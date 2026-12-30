/*
 * libisim_host: the simulator "device" — window, input, software rendering and
 * system chrome. Guest UIKit calls these isim-private functions (install name
 * /usr/lib/libisim_host.dylib). Rendering: cairo + pango into an ARGB surface
 * presented through an SDL3 window surface (no GPU path).
 *
 * Environment:
 *   ISIM_DEVICE    iphone15 (default) | iphonese | ipad
 *   ISIM_ZOOM      window zoom factor (default 1)
 *   ISIM_HEADLESS  1 = no window (use with ISIM_SCRIPT)
 *   ISIM_SCRIPT    "wait S; tap X Y; drag X1 Y1 X2 Y2; shot FILE.png; quit" (points)
 *                  "tapid ID; holdid ID S" (view by accessibilityIdentifier), "type TEXT", "key backspace|return|tab|escape", "dump" (view tree), "taptext TEXT" (view showing that text)
 *                  shell only: "home", "launch BUNDLE-ID", "lock", "unlock", "switcher", "notifications", "controlcenter",
 *                  "spotlight", "siri [PHRASE]", "visualintelligence LABEL[,LABEL...]", "island", "bgtask BUNDLE-ID TASK-ID", "openurl URL", "homepage N|library", "iconstyle STYLE [#RRGGBB] [small|large]", "swipehome left|right",
 *                  "push BUNDLE-ID FILE", "handoff TYPE [URL] [TITLE]", "terminate BUNDLE-ID", "appclip URL|register|unregister|expire|list ...",
 *                  "focus [dnd|personal|work|sleep|off]", "actionbutton [assign CONTROL]", "lockcontrol left|right CONTROL",
 *                  "silent [on|off]" (Silent Mode: the Ring/Silent switch),
 *                  "standby on|off", "lockscreen customize|done"
 *
 * Shell mode (`isim boot`): isim_shell_main() owns the window; every app (home screen, Settings,
 * installed apps) is a child process ("client") that renders into a shared-memory surface and
 * receives input/lifecycle events over a socket (ISIM_CLIENT_SOCK / ISIM_CLIENT_SURFACE).
 */
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <cairo.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>
#include <hb.h>
#include <hb-ot.h>
#include <fontconfig/fontconfig.h>
#include <fontconfig/fcfreetype.h>
#include <libgen.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/prctl.h>

#include "runtime.h"
#include "glass_color.h"
#include "host_paint.h"
#include "platform.h"
#include "host_crypto.h"
/* host_pki.c */
ISIM_GUEST_ABI int isim_pki_available(void); const char *isim_pki_error(void);
ISIM_GUEST_ABI int isim_pki_generate(int, int, uint8_t *, size_t *); int isim_pki_public(int, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_key_bits(int, const uint8_t *, size_t, int);
ISIM_GUEST_ABI int isim_pki_sign(int, const uint8_t *, size_t, int, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_verify(int, const uint8_t *, size_t, int, const uint8_t *, size_t, const uint8_t *, size_t);
ISIM_GUEST_ABI int isim_pki_encrypt(const uint8_t *, size_t, int, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_decrypt(const uint8_t *, size_t, int, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_ecdh(const uint8_t *, size_t, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_cert_parse(const uint8_t *, size_t, char *, size_t);
ISIM_GUEST_ABI int isim_pki_key_der(int, const uint8_t *, size_t, uint8_t *, size_t *);
ISIM_GUEST_ABI int isim_pki_trust(const uint8_t *, const size_t *, int, const uint8_t *, const size_t *, int, int, int, const char *, double, char *, size_t, int *);
ISIM_GUEST_ABI int isim_pki_trust_ex(const uint8_t *, const size_t *, int, const uint8_t *, const size_t *, int, int, int, const char *, double, int, const uint8_t *, size_t, int, char *, size_t, int *, int *);
ISIM_GUEST_ABI int isim_pki_pkcs12(const uint8_t *, size_t, const char *, uint8_t *, size_t *, int *, uint8_t *, size_t, size_t *, int *);

struct isim_device { double width, height, scale, safe_top, safe_bottom, corner_radius; int has_island; char name[48];
                     double safe_left, safe_right; int orientation; };   /* orientation: UIInterfaceOrientation (0 = portrait) */
struct isim_event { int type, pad; double x, y, timestamp; int key, mods; char text[1024]; };
enum { EV_NONE, EV_TOUCH_DOWN, EV_TOUCH_MOVE, EV_TOUCH_UP, EV_QUIT, EV_KEY, EV_TEXT, EV_REDRAW, EV_ID_DOWN, EV_ID_UP, EV_DUMP, EV_TEXT_DOWN, EV_TEXT_UP,
       EV_BACKGROUND, EV_FOREGROUND, EV_SETTINGS, EV_LAUNCH_ID, EV_OPEN_URL, EV_HOME /* shell-internal */, EV_KEY_UP, EV_NOTIFICATION_RESPONSE,
       EV_DEVICE_ORIENTATION /* key = UIDeviceOrientation */,
       EV_SYSTEM = 50 /* text: a system message for the app (shell_system.inc) */, EV_SHELL_CMD = 51 /* shell-internal: script system command */ };
/* shell <-> client protocol (SOCK_SEQPACKET, fixed-size messages) */
struct shell_msg { int type; struct isim_event ev; char a[1536], b[1536], c[1536]; };
enum { SM_EVENT = 1, SM_FRAME, SM_LAUNCH, SM_SETTINGS, SM_HOME, SM_TERMINATE_OTHERS, SM_TERMINATE_APP, SM_ICON, SM_RESTART_SYSTEM, SM_NOTIFY, SM_ORIENT /* a = UIInterfaceOrientation of the client's screen */,
       SM_DEFER_EDGES /* a = screen edges (UIRectEdge bits) whose system gestures the app defers */,
       SM_PHONE_COMPAT /* this client uses the iPhone compatibility canvas on an iPad */,
       SM_SYSTEM = 40 /* a = verb, b/c = arguments (shell_system.inc) */ };
static int client_sock = -1, client_wake[2] = { -1, -1 };
static unsigned char *client_pixels;
static size_t client_bytes;

static struct isim_device dev;
static struct isim_device portrait_dev;             /* the preset, upright */
static int phone_compat;
static int device_orient = 1;                       /* UIDeviceOrientation: 1 portrait, 2 upside down, 3 landscape left, 4 landscape right */
static double zoom = 1, px_scale = 1;
static int headless;
static SDL_Window *win;
static cairo_surface_t *surf;
/* The drawing target: the screen, or a thread's own target (a bitmap or PDF context, an offscreen image) while that
   thread draws into one. Per thread, like UIKit's graphics context stack: a context drawn on another thread never
   becomes the main thread's target mid-frame (#717). */
static cairo_t *screen_cr;
static _Thread_local cairo_t *thread_cr;
#define cr (thread_cr ? thread_cr : screen_cr)
static PangoContext *pctx, *optical_ctx;
static int surf_w, surf_h;
static double t0;
static struct isim_device oriented(int o);

/* ---------------- script ---------------- */
static char *script, *script_pos;
static int shell_mode;                  /* this process is the device shell (isim boot): system script commands go to it */
static double script_resume;
static struct isim_event pending[16]; static int npending;

static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }
ISIM_GUEST_ABI double isim_time(void) { return now() - t0; }
/* the simulator window around the screen: toolbar, device bezel, menus and forms (window_chrome.inc) */
static void window_show(cairo_surface_t *screen);          /* presents a screen frame (device pixels) in the window */
static void window_redraw(void);                           /* presents the last frame again (the chrome changed) */
static void window_size(int *w, int *h);                   /* the window's size in points for the current screen */
static void window_resize(void);
static int chrome_sdl_event(SDL_Event *e, struct isim_event *ev);   /* 2: ev filled, 1: consumed, 0: pass on (mapped) */
static int chrome_script_cmd(const char *cmd, const char *args);
static void chrome_tick(void);
static int chrome_wait_ms(int ms);
static void window_title(void);
static void window_sdl_hints(void);                        /* after SDL_Init (video), before the first window surface */
static int text_input_on;                                  /* the app asked for text input (isim_text_input) */
static int capture_buttons;                                /* AVKit: a capture event interaction takes the volume buttons */
#include "host_input.inc"             /* second finger, hover, IME composition, voiceover script commands */

/* script commands passed to the app as they are ("VERB ARGS"): its UIKit handles them (isim_sys_event) */
static int is_app_verb(const char *cmd) {
    static const char *verbs[] = { "attributions", "fullpage", "tilt", "guidedaccess", "accessibility", "takescreenshot", "privacy", "biometry",
                                   "cameracontrol", "camerapressure", "videoeffect", "midi", "ar", "shareplay", "gamesave", NULL };
    for (int i = 0; verbs[i]; i++) if (!strcmp(cmd, verbs[i])) return 1;
    return 0;
}
/* device presets (points, scale, safe areas, display corner radius, cutout: 0 none, 1 Dynamic Island, 2 notch) */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"     /* orientation fields default to 0 */
/* minos: the first iOS release the device runs (what it shipped with), like the device type's minimum runtime
   in Xcode/CoreSimulator: a device is never paired with an older runtime. None of these presets is dropped by iOS 27. */
static const struct { const char *id; struct isim_device d; int min_major, min_minor; } devices[] = {
    { "iphonese",       { 375, 667, 2, 20, 0, 0, 0, "iPhone SE (3rd generation)" }, 15, 4 },
    { "iphone13mini",   { 375, 812, 3, 50, 34, 44, 2, "iPhone 13 mini" }, 15, 0 },
    { "iphone14",       { 390, 844, 3, 47, 34, 47, 2, "iPhone 14" }, 16, 0 },
    { "iphone15",       { 393, 852, 3, 59, 34, 55, 1, "iPhone 15" }, 17, 0 },
    { "iphone15plus",   { 430, 932, 3, 59, 34, 55, 1, "iPhone 15 Plus" }, 17, 0 },
    { "iphone15promax", { 430, 932, 3, 59, 34, 55, 1, "iPhone 15 Pro Max" }, 17, 0 },
    { "iphone16plus",   { 430, 932, 3, 59, 34, 55, 1, "iPhone 16 Plus" }, 18, 0 },
    { "iphone16pro",    { 402, 874, 3, 62, 34, 62, 1, "iPhone 16 Pro" }, 18, 0 },
    { "iphone16promax", { 440, 956, 3, 62, 34, 62, 1, "iPhone 16 Pro Max" }, 18, 0 },
    { "iphone16e",      { 390, 844, 3, 47, 34, 47, 2, "iPhone 16e" }, 18, 3 },
    { "iphone17",       { 402, 874, 3, 62, 34, 62, 1, "iPhone 17" }, 26, 0 },
    { "iphoneair",      { 420, 912, 3, 62, 34, 62, 1, "iPhone Air" }, 26, 0 },
    { "iphone17pro",    { 402, 874, 3, 62, 34, 62, 1, "iPhone 17 Pro" }, 26, 0 },
    { "iphone17promax", { 440, 956, 3, 62, 34, 62, 1, "iPhone 17 Pro Max" }, 26, 0 },
    { "ipadmini",       { 744, 1133, 2, 24, 20, 21, 0, "iPad mini (6th generation)" }, 15, 0 },
    { "ipada16",        { 820, 1180, 2, 24, 20, 18, 0, "iPad (A16)" }, 18, 4 },
    { "ipad",           { 820, 1180, 2, 24, 20, 18, 0, "iPad Air 11-inch (M2)" }, 17, 5 },
    { "ipadair11",      { 820, 1180, 2, 24, 20, 18, 0, "iPad Air 11-inch (M2)" }, 17, 5 },
    { "ipadair13",      { 1024, 1366, 2, 24, 20, 18, 0, "iPad Air 13-inch (M2)" }, 17, 5 },
    { "ipadpro11",      { 834, 1210, 2, 24, 20, 18, 0, "iPad Pro 11-inch (M4)" }, 17, 5 },
    { "ipadpro13",      { 1032, 1376, 2, 24, 20, 18, 0, "iPad Pro 13-inch (M4)" }, 17, 5 },
    /* iPhone Duo, folded: the cover display. 466 x 678 pt at 3x and the 59 pt corners are the device type's (Xcode 27.2
       beta 2's capabilities.plist, as read by a third party; Apple's specs: 1398 x 2034 px). The safe areas are
       estimated: no status bar band at the top, a status bar and camera strip down the right edge (84 pt) and the home
       indicator (34 pt), as one third-party listing gives them; the hinge-side corners (8 pt) are drawn round. */
    { "iphoneduo",      { 466, 678, 3, 0, 34, 59, 0, "iPhone Duo", 0, 84 }, 27, 1 },
};
/* foldable presets: the inner display, upright as the device is held open (twice the cover's width). iPhone Duo:
   951 x 669 pt at 3x, the device type's landscape-native panel (2007 x 2853 px, native orientation 270), with 55 pt
   corners; its safe areas (a 24 pt status bar at the top, the home indicator's 20 pt) are estimated. */
static const struct { const char *id; struct isim_device d; } inner_displays[] = {
    { "iphoneduo",      { 951, 669, 3, 24, 20, 55, 0, "iPhone Duo" } },
};
#pragma GCC diagnostic pop
/* the fold (script `fold open|closed`, ISIM_FOLD): which display a foldable preset shows */
static struct isim_device outer_dev;                     /* the preset folded (the cover display), upright */
static int fold_inner = -1;                              /* its inner display (inner_displays), -1: not foldable */
static int fold_open;                                    /* the device is unfolded */
static double fold_angle;                                /* the hinge, in degrees: 0 closed .. 180 flat (script `fold angle N`) */
#define FOLD_INNER_MIN 30                                /* from this angle the inner display is in use (proposed: Apple does not say) */
/* a fold command's argument (open, closed, toggle, angle N or N): the angle it asks for, or -1 */
static double fold_parse(const char *arg) {
    double a;
    if (!strncmp(arg, "open", 4)) return 180;
    if (!strncmp(arg, "closed", 6)) return 0;
    if (!strncmp(arg, "toggle", 6)) return fold_open ? 0 : 180;
    if (!strncmp(arg, "angle", 5)) arg += 5;
    char *end;
    a = strtod(arg, &end);
    if (end == arg) return -1;
    return a < 0 ? 0 : a > 180 ? 180 : a;
}
static int fold_letterbox;                               /* this app keeps the cover's size on the inner display */
static int dev_is_pad(void);
static int fold_letterboxed_app(void);
static void device_from_env(void) {
    const char *d = getenv("ISIM_DEVICE");
    dev = devices[3].d;                                   /* iPhone 15 */
    int found = !d;
    for (size_t i = 0; d && i < sizeof devices / sizeof *devices; i++) if (!strcmp(devices[i].id, d)) { dev = devices[i].d; found = 1; }
    if (!found) {
        fprintf(stderr, "isim: unknown device '%s'; available:", d);
        for (size_t i = 0; i < sizeof devices / sizeof *devices; i++) fprintf(stderr, " %s", devices[i].id);
        fprintf(stderr, " (using iPhone 15)\n");
    }
    const char *z = getenv("ISIM_ZOOM"); if (z) zoom = atof(z) > 0.1 ? atof(z) : 1;
    dev.orientation = 1;
    outer_dev = dev;
    for (size_t i = 0; d && i < sizeof inner_displays / sizeof *inner_displays; i++) if (!strcmp(inner_displays[i].id, d)) fold_inner = (int)i;
    const char *f = getenv("ISIM_FOLD");
    fold_angle = f ? fold_parse(f) : 0;                  /* open, closed or an angle */
    if (fold_angle < 0) fold_angle = 0;
    fold_open = fold_inner >= 0 && fold_angle >= FOLD_INNER_MIN;
    if (fold_open && getenv("ISIM_CLIENT_SOCK") && fold_letterboxed_app()) fold_letterbox = 1;   /* launched unfolded */
    if (fold_open && !fold_letterbox) { dev = inner_displays[fold_inner].d; dev.orientation = 1; }
    portrait_dev = dev;
    const char *o = getenv("ISIM_DEVICE_ORIENTATION");     /* set by the shell for apps launched while turned */
    if (o && atoi(o) >= 1 && atoi(o) <= 4) device_orient = atoi(o);
}

/* ---- iOS version (isim --os, ISIM_OS_VERSION). isim supports the API levels of iOS 17, 18, 26 and 27; the
   selected version is what UIDevice/ProcessInfo report, what #available / @available answer (libSystem's
   __isPlatformVersionAtLeast) and which look the system draws (Liquid Glass from 26). Pairing follows Xcode:
   an explicitly requested version older than the device's first iOS is an error (like `simctl create` with
   an incompatible runtime); without one (or with the device data's remembered version) the nearest valid
   version is used and logged. ---- */
static const int isim_os_majors[] = { 17, 18, 26, 27 };
#define ISIM_OS_DEFAULT_MAJOR 18
static int os_parse(const char *s, int v[3]) {
    v[0] = v[1] = v[2] = 0;
    if (!s || !*s) return 0;
    char tail = 0; int n = sscanf(s, "%d.%d.%d%c", &v[0], &v[1], &v[2], &tail);
    if (n < 1 || n > 3 || v[1] < 0 || v[1] > 9 || v[2] < 0 || v[2] > 9) return 0;
    for (size_t i = 0; i < sizeof isim_os_majors / sizeof *isim_os_majors; i++) if (isim_os_majors[i] == v[0]) return 1;
    return 0;
}
static int os_cmp(const int a[3], int maj, int min) { return a[0] != maj ? a[0] - maj : a[1] - min; }
static int device_index(const char *id) {
    for (size_t i = 0; i < sizeof devices / sizeof *devices; i++) if (!strcmp(devices[i].id, id)) return (int)i;
    return -1;
}
/* versions a device can run: "17.0 18.0 26.0 27.0" (its first supported point release when newer than N.0) */
static void device_versions(int di, char *out, size_t cap) {
    out[0] = 0;
    for (size_t i = 0; i < sizeof isim_os_majors / sizeof *isim_os_majors; i++) {
        int m = isim_os_majors[i], mi = 0;
        if (m < devices[di].min_major) continue;
        if (m == devices[di].min_major) mi = devices[di].min_minor;
        size_t l = strlen(out); snprintf(out + l, cap - l, "%s%d.%d", l ? " " : "", m, mi);
    }
}
static void os_format(const int v[3], char *out, size_t cap) {
    if (v[2]) snprintf(out, cap, "%d.%d.%d", v[0], v[1], v[2]); else snprintf(out, cap, "%d.%d", v[0], v[1]);
}
/* ---- the environment Apple's Simulator gives apps (SIMULATOR_*): DeviceKit, analytics and crash SDKs read them to
   tell a simulator from a device and to name the model. Set once per run for the apps this process starts. ---- */
static const struct { const char *id, *model; } model_ids[] = {
    { "iphonese", "iPhone14,6" }, { "iphone13mini", "iPhone14,4" }, { "iphone14", "iPhone14,7" }, { "iphone15", "iPhone15,4" },
    { "iphone15plus", "iPhone15,5" }, { "iphone15promax", "iPhone16,2" }, { "iphone16pro", "iPhone17,1" },
    { "iphone16promax", "iPhone17,2" }, { "iphone17", "iPhone18,3" }, { "iphoneair", "iPhone18,4" }, { "iphone17pro", "iPhone18,1" },
    { "iphone17promax", "iPhone18,2" }, { "ipadmini", "iPad14,1" }, { "ipad", "iPad14,8" }, { "ipadair11", "iPad14,8" },
    { "ipadpro11", "iPad16,3" }, { "ipadpro13", "iPad16,5" }, { "iphone16plus", "iPhone17,4" }, { "iphone16e", "iPhone17,5" },
    { "ipadair13", "iPad14,10" }, { "ipada16", "iPad15,7" }, { "iphoneduo", "iPhone19,4" },
};
const char *isim_sysroot(void);
/* the device's UDID: made once and kept with its data (<isim data>/Library/isim/UDID), like a CoreSimulator device's */
static void device_udid(char *out, size_t cap) {
    char dir[1024], path[1100];
    const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(dir, sizeof dir, "%s", data);
    else snprintf(dir, sizeof dir, "%s/.local/share/isim", home ? home : "");
    snprintf(path, sizeof path, "%s/Library/isim/UDID", dir);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[64] = "";
        if (fgets(line, sizeof line, f) && strlen(line) >= 36) { line[36] = 0; snprintf(out, cap, "%s", line); fclose(f); return; }
        fclose(f);
    }
    unsigned char r[16];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, r, sizeof r) != sizeof r) for (int i = 0; i < 16; i++) r[i] = (unsigned char)(rand() ^ (i * 37));
    if (fd >= 0) close(fd);
    r[6] = (r[6] & 0x0f) | 0x40; r[8] = (r[8] & 0x3f) | 0x80;          /* version 4 */
    snprintf(out, cap, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", r[0], r[1], r[2], r[3], r[4], r[5],
             r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    char lib[1100]; snprintf(lib, sizeof lib, "%s/Library", dir); mkdir(dir, 0755); mkdir(lib, 0755);
    snprintf(lib, sizeof lib, "%s/Library/isim", dir); mkdir(lib, 0755);
    if ((f = fopen(path, "w"))) { fprintf(f, "%s\n", out); fclose(f); }
}
static void simulator_env(int di, const char *version) {
    const char *model = "iPhone15,4";
    for (size_t i = 0; i < sizeof model_ids / sizeof *model_ids; i++) if (!strcmp(model_ids[i].id, devices[di].id)) model = model_ids[i].model;
    char udid[64], v[300], dir[1024];
    device_udid(udid, sizeof udid);
    const struct isim_device *d = &devices[di].d;
    setenv("SIMULATOR_MODEL_IDENTIFIER", model, 1);
    setenv("SIMULATOR_DEVICE_NAME", d->name, 1);
    setenv("SIMULATOR_RUNTIME_VERSION", version, 1);
    setenv("SIMULATOR_UDID", udid, 1);
    const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(dir, sizeof dir, "%s", data); else snprintf(dir, sizeof dir, "%s/.local/share/isim", home ? home : "");
    setenv("SIMULATOR_SHARED_RESOURCES_DIRECTORY", dir, 1);            /* the device's data, as CoreSimulator's .../data */
    const char *root = isim_sysroot();
    if (root && *root) setenv("SIMULATOR_ROOT", root, 1);              /* the runtime root: isim's SDK */
    if (home && !getenv("SIMULATOR_HOST_HOME")) setenv("SIMULATOR_HOST_HOME", home, 1);
    snprintf(v, sizeof v, "%.0f", d->width * d->scale); setenv("SIMULATOR_MAINSCREEN_WIDTH", v, 1);
    snprintf(v, sizeof v, "%.0f", d->height * d->scale); setenv("SIMULATOR_MAINSCREEN_HEIGHT", v, 1);
    snprintf(v, sizeof v, "%.1f", d->scale); setenv("SIMULATOR_MAINSCREEN_SCALE", v, 1);
    snprintf(v, sizeof v, "CoreSimulator isim - Device: %s (%s) - Runtime: iOS %s - DeviceType: %s", d->name, udid, version, d->name);
    setenv("SIMULATOR_VERSION_INFO", v, 1);
}

/* Resolves ISIM_OS_VERSION for this device (and exports it for the apps the process starts).
   Returns 0, or 2 after printing why the requested combination is invalid. */
int isim_os_select(void) {
    if (getenv("ISIM_CLIENT_SOCK")) return 0;                         /* an app under the shell: chosen by the shell */
    const char *did = getenv("ISIM_DEVICE"); if (!did || !*did) did = "iphone15";
    int di = device_index(did); if (di < 0) di = device_index("iphone15");   /* device_from_env reports unknown names */
    const char *dname = devices[di].d.name;
    int v[3]; char buf[32], list[64]; device_versions(di, list, sizeof list);
    const char *req = getenv("ISIM_OS_VERSION");
    if (req && *req) {
        if (!os_parse(req, v)) {
            fprintf(stderr, "isim: iOS %s is not supported; choose --os 17, 18, 26 or 27 (or a point release such as 17.5)\n", req);
            return 2;
        }
        if (os_cmp(v, devices[di].min_major, devices[di].min_minor) < 0) {
            fprintf(stderr, "isim: %s requires iOS %d.%d or later; iOS %s is not available for it (like Xcode, isim does not pair a "
                            "device with an older runtime). Available: %s. Choose a matching --os or another --device.\n",
                    dname, devices[di].min_major, devices[di].min_minor, req, list);
            return 2;
        }
    } else {
        const char *soft = getenv("ISIM_OS_DEFAULT");                 /* the device data's remembered version */
        int from_data = soft && *soft && os_parse(soft, v);
        if (!from_data) { v[0] = ISIM_OS_DEFAULT_MAJOR; v[1] = v[2] = 0; }
        if (os_cmp(v, devices[di].min_major, devices[di].min_minor) < 0) {
            char was[32]; os_format(v, was, sizeof was);
            /* nearest valid: the device's first supported release (or the next supported major) */
            int nv[3] = { 0, 0, 0 };
            for (size_t i = 0; i < sizeof isim_os_majors / sizeof *isim_os_majors && !nv[0]; i++) {
                if (isim_os_majors[i] < devices[di].min_major) continue;
                nv[0] = isim_os_majors[i]; nv[1] = isim_os_majors[i] == devices[di].min_major ? devices[di].min_minor : 0;
            }
            memcpy(v, nv, sizeof nv);
            os_format(v, buf, sizeof buf);
            fprintf(stderr, "isim: %s requires iOS %d.%d or later; using iOS %s instead of the %s iOS %s (pass --os to choose: %s)\n",
                    dname, devices[di].min_major, devices[di].min_minor, buf, from_data ? "device data's" : "default", was, list);
        }
    }
    os_format(v, buf, sizeof buf);
    setenv("ISIM_OS_VERSION", buf, 1);
    simulator_env(di, buf);
    return 0;
}
/* isim-runtime --list-devices: id, name, supported iOS versions */
void isim_list_devices(void) {
    printf("%-16s %-28s %s\n", "DEVICE", "NAME", "iOS VERSIONS");
    for (size_t i = 0; i < sizeof devices / sizeof *devices; i++) {
        if (!strcmp(devices[i].id, "ipad")) continue;                 /* alias of ipadair11 */
        char list[64]; device_versions((int)i, list, sizeof list);
        printf("%-16s %-28s %s\n", devices[i].id, devices[i].d.name, list);
    }
}
/* the selected version, parsed (guest frameworks: UIKit's look, SwiftUI): major*10000 + minor*100 + patch */
ISIM_GUEST_ABI int isim_os_version(void) {
    int v[3]; const char *e = getenv("ISIM_OS_VERSION");
    if (!os_parse(e, v)) { v[0] = ISIM_OS_DEFAULT_MAJOR; v[1] = v[2] = 0; }
    return v[0] * 10000 + v[1] * 100 + v[2];
}

ISIM_GUEST_ABI void isim_device_metrics(struct isim_device *out) { if (!dev.width) device_from_env(); *out = dev; }

/* iPadOS presents an iPhone-only app on an iPhone-sized compatibility canvas. Keep the physical device's name for
   diagnostics, but use iPhone SE geometry and scale for every guest UIKit decision. The shell retains the physical
   iPad geometry and composites this smaller client surface into it. */
ISIM_GUEST_ABI void isim_set_phone_compatibility_mode(void) {
    if (!dev.width) device_from_env();
    if (!dev_is_pad() || phone_compat) return;
    char physical_name[sizeof portrait_dev.name]; snprintf(physical_name, sizeof physical_name, "%s", portrait_dev.name);
    portrait_dev = devices[0].d;                    /* 375 x 667 pt, scale 2: the classic compatibility size */
    snprintf(portrait_dev.name, sizeof portrait_dev.name, "%s", physical_name);
    phone_compat = 1;
    dev = oriented(dev.orientation ? dev.orientation : 1);
}

/* ---- orientation. The device (portrait geometry from the preset) can be turned (Ctrl+Left/Right, script
   `rotate`); each app then picks its interface orientation and the screen takes that shape: landscape swaps
   width/height, moves the sensor housing to a side (left/right safe areas), and hides the iPhone status bar. ---- */
static int dev_is_pad(void) { if (!portrait_dev.width) device_from_env(); return fmin(portrait_dev.width, portrait_dev.height) >= 700; }
static struct isim_device oriented(int o) {        /* o: UIInterfaceOrientation 1 portrait, 2 upside down, 3 landscape right, 4 landscape left */
    if (!portrait_dev.width) device_from_env();
    struct isim_device d = portrait_dev;
    d.orientation = o < 1 ? 1 : o;
    int pad = dev_is_pad();
    if (portrait_dev.safe_right > 0) {            /* a side strip (iPhone Duo's cover): it turns with the screen */
        double t = portrait_dev.safe_top, b = portrait_dev.safe_bottom, l = portrait_dev.safe_left, r = portrait_dev.safe_right;
        if (o == 3 || o == 4) { d.width = portrait_dev.height; d.height = portrait_dev.width; }
        if (o == 2) { d.safe_top = t; d.safe_bottom = b; d.safe_left = r; d.safe_right = l; }
        else if (o == 3) { d.safe_top = r; d.safe_bottom = l; d.safe_left = t; d.safe_right = b > 21 ? 21 : b; }   /* the home indicator: 21 pt */
        else if (o == 4) { d.safe_top = l; d.safe_bottom = r; d.safe_left = b > 21 ? 21 : b; d.safe_right = t; }
        return d;
    }
    if (o == 3 || o == 4) {
        d.width = portrait_dev.height; d.height = portrait_dev.width;
        if (pad) { d.safe_left = d.safe_right = 0; }
        else {          /* status bar hidden; the cutout's side and the opposite one are inset; home indicator band 21 */
            d.safe_top = 0; d.safe_bottom = portrait_dev.has_island ? 21 : 0;
            d.safe_left = d.safe_right = portrait_dev.has_island ? portrait_dev.safe_top : 0;
        }
    }
    return d;
}
ISIM_GUEST_ABI int isim_device_orientation(void) { return device_orient; }
/* the fold, as this app sees it: 0 not a foldable device, 1 folded (or letterboxed on the inner display), 2 unfolded */
ISIM_GUEST_ABI int isim_device_fold_state(void) {
    if (!portrait_dev.width) device_from_env();
    return fold_inner < 0 ? 0 : fold_open && !fold_letterbox ? 2 : 1;
}
/* the hinge's angle in degrees (0 closed, 180 flat), or -1 on a device that does not fold */
ISIM_GUEST_ABI double isim_device_hinge_angle(void) {
    if (!portrait_dev.width) device_from_env();
    return fold_inner < 0 ? -1 : fold_angle;
}
/* the device folds or unfolds: the screen becomes the other display, in the same orientation */
static void fold_set(int open) {
    if (!portrait_dev.width) device_from_env();
    fold_open = open;
    struct isim_device p = open && !fold_letterbox ? inner_displays[fold_inner].d : outer_dev;
    p.orientation = 1;
    portrait_dev = p;
    dev = oriented(dev.orientation ? dev.orientation : 1);
}
/* apps linked against an Apple SDK older than iOS 27.1 keep the cover's size on the inner display, letterboxed with
   black borders, as on iPhone Duo; isim's own SDK (version 0.0) has the 27.1 APIs, so its apps resize */
uint32_t isim_main_executable_sdk(void);
static void make_surface(void);
static int fold_letterboxed_app(void) { uint32_t s = isim_main_executable_sdk(); return s && s < 0x1b0100; }
/* under the shell: the device folded or unfolded ("fold open|closed"). Returns 1 when the app's screen changed (UIKit
   then resizes the scenes), 0 when a letterboxed app keeps its size (the shell scales its canvas) */
static int client_fold(int open) {
    if (fold_inner < 0 || open == fold_open) return 0;
    if (fold_letterboxed_app()) {
        fold_letterbox = open; fold_set(open);
        struct shell_msg m = { .type = SM_PHONE_COMPAT };
        snprintf(m.a, sizeof m.a, "%g", open ? portrait_dev.width : 0); snprintf(m.b, sizeof m.b, "%g", portrait_dev.height);
        send(client_sock, &m, sizeof m, MSG_NOSIGNAL);
        return 0;
    }
    fold_set(open);
    make_surface();
    return 1;
}
static void send_orient_to_shell(int o);
static void make_surface(void);
/* the app's screen takes interface orientation o; returns 1 if the geometry changed */
ISIM_GUEST_ABI int isim_set_orientation(int o) {
    if (!dev.width) device_from_env();
    if (o < 1 || o > 4 || o == (dev.orientation ? dev.orientation : 1)) return 0;
    struct isim_device old = dev;
    dev = oriented(o);
    if (old.width == dev.width && old.height == dev.height) { send_orient_to_shell(o); return 1; }
    if (cr) make_surface();
    window_resize();
    send_orient_to_shell(o);
    return 1;
}

static void send_orient_to_shell(int o) {
    if (client_sock < 0) return;
    struct shell_msg m = { .type = SM_ORIENT }; snprintf(m.a, sizeof m.a, "%d", o);
    send(client_sock, &m, sizeof m, MSG_NOSIGNAL);
}
static void system_width_matrix(FcPattern *pattern, gpointer data);
/* Pango's default map is thread-local. A worker that registers an app
   font invalidates its own map, but the layout map may still cache a
   missing glyph. Refresh that map on the drawing thread before use. */
static _Thread_local PangoFontMap *local_layout_map;
static int fonts_pending;
/* the Pango context the isim_text_* functions lay text out with (the shell, which has no app surface, makes it for
   the status bar it draws over its overlays) */
static void text_context(cairo_t *c) {
    if (!pctx) {
        pctx = pango_cairo_create_context(c);
        pango_cairo_context_set_resolution(pctx, 72);
        PangoFontMap *map = pango_context_get_font_map(pctx);
        local_layout_map = map;
        if (PANGO_IS_FC_FONT_MAP(map)) pango_fc_font_map_set_default_substitute(PANGO_FC_FONT_MAP(map), system_width_matrix, NULL, NULL);
        /* Keep custom, monospaced and legacy layouts on the normal
           context. TextKit can retain a layout across other text draws. */
        optical_ctx = pango_cairo_create_context(c);
        pango_cairo_context_set_resolution(optical_ctx, 72);
        pango_context_set_round_glyph_positions(optical_ctx, FALSE);
    }
    cairo_font_options_t *fo = cairo_font_options_create();
    cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_OFF);   /* advances independent of the pixel scale: measure == draw */
    pango_cairo_context_set_font_options(pctx, fo);
    /* iOS draws the system font's own outlines, at fractional positions */
    cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_NONE);
    pango_cairo_context_set_font_options(optical_ctx, fo);
    cairo_font_options_destroy(fo);
}
static void prepare_text(cairo_t *c) {
    if (!pctx) text_context(c);
    if (!__atomic_load_n(&fonts_pending, __ATOMIC_ACQUIRE) ||
        !__atomic_exchange_n(&fonts_pending, 0, __ATOMIC_ACQ_REL)) return;
    PangoFontMap *map = pango_context_get_font_map(pctx);
    if (PANGO_IS_FC_FONT_MAP(map)) pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(map));
}
static void make_surface(void) {
    if (screen_cr) { cairo_destroy(screen_cr); cairo_surface_destroy(surf); }
    surf_w = (int)lround(dev.width * px_scale); surf_h = (int)lround(dev.height * px_scale);
    /* under the shell the app draws privately and publishes whole frames (no tearing while the shell reads) */
    surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, surf_w, surf_h);
    screen_cr = cairo_create(surf);
    text_context(screen_cr);
}

/* The desktop identity of isim's windows: the app id "dev.isim.Simulator" (Wayland app_id, X11 WM_CLASS; the desktop
   entry from `isim desktop install` names it in StartupWMClass, so the dock groups the window with the launcher) and
   the window icon (icons/, rendered by build.py to ../share/icons next to the runtime). Call before SDL_Init. */
static void app_identity(void) {
    SDL_SetAppMetadata("isim Simulator", NULL, "dev.isim.Simulator");
}
static void window_icon(SDL_Window *w) {
    char self[PATH_MAX]; int n = isim_self_path(self, sizeof self);
    if (n <= 0) return;
    self[n] = 0;
    char *slash = strrchr(self, '/'); if (!slash) return;
    *slash = 0;
    char path[PATH_MAX + 64]; snprintf(path, sizeof path, "%s/../share/icons/hicolor/256x256/apps/dev.isim.Simulator.png", self);
    if (access(path, R_OK)) return;
    cairo_surface_t *png = cairo_image_surface_create_from_png(path);
    if (cairo_surface_status(png) == CAIRO_STATUS_SUCCESS) {
        int iw = cairo_image_surface_get_width(png), ih = cairo_image_surface_get_height(png);
        SDL_Surface *s = SDL_CreateSurface(iw, ih, SDL_PIXELFORMAT_ARGB8888);
        if (s) {
            /* cairo's ARGB32 is premultiplied, SDL's ARGB8888 is not */
            const unsigned char *src = cairo_image_surface_get_data(png); int ss = cairo_image_surface_get_stride(png);
            for (int y = 0; y < ih; y++) {
                const uint32_t *in = (const uint32_t *)(src + (size_t)y * ss);
                uint32_t *out = (uint32_t *)((unsigned char *)s->pixels + (size_t)y * s->pitch);
                for (int x = 0; x < iw; x++) {
                    uint32_t p = in[x], a = p >> 24;
                    if (a == 0 || a == 255) { out[x] = p; continue; }
                    uint32_t r = ((p >> 16) & 255) * 255 / a, g = ((p >> 8) & 255) * 255 / a, b = (p & 255) * 255 / a;
                    out[x] = a << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
                }
            }
            SDL_SetWindowIcon(w, s);
            SDL_DestroySurface(s);
        }
    }
    cairo_surface_destroy(png);
}

ISIM_GUEST_ABI int isim_display_open(const char *title) {
    if (!dev.width) device_from_env();
    t0 = now();
    if (getenv("ISIM_CLIENT_SOCK")) {              /* running under the shell: draw into its shared surface */
        client_sock = atoi(getenv("ISIM_CLIENT_SOCK"));
        px_scale = atof(getenv("ISIM_CLIENT_SCALE"));
        headless = 1;
        int w = (int)lround(dev.width * px_scale), h = (int)lround(dev.height * px_scale);
        const char *sb = getenv("ISIM_CLIENT_SURFACE_BYTES");   /* a foldable's surface holds either display */
        client_bytes = sb && strtoull(sb, NULL, 10) >= (size_t)w * h * 4 ? (size_t)strtoull(sb, NULL, 10) : (size_t)w * h * 4;
        client_pixels = isim_shm_map(atoi(getenv("ISIM_CLIENT_SURFACE")), client_bytes, 1);
        if (!client_pixels) { perror("isim client: map surface"); exit(1); }
        if (pipe2(client_wake, O_NONBLOCK | O_CLOEXEC)) perror("isim client: pipe");
        make_surface();
        if (phone_compat || fold_letterbox) {
            struct shell_msg m = { .type = SM_PHONE_COMPAT };
            snprintf(m.a, sizeof m.a, "%g", portrait_dev.width); snprintf(m.b, sizeof m.b, "%g", portrait_dev.height);
            send(client_sock, &m, sizeof m, MSG_NOSIGNAL);
        }
        return 0;
    }
    headless = getenv("ISIM_HEADLESS") && atoi(getenv("ISIM_HEADLESS"));
    if (getenv("ISIM_SCRIPT")) { script = strdup(getenv("ISIM_SCRIPT")); script_pos = script; }
    if (!headless) {
        app_identity();
        if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "isim host: SDL_Init failed: %s (falling back to headless)\n", SDL_GetError()); headless = 1; }
        else window_sdl_hints();
    }
    if (!headless) {
        (void)title;                                 /* the window shows the device: "isim — iPhone 15 · iOS 18" */
        int ww, wh; window_size(&ww, &wh);
        win = SDL_CreateWindow("isim", ww, wh, SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!win) { fprintf(stderr, "isim host: SDL_CreateWindow failed: %s\n", SDL_GetError()); headless = 1; }
        else { px_scale = SDL_GetWindowPixelDensity(win) * zoom; window_icon(win); window_title(); }
        if (isim_verbose) fprintf(stderr, "isim host: video driver %s, pixel scale %.2f\n", SDL_GetCurrentVideoDriver(), px_scale);
    }
    if (headless) px_scale = getenv("ISIM_SHOT_SCALE") ? atof(getenv("ISIM_SHOT_SCALE")) : 2;
    make_surface();
    return 0;
}

/* ---------------- drawing (all coordinates in points) ---------------- */
/* The last gradients of the frame drawn on a surface, for the glass over them: those through colours outside sRGB
   (host_paint.c) and the plain ones on top of them, which have nothing `beyond`. Only opaque pixels are kept,
   each with its painted part in the surface's pixels, oldest first. They live and die with the surface. */
struct wide_gradient { cairo_pattern_t *shown, *beyond; cairo_region_t *covered; cairo_matrix_t m, cover; double x0, y0, x1, y1; };      /* cover: to the pixels of `covered` */
struct wide_list { int n; struct wide_gradient at[4]; };
static cairo_user_data_key_t wide_key;
static void wide_drop(struct wide_list *l, int i) {
    cairo_region_destroy(l->at[i].covered);
    cairo_pattern_destroy(l->at[i].shown); cairo_pattern_destroy(l->at[i].beyond);
    memmove(&l->at[i], &l->at[i + 1], (size_t)(--l->n - i) * sizeof *l->at);
}
static void wide_free(void *list) {
    struct wide_list *l = list;
    while (l->n) wide_drop(l, l->n - 1);
    free(l);
}
/* for a surface that is drawn on anew */
void isim_host_forget_gradients(cairo_surface_t *s) { cairo_surface_set_user_data(s, &wide_key, NULL, NULL); }
/* User-space bounds of the clipped path (or, `whole`, the clip). True only for a filled rectangle. */
static int wide_area(int whole, double *x0, double *y0, double *x1, double *y1) {
    cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
    int ok = clip->status == CAIRO_STATUS_SUCCESS && clip->num_rectangles == 1;
    if (ok) {
        cairo_rectangle_t c = clip->rectangles[0];
        *x0 = c.x; *y0 = c.y; *x1 = c.x + c.width; *y1 = c.y + c.height;
    } else cairo_clip_extents(cr, x0, y0, x1, y1);
    cairo_rectangle_list_destroy(clip);
    if (whole) return ok;
    double l, t, r, b;
    cairo_path_extents(cr, &l, &t, &r, &b);
    *x0 = fmax(*x0, l); *y0 = fmax(*y0, t); *x1 = fmin(*x1, r); *y1 = fmin(*y1, b);
    if (!ok || !(*x0 < *x1 && *y0 < *y1)) return 0;
    cairo_path_t *path = cairo_copy_path(cr);
    if (host_rectangular_path(path)) { cairo_path_destroy(path); return 1; }
    double e = 1e-3 * fmin(r - l, b - t);
    ok = path->status == CAIRO_STATUS_SUCCESS && cairo_in_fill(cr, l + e, t + e) && cairo_in_fill(cr, r - e, t + e) &&
         cairo_in_fill(cr, l + e, b - e) && cairo_in_fill(cr, r - e, b - e);
    for (int i = 0; ok && i < path->num_data; i += path->data[i].header.length) {
        const cairo_path_data_t *d = &path->data[i];
        if (d->header.type == CAIRO_PATH_CLOSE_PATH) continue;
        double x = d[1].point.x, y = d[1].point.y;
        ok = d->header.type != CAIRO_PATH_CURVE_TO && fmin(fabs(x - l), fabs(x - r)) < e && fmin(fabs(y - t), fabs(y - b)) < e;
    }
    cairo_path_destroy(path);
    return ok;
}
/* Keep only fully painted pixels. Allow inverse CTM roundoff on Cairo's
   1/256 pixel grid. With antialiasing off, Cairo samples pixel centres. */
static int opaque_box(double *l, double *t, double *r, double *b) {
    if (cairo_get_antialias(cr) == CAIRO_ANTIALIAS_NONE) {
        *l = ceil(*l - .501); *t = ceil(*t - .501);
        *r = ceil(*r - .501); *b = ceil(*b - .501);
    } else {
        double x0 = ceil(*l - 1e-3), y0 = ceil(*t - 1e-3);
        double x1 = floor(*r + 1e-3), y1 = floor(*b + 1e-3);
        /* A 255/256 span can saturate to 255 along a side but not
           at a corner. Let the actual mask decide in that case. */
        if (x0 - *l >= 254.5 / 256 || y0 - *t >= 254.5 / 256 ||
            *r - x1 >= 254.5 / 256 || *b - y1 >= 254.5 / 256) return 0;
        *l = x0; *t = y0; *r = x1; *b = y1;
    }
    return 1;
}
static int surface_pixel_grid(cairo_surface_t *s);
/* The clip list is in user coordinates. Only whole pixels on the
   target grid can stand in for a coverage mask. */
static int clip_pixels(cairo_rectangle_t r, double ox, double oy, cairo_rectangle_int_t *out) {
    double x = r.x + ox, y = r.y + oy;
    if (!(fabs(x) <= G_MAXINT / 2 && fabs(y) <= G_MAXINT / 2 &&
          r.width >= 0 && r.width <= G_MAXINT / 2 && r.height >= 0 && r.height <= G_MAXINT / 2) ||
        x != floor(x) || y != floor(y) || r.width != floor(r.width) || r.height != floor(r.height)) return 0;
    *out = (cairo_rectangle_int_t){ (int)x, (int)y, (int)r.width, (int)r.height };
    return 1;
}
static int solid_cover(const double *rgba);
static void glass_ground_hide(int whole);
static void wide_append(cairo_surface_t *tgt, struct wide_gradient w) {
    struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    if (!l) {
        l = calloc(1, sizeof *l);
        if (!l) { cairo_region_destroy(w.covered); return; }
        if (cairo_surface_set_user_data(tgt, &wide_key, l, wide_free) != CAIRO_STATUS_SUCCESS) { free(l); cairo_region_destroy(w.covered); return; }
    }
    if (l->n == (int)(sizeof l->at / sizeof *l->at)) wide_drop(l, 0);
    cairo_pattern_reference(w.shown);
    if (w.beyond) cairo_pattern_reference(w.beyond);
    l->at[l->n++] = w;
}
/* A damage clip may omit other ramps without changing this one. */
static int wide_isolated(const struct wide_list *l, const struct wide_gradient *w) {
    for (int i = 0; l && i < l->n; i++) {
        const struct wide_gradient *p = &l->at[i];
        if (p != w && p->x0 < w->x1 && p->x1 > w->x0 && p->y0 < w->y1 && p->y1 > w->y0) return 0;
    }
    return 1;
}
/* Opaque pixels hide the previous ramps even if their displayed colours match. */
static void wide_hide(struct wide_list *l, const cairo_region_t *px) {
    for (int i = l && px ? l->n - 1 : -1; i >= 0; i--) {
        struct wide_gradient *w = &l->at[i];
        if (!w->beyond) continue;
        if (!w->covered) w->covered = cairo_region_create();
        if (cairo_region_union(w->covered, px)) wide_drop(l, i);
    }
}
static cairo_region_t *masked_pixels(int whole, const cairo_rectangle_int_t *in);
void isim_host_wide_gradient(cairo_pattern_t *shown, cairo_pattern_t *beyond, int whole) {
    if (!solid_cover((const double[]){ 0, 0, 0, 1 })) return;                 /* blended with what is there, it hides nothing */
    /* Only solid fills (shown == NULL) and padded linear gradients certainly cover their whole area. */
    int full = !shown || ((cairo_pattern_get_type(shown) == CAIRO_PATTERN_TYPE_LINEAR ||
                           cairo_pattern_get_type(shown) == CAIRO_PATTERN_TYPE_SURFACE) &&
                          cairo_pattern_get_extend(shown) != CAIRO_EXTEND_NONE);
    if (shown && full) glass_ground_hide(whole);
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    if ((!beyond && (!l || !l->n)) || !surface_pixel_grid(tgt)) return;
    struct wide_gradient w = { .shown = shown, .beyond = beyond };
    cairo_matrix_init_identity(&w.cover);
    cairo_get_matrix(cr, &w.m);
    if (w.m.xy || w.m.yx || w.m.xx <= 0 || w.m.yy <= 0) return;
    int box = wide_area(whole, &w.x0, &w.y0, &w.x1, &w.y1);
    double ox, oy;
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    if (ox != floor(ox) || oy != floor(oy) || fabs(ox) > G_MAXINT / 4 || fabs(oy) > G_MAXINT / 4) return;
    w.m.x0 += ox; w.m.y0 += oy;
    cairo_matrix_transform_point(&w.m, &w.x0, &w.y0); cairo_matrix_transform_point(&w.m, &w.x1, &w.y1);
    int mask = !box || (full && !whole && !opaque_box(&w.x0, &w.y0, &w.x1, &w.y1));
    if (!(w.x1 > w.x0 && w.y1 > w.y0 &&
          w.x0 >= -G_MAXINT / 4 && w.y0 >= -G_MAXINT / 4 && w.x1 <= G_MAXINT / 4 && w.y1 <= G_MAXINT / 4)) return;
    if (mask) {
        /* An overlapping ramp still hides the earlier colour even
           when we cannot sample both through the same mask. */
        if (!full) return;
        int keep = beyond && (box || wide_isolated(l, &w));
        if (!keep && !beyond && wide_isolated(l, &w)) return;
        if (keep && !box) {
            double rgb[3];
            if (!isim_host_gradient_sample(shown, 0, 0, rgb, 1)) return;
        }
        int x = (int)floor(w.x0), y = (int)floor(w.y0);
        cairo_rectangle_int_t bounds = { x - (int)ox, y - (int)oy, (int)ceil(w.x1) - x, (int)ceil(w.y1) - y };
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_region_t *inside = masked_pixels(whole, &bounds);
        cairo_restore(cr);
        if (!inside) return;
        cairo_region_translate(inside, (int)ox, (int)oy);
        if (!keep) {
            wide_hide(l, inside);
            cairo_region_destroy(inside);
            return;
        }
        bounds.x = x; bounds.y = y;
        w.covered = cairo_region_create_rectangle(&bounds);
        int ok = !cairo_region_status(inside) && !cairo_region_is_empty(inside) && !cairo_region_subtract(w.covered, inside);
        cairo_region_destroy(inside);
        if (ok) wide_append(tgt, w); else cairo_region_destroy(w.covered);
        return;
    }
    /* For patterns that are not `full` the grid checks alpha. A solid can match the clipped RGB exactly, so record its
       coverage separately, along with ordinary padded linear gradients. Neither needs a slot in the list. */
    for (int i = full && l ? l->n - 1 : -1; i >= 0; i--) {
        struct wide_gradient *o = &l->at[i];
        if (o->x0 >= w.x0 && o->y0 >= w.y0 && o->x1 <= w.x1 && o->y1 <= w.y1) { wide_drop(l, i); continue; }
        if (beyond || !o->beyond || w.x0 >= o->x1 || w.x1 <= o->x0 || w.y0 >= o->y1 || w.y1 <= o->y0) continue;
        int x = floor(w.x0), y = floor(w.y0);
        cairo_rectangle_int_t r = {x, y, ceil(w.x1) - x, ceil(w.y1) - y};
        if (!o->covered) o->covered = cairo_region_create();
        if (cairo_region_union_rectangle(o->covered, &r) != CAIRO_STATUS_SUCCESS) wide_drop(l, i);
    }
    if (!beyond && (full || !l->n)) return;
    wide_append(tgt, w);
}
static uint32_t *surface_argb(cairo_surface_t *s, int *w, int *h, int *stride);
static const cairo_user_data_key_t under_key;
/* On light Liquid Glass black text and symbols are taken away from the colours behind them (Core Animation's "plus
   darker"), not mixed with them: a half covered pixel over (.7, .6, 1) is (.2, .1, .5). White ink on glass is added to
   them, a little less than fully, and then mixed: where a channel is 0, or below in colours beyond sRGB, as on a blue
   button, it stays short of white. These are the panes drawn so far in this frame, in device pixels, for ink inside of them. */
struct glass_past { float *at; double x, y, step; int w, h; };                /* at (x, y) and every `step` pixels from there */
struct glass_pane {
    double box[4], radius;
    int dark, clear;
    int batch;                       /* panes drawn together share the last pane's map */
    int layer;                       /* owner group, 0 on the base surface */
    int opacity;                     /* original pane alpha after group opacity, or 0 when unknown */
    double shown;                    /* the same for nested glass, also of a pane with fills on it */
    cairo_region_t *lost;            /* those fills, once the group they share with the pane is faint */
    struct glass_past past;
    struct { double box[4], light; } held;  /* selected tab's pill (glass_selection) */
};
/* The pixels that opaque fills have hidden of the panes up to `batch`. What was filled in a group is known by the group. */
struct glass_cover { cairo_region_t *px; cairo_surface_t *group; int batch; };
/* Pane maps and occlusion regions belong to a drawing context. A bitmap can
   be rebound after another context has drawn glass, and a temporary shadow
   context can be destroyed and its address reused between draws. */
struct pane_history { cairo_t *on; int n, batch, covers; struct glass_pane pane[48]; struct glass_cover cover[48]; };
static cairo_user_data_key_t pane_key;
static void pane_history_free(void *data) {
    struct pane_history *p = data;
    for (int i = 0; i < p->n; i++) { free(p->pane[i].past.at); cairo_region_destroy(p->pane[i].lost); }
    for (int i = 0; i < p->covers; i++) cairo_region_destroy(p->cover[i].px);
    free(p);
}
static struct pane_history *pane_history_current(void) {
    static _Thread_local struct pane_history empty;
    struct pane_history *p = cr ? cairo_get_user_data(cr, &pane_key) : NULL;
    return p ? p : &empty;
}
#define glass_ground (*pane_history_current())
static int glass_begin_batch(void) {
    if (!cr) return 0;
    struct pane_history *p = cairo_get_user_data(cr, &pane_key);
    if (!p) {
        p = calloc(1, sizeof *p);
        if (!p || cairo_set_user_data(cr, &pane_key, p, pane_history_free)) { free(p); return 0; }
        p->on = cr;
    }
    p->batch++;
    return 1;
}
static _Thread_local struct glass_past glass_past;                            /* of the shapes just drawn */
static const double GlassWhite = .965, GlassWhiteBeyond = .953;                /* the second where the colour beyond sRGB is known (measured) */
/* What bars and buttons write on their own glass by default is not quite white or black, and keeps a third of the glass:
   .935 + .33 g over a dark channel g, the mirror image of it over a light one (measured on a phone, plain and coloured pages;
   dimmed ink goes as far towards that). Its colour is beyond white or black, so that it is plain ink elsewhere.
   A white of 1.5 stays white on glass (the label of SwiftUI's .glassProminent). */
static const double BarInk = .935, BarGlass = .33;
enum { PlainInk = 256 };                                                    /* from isim_host_bar_ink: white that is not to let the glass through */
int isim_host_bar_ink(const double *rgba) {
    if (rgba[0] == 1.5 && rgba[1] == 1.5 && rgba[2] == 1.5) return PlainInk << 8;
    double full = rgba[0] > 1 ? .973 : .935;                                  /* its opacity off glass, isim_ui_glass_ink's */
    return rgba[0] == rgba[1] && rgba[1] == rgba[2] && (rgba[0] >= 2 || rgba[0] <= -1) ? (int)lround(255 * full - 2) << 8 : 0;   /* (a mask rounds down twice) */
}
static void glass_cover_drop(int i) {
    cairo_region_destroy(glass_ground.cover[i].px);
    memmove(&glass_ground.cover[i], &glass_ground.cover[i + 1], sizeof *glass_ground.cover * (size_t)(--glass_ground.covers - i));
}
static void glass_ground_drop(int i) {
    struct glass_pane *p = &glass_ground.pane[i];
    if (p->past.at && i && p[-1].batch == p->batch) p[-1].past = p->past; else free(p->past.at);
    cairo_region_destroy(p->lost);
    memmove(&glass_ground.pane[i], &glass_ground.pane[i + 1], sizeof *glass_ground.pane * (size_t)(--glass_ground.n - i));
    while (!glass_ground.n && glass_ground.covers) glass_cover_drop(glass_ground.covers - 1);
}
static void glass_ground_clear(void) { while (glass_ground.n) glass_ground_drop(glass_ground.n - 1); }
static void device_box(double x, double y, double w, double h, double b[4]) {
    b[0] = b[1] = INFINITY; b[2] = b[3] = -INFINITY;
    for (int i = 0; i < 4; i++) {
        double px = i & 1 ? x + w : x, py = i & 2 ? y + h : y;
        cairo_user_to_device(cr, &px, &py);
        b[0] = fmin(b[0], px); b[1] = fmin(b[1], py); b[2] = fmax(b[2], px); b[3] = fmax(b[3], py);
    }
}
/* A temporary pane may disappear or supply only a mask. Supersede
   older glass in its own layer first, then in the parent when promoted. */
static int glass_ground_cover(const double b[4], int layer, int before) {
    for (int i = before - 1; i >= 0; i--) {
        const struct glass_pane *p = &glass_ground.pane[i];
        const double *g = p->box;
        if (p->layer == layer && g[0] >= b[0] - .5 && g[1] >= b[1] - .5 && g[2] <= b[2] + .5 && g[3] <= b[3] + .5) {
            glass_ground_drop(i);
            before--;
        }
    }
    return before;
}
/* Identify a transparency group by the first glass batch drawn in
   it. The surface itself can be destroyed and its address reused. */
static const cairo_user_data_key_t glass_layer_key;
static int glass_layer(cairo_surface_t *group, int create) {
    int *id = cairo_surface_get_user_data(group, &glass_layer_key);
    if (!id && create && group != cairo_get_target(cr)) {
        if (!(id = malloc(sizeof *id))) return 0;
        *id = create;
        if (cairo_surface_set_user_data(group, &glass_layer_key, id, free)) { free(id); return 0; }
    }
    return id ? *id : 0;
}
static void glass_ground_add(double x, double y, double w, double h, double radius, int dark, int clear) {
    if (!(w > 0 && h > 0)) return;
    int layer = glass_layer(cairo_get_group_target(cr), glass_ground.batch);
    double box[4]; device_box(x, y, w, h, box);
    glass_ground_cover(box, layer, glass_ground.n);
    if (glass_ground.n == sizeof glass_ground.pane / sizeof *glass_ground.pane) glass_ground_drop(0);
    struct glass_pane *p = &glass_ground.pane[glass_ground.n++];
    *p = (struct glass_pane){ .dark = dark, .clear = clear, .batch = glass_ground.batch };
    p->layer = layer; p->opacity = 255; p->shown = 1;
    memcpy(p->box, box, sizeof box);
    if (radius > 0) {
        double dx = radius, dy = 0;
        cairo_user_to_device_distance(cr, &dx, &dy);
        p->radius = fmin(hypot(dx, dy), .5 * fmin(p->box[2] - p->box[0], p->box[3] - p->box[1]));
    }
}
/* Forgets the fills of groups that are gone. push_group links each group to what is under it; any other one is short-lived,
   inside of those there are. */
static void glass_covers_sync(void) {
    while (glass_ground.on == cr && glass_ground.covers) {
        cairo_surface_t *group = glass_ground.cover[glass_ground.covers - 1].group, *base = cairo_get_target(cr), *s = cairo_get_group_target(cr);
        while (s && s != group && s != base) s = cairo_surface_get_user_data(s, &under_key);
        if (!s || s == group) return;
        glass_cover_drop(glass_ground.covers - 1);
    }
}
/* Cull distant panes before narrowing device coordinates to int. */
static int glass_contains(const cairo_region_t *px, const double *q) {
    cairo_rectangle_int_t bounds;
    cairo_region_get_extents(px, &bounds);
    double l = ceil(q[0] - 1e-3), t = ceil(q[1] - 1e-3), r = floor(q[2] + 1e-3), b = floor(q[3] + 1e-3);
    if (!(r > l && b > t && l >= bounds.x && t >= bounds.y &&
          r <= (double)bounds.x + bounds.width && b <= (double)bounds.y + bounds.height)) return 0;
    cairo_rectangle_int_t all = { (int)l, (int)t, (int)(r - l), (int)(b - t) };
    return cairo_region_contains_rectangle(px, &all) == CAIRO_REGION_OVERLAP_IN;
}
/* Forgets the panes that a cover hides all of; with the last pane go the covers. */
static void glass_ground_prune(const struct glass_cover *c) {
    if (c->group != cairo_get_target(cr)) return;                             /* the group may turn out to be faint */
    for (int i = glass_ground.n - 1; i >= 0; i--) {
        const struct glass_pane *p = &glass_ground.pane[i];
        if (p->batch <= c->batch && glass_contains(c->px, p->box)) glass_ground_drop(i);
        if (!glass_ground.n) return;
    }
}
/* A group was popped: painted at full strength (`whole`), its fills hide as much as if they were drawn directly. */
static void glass_covers_popped(cairo_surface_t *group, int whole, int layer, int discard, const cairo_region_t *opaque, double alpha) {
    if (glass_ground.on != cr) return;
    cairo_surface_t *under = cairo_get_group_target(cr);
    if (layer) {
        /* Only a full-strength group leaves the original glass colour
           intact for a containing group or a subsequent lens. */
        int owner = discard ? 0 : glass_layer(under, glass_ground.batch);
        for (int i = glass_ground.n - 1; i >= 0; i--) {
            struct glass_pane *p = &glass_ground.pane[i];
            if (p->layer != layer) continue;
            if (discard || (opaque && !glass_contains(opaque, p->box))) {
                glass_ground_drop(i);
                continue;
            }
            p->layer = owner;
            if (!whole) {
                /* A later wide composite can still receive the signed
                   channels of a pane faded into an empty parent. Reject
                   replacement fills before their covers are retired. */
                int a = alpha > 0 && alpha < 1 && cairo_get_operator(cr) == CAIRO_OPERATOR_OVER ? (int)lround(255 * alpha) : 0;
                p->opacity = a < 255 ? (p->opacity * a + 127) / 255 : 0;
                for (int j = 0; p->opacity && j < glass_ground.covers; j++) {
                    const struct glass_cover *c = &glass_ground.cover[j];
                    if (c->group == group && c->batch >= p->batch) p->opacity = 0;
                }
                /* The amount of nested glass must not jump at the end of a fade.
                   Remember what those fills hide, wherever a control is drawn. */
                p->shown *= alpha > 0 && alpha < 1 && cairo_get_operator(cr) == CAIRO_OPERATOR_OVER ? alpha : 0;
                for (int j = 0; p->shown > 0 && j < glass_ground.covers; j++) {
                    const struct glass_cover *c = &glass_ground.cover[j];
                    if (c->group != group || c->batch < p->batch) continue;
                    if (!p->lost) p->lost = cairo_region_create();
                    if (cairo_region_union(p->lost, c->px)) p->shown = 0;
                }
            }
            if (p->opacity == 255) {
                double box[4]; memcpy(box, p->box, sizeof box);
                i = glass_ground_cover(box, owner, i);
            }
        }
    }
    for (int i = glass_ground.covers - 1; i >= 0 && glass_ground.n; i--) {
        struct glass_cover *c = &glass_ground.cover[i];
        if (c->group != group) continue;
        if (!whole || (opaque && (cairo_region_intersect(c->px, opaque) || cairo_region_is_empty(c->px)))) {
            glass_cover_drop(i);
            continue;
        }
        int j = i - 1;
        while (j >= 0 && (glass_ground.cover[j].group != under || glass_ground.cover[j].batch != c->batch)) j--;
        if (j >= 0) {                                                         /* one for all that is there */
            cairo_region_union(glass_ground.cover[j].px, c->px);
            glass_cover_drop(i);
            c = &glass_ground.cover[j];
        } else c->group = under;
        glass_ground_prune(c);
    }
}
/* the pixels in the clip that the path (or, `whole`, all of the clip) covers entirely, of those in `in`; keeps the path */
static cairo_region_t *covered_pixels(int whole, const cairo_rectangle_int_t *in) {
    double l, t, r, b;
    if (wide_area(whole, &l, &t, &r, &b) && opaque_box(&l, &t, &r, &b)) {
        cairo_rectangle_int_t px = { (int)fmax(l, in->x), (int)fmax(t, in->y), 0, 0 };
        px.width = (int)fmin(r, in->x + in->width) - px.x; px.height = (int)fmin(b, in->y + in->height) - px.y;
        return px.width > 0 && px.height > 0 ? cairo_region_create_rectangle(&px) : NULL;
    }
    return masked_pixels(whole, in);
}
static cairo_region_t *masked_pixels(int whole, const cairo_rectangle_int_t *in) {
    cairo_path_t *path = cairo_copy_path(cr);
    /* A split damage clip can span a window but contain only a few
       rectangles. Keep those rectangles instead of rasterizing the gap. */
    if (whole || host_rectangular_path(path)) {
        cairo_save(cr);
        if (!whole) cairo_clip_preserve(cr);
        cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
        cairo_restore(cr);
        if (!clip->status) {
            int n = clip->num_rectangles;
            cairo_rectangle_int_t *boxes = g_try_new(cairo_rectangle_int_t, n);
            int valid = boxes != NULL;
            for (int i = 0; valid && i < n; i++)
                valid = clip_pixels(clip->rectangles[i], 0, 0, &boxes[i]);
            cairo_region_t *px = valid ? cairo_region_create_rectangles(boxes, n) : NULL;
            g_free(boxes);
            if (px && !cairo_region_intersect_rectangle(px, in)) {
                cairo_rectangle_list_destroy(clip);
                cairo_path_destroy(path);
                if (!cairo_region_is_empty(px)) return px;
                cairo_region_destroy(px);
                return NULL;
            }
            cairo_region_destroy(px);
        }
        cairo_rectangle_list_destroy(clip);
    }
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_rectangle(cr, in->x, in->y, in->width, in->height);
    cairo_clip(cr);
    cairo_push_group_with_content(cr, CAIRO_CONTENT_ALPHA);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);
    if (whole) cairo_paint(cr); else { cairo_append_path(cr, path); cairo_fill(cr); }
    cairo_pattern_t *p = cairo_pop_group(cr);
    cairo_restore(cr);
    cairo_new_path(cr);
    cairo_append_path(cr, path);
    cairo_path_destroy(path);
    cairo_surface_t *s = NULL;
    cairo_region_t *px = NULL;
    cairo_rectangle_int_t *run = NULL;
    int n = 0, room = 0;
    if (cairo_pattern_get_surface(p, &s) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE && cairo_image_surface_get_format(s) == CAIRO_FORMAT_A8) {
        double ox, oy;
        cairo_surface_flush(s);
        cairo_surface_get_device_offset(s, &ox, &oy);
        int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s), stride = cairo_image_surface_get_stride(s);
        int dx = (int)lround(ox), dy = (int)lround(oy);
        const unsigned char *row = cairo_image_surface_get_data(s);
        for (int y = 0; row && y < h; y++, row += stride) for (int x = 0; x < w; x++) {
            const unsigned char *start = memchr(row + x, 255, w - x);
            if (!start) break;
            int from = x = (int)(start - row);
            for (uint64_t eight; x + 8 <= w && (memcpy(&eight, row + x, 8), eight == UINT64_MAX);) x += 8;
            while (x < w && row[x] == 255) x++;
            cairo_rectangle_int_t r = { from - dx, y - dy, x - from, 1 };
            /* Merge the straight sides before asking Cairo to union the rows. */
            cairo_rectangle_int_t *last = n ? &run[n - 1] : NULL;
            if (last && last->x == r.x && last->width == r.width && last->y + last->height == r.y) {
                last->height++;
                continue;
            }
            if (n == room) {
                cairo_rectangle_int_t *more = realloc(run, sizeof *run * (size_t)(room = room ? 2 * room : 256));
                if (!more) { free(run); cairo_pattern_destroy(p); return NULL; }
                run = more;
            }
            run[n++] = r;
        }
    }
    if (n) px = cairo_region_create_rectangles(run, n);
    free(run);
    cairo_pattern_destroy(p);
    return px;
}
static void glass_ground_hide_pixels(cairo_region_t *px);
/* An opaque fill of the path (or, `whole`, of the clip) hides the glass under it: what is drawn there next is not on glass. */
static void glass_ground_hide(int whole) {
    if (glass_ground.on != cr || !glass_ground.n || !surface_pixel_grid(cairo_get_group_target(cr))) return;
    double g[4] = { INFINITY, INFINITY, -INFINITY, -INFINITY }, c[4], f[4];
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    cairo_identity_matrix(cr);
    cairo_clip_extents(cr, &c[0], &c[1], &c[2], &c[3]);
    if (whole) memcpy(f, c, sizeof f); else cairo_path_extents(cr, &f[0], &f[1], &f[2], &f[3]);
    for (int i = 0; i < glass_ground.n; i++) {                                /* only the parts on panes, not what is between them */
        const double *q = glass_ground.pane[i].box;
        double x0 = fmax(q[0], fmax(c[0], f[0])), y0 = fmax(q[1], fmax(c[1], f[1])), x1 = fmin(q[2], fmin(c[2], f[2])), y1 = fmin(q[3], fmin(c[3], f[3]));
        if (!(x1 > x0 && y1 > y0)) continue;
        g[0] = fmin(g[0], x0); g[1] = fmin(g[1], y0); g[2] = fmax(g[2], x1); g[3] = fmax(g[3], y1);
    }
    cairo_region_t *px = NULL;
    if (g[2] > g[0]) {
        int l = (int)floor(g[0]), t = (int)floor(g[1]);
        px = covered_pixels(whole, &(cairo_rectangle_int_t){ l, t, (int)ceil(g[2]) - l, (int)ceil(g[3]) - t });
    }
    cairo_set_matrix(cr, &m);
    glass_ground_hide_pixels(px);
}
static void glass_ground_hide_pixels(cairo_region_t *px) {
    if (!px) return;
    glass_covers_sync();
    cairo_surface_t *group = cairo_get_group_target(cr);
    struct glass_cover *last = glass_ground.covers ? &glass_ground.cover[glass_ground.covers - 1] : NULL;
    if (last && last->group == group && last->batch == glass_ground.batch) {
        cairo_region_union(last->px, px);
        cairo_region_destroy(px);
    } else {
        if (glass_ground.covers == sizeof glass_ground.cover / sizeof *glass_ground.cover) glass_cover_drop(0);
        last = &glass_ground.cover[glass_ground.covers++];
        *last = (struct glass_cover){ px, group, glass_ground.batch };
    }
    glass_ground_prune(last);
}
/* the pixels of a box where pane `on` is hidden, NULL if there are none */
static cairo_region_t *glass_hidden(int on, double x0, double y0, double x1, double y1) {
    cairo_region_t *px = NULL;
    glass_covers_sync();
    cairo_rectangle_int_t box = { (int)floor(x0), (int)floor(y0), 0, 0 };
    box.width = (int)ceil(x1) - box.x; box.height = (int)ceil(y1) - box.y;
    for (int i = 0; on > 0 && i < glass_ground.covers; i++) {
        const struct glass_cover *c = &glass_ground.cover[i];
        if (c->batch < glass_ground.pane[on - 1].batch || cairo_region_contains_rectangle(c->px, &box) == CAIRO_REGION_OVERLAP_OUT) continue;
        if (!px) px = cairo_region_create();
        cairo_region_union(px, c->px);
    }
    if (px) cairo_region_intersect_rectangle(px, &box);
    return px;
}
static int hidden_at(const cairo_region_t *px, double x, double y) { return px && cairo_region_contains_point(px, (int)lround(x), (int)lround(y)); }
/* Which pane is a box over? Its middle must be, and the pixels there must be ones to change. 1 more than the pane's
   number, or 0 */
static int glass_pane_at(double x, double y, double w, double h) {
    if (glass_ground.on != cr || !glass_ground.n || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return 0;
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    if (cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(tgt) != CAIRO_FORMAT_ARGB32) return 0;
    double b[4]; device_box(x, y, w, h, b);
    double mx = .5 * (b[0] + b[2]), my = .5 * (b[1] + b[3]);
    for (int i = glass_ground.n - 1; i >= 0; i--) {
        const double *g = glass_ground.pane[i].box;
        if (mx > g[0] && mx < g[2] && my > g[1] && my < g[3]) return i + 1;
    }
    return 0;
}
/* ... and is any of that pane still to be seen there, for text or a symbol to be on it? */
int isim_host_on_glass(double x, double y, double w, double h) {
    int on = glass_pane_at(x, y, w, h);
    if (!on || !glass_ground.covers) return on;
    double b[4]; device_box(x, y, w, h, b);
    cairo_region_t *px = glass_hidden(on, b[0], b[1], b[2], b[3]);
    if (!px) return on;
    cairo_rectangle_int_t box = { (int)floor(b[0]), (int)floor(b[1]), 0, 0 };
    box.width = (int)ceil(b[2]) - box.x; box.height = (int)ceil(b[3]) - box.y;
    if (cairo_region_contains_rectangle(px, &box) == CAIRO_REGION_OVERLAP_IN) on = 0;
    cairo_region_destroy(px);
    return on;
}
/* the colours beyond sRGB of pane `on`, NULL where it has none; panes drawn together share the last one's */
static struct glass_past *glass_past_of(int on) {
    for (int i = on - 1; on > 0 && i < glass_ground.n && glass_ground.pane[i].batch == glass_ground.pane[on - 1].batch; i++)
        if (glass_ground.pane[i].past.at) return &glass_ground.pane[i].past;
    return NULL;
}
/* ... at a pixel of the surface's own numbering, between the four nearest that are known */
static int glass_past_at(const struct glass_past *p, double x, double y, double off[3]) {
    double u = (x - p->x) / p->step, v = (y - p->y) / p->step;
    if (!(u > -.5 && v > -.5 && u < p->w && v < p->h)) return 0;
    u = fmin(p->w - 1, fmax(0, u)); v = fmin(p->h - 1, fmax(0, v));
    int i = (int)u, j = (int)v; u -= i; v -= j;
    const float *a = p->at + 3 * ((size_t)j * p->w + i), *b = i + 1 < p->w ? a + 3 : a;
    size_t down = j + 1 < p->h ? 3 * (size_t)p->w : 0;
    int any = 0;
    for (int k = 0; k < 3; k++) {
        off[k] = (1 - v) * ((1 - u) * a[k] + u * b[k]) + v * ((1 - u) * a[k + down] + u * b[k + down]);
        any |= off[k] != 0;
    }
    return any;
}
static uint32_t glass_black_ink(uint32_t pixel, const double beyond[3], double alpha);

/* The subtractive ink of a label can be darker than black. A translucent
   parent can bring it back into range. Keep the local colour and coverage
   until that group is painted, in tiles allocated only over such ink. */
struct glass_subtraction { int batch; uint32_t shown, source; };
struct glass_subtractions { size_t columns, count; struct glass_subtraction *tile[]; };
static cairo_user_data_key_t subtraction_key;
static void glass_free_subtractions(void *data) {
    struct glass_subtractions *map = data;
    for (size_t i = 0; i < map->count; i++) free(map->tile[i]);
    free(map);
}
static struct glass_subtractions *glass_subtractions(cairo_surface_t *group, int w, int h) {
    cairo_surface_t *under = cairo_surface_get_user_data(group, &under_key);
    const struct wide_list *l = under ? cairo_surface_get_user_data(under, &wide_key) : NULL;
    if (!l || l->n != 1 || !l->at[0].beyond) return NULL;
    struct glass_subtractions *map = cairo_surface_get_user_data(group, &subtraction_key);
    if (!map) {
        size_t columns = ((size_t)w + 15) / 16, count = columns * (((size_t)h + 15) / 16);
        if (count > (SIZE_MAX - sizeof *map) / sizeof *map->tile) return NULL;
        map = calloc(1, sizeof *map + count * sizeof *map->tile);
        if (!map) return NULL;
        map->columns = columns;
        map->count = count;
        if (cairo_surface_set_user_data(group, &subtraction_key, map, glass_free_subtractions)) { free(map); return NULL; }
    }
    return map;
}
static struct glass_subtraction *glass_subtraction_at(struct glass_subtractions *map, int x, int y, int create) {
    struct glass_subtraction **tile = &map->tile[(y >> 4) * map->columns + (x >> 4)];
    if (!*tile && create) *tile = calloc(256, sizeof **tile);
    return *tile ? *tile + 16 * (y & 15) + (x & 15) : NULL;
}

/* Takes the group pushed last and puts it on the glass, `on` as from isim_host_on_glass. Ink of another colour than black
   on light glass and white is mixed as usual, and so is all ink on an opaque fill that hides the glass. `on` may have
   isim_host_bar_ink of the colour added. */
void isim_host_pop_ink(int on) {
    int plain = on >> 8 == PlainInk;
    double bar = plain ? 0 : on >> 8;
    on &= 255;
    const struct glass_pane *pane = &glass_ground.pane[on - 1];
    const struct glass_past *past = glass_past_of(on);
    cairo_pattern_t *p = cairo_pop_group(cr);
    cairo_surface_t *ink = NULL, *tgt = cairo_get_group_target(cr);
    double ix, iy, ox, oy;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    int iw, ih, is, tw, th, ts;
    uint32_t *from = NULL, *to = surface_argb(tgt, &tw, &th, &ts);
    if (cairo_pattern_get_surface(p, &ink) == CAIRO_STATUS_SUCCESS) from = surface_argb(ink, &iw, &ih, &is);
    cairo_surface_t *out = from && to ? cairo_image_surface_create(CAIRO_FORMAT_ARGB32, iw, ih) : NULL;
    if (out && cairo_surface_status(out) == CAIRO_STATUS_SUCCESS) {
        cairo_surface_get_device_offset(ink, &ix, &iy); cairo_surface_get_device_offset(tgt, &ox, &oy);
        int dx = (int)lround(ox - ix), dy = (int)lround(oy - iy), os;
        uint32_t *res = surface_argb(out, &iw, &ih, &os);
        cairo_region_t *hidden = glass_hidden(on, -ix, -iy, iw - ix, ih - iy);
        int retain = pane->layer && !pane->dark && !pane->clear;
        struct glass_subtractions *sub = NULL;
        for (int j = 0; j < ih; j++) for (int i = 0; i < iw; i++) {
            uint32_t s = from[(size_t)j * is + i], *r = &res[(size_t)j * os + i];
            int x = i + dx, y = j + dy;
            if (x < 0 || y < 0 || x >= tw || y >= th) { *r = 0; continue; }
            uint32_t d = to[(size_t)y * ts + x], a = s >> 24, v = 0;
            double off[3];
            const double *held = pane->held.box;
            if (i - ix >= held[0] && i - ix < held[2] && j - iy >= held[1] && j - iy < held[3]) {
                /* On a selected tab's pill all ink is mixed. A colour is a little darker on a light bar, and on a dark one it
                   takes on light from what is behind the bar, less of the red. */
                double more = a && pane->dark ? pane->held.light * a : 0;
                int tinted = (s & 0xffffff) != a * 0x010101u && s & 0xffffff;
                /* A bright selection leaves less shadow to subtract from
                   coloured ink. Measure the local light before adding ink,
                   with the ordinary attenuation as the limit. */
                double loss = 0;
                if (tinted && !pane->dark) {
                    double light = .21 * (d >> 16 & 255) + .72 * (d >> 8 & 255) + .07 * (d & 255);
                    loss = .30 * (1 - light / 255) * a;
                }
                for (int k = 0; k < 32; k += 8) {
                    double c = s >> k & 255;
                    if (tinted && k < 24) c = fmin(a, pane->dark ? c + more * (k == 16 ? .4 : .45)
                                                                : fmax(c * .955, c - loss));
                    v |= (uint32_t)lround(fmin(255, c + (d >> k & 255) * (255 - a) / 255.)) << k;
                }
                *r = v;
                continue;
            }
            int bare = a && hidden_at(hidden, i - ix, j - iy), beyond = a && !bare && past && d >> 24 == 255 && glass_past_at(past, i - ix, j - iy, off);
            if (bar > 0 && a && !bare && s == (pane->dark ? a * 0x01010101u : a << 24) && d >> 24 == 255) {
                double part = fmin(1, a / bar);
                for (int k = 0; k < 3; k++) {
                    double under = (d >> 8 * k & 255) / 255. + (beyond ? off[k] : 0), over = pane->dark ? BarInk + BarGlass * under : 1 - BarInk - BarGlass * (1 - under);
                    v |= (uint32_t)lround(255 * fmin(1, fmax(0, under + (over - under) * part))) << 8 * k;
                }
                *r = v | 0xff000000u;
                continue;
            }
            if (a && !bare && !plain && s == a * 0x01010101u && d >> 24 == 255) {
                double part = a / 255.;
                for (int k = 0; k < 3; k++) {
                    double under = (d >> 8 * k & 255) / 255. + (beyond ? off[k] : 0), over = fmin(1, under + (beyond ? GlassWhiteBeyond : GlassWhite));
                    v |= (uint32_t)lround(255 * fmin(1, fmax(0, under + (over - under) * part))) << 8 * k;
                }
                *r = v | 0xff000000u;
                continue;
            }
            /* Clear glass shows the display-space mix even at a glyph's
               partially covered edges. Regular glass needs it where a
               highlight exceeds white, with about two levels more ink. */
            if (!pane->dark && !(s & 0xffffff) && !bare && a && d >> 24 == 255 &&
                (beyond || (pane->clear && a < 255))) {
                *r = glass_black_ink(d, beyond ? off : NULL, a / 255. * (pane->clear ? 1 : 1.008));
                goto black;
            }
            if (beyond) {
                for (int k = 0; k < 3; k++) {
                    double under = (d >> 8 * k & 255) + 255 * off[k], c = (s >> 8 * k & 255) + under * (255 - a) / 255.;
                    v |= (uint32_t)lround(fmin(255, fmax(0, c))) << 8 * k;
                }
                *r = v | 0xff000000u;
                continue;
            }
            for (int k = 0; k < 32; k += 8) {
                uint32_t dc = d >> k & 255, sc = s >> k & 255;
                uint32_t c = !pane->dark && !bare && k < 24 && !(s & 0xffffff) && d >> 24 == 255 ? (dc > a ? dc - a : 0) : sc + (dc * (255 - a) + 127) / 255;
                v |= (c > 255 ? 255 : c) << k;
            }
            *r = v;
            if (!a || bare || (s & 0xffffff) || d >> 24 != 255) continue;
        black:
            if (retain && !((*r & 255) && (*r >> 8 & 255) && (*r >> 16 & 255))) {
                if (!sub && !(sub = glass_subtractions(tgt, tw, th))) { retain = 0; continue; }
                struct glass_subtraction *saved = glass_subtraction_at(sub, x, y, 1);
                if (saved) *saved = (struct glass_subtraction){ pane->batch, *r, (d & 0xffffff) | (a << 24) };
            }
        }
        cairo_region_destroy(hidden);
        cairo_surface_mark_dirty(out);
        cairo_surface_set_device_offset(out, ix, iy);
        cairo_set_source_surface(cr, out, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
        cairo_new_path(cr);
        cairo_rectangle(cr, -ix, -iy, iw, ih);
        cairo_clip(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_paint(cr);
    } else { cairo_set_source(cr, p); cairo_paint(cr); }
    cairo_restore(cr);
    if (out) cairo_surface_destroy(out);
    cairo_pattern_destroy(p);
}
ISIM_GUEST_ABI void isim_frame_begin(void) {
    glass_ground_clear();
    isim_host_forget_gradients(cairo_get_group_target(cr));
    cairo_identity_matrix(cr);
    cairo_reset_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, px_scale, px_scale);
}
ISIM_GUEST_ABI void isim_gfx_save(void) { cairo_save(cr); }
ISIM_GUEST_ABI void isim_gfx_restore(void) { cairo_restore(cr); }
ISIM_GUEST_ABI void isim_gfx_translate(double x, double y) { cairo_translate(cr, x, y); }
ISIM_GUEST_ABI void isim_gfx_scale(double sx, double sy) { cairo_scale(cr, sx, sy); }

/* corner shape of rounded rects: 1 continuous (Apple's "squircle" corners, the default for system drawing),
   0 circular arcs (CALayer's default cornerCurve), 2 the continuous corner of iOS 26's glass panels and popovers,
   which come into their edges a little sooner than filled shapes do */
static int corner_continuous = 1;
ISIM_GUEST_ABI int isim_gfx_corner_curve(int continuous) {
    int was = corner_continuous;
    if (continuous >= 0) corner_continuous = continuous > 2 ? 1 : continuous;
    return was;
}
/* The room along the sides of continuous corners, above all for a list's card: each of its rows has corners of its own, so the
   card's upper corners have half the first row and its lower ones half the last. 0: half the shape, as ever. */
static double corner_side[2];
ISIM_GUEST_ABI void isim_gfx_corner_room(double upper, double lower) {
    corner_side[0] = upper > 0 ? upper : 0; corner_side[1] = lower > 0 ? lower : 0;
}
/* How much of iOS's continuous corner fits an edge with `room` for a corner of radius r: 1 the whole curve, which starts
   1.528665 r from the corner; 0 a circular arc, which starts r from it. Each of the two edges has its own room, so a wide
   pill still eases into its long edges. */
#define CORNER_REACH 1.528665
static double corner_ease(double r, double room) {
    if (!corner_continuous || r <= 0) return 0;
    return fmax(0, fmin(1, (room / r - 1) / (CORNER_REACH - 1)));
}
/* half a corner of radius 1, from the edge to the middle: along the edge and away from it, both from the corner itself */
static void corner_half(double ease, double p[6][2]) {
    static const double round_[6][2] = { { 1, 0 }, { .873986, 0 }, { .748665, .023890 }, { .669934, .056031 }, { .631494, .070396 }, { .374777, .171965 } };
    static const double eased[6][2] = { { CORNER_REACH, 0 }, { 1.516034, 0 }, { .880241, 0 }, { .743689, .047456 }, { .631494, .074911 }, { .372824, .169059 } };
    static const double panel[6][2] = { { CORNER_REACH, 0 }, { 1.088493, 0 }, { .868407, 0 }, { .669934, .065496 }, { .631494, .074911 }, { .372824, .169059 } };
    const double (*to)[2] = corner_continuous == 2 ? panel : eased;
    for (int i = 0; i < 6; i++) for (int k = 0; k < 2; k++) p[i][k] = round_[i][k] + (to[i][k] - round_[i][k]) * ease;
}
/* one corner at k, entering along u and leaving along v (unit axis vectors), radius r, with room ru along u and rv along v;
   starts with a line to the curve's start */
static void corner_to(double kx, double ky, double ux, double uy, double vx, double vy, double r, double ru, double rv) {
    if (r <= 0) { cairo_line_to(cr, kx, ky); return; }
    double eu = corner_ease(r, ru), ev = corner_ease(r, rv);
#define PT(s, t) kx + (s) * r * ux + (t) * r * vx, ky + (s) * r * uy + (t) * r * vy   /* k + s u + t v */
    if (eu <= 0 && ev <= 0) {                                  /* a quarter circle, as cairo_arc draws one */
        const double h = 1 - .5522847498;
        cairo_line_to(cr, PT(-1, 0));
        cairo_curve_to(cr, PT(-h, 0), PT(0, h), PT(0, 1));
        return;
    }
    double a[6][2], b[6][2];
    corner_half(eu, a); corner_half(ev, b);
    cairo_line_to(cr, PT(-a[0][0], a[0][1]));
    cairo_curve_to(cr, PT(-a[1][0], a[1][1]), PT(-a[2][0], a[2][1]), PT(-a[3][0], a[3][1]));
    cairo_line_to(cr, PT(-a[4][0], a[4][1]));
    cairo_curve_to(cr, PT(-a[5][0], a[5][1]), PT(-b[5][1], b[5][0]), PT(-b[4][1], b[4][0]));
    cairo_line_to(cr, PT(-b[3][1], b[3][0]));
    cairo_curve_to(cr, PT(-b[2][1], b[2][0]), PT(-b[1][1], b[1][0]), PT(-b[0][1], b[0][0]));
#undef PT
}
/* rounded rect with a radius per corner: c = top-left, top-right, bottom-left, bottom-right; continuous or circular
   corners (isim_gfx_corner_curve) */
ISIM_GUEST_ABI void isim_path_corners(double x, double y, double w, double h, const double *c) {
    double lim = fmin(w, h) / 2;
    double rw = w / 2, up = h / 2, low = h / 2;                 /* the room of a corner along either edge */
    if (corner_continuous && corner_side[0] > 0) up = fmin(up, corner_side[0]);
    if (corner_continuous && corner_side[1] > 0) low = fmin(low, corner_side[1]);
    double tl = fmax(0, fmin(c[0], fmin(lim, up))), tr = fmax(0, fmin(c[1], fmin(lim, up)));
    double bl = fmax(0, fmin(c[2], fmin(lim, low))), br = fmax(0, fmin(c[3], fmin(lim, low)));
    double x1 = x + w, y1 = y + h;
    cairo_new_sub_path(cr);
    cairo_move_to(cr, x + tl * (1 + (CORNER_REACH - 1) * corner_ease(tl, rw)), y);
    corner_to(x1, y, 1, 0, 0, 1, tr, rw, up);
    corner_to(x1, y1, 0, 1, -1, 0, br, low, rw);
    corner_to(x, y1, -1, 0, 0, -1, bl, rw, low);
    corner_to(x, y, 0, -1, 1, 0, tl, up, rw);
    cairo_close_path(cr);
}
static void rounded(double x, double y, double w, double h, double r) {
    if (r <= 0) { cairo_rectangle(cr, x, y, w, h); return; }
    r = fmin(r, fmin(w, h) / 2);
    if (!corner_continuous) {
        cairo_new_sub_path(cr);
        cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
        cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
        cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
        cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
        cairo_close_path(cr);
        return;
    }
    double c[4] = { r, r, r, r };
    isim_path_corners(x, y, w, h, c);
}
static void rounded_panel(double x, double y, double w, double h, double r) {
    int was = corner_continuous;
    if (was) corner_continuous = 2;
    rounded(x, y, w, h, r);
    corner_continuous = was;
}
static int layer_rounded(double x, double y, double w, double h, double r, const double *rgba);
/* each starts a new path: isim_path_fill / isim_path_stroke keep theirs (preserve) */
static int pixel_quad(double x, double y, double w, double h, double p[4]);
/* A square clip takes whole pixels, as a layer that is filled does. */
ISIM_GUEST_ABI void isim_gfx_clip_rounded(double x, double y, double w, double h, double r) {
    double p[4];
    cairo_new_path(cr);
    if (r <= 0 && pixel_quad(x, y, w, h, p)) {
        cairo_matrix_t m; cairo_get_matrix(cr, &m);
        cairo_identity_matrix(cr);
        cairo_rectangle(cr, p[0], p[1], fmax(0, p[2] - p[0]), fmax(0, p[3] - p[1]));
        cairo_set_matrix(cr, &m);
    } else layer_rounded(x, y, w, h, r, NULL);
    cairo_clip(cr);
}
static int solid_cover(const double *rgba) {
    if (!(rgba[3] >= 1)) return 0;
    cairo_operator_t op = cairo_get_operator(cr);
    return op == CAIRO_OPERATOR_OVER || op == CAIRO_OPERATOR_SOURCE;
}
static uint32_t *surface_argb(cairo_surface_t *s, int *w, int *h, int *stride);
/* v as a half precision number, which is how the phone's GPU holds a colour and its opacity: it decides which way an exact
 * tie goes (30% of 235 over black is 70, 17% of 192 over 242 is 234) */
static double half_float(double v) {
    int e;
    if (!(fabs(v) > 6.2e-5)) return v;
    frexp(v, &e);
    return ldexp(rint(ldexp(v, 11 - e)), e - 11);
}
/* Fills the path. Cairo mixes a translucent colour in with 8 bits for the colour, its alpha and their product, which can be
   more than a level off over a whole view; here the premultiplied channels, including alpha, are mixed and rounded once.
   So is an opaque colour that is added to the backdrop, or taken away from it (never past black, unlike a difference). */
#define TAKES_AWAY CAIRO_OPERATOR_DEST          /* isim_gfx_set_blend(6): Cairo has no such operator, and nothing else uses this one */
ISIM_GUEST_ABI void isim_gfx_pop_group(double alpha);
struct glass_wide;
static struct glass_wide *wide_under(cairo_surface_t *tgt, int x0, int y0, int w, int h);
static uint32_t wide_mix(const struct glass_wide *wide, int x, int y, uint32_t under, const double ink[3], double rest);
static void wide_done(struct glass_wide *wide);
/* The path covers these pixels of the target whole, and so does the clip: x0...y1 in device space, under an identity matrix. */
static int whole_pixels(double x0, double y0, double x1, double y1) {
    cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
    const cairo_rectangle_t *c = clip->rectangles;
    int ok = clip->status == CAIRO_STATUS_SUCCESS && clip->num_rectangles == 1
             && c->x <= x0 && c->y <= y0 && c->x + c->width >= x1 && c->y + c->height >= y1;
    cairo_rectangle_list_destroy(clip);
    if (!ok) return 0;
    cairo_path_t *path = cairo_copy_path(cr);
    const cairo_path_data_t *d = path->data;
    ok = host_rectangular_path(path)
         && fmin(d[1].point.x, d[3].point.x) <= x0 && fmax(d[1].point.x, d[3].point.x) >= x1
         && fmin(d[1].point.y, d[5].point.y) <= y0 && fmax(d[1].point.y, d[5].point.y) >= y1;
    cairo_path_destroy(path);
    return ok;
}
/* Every channel of premultiplied pixels times `rest`, plus `ink`, rounded once and cut off at 0 and 255. Half precision numbers
   are whole in 16.16 bits unless they are tiny, and a product fits 16 bits for each half of them. For tiny ones, or where a
   channel can be cut off, `level` has all 256 results. */
typedef uint16_t mix_wide __attribute__((vector_size(32)));
typedef uint8_t mix_bytes __attribute__((vector_size(16)));
struct mix { mix_wide high, low, ink, ink_low; int plain; uint8_t level[4][256]; };
static void mix_set(struct mix *m, double rest, const double ink[4]) {
    double part = rest * 65536;
    m->plain = part < 65536 && part == floor(part);
    for (int k = 0; k < 4; k++) m->plain &= ink[k] >= 0 && 255 * (rest + ink[k]) + .5 < 256;
    for (int i = 0; m->plain && i < 16; i++) {
        uint32_t of = (uint32_t)part, add = (uint32_t)((255 * ink[i % 4] + .5) * 65536);
        m->high[i] = (uint16_t)(of >> 8); m->low[i] = of & 255;
        m->ink[i] = (uint16_t)(add >> 8); m->ink_low[i] = add & 255;
    }
    for (int k = 0; !m->plain && k < 4; k++)
        for (int i = 0; i < 256; i++) m->level[k][i] = (uint8_t)fmin(255, fmax(0, floor(i * rest + 255 * ink[k] + .5)));
}
static inline mix_bytes mix_four(mix_bytes v, const struct mix *m) {
    mix_wide c = __builtin_convertvector(v, mix_wide);
    return __builtin_convertvector((c * m->high + ((c * m->low + m->ink_low) >> 8) + m->ink) >> 8, mix_bytes);
}
static void mix_pixels(uint32_t *to, const uint32_t *from, int n, const struct mix *restrict m) {
    if (m->plain) {
        int i = 0;
        for (; i <= n - 4; i += 4) {
            mix_bytes v;
            memcpy(&v, from + i, sizeof v);
            v = mix_four(v, m);
            memcpy(to + i, &v, sizeof v);
        }
        if (i < n) {
            mix_bytes v = { 0 };
            memcpy(&v, from + i, sizeof *from * (size_t)(n - i));
            v = mix_four(v, m);
            memcpy(to + i, &v, sizeof *to * (size_t)(n - i));
        }
    } else for (int i = 0; i < n; i++) {
        uint32_t v = from[i];
        to[i] = (uint32_t)m->level[3][v >> 24] << 24 | (uint32_t)m->level[2][v >> 16 & 255] << 16
              | (uint32_t)m->level[1][v >> 8 & 255] << 8 | m->level[0][v & 255];
    }
}
/* Check opacity before writing any part of the target when a blend needs it. In either
   case comparing with the first pixel tells us when one mix suffices for the whole row. */
static int mixable_row(const uint32_t *px, int n, int any_alpha, uint8_t *uniform) {
    if (any_alpha) {
        if (uniform) *uniform = n <= 1 || (px[0] == px[n - 1] && !memcmp(px, px + 1, (size_t)(n - 1) * sizeof *px));
        return 1;
    }
    uint32_t first = px[0] | 0xff000000u, diff = 0;
    for (int i = 0; i < n; i++) diff |= px[i] ^ first;
    if (uniform) *uniform = diff == 0;
    return !(diff & 0xff000000u);
}
static void mix_row(uint32_t *to, const uint32_t *from, int n, const struct mix *m, int uniform) {
    if (uniform) {
        uint32_t colour;
        mix_pixels(&colour, from, 1, m);
        for (int i = 0; i < n; i++) to[i] = colour;
    } else mix_pixels(to, from, n, m);
}
static void mix_rgba(struct mix *mix, const double *rgba, int adds) {
    double ink[4], part = half_float(rgba[3]);
    ink[3] = adds ? 0 : part;
    for (int k = 0; k < 3; k++) ink[k] = adds ? adds * half_float(rgba[2 - k]) : half_float(half_float(rgba[2 - k]) * part);
    mix_set(mix, adds ? 1 : half_float(1 - part), ink);
}
/* Cairo's device coordinates exclude the backing surface's own scale.
   Direct pixels and one-pixel corner spans need a one-to-one grid. */
static int surface_pixel_grid(cairo_surface_t *s) {
    double sx, sy;
    cairo_surface_get_device_scale(s, &sx, &sy);
    return sx == 1 && sy == 1;
}
/* A pane keeps the unclipped part of each channel in BGR order. Read
   between grid nodes, then update the nodes from the original pixels. */
static uint32_t glass_past_mix(const struct glass_past *past, double x, double y, uint32_t d,
                               const double ink[3], double rest) {
    double off[3];
    if (!glass_past_at(past, x, y, off)) return 0;
    uint32_t v = 0xff000000u;
    for (int k = 0; k < 3; k++) v |= (uint32_t)lround(255 * fmin(1, fmax(0, ((d >> 8 * k & 255) / 255. + off[k]) * rest + ink[k]))) << 8 * k;
    return v;
}
static void glass_past_update(float *f, int bare, uint32_t d, const double ink[3], double rest) {
    for (int k = 0; k < 3; k++) {
        if (bare && f[k] == 0) continue;
        double w = ((bare ? f[k] > 0 : (d >> 8 * k & 255) / 255.) + f[k]) * rest + ink[k];
        f[k] = (float)(w - fmin(1, fmax(0, w)));
    }
}
static void fill_exact(const double *rgba, int preserve) {
    cairo_surface_t *tgt = cairo_get_group_target(cr), *mixed = NULL;
    int tw, th, ts;
    cairo_operator_t op = cairo_get_operator(cr);
    int adds = op == CAIRO_OPERATOR_ADD ? 1 : op == TAKES_AWAY ? -1 : 0;        /* isim_gfx_set_blend */
    int mixes = adds ? rgba[3] >= 1 : rgba[3] > 0 && rgba[3] < 1 && op == CAIRO_OPERATOR_OVER;
    uint32_t *to = mixes ? surface_argb(tgt, &tw, &th, &ts) : NULL;
    if (to && surface_pixel_grid(tgt)) {
        double x0, y0, x1, y1, cx0, cy0, cx1, cy1, ox, oy;
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_path_extents(cr, &x0, &y0, &x1, &y1);
        cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1);
        cairo_surface_get_device_offset(tgt, &ox, &oy);
        int l = (int)fmax(0, floor(fmax(x0, cx0) + ox)), t = (int)fmax(0, floor(fmax(y0, cy0) + oy));
        int r = (int)fmin(tw, ceil(fmin(x1, cx1) + ox)), b = (int)fmin(th, ceil(fmin(y1, cy1) + oy)), usable = 1;
        int mw, mh, ms, on = 0, direct = 0, any_alpha = 0;
        int in_gamut = !adds && rgba[0] >= 0 && rgba[0] <= 1 && rgba[1] >= 0 && rgba[1] <= 1 && rgba[2] >= 0 && rgba[2] <= 1;
        struct mix mix;
        struct glass_past *past = NULL;
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        if (r > l && b > t) {
            mix_rgba(&mix, rgba, adds);
            past = glass_past_of(on = glass_pane_at(x0, y0, x1 - x0, y1 - y0));
            /* Whole pixels with nothing brighter than white or darker than black under them are mixed in place. */
            const struct wide_list *beyond = cairo_surface_get_user_data(tgt, &wide_key);
            int ordinary = !past && !(beyond && beyond->n);
            /* An in-gamut OVER keeps each channel at or below the new alpha. Extended colours
               and other blend modes still need an opaque target or Cairo's fallback. */
            any_alpha = ordinary && in_gamut;
            direct = ordinary && whole_pixels(l - ox, t - oy, r - ox, b - oy);
            if (direct) {
                /* In-gamut OVER accepts any destination alpha. Mix each row while it
                   is hot. Only blends that might fall back need a full preflight. */
                uint8_t *uniform = any_alpha ? NULL : g_try_malloc(b - t);
                if (!any_alpha) for (int y = t; y < b && usable; y++)
                    usable = mixable_row(to + (size_t)y * ts + l, r - l, 0, uniform ? &uniform[y - t] : NULL);
                for (int y = t; y < b && usable; y++) {
                    uint32_t *row = to + (size_t)y * ts + l;
                    uint8_t flat = uniform && uniform[y - t];
                    if (any_alpha) mixable_row(row, r - l, 1, &flat);
                    mix_row(row, row, r - l, &mix, flat);
                }
                g_free(uniform);
                if (usable) cairo_surface_mark_dirty_rectangle(tgt, l, t, r - l, b - t);
            } else mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, r - l, b - t);
        }
        uint32_t *px = mixed ? surface_argb(mixed, &mw, &mh, &ms) : NULL;
        if (px) {
            for (int j = 0; j < mh && usable; j++) {
                const uint32_t *d = to + (size_t)(t + j) * ts + l;
                uint8_t uniform;
                usable = mixable_row(d, mw, any_alpha, &uniform);
                if (usable) mix_row(px + (size_t)j * ms, d, mw, &mix, uniform);
            }
            /* Glass can be brighter than white in a channel, or darker than black. What a thin fill leaves of that shows
               again, and is there for what comes after. */
            if (!usable) past = NULL;
            if (past) {
                /* In-gamut OVER cannot push empty cells outside [0, 1]. For a tiny fill,
                   sampling its pixels is cheaper than scanning the entire pane. */
                size_t cells = (size_t)past->w * past->h;
                int any_past = cells > (size_t)mw * mh;
                for (size_t k = 0; !any_past && k < 3 * cells; k++)
                    if (past->at[k] != 0) { any_past = 1; break; }
                if (any_past || !in_gamut) {
                    cairo_region_t *hidden = glass_hidden(on, l - ox, t - oy, r - ox, b - oy);
                    double ink[3], rest = adds ? 1 : 1 - rgba[3];
                    for (int k = 0; k < 3; k++) ink[k] = (adds ? adds : rgba[3]) * rgba[2 - k];
                    if (any_past) {
                        for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) {
                            if (hidden_at(hidden, l + i - ox, t + j - oy)) continue;
                            uint32_t d = to[(size_t)(t + j) * ts + l + i];
                            uint32_t v = glass_past_mix(past, l + i - ox, t + j - oy, d, ink, rest);
                            if (v) px[(size_t)j * ms + i] = v;
                        }
                    }
                    for (int j = 0; j < past->h; j++) {
                        int y = (int)lround(past->y + past->step * j + oy);
                        if (y < t || y >= b) continue;
                        for (int i = 0; i < past->w; i++) {
                            float *f = past->at + 3 * ((size_t)j * past->w + i);
                            if (in_gamut && f[0] == 0 && f[1] == 0 && f[2] == 0) continue;
                            int x = (int)lround(past->x + past->step * i + ox);
                            if (x < l || x >= r || !cairo_in_fill(cr, x - ox + .5, y - oy + .5)) continue;
                            int bare = hidden_at(hidden, x - ox, y - oy);     /* the glass beside it still needs this; what shows of it was white or black */
                            uint32_t d = to[(size_t)y * ts + x];
                            glass_past_update(f, bare, d, ink, rest);
                        }
                    }
                    cairo_region_destroy(hidden);
                }
            }
            /* So does a gradient beyond sRGB. */
            struct glass_wide *wide = usable && !past && !adds ? wide_under(tgt, l, t, mw, mh) : NULL;
            if (wide) {
                double ink[3];
                for (int k = 0; k < 3; k++) ink[k] = rgba[3] * rgba[2 - k];
                for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) {
                    uint32_t v = wide_mix(wide, i, j, to[(size_t)(t + j) * ts + l + i], ink, 1 - rgba[3]);
                    if (v) px[(size_t)j * ms + i] = v;
                }
                wide_done(wide);
            }
            cairo_surface_mark_dirty(mixed);
            if (usable) {
                cairo_set_source_surface(cr, mixed, l - ox, t - oy);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
                cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
                cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                cairo_fill_preserve(cr);
            }
        }
        cairo_restore(cr);
        if (mixed) cairo_surface_destroy(mixed);
        if (r <= l || b <= t || ((px || direct) && usable)) { if (!preserve) cairo_new_path(cr); return; }
    }
    if (adds < 0) {                                /* the clip applies when the group is popped */
        cairo_push_group(cr);
        cairo_reset_clip(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    }
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    if (preserve) cairo_fill_preserve(cr); else cairo_fill(cr);
    if (adds < 0) isim_gfx_pop_group(1);
}
/* The pixels whose centres fall inside a layer: their left, top, right and bottom edges. 0 for an aligned or turned layer. */
static int pixel_quad(double x, double y, double w, double h, double p[4]) {
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    if (m.xy || m.yx || !(m.xx > 0 && m.yy > 0) || !(w > 0 && h > 0)) return 0;
    /* A transform can shrink a one-pixel divider below a device pixel.
       Snapping both ends would either lose it or make it fully opaque.
       Let the path cover the two neighbouring pixels proportionally. */
    if (m.xx == m.yy && fabs(m.xx - round(m.xx)) > 1e-6 && fmin(w, h) * m.xx < 1 - 1e-6) return 0;
    double e[4] = { x * m.xx + m.x0, y * m.yy + m.y0, (x + w) * m.xx + m.x0, (y + h) * m.yy + m.y0 };
    int whole = 1;
    for (int i = 0; i < 4; i++) {
        if (!(fabs(e[i]) < 1e6)) return 0;
        whole &= fabs(e[i] - round(e[i])) < .01;
        p[i] = ceil(e[i] - .5 - 1e-3);
    }
    return !whole;
}
/* Clip to them. Preserve the device-space rectangle so square fills can reuse it without sharing coordinates between
   threads. On success the caller restores the clip. */
static int clip_quad(double x, double y, double w, double h) {
    double p[4];
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    if (!pixel_quad(x, y, w, h, p)) return 0;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_new_path(cr);
    cairo_rectangle(cr, p[0], p[1], fmax(0, p[2] - p[0]), fmax(0, p[3] - p[1]));
    cairo_clip_preserve(cr);
    cairo_set_matrix(cr, &m);
    return 1;
}
/* A layer corner in diagonal coordinates, in units of its radius. For a pixel (x,y) measured
   inward from the corner, x-y is constant on its inward diagonal. The boundary crosses that
   diagonal where min(x,y) = inset(abs(x-y)). The part of that diagonal inside the layer is
   a linear coverage ramp, with a width of one projected pixel for a straight edge.
   Interpolate per edge between a circle and a cubic Hermite approximation to the continuous profile
   according to the room available. The latter shares the circle's midpoint and tangent and levels off at its
   reach. Heights and slopes between them are measured on plain rounded layers. */
static double corner_hermite(double t, double length, double a, double b, double da, double db) {
    double s = 1 - t;
    return a * s * s * (1 + 2 * t) + b * t * t * (1 + 2 * s) + length * s * t * (s * da - t * db);
}
static double continuous_inset(double d) {
    if (d >= CORNER_REACH) return 0;
    if (d < .5) return corner_hermite(2 * d, .5, 1 - M_SQRT1_2, .0925, -.5, -.285);
    if (d < 1) return corner_hermite(2 * d - 1, .5, .0925, .01295, -.285, -.053);
    if (d < 1.25) return corner_hermite(4 * (d - 1), .25, .01295, .0046, -.053, -.020);
    return corner_hermite((d - 1.25) / (CORNER_REACH - 1.25), CORNER_REACH - 1.25, .0046, 0, -.020, 0);
}
static double layer_inset(double delta, double r, double ex, double ey) {
    double d = fabs(delta) / r, ease = delta > 0 ? ex : ey;
    double arc = ease < 1 && d < 1 ? 1 - .5 * (d + sqrt(2 - d * d)) : 0;
    return r * ((1 - ease) * arc + ease * continuous_inset(d));
}

/* Work in whole device pixels, inward from one corner. Clips and general fills
   collect disjoint rectangles in a single Cairo path. For a plain image fill,
   write those same spans directly instead of tessellating hundreds of boxes. */
struct layer_target {
    uint32_t *px, color;
    int stride, x, y, sx, sy, l, t, r, b;
    const struct mix *mix;
};
/* As in Cairo's image spans, multiply each byte by coverage with a bias of
   127 before adding the high byte. Source and destination round separately. */
static uint32_t layer_scale(uint32_t v, uint32_t a) {
    uint32_t rb = (v & 0xff00ff) * a + 0x7f007f, ag = (v >> 8 & 0xff00ff) * a + 0x7f007f;
    return ((rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff) + ((ag + (ag >> 8 & 0xff00ff)) & 0xff00ff00);
}
static void layer_blend(const struct layer_target *d, uint32_t *p, uint32_t a) {
    uint32_t ink = d->color;
    if (d->mix) mix_pixels(&ink, p, 1, d->mix);
    *p = layer_scale(ink, a) + layer_scale(*p, 255 - a);
}
/* Cairo rounds both the start in device coordinates and the relative length
   to 24.8 fixed point. A one-pixel box can be limited by either. */
static uint32_t layer_alpha(int origin, int step, double start, int first, int end) {
    if (first >= start) return 255;
    double edge = origin + step * start;
    double part = (origin + step * (first + 1) - edge) * step;
    return (uint32_t)fmin(255, rint(fmin(part, end - start) * 256));
}
/* Only one edge of each box can be fractional. */
static void layer_box(const struct layer_target *d, double x, double y, int r, int b) {
    if (!d->px) {
        cairo_rectangle(cr, d->x + d->sx * x, d->y + d->sy * y, d->sx * (r - x), d->sy * (b - y));
        return;
    }
    int l = MAX((int)x, d->l), t = MAX((int)y, d->t);
    if (l >= r || t >= b || l >= d->r || t >= d->b) return;
    uint32_t a = layer_alpha(d->x, d->sx, x, l, r), u = layer_alpha(d->y, d->sy, y, t, b);
    r = MIN(r, d->r); b = MIN(b, d->b);
    int start = d->sx > 0 ? d->x + l : d->x - r, width = r - l;
    uint32_t color = d->color;
    for (int j = t; j < b; j++) {
        int line = d->sy > 0 ? d->y + j : d->y - 1 - j;
        uint32_t *row = d->px + (size_t)line * d->stride + start;
        if (j == t && u < 255) {
            for (int i = 0; i < width; i++) layer_blend(d, row + i, u);
            continue;
        }
        int n = width;
        if (a < 255) {
            layer_blend(d, row + (d->sx > 0 ? 0 : width - 1), a);
            if (d->sx > 0) row++;
            if (!--n) continue;
        }
        if (d->mix) mix_pixels(row, row, n, d->mix);
        else for (int i = 0; i < n; i++) row[i] = color;
    }
}
static void layer_quarter(const struct layer_target *d, double x, double y, int w, int h, double r, double ex, double ey) {
    int right = (int)fmin(w, ceil(x + r * (ex ? CORNER_REACH : 1)));
    int bottom = (int)fmin(h, ceil(y + r * (ey ? CORNER_REACH : 1)));
    if (bottom < h) layer_box(d, x, bottom, w, h);
    if (right < w) layer_box(d, right, y, w, bottom);
    /* Only the corner remains. The clip may expose just the straight
       strips already drawn. Path construction still needs the entire outline. */
    if (d->px && (d->l >= right || d->t >= bottom)) return;
    /* Each diagonal i - j = k meets the boundary in one pixel. Walk them
       from top to left. In each new row, extend the first box to the solid
       interior, then stop each subsequent box at its neighbour. */
    int prev = -1, end = right;
    for (int k = right - 1; k > -bottom; k--) {
        double edge = fmax(x, k + y) + layer_inset(k - x + y, r, ex, ey);
        int i = (int)edge, j = i - k;
        if (i >= right || j >= bottom) continue;
        if (j != prev) end = right;
        layer_box(d, edge, j, end, j + 1);
        prev = j;
        end = i;
    }
}
/* Match fill_exact's opaque-backdrop mix. Glass coverage, wide colours,
   nonrectangular clips, other operators and other image formats need the path. */
static void layer_pixels(struct layer_target *d, struct mix *mix, const double *rgba,
                         double l, double t, double r, double b) {
    if (!rgba || !(rgba[3] > 0) || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return;
    if (glass_ground.on == cr) for (int i = 0; i < glass_ground.n; i++) {
        const double *q = glass_ground.pane[i].box;
        if (q[0] < ceil(r) && q[1] < ceil(b) && q[2] > floor(l) && q[3] > floor(t)) return;
    }
    cairo_surface_t *s = cairo_get_group_target(cr);
    double dx, dy;
    cairo_surface_get_device_offset(s, &dx, &dy);
    if (!(dx == floor(dx) && dy == floor(dy) && fabs(dx) < 1e6 && fabs(dy) < 1e6)) return;
    int tw, th;
    uint32_t *px = surface_argb(s, &tw, &th, &d->stride);
    if (!px || d->stride < tw || (uintptr_t)px % _Alignof(uint32_t)) return;
    double x0, y0, x1, y1;
    cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
    int left = (int)fmax(0, floor(fmax(l, x0) + dx)), top = (int)fmax(0, floor(fmax(t, y0) + dy));
    int right = (int)fmin(tw, ceil(fmin(r, x1) + dx)), bottom = (int)fmin(th, ceil(fmin(b, y1) + dy));
    const struct wide_list *wide = cairo_surface_get_user_data(s, &wide_key);
    if (wide && wide->n) return;
    if (rgba[3] < 1) {
        if (right <= left || bottom <= top) return;
        for (int j = top; j < bottom; j++)
            if (!mixable_row(px + (size_t)j * d->stride + left, right - left, 0, NULL)) return;
        mix_rgba(mix, rgba, 0);
        d->mix = mix;
    } else {
        d->color = 255;
        for (int i = 0; i < 3; i++) d->color = d->color << 8 | ((uint32_t)(65535 * fmin(1, fmax(0, rgba[i])) + .5) >> 8);
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    d->px = px; d->l = left; d->t = top; d->r = right; d->b = bottom;
    d->x = (int)dx; d->y = (int)dy;
}
/* Returns 1 for a completed fill, 0 for a path to fill or clip. */
static int layer_rounded(double x, double y, double w, double h, double r, const double *rgba) {
    if (!(r > 0 && w > 0 && h > 0) || corner_continuous != 1 || corner_side[0] || corner_side[1]) {
        rounded(x, y, w, h, r);
        return 0;
    }
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    double radius = fmin(r, fmin(w, h) / 2), size = radius * m.xx;
    double l = x * m.xx + m.x0, t = y * m.yy + m.y0, right = l + w * m.xx, bottom = t + h * m.yy;
    /* Keep vector paths for turns, nonuniform scales, non-image targets and oversized shapes. */
    if (m.xy || m.yx || m.xx != m.yy ||
        !(size >= 1 && size <= 2048 && l > -1e6 && t > -1e6 && right < 1e6 && bottom < 1e6) ||
        cairo_get_antialias(cr) == CAIRO_ANTIALIAS_NONE || cairo_surface_get_type(cairo_get_group_target(cr)) != CAIRO_SURFACE_TYPE_IMAGE ||
        !surface_pixel_grid(cairo_get_group_target(cr))) {
        rounded(x, y, w, h, r);
        return 0;
    }
    /* Split on whole pixels and draw each quarter inward from its outermost pixel.
       Cairo groups move the surface by an integer offset, leaving this grid intact. */
    double ex = corner_ease(radius, w / 2), ey = corner_ease(radius, h / 2);
    int cx = (int)round((l + right) / 2), cy = (int)round((t + bottom) / 2);
    /* Cairo can join a single column between fractional corner spans to its neighbours. */
    double reach = size * (ex ? CORNER_REACH : 1);
    if ((t != floor(t) || bottom != ceil(bottom)) &&
        (cx - ceil(l + reach) == 1 || floor(right - reach) - cx == 1)) rgba = NULL;
    cairo_identity_matrix(cr);
    struct layer_target clip = { 0 };
    struct mix mix;
    layer_pixels(&clip, &mix, rgba, l, t, right, bottom);
    for (int i = 0; i < 4; i++) {
        int sx = i & 1 ? -1 : 1, sy = i & 2 ? -1 : 1;
        int x0 = (int)(sx > 0 ? floor(l) : ceil(right)), y0 = (int)(sy > 0 ? floor(t) : ceil(bottom));
        int qw = sx * (cx - x0), qh = sy * (cy - y0);
        struct layer_target d = clip;
        d.x += x0; d.y += y0; d.sx = sx; d.sy = sy;
        if (d.px) {
            d.l = sx > 0 ? clip.l - d.x : d.x - clip.r;
            d.r = sx > 0 ? clip.r - d.x : d.x - clip.l;
            d.t = sy > 0 ? clip.t - d.y : d.y - clip.b;
            d.b = sy > 0 ? clip.b - d.y : d.y - clip.t;
            if (d.l >= qw || d.t >= qh || d.r <= 0 || d.b <= 0) continue;
        }
        layer_quarter(&d, sx > 0 ? l - x0 : x0 - right, sy > 0 ? t - y0 : y0 - bottom, qw, qh, size, ex, ey);
    }
    cairo_set_matrix(cr, &m);
    if (clip.px && clip.r > clip.l && clip.b > clip.t)
        cairo_surface_mark_dirty_rectangle(cairo_get_group_target(cr), clip.l, clip.t, clip.r - clip.l, clip.b - clip.t);
    return clip.px != NULL;
}
#include "host_shapes.inc"
ISIM_GUEST_ABI void isim_gfx_fill_rounded(double x, double y, double w, double h, double r, const double *rgba) {
    /* Check the original clip, before the quad can hide a curved boundary. */
    double l, t, right, bottom;
    int simple = r > 0 && corner_continuous == 1 && wide_area(1, &l, &t, &right, &bottom);
    int quad = clip_quad(x, y, w, h);
    if (!quad || r > 0) {
        cairo_new_path(cr);
        if (layer_rounded(x, y, w, h, r, simple ? rgba : NULL)) {
            if (quad) cairo_restore(cr);
            return;
        }
    }
    if (solid_cover(rgba)) {
        isim_host_wide_gradient(NULL, NULL, 0);
        glass_ground_hide(0);
    }
    if (!quad && r <= 0 && layer_shape_mask(x, y, w, h, 0, 0, rgba)) cairo_new_path(cr);
    else fill_exact(rgba, 0);
    if (quad) cairo_restore(cr);
}
ISIM_GUEST_ABI void isim_gfx_stroke_rounded(double x, double y, double w, double h, double r, double lw, const double *rgba) {
    /* On this private bridge a positive width is an inside CALayer border.
       A negative width requests a SwiftUI stroke centred on the given path,
       with no hard clip at the outside edge. Keep the SDK entry point. */
    if (lw < 0) {
        lw = -lw;
        cairo_new_path(cr);
        cairo_set_line_width(cr, lw);
        if (corner_continuous != 2 && !corner_side[0] && !corner_side[1] &&
            !cairo_get_dash_count(cr) && cairo_get_line_join(cr) == CAIRO_LINE_JOIN_MITER &&
            (r > 0 || cairo_get_miter_limit(cr) >= M_SQRT2) &&
            layer_shape_mask(x - lw / 2, y - lw / 2, w + lw, h + lw, r > 0 ? r + lw / 2 : 0, lw, rgba))
            return;
        rounded(x, y, w, h, r);
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
        cairo_stroke(cr);
        return;
    }
    int quad = clip_quad(x, y, w, h);
    if (quad && r <= 0 && w > 2 * lw && h > 2 * lw) {             /* the outer edge is the layer's, on whole pixels; only the inner one is smoothed */
        cairo_fill_rule_t rule = cairo_get_fill_rule(cr);
        cairo_rectangle(cr, x + lw, y + lw, w - 2 * lw, h - 2 * lw);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]); cairo_fill(cr);
        cairo_set_fill_rule(cr, rule);
        cairo_restore(cr);
        return;
    }
    cairo_new_path(cr);
    rounded(x + lw / 2, y + lw / 2, w - lw, h - lw, r - lw / 2);
    cairo_set_line_width(cr, lw); cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]); cairo_stroke(cr);
    if (quad) cairo_restore(cr);
}
ISIM_GUEST_ABI void isim_gfx_fill_ellipse(double x, double y, double w, double h, const double *rgba) {
    cairo_new_path(cr); cairo_save(cr); cairo_translate(cr, x + w / 2, y + h / 2); cairo_scale(cr, w / 2, h / 2);
    cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI); cairo_restore(cr);
    if (solid_cover(rgba)) glass_ground_hide(0);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]); cairo_fill(cr);
}
ISIM_GUEST_ABI void isim_gfx_rotate(double radians) { cairo_rotate(cr, radians); }
/* multiplies the current transform by [a b c d tx ty] (CGAffineTransform layout) */
ISIM_GUEST_ABI void isim_gfx_concat(double a, double b, double c, double d, double tx, double ty) {
    cairo_matrix_t m; cairo_matrix_init(&m, a, b, c, d, tx, ty); cairo_transform(cr, &m);
}
/* clips to the current path (then clears it) */
ISIM_GUEST_ABI void isim_gfx_clip_path(void) { cairo_clip(cr); }
/* Backdrop blur (UIVisualEffectView / SwiftUI materials): blurs what is already drawn under the rounded
 * rect (x, y, w, h, corner r) by `radius` points. Works at reduced resolution (downsample, edge-clamped
 * 3-pass box blur, bilinear upsample) and paints back through the shape, so clips and corners apply.
 * Inside a transparency group only the group's own content is behind the view (not blurred through). */
/* fmin and fmax for the pixel loops: inline, and without their care for NaN, which no pixel has */
static inline double dmin(double a, double b) { return a < b ? a : b; }
static inline double dmax(double a, double b) { return a > b ? a : b; }
/* A box of 3 to 9 pixels adds up whole rows of bytes at once: the same sums and rounding as below. */
static void box_blur_row(uint8_t *restrict to, const uint8_t *const *from, size_t n, int taps) {
    uint16_t part = (uint16_t)((65536 + taps - 1) / taps);      /* exact for sums up to 9 * 255 */
    uint16_t round = (uint16_t)(taps / 2);
    if (taps == 3) {
        const uint8_t *a = from[0], *b = from[1], *c = from[2];
        for (size_t i = 0; i < n; i++) to[i] = (uint8_t)((uint32_t)(uint16_t)(a[i] + b[i] + c[i] + round) * part >> 16);
        return;
    }
    uint16_t sum[256];
    for (size_t at = 0; at < n; at += 256) {
        size_t m = MIN((size_t)256, n - at);
        for (size_t i = 0; i < m; i++) sum[i] = round;
        for (int k = 0; k < taps; k++) { const uint8_t *q = from[k] + at; for (size_t i = 0; i < m; i++) sum[i] = (uint16_t)(sum[i] + q[i]); }
        for (size_t i = 0; i < m; i++) to[at + i] = (uint8_t)((uint32_t)sum[i] * part >> 16);
    }
}
static int box_blur_small(uint32_t *px, int w, int h, int stride, int r, int horizontal) {
    int taps = 2 * r + 1;
    const uint8_t *from[9];
    size_t wide = (size_t)w + (horizontal ? 2 * (size_t)r : 0);
    uint32_t *kept = malloc(sizeof *kept * wide * (horizontal ? 1 : (size_t)r + 1));
    if (!kept) return 0;
    if (horizontal) {
        for (int k = 0; k < taps; k++) from[k] = (const uint8_t *)(kept + k);
        for (int y = 0; y < h; y++) {
            uint32_t *row = px + (size_t)y * stride;
            for (int i = 0; i < r; i++) { kept[i] = row[0]; kept[r + w + i] = row[w - 1]; }
            memcpy(kept + r, row, (size_t)w * sizeof *row);
            box_blur_row((uint8_t *)row, from, 4 * (size_t)w, taps);
        }
    } else for (int y = 0; y < h; y++) {           /* the rows above are gone: as they were, they are kept in turn */
        uint32_t *row = px + (size_t)y * stride;
        memcpy(kept + (size_t)(y % (r + 1)) * w, row, (size_t)w * sizeof *row);
        for (int k = 0; k < taps; k++) {
            int l = MIN(h - 1, MAX(0, y + k - r));
            from[k] = (const uint8_t *)(l > y ? px + (size_t)l * stride : kept + (size_t)(l % (r + 1)) * w);
        }
        box_blur_row((uint8_t *)row, from, 4 * (size_t)w, taps);
    }
    free(kept);
    return 1;
}
static void box_blur_pass(uint32_t *px, int w, int h, int stride, int r, int horizontal) {
    if (r < 1 || w <= 0 || h <= 0) return;
    if (r <= 4 && box_blur_small(px, w, h, stride, r, horizontal)) return;
    if (r > 32767) r = 32767;   /* cap extreme transforms at Cairo's maximum image dimension */
    /* Cairo image dimensions are at most 32767. The largest possible
       channel sum (255 * 65535) fits into 24 bits. Use a fixed-point
       reciprocal for the four divisions in each pixel. The error is
       smaller than 1/window, so truncation agrees with integer division. */
    uint32_t window = (uint32_t)r * 2 + 1;
    uint64_t reciprocal = ((UINT64_C(1) << 40) + window - 1) / window;
    uint32_t ur = (uint32_t)r;

    if (horizontal) {
        size_t pad_n = (size_t)w + (size_t)2 * r + 1;
        uint32_t *tmp = malloc(sizeof *tmp * pad_n);
        if (!tmp) return;
        for (int l = 0; l < h; l++) {
            uint32_t *row = px + (size_t)l * stride;
            uint32_t first = row[0], last = row[w - 1];
            for (int i = 0; i < r; i++) tmp[i] = first;
            memcpy(tmp + r, row, (size_t)w * sizeof *row);
            for (int i = 0; i <= r; i++) tmp[r + w + i] = last;
            uint32_t s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            for (int k = 0; k <= 2 * r; k++) {
                uint32_t v = tmp[k];
                s0 += v & 255; s1 += (v >> 8) & 255; s2 += (v >> 16) & 255; s3 += v >> 24;
            }
            const uint32_t *p_sub = tmp, *p_add = tmp + 2 * r + 1;
            for (int i = 0; i < w; i++) {
                row[i] = (uint32_t)(((s0 + ur) * reciprocal) >> 40)
                       | ((uint32_t)(((s1 + ur) * reciprocal) >> 40) << 8)
                       | ((uint32_t)(((s2 + ur) * reciprocal) >> 40) << 16)
                       | ((uint32_t)(((s3 + ur) * reciprocal) >> 40) << 24);   /* round, not darken */
                uint32_t add = p_add[i], sub = p_sub[i];
                s0 += (add & 255) - (sub & 255);
                s1 += ((add >> 8) & 255) - ((sub >> 8) & 255);
                s2 += ((add >> 16) & 255) - ((sub >> 16) & 255);
                s3 += (add >> 24) - (sub >> 24);
            }
        }
        free(tmp);
        return;
    }

    /* Vertical pass: walk contiguous column strips row-by-row so memory access
       is sequential and the ring buffer + channel sums stay inside L1d (<= 65 KiB). */
    int ring_len = MIN(r + 1, h);
    int tile = 64;
    if ((size_t)ring_len * (size_t)tile > 16384u) {
        tile = (int)(16384u / (size_t)ring_len);
        if (tile < 1) tile = 1;
    }
    uint32_t *ring = malloc(sizeof *ring * (size_t)ring_len * (size_t)tile);
    uint32_t *sum = malloc(sizeof *sum * 4u * (size_t)tile);
    if (!ring || !sum) { free(ring); free(sum); return; }

    for (int x0 = 0; x0 < w; x0 += tile) {
        int tw = MIN(tile, w - x0);
        uint32_t *s0 = sum, *s1 = sum + tw, *s2 = sum + 2 * tw, *s3 = sum + 3 * tw;
        const uint32_t *first_row = px + x0;
        uint32_t mult = (uint32_t)(r + 1);
        for (int x = 0; x < tw; x++) {
            uint32_t v = first_row[x];
            s0[x] = (v & 255) * mult;
            s1[x] = ((v >> 8) & 255) * mult;
            s2[x] = ((v >> 16) & 255) * mult;
            s3[x] = (v >> 24) * mult;
        }
        for (int k = 1; k <= r; k++) {
            int ky = k < h ? k : h - 1;
            const uint32_t *kr = px + (size_t)ky * stride + x0;
            for (int x = 0; x < tw; x++) {
                uint32_t v = kr[x];
                s0[x] += v & 255; s1[x] += (v >> 8) & 255; s2[x] += (v >> 16) & 255; s3[x] += v >> 24;
            }
        }
        int ring_pos = 0;
        for (int y = 0; y < h; y++) {
            uint32_t *cur = px + (size_t)y * stride + x0;
            uint32_t *saved = ring + (size_t)ring_pos * (size_t)tw;
            memcpy(saved, cur, (size_t)tw * sizeof *cur);
            const uint32_t *add_row = (y + r + 1 < h) ? (px + (size_t)(y + r + 1) * stride + x0)
                                    : (y + 1 < h ? px + (size_t)(h - 1) * stride + x0 : saved);
            const uint32_t *sub_row = (y <= r) ? ring
                                    : ring + (size_t)(ring_pos + 1 == ring_len ? 0 : ring_pos + 1) * (size_t)tw;
            for (int x = 0; x < tw; x++) {
                cur[x] = (uint32_t)(((s0[x] + ur) * reciprocal) >> 40)
                       | ((uint32_t)(((s1[x] + ur) * reciprocal) >> 40) << 8)
                       | ((uint32_t)(((s2[x] + ur) * reciprocal) >> 40) << 16)
                       | ((uint32_t)(((s3[x] + ur) * reciprocal) >> 40) << 24);
                uint32_t add = add_row[x], sub = sub_row[x];
                s0[x] += (add & 255) - (sub & 255);
                s1[x] += ((add >> 8) & 255) - ((sub >> 8) & 255);
                s2[x] += ((add >> 16) & 255) - ((sub >> 16) & 255);
                s3[x] += (add >> 24) - (sub >> 24);
            }
            if (++ring_pos == ring_len) ring_pos = 0;
        }
    }
    free(ring);
    free(sum);
}
/* A material compresses brightness for contrast, retaining more of the
   backdrop's chroma. Apply the colour matrix once on the small blur buffer.
   filter = { luma gain, neutral offset (0..1), chroma gain }. */
static void material_filter(uint32_t *data, int w, int h, int stride, const double filter[3]) {
    double gain = filter[0], bias = 255 * filter[1], saturation = filter[2];
    for (int y = 0; y < h; y++) {
        uint32_t *row = data + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            uint32_t v = row[x];
            double r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255, a = v >> 24;
            double luma = r * .21 + g * .72 + b * .07;
            double lift = gain * luma + bias;
            unsigned alpha = 255 - (unsigned)lround(gain * (255 - a));
            uint32_t out = alpha << 24;
            for (int i = 0; i < 3; i++) {
                double c = ((v >> (8 * i)) & 255) - luma;
                double channel = lift + saturation * c;
                out |= (uint32_t)lround(dmin(alpha, dmax(0, channel))) << (8 * i);
            }
            row[x] = out;
        }
    }
}
/* What shows through a group. A view with an opacity (or a mask, shadow or filter) is drawn into a transparent group first,
   but glass and materials in it are over what the group will be over. Each group knows what it was pushed over; while glass
   is drawn, the group holds that too, and afterwards every pixel the glass left alone is the group's own again. What it covers
   stays, also where it looks just like what is behind it. */
static const cairo_user_data_key_t under_key;
static void unref_surface(void *s) { cairo_surface_destroy(s); }
static void push_group(void) {
    glass_covers_sync();                                /* a new group can have the address of one that is gone */
    cairo_surface_t *under = cairo_get_group_target(cr);
    cairo_push_group(cr);
    cairo_surface_t *group = cairo_get_group_target(cr);
    if (group != under && cairo_surface_set_user_data(group, &under_key, cairo_surface_reference(under), unref_surface) != CAIRO_STATUS_SUCCESS)
        cairo_surface_destroy(under);
}
/* Scope this to the drawing of a vibrant label, including its temporary
   text bitmap. Intrinsic colours take precedence over a coincident tint.
   Only a layer that actually draws colour glyphs needs a coverage mask. */
static _Thread_local int vibrant_text;
ISIM_GUEST_ABI int isim_gfx_vibrant_text(int enabled) {
    int prior = vibrant_text;
    vibrant_text = enabled;
    return prior;
}
static const cairo_user_data_key_t intrinsic_key;
cairo_surface_t *isim_host_intrinsic_mask(cairo_surface_t *s) {
    return cairo_surface_get_user_data(s, &intrinsic_key);
}
static void mark_intrinsic_alpha(double opacity) {
    if (!vibrant_text) return;
    cairo_surface_t *s = cairo_get_group_target(cr);
    if (cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE) return;
    cairo_surface_t *mask = isim_host_intrinsic_mask(s);
    if (!mask) {
        mask = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cairo_image_surface_get_width(s), cairo_image_surface_get_height(s));
        if (cairo_surface_status(mask) || cairo_surface_set_user_data(s, &intrinsic_key, mask, unref_surface)) {
            cairo_surface_destroy(mask);
            return;
        }
        double x, y;
        cairo_surface_get_device_offset(s, &x, &y); cairo_surface_set_device_offset(mask, x, y);
        cairo_surface_get_device_scale(s, &x, &y); cairo_surface_set_device_scale(mask, x, y);
    }
    /* Paint through the actual clip, which may be curved or rotated.
       Keep premultiplied colour as well as alpha so the material filter
       can separate a glyph edge from any tint underneath it. */
    cairo_push_group(cr);
    cairo_paint_with_alpha(cr, opacity);
    cairo_pattern_t *piece = cairo_pop_group(cr);
    cairo_t *out = cairo_create(mask);
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    cairo_set_matrix(out, &m);
    cairo_set_source(out, piece);
    cairo_paint(out);
    cairo_destroy(out);
    cairo_pattern_destroy(piece);
}
static void mark_intrinsic(void) { mark_intrinsic_alpha(1); }
static uint32_t *surface_argb(cairo_surface_t *s, int *w, int *h, int *stride) {
    if (cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(s) != CAIRO_FORMAT_ARGB32) return NULL;
    cairo_surface_flush(s);
    *w = cairo_image_surface_get_width(s); *h = cairo_image_surface_get_height(s); *stride = cairo_image_surface_get_stride(s) / 4;
    return (uint32_t *)cairo_image_surface_get_data(s);
}
struct seen { cairo_surface_t *group, *backdrop, *extended; uint32_t *own, *shown; int x, y, w, h, blank, opaque; cairo_pattern_t *cover; int read_x0, read_y0, read_x1, read_y1; };
static _Thread_local struct seen *glass_seen;                                  /* for glass_shapes */

/* Composite one parent behind the group. Keep the same rounded division by
   255 and the same packed addition, including at non-opaque group edges. */
static void backdrop_under(uint32_t *row, const uint32_t *under, int n) {
    typedef uint32_t pixels4 __attribute__((vector_size(16)));
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        pixels4 front;
        mix_bytes back;
        memcpy(&front, row + i, sizeof front);
        memcpy(&back, under + i, sizeof back);
        mix_bytes alpha = (mix_bytes)((front >> 24) * 0x01010101u);
        mix_wide scaled = __builtin_convertvector(back, mix_wide) * __builtin_convertvector(~alpha, mix_wide) + 128;
        mix_bytes add = __builtin_convertvector((scaled + (scaled >> 8)) >> 8, mix_bytes);
        pixels4 result = front + (pixels4)add;
        memcpy(row + i, &result, sizeof result);
    }
    for (; i < n; i++) {
        uint32_t a = 255 - (row[i] >> 24), b = under[i];
        uint32_t rb = (b & 0xff00ff) * a + 0x800080, ag = (b >> 8 & 0xff00ff) * a + 0x800080;
        row[i] += ((rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff) + ((ag + (ag >> 8 & 0xff00ff)) & 0xff00ff00);
    }
}
/* Borrow one aligned view of each parent while filtering the foreground.
   Its group chain holds the surfaces alive. No backdrop is ever painted
   into an intermediate group, which still has its own opacity and clip. */
struct backdrop_layer { const uint32_t *pixels; int stride; };
struct backdrop_layer *isim_host_backdrop_layers(cairo_surface_t *group, int x, int y, int w, int h) {
    cairo_surface_t *s = group;
    size_t count = 0;
    while ((s = cairo_surface_get_user_data(s, &under_key))) count++;
    if (!count) return NULL;
    struct backdrop_layer *layers = calloc(count + 1, sizeof *layers);
    if (!layers) return NULL;
    double gx, gy;
    cairo_surface_get_device_offset(group, &gx, &gy);
    s = group;
    for (size_t i = 0; i < count; i++) {
        s = cairo_surface_get_user_data(s, &under_key);
        int sw, sh, stride;
        const uint32_t *px = surface_argb(s, &sw, &sh, &stride);
        if (!px) break;
        double ox, oy;
        cairo_surface_get_device_offset(s, &ox, &oy);
        double dx = ox - gx + x, dy = oy - gy + y;
        if (!(dx >= 0 && dx <= sw - w && dy >= 0 && dy <= sh - h &&
              dx == floor(dx) && dy == floor(dy))) break;
        layers[i] = (struct backdrop_layer){ px + (size_t)(int)dy * stride + (int)dx, stride };
    }
    return layers;
}
uint32_t isim_host_backdrop_pixel(const struct backdrop_layer *layer, int x, int y, uint32_t p) {
    for (; layer->pixels; layer++) {
        const uint32_t *below = layer->pixels + (size_t)y * layer->stride + x;
        if (!p) p = *below;
        else backdrop_under(&p, below, 1);
        if ((p >> 24) == 255) break;
    }
    return p;
}
/* The shape is in user space. Its filter and output margin, reach,
   is measured in device pixels by the caller. */
static struct seen sample_backdrop(double x, double y, double w, double h, double reach, int keep_shown) {
    struct seen v = { 0 };
    cairo_surface_t *group = cairo_get_group_target(cr), *s = group;
    if (!cairo_surface_get_user_data(group, &under_key)) return v;
    int sw, sh, stride;
    uint32_t *px = surface_argb(group, &sw, &sh, &stride);
    if (!px) return v;
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY, gx, gy;
    cairo_surface_get_device_offset(group, &gx, &gy);
    for (int i = 0; i < 4; i++) {
        double cx = i & 1 ? x + w : x, cy = i & 2 ? y + h : y;
        cairo_user_to_device(cr, &cx, &cy);
        left = fmin(left, cx); right = fmax(right, cx); top = fmin(top, cy); bottom = fmax(bottom, cy);
    }
    v.x = (int)floor(fmax(0, fmin(sw, left + gx - reach))); v.w = (int)ceil(fmin(sw, fmax(0, right + gx + reach))) - v.x;
    v.y = (int)floor(fmax(0, fmin(sh, top + gy - reach))); v.h = (int)ceil(fmin(sh, fmax(0, bottom + gy + reach))) - v.y;
    if (!(right >= left) || v.w <= 0 || v.h <= 0) return v;
    /* A material restores the entire group before filling. Only glass that
       draws directly into the group needs the composite for comparison. */
    uint32_t *top_row = px + (size_t)v.y * stride + v.x;
    uint32_t any = 0, all = 0xff000000u;
    for (int j = 0; j < v.h; j++) {
        const uint32_t *row = top_row + (size_t)j * stride;
        for (int i = 0; i < v.w; i++) { any |= row[i]; all &= row[i]; }
    }
    if (!keep_shown && all == 0xff000000u) { v.opaque = 1; return v; }
    v.blank = !any;
    /* A blank group can be restored with zeroes. If we need the composite,
       it occupies the only allocation in this case. */
    size_t count = (size_t)v.w * v.h, copies = (v.blank ? 0 : 1) + keep_shown;
    if (copies && !(v.own = malloc(copies * count * sizeof *v.own))) return v;
    if (keep_shown) v.shown = v.own + (v.blank ? 0 : count);
    if (!v.blank) for (int j = 0; j < v.h; j++)
        memcpy(v.own + (size_t)j * v.w, top_row + (size_t)j * stride, sizeof *px * (size_t)v.w);
    int empty = v.blank;
    while ((s = cairo_surface_get_user_data(s, &under_key))) {
        int uw, uh, us;
        double ox, oy;
        const uint32_t *at = surface_argb(s, &uw, &uh, &us);
        if (!at) break;
        cairo_surface_get_device_offset(s, &ox, &oy);
        int dx = (int)lround(ox - gx) + v.x, dy = (int)lround(oy - gy) + v.y;
        if (dx >= uw || dx <= -v.w || dy >= uh || dy <= -v.h) continue;
        int start = MAX(0, -dx), stop = MIN(v.w, uw - dx);
        if (keep_shown && empty) {
            /* A gradient can be several transparent groups below the lens.
               Record the first surface that actually contributes. Even an
               opaque fill matching the clipped RGB blocks a deeper gradient. */
            if (cairo_surface_get_user_data(s, &under_key)) {
                uint32_t filled = 0;
                for (int j = MAX(0, -dy); !filled && j < v.h && j + dy < uh; j++) {
                    const uint32_t *row = at + (size_t)(j + dy) * us + (start + dx);
                    for (int i = 0; i < stop - start; i++) filled |= row[i];
                }
                if (!filled) continue;
            }
            v.backdrop = s;
        }
        for (int j = MAX(0, -dy); j < v.h && j + dy < uh; j++) {
            uint32_t *row = top_row + (size_t)j * stride + start;
            const uint32_t *under = at + (size_t)(j + dy) * us + (start + dx);
            if (empty) memcpy(row, under, (size_t)(stop - start) * sizeof *row);
            else backdrop_under(row, under, stop - start);
        }
        empty = 0;
    }
    if (keep_shown) for (int j = 0; j < v.h; j++)
        memcpy(v.shown + (size_t)j * v.w, top_row + (size_t)j * stride, sizeof *px * (size_t)v.w);
    cairo_surface_mark_dirty(group);
    v.group = group;
    return v;
}
/* Notes what is covered, within the clip: the inside of the path, or of a mask at (x, y) of the target. */
static void see_cover(struct seen *v, cairo_surface_t *mask, double x, double y) {
    if (!v->group) return;
    cairo_push_group_with_content(cr, CAIRO_CONTENT_ALPHA);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (mask) { cairo_identity_matrix(cr); cairo_set_source_surface(cr, mask, x, y); cairo_paint(cr); }
    else { cairo_set_source_rgb(cr, 0, 0, 0); cairo_fill_preserve(cr); }
    v->cover = cairo_pop_group(cr);
}
/* The sampled material now has its own pixels. Put the group's original contents back before filling
   the path so the antialiased edge blends with the group, not with a copy of the opaque backdrop. */
static void restore_before_fill(struct seen *v) {
    if (!v->group) return;
    int w, h, stride;
    uint32_t *px = surface_argb(v->group, &w, &h, &stride);
    for (int j = 0; j < v->h; j++) {
        uint32_t *row = px + (size_t)(v->y + j) * stride + v->x;
        if (v->blank) memset(row, 0, (size_t)v->w * sizeof *px);
        else memcpy(row, v->own + (size_t)j * v->w, (size_t)v->w * sizeof *px);
    }
    cairo_surface_mark_dirty(v->group);
    v->group = NULL;                /* see_own still frees the saved pixels */
}
static void see_own(struct seen *v) {
    if (!v->shown) restore_before_fill(v);           /* also on early exits from material sampling */
    if (v->group) {
        cairo_surface_t *cover = NULL;
        const unsigned char *in = NULL;
        int iw = 0, ih = 0, is = 0, dx = 0, dy = 0;
        if (v->cover && cairo_pattern_get_surface(v->cover, &cover) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(cover) == CAIRO_SURFACE_TYPE_IMAGE
            && cairo_image_surface_get_format(cover) == CAIRO_FORMAT_A8) {
            double gx, gy, ox, oy;
            cairo_surface_get_device_offset(v->group, &gx, &gy); cairo_surface_get_device_offset(cover, &ox, &oy);
            dx = (int)lround(ox - gx) + v->x; dy = (int)lround(oy - gy) + v->y;
            cairo_surface_flush(cover);
            in = cairo_image_surface_get_data(cover); is = cairo_image_surface_get_stride(cover);
            iw = cairo_image_surface_get_width(cover); ih = cairo_image_surface_get_height(cover);
        }
        int sw, sh, stride;
        uint32_t *px = surface_argb(v->group, &sw, &sh, &stride);
        for (int j = 0; j < v->h; j++) {
            uint32_t *row = px + (size_t)(v->y + j) * stride + v->x;
            const uint32_t *own = v->own + (size_t)j * v->w, *shown = v->shown + (size_t)j * v->w;
            const unsigned char *covered = in && j + dy >= 0 && j + dy < ih ? in + (size_t)(j + dy) * is : NULL;
            for (int i = 0; i < v->w; i++)
                if (row[i] == shown[i] && !(covered && i + dx >= 0 && i + dx < iw && covered[i + dx])) row[i] = v->blank ? 0 : own[i];
        }
        cairo_surface_mark_dirty(v->group);
    }
    if (v->cover) cairo_pattern_destroy(v->cover);
    if (v->extended) cairo_surface_destroy(v->extended);
    free(v->own);
}
int isim_host_blur_backdrop(uint32_t *px, int w, int h, int stride, int r);     /* host_ca.c */
/* A cropped group can sample beyond its edges on the original canvas.
   Keep the group's own ink in front. Its saved region already includes
   the backdrop, so replace those pixels instead of blending twice. */
static cairo_surface_t *backdrop_source(cairo_surface_t *tgt, struct seen *seen) {
    if (!seen || (seen->group != tgt && !seen->opaque)) return tgt;
    if (seen->extended) return seen->extended;
    cairo_surface_t *under = cairo_surface_get_user_data(tgt, &under_key);
    if (under != cairo_get_target(cr) || cairo_surface_get_type(under) != CAIRO_SURFACE_TYPE_IMAGE ||
        cairo_image_surface_get_format(under) != CAIRO_FORMAT_ARGB32) return tgt;
    int w = cairo_image_surface_get_width(tgt), h = cairo_image_surface_get_height(tgt);
    int sw = cairo_image_surface_get_width(under), sh = cairo_image_surface_get_height(under);
    if (w >= sw && h >= sh) return tgt;
    if (seen->blank && (!seen->shown || (!seen->x && !seen->y && seen->w == w && seen->h == h))) return under;
    if (sh <= 0 || sw <= 0 || sw > 8 * 1024 * 1024 / sh) return tgt;
    double ox, oy;
    cairo_surface_get_device_offset(under, &ox, &oy);
    cairo_surface_t *copy = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sw, sh);
    cairo_surface_set_device_offset(copy, ox, oy);
    if (cairo_surface_status(copy)) { cairo_surface_destroy(copy); return tgt; }
    return seen->extended = copy;
}
/* The saved rectangle already contains the canvas. Filter taps beyond
   it see the group's own ink over the canvas, including transparent gaps. */
static void backdrop_group(cairo_t *c, cairo_surface_t *group, const struct seen *seen) {
    double gx, gy;
    cairo_surface_get_device_offset(group, &gx, &gy);
    int w = cairo_image_surface_get_width(group), h = cairo_image_surface_get_height(group);
    cairo_set_source_surface(c, group, 0, 0);
    if (seen->group == group) {
        cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
        cairo_rectangle(c, seen->x - gx, seen->y - gy, seen->w, seen->h);
        if (seen->w == w && seen->h == h) { cairo_fill(c); return; }
        cairo_fill_preserve(c);
        cairo_set_fill_rule(c, CAIRO_FILL_RULE_EVEN_ODD);
    }
    cairo_set_operator(c, CAIRO_OPERATOR_OVER);
    cairo_rectangle(c, -gx, -gy, w, h);
    cairo_fill(c);
}
/* Keep the full canvas origin and grid phase, but only copy pixels the
   current pass reads. Bounds are in canvas pixels, including filter taps. */
static int backdrop_read(cairo_surface_t *src, struct seen *seen, int x0, int y0, int x1, int y1) {
    if (!seen || src != seen->extended) return 1;
    /* glass_between restores the group between passes. Reuse the first
       pass's pixels, copying only the extra margin of the second pass. */
    x0 = MAX(0, x0); y0 = MAX(0, y0);
    x1 = MIN(cairo_image_surface_get_width(src), x1); y1 = MIN(cairo_image_surface_get_height(src), y1);
    if (x1 <= x0 || y1 <= y0) return 1;
    int l = MAX(x0, seen->read_x0), t = MAX(y0, seen->read_y0);
    int r = MIN(x1, seen->read_x1), b = MIN(y1, seen->read_y1);
    if (l == x0 && t == y0 && r == x1 && b == y1) return 1;
    cairo_surface_t *group = cairo_get_group_target(cr);
    double ox, oy;
    cairo_surface_get_device_offset(src, &ox, &oy);
    cairo_t *c = cairo_create(src);
    cairo_rectangle(c, x0 - ox, y0 - oy, x1 - x0, y1 - y0);
    if (r > l && b > t) {
        cairo_set_fill_rule(c, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_rectangle(c, l - ox, t - oy, r - l, b - t);
    }
    cairo_clip(c);
    cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(c, cairo_get_target(cr), 0, 0);
    cairo_paint(c);
    backdrop_group(c, group, seen);
    int ok = !cairo_status(c) && !cairo_surface_status(src);
    cairo_destroy(c);
    cairo_surface_flush(src);
    if (ok) {
        seen->read_x0 = x0; seen->read_y0 = y0;
        seen->read_x1 = x1; seen->read_y1 = y1;
    }
    return ok;
}
static void backdrop_blur(struct seen *seen, double x, double y, double w, double h, double r, double radius, const double *filter) {
    if (!(w > 0 && h > 0) || !isfinite(radius)) return;
    cairo_surface_t *tgt = backdrop_source(cairo_get_group_target(cr), seen);
    if (cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE) return;
    cairo_surface_flush(tgt);
    double xs[4] = { x, x + w, x, x + w }, ys[4] = { y, y, y + h, y + h };
    double bx0 = 1e18, by0 = 1e18, bx1 = -1e18, by1 = -1e18;
    for (int i = 0; i < 4; i++) {
        cairo_user_to_device(cr, &xs[i], &ys[i]);
        bx0 = fmin(bx0, xs[i]); by0 = fmin(by0, ys[i]); bx1 = fmax(bx1, xs[i]); by1 = fmax(by1, ys[i]);
    }
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    double scale = sqrt(m.xx * m.xx + m.yx * m.yx), rad = radius * scale;
    double ox, oy; cairo_surface_get_device_offset(tgt, &ox, &oy);
    int sw = cairo_image_surface_get_width(tgt), sh = cairo_image_surface_get_height(tgt);
    rad = fmin(fmax(0, rad), fmax(sw, sh));
    int px0 = (int)floor(fmax(0, fmin(sw, bx0 + ox - rad))), py0 = (int)floor(fmax(0, fmin(sh, by0 + oy - rad)));
    int px1 = (int)ceil(fmax(0, fmin(sw, bx1 + ox + rad))), py1 = (int)ceil(fmax(0, fmin(sh, by1 + oy + rad)));
    if (px1 <= px0 || py1 <= py0) return;
    int f = rad > 24 ? 6 : rad > 12 ? 4 : rad > 4 ? 2 : 1;
    int W = (px1 - px0 + f - 1) / f, H = (py1 - py0 + f - 1) / f;
    /* Include the last partial block and extra taps of Cairo's GOOD filter. */
    if (!backdrop_read(tgt, seen, px0 - 2 * f, py0 - 2 * f, px0 + (W + 2) * f, py0 + (H + 2) * f)) return;
    cairo_surface_t *small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    if (cairo_surface_status(small) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(small); return; }
    cairo_t *c2 = cairo_create(small);
    cairo_scale(c2, 1.0 / f, 1.0 / f);
    cairo_set_source_surface(c2, tgt, ox - px0, oy - py0);
    cairo_pattern_set_extend(cairo_get_source(c2), CAIRO_EXTEND_PAD);
    cairo_pattern_set_filter(cairo_get_source(c2), CAIRO_FILTER_GOOD);
    cairo_set_operator(c2, CAIRO_OPERATOR_SOURCE);
    cairo_paint(c2);
    cairo_destroy(c2);
    cairo_surface_flush(small);
    uint32_t *data = (uint32_t *)cairo_image_surface_get_data(small);
    int stride = cairo_image_surface_get_stride(small) / 4, br = (int)lround(rad / f / 2);
    if (!isim_host_blur_backdrop(data, W, H, stride, br))
        for (int pass = 0; pass < 3; pass++) { box_blur_pass(data, W, H, stride, br, 1); box_blur_pass(data, W, H, stride, br, 0); }
    if (filter) material_filter(data, W, H, stride, filter);
    cairo_surface_mark_dirty(small);
    cairo_save(cr);
    cairo_new_path(cr);
    rounded(x, y, w, h, r);
    cairo_identity_matrix(cr);
    cairo_pattern_t *p = cairo_pattern_create_for_surface(small);
    cairo_matrix_t pm; cairo_matrix_init_scale(&pm, 1.0 / f, 1.0 / f); cairo_matrix_translate(&pm, ox - px0, oy - py0);
    cairo_pattern_set_matrix(p, &pm);
    cairo_pattern_set_filter(p, CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    restore_before_fill(seen);
    cairo_set_source(cr, p);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_fill(cr);
    cairo_restore(cr);
    cairo_pattern_destroy(p);
    cairo_surface_destroy(small);
}
static void backdrop_seen(double x, double y, double w, double h, double r, double radius, const double *filter) {
    double dx = isfinite(radius) ? 2 * fmax(0, radius) : 0, dy = 0;
    cairo_user_to_device_distance(cr, &dx, &dy);
    struct seen seen = sample_backdrop(x, y, w, h, hypot(dx, dy), 0);
    backdrop_blur(&seen, x, y, w, h, r, radius, filter);
    see_own(&seen);
}
ISIM_GUEST_ABI void isim_gfx_backdrop_blur(double x, double y, double w, double h, double r, double radius) {
    backdrop_seen(x, y, w, h, r, radius, NULL);
}
ISIM_GUEST_ABI void isim_gfx_backdrop_material(double x, double y, double w, double h, double r, double radius, const double *filter) {
    backdrop_seen(x, y, w, h, r, radius, filter);
}

static int gradient_wide_visible(const struct wide_list *list, double x, double y);
#include "host_glass.inc"

/* Only save nodes close enough to round into the clipped bounds. */
static int glass_node(double edge, double start, double step, int n) {
    return (int)fmin(n, fmax(0, ceil((edge - start) / step)));
}

/* The ramp uses premultiplied RGB bytes, the retained maps use BGR in units of white. */
static void gradient_ink(const struct gradient_sample *p, double ink[3]) {
    for (int c = 0; c < 3; c++) ink[c] = p->src[2 - c] / 255.;
}

/* The coarse grid interpolates through a boundary where the clipped
   colour is identical on either side. Never apply that interpolation
   outside the retained geometry or through an opaque cover. */
static int gradient_wide_visible(const struct wide_list *list, double x, double y) {
    for (int i = list->n - 1; i >= 0; i--) {
        const struct wide_gradient *w = &list->at[i];
        double px = x + .5, py = y + .5;
        if (!w->beyond || px < w->x0 || py < w->y0 || px >= w->x1 || py >= w->y1) continue;
        if (!w->covered) return 1;
        cairo_matrix_transform_point(&w->cover, &px, &py);
        if (!(px >= INT32_MIN && px <= INT32_MAX && py >= INT32_MIN && py <= INT32_MAX)) continue;
        if (!cairo_region_contains_point(w->covered, (int)floor(px), (int)floor(py))) return 1;
    }
    return 0;
}

/* A translucent ramp can have opaque stops and padded ends. A later
   draw must not recover the old colour there, even when the new RGB
   matches it exactly. Defer coverage until all tiles have read the grid. */
static int gradient_hides(const struct gradient_sample *p, int keep_signed) {
    if (p->rest != 0) return 0;
    /* A selected pane has already stored the new out-of-gamut colour. */
    if (keep_signed) for (int i = 0; i < 3; i++) if (p->src[i] < 0 || p->src[i] > 255) return 0;
    return 1;
}
static cairo_region_t *gradient_opaque(const cairo_rectangle_list_t *list, int vertical, int low,
                                       const struct gradient_sample *ramp, double ox, double oy, int keep_signed) {
    cairo_region_t *px = NULL;
    int runs = 0;
    for (int k = 0; k < list->num_rectangles; k++) {
        cairo_rectangle_t box = list->rectangles[k];
        int x = (int)(box.x + ox), y = (int)(box.y + oy), w = (int)box.width, h = (int)box.height;
        int start = vertical ? y : x, end = start + (vertical ? h : w);
        for (int i = start; i < end;) {
            if (!gradient_hides(&ramp[i - low], keep_signed)) { i++; continue; }
            int first = i++;
            while (i < end && gradient_hides(&ramp[i - low], keep_signed)) i++;
            cairo_rectangle_int_t r = vertical ? (cairo_rectangle_int_t){ x, first, w, i - first }
                                               : (cairo_rectangle_int_t){ first, y, i - first, h };
            if (!px) px = cairo_region_create();
            /* Bound the product of disjoint clip boxes and opaque runs. */
            if (++runs > GradientSampleLimit || cairo_region_union_rectangle(px, &r) != CAIRO_STATUS_SUCCESS) {
                cairo_region_destroy(px);
                return NULL;
            }
        }
    }
    return px;
}

/* Opaque stops and padded ends of a sampled ramp hide previous colour
   even where the displayed RGB stays identical. Visit only drawn phases.
   In a temporary group the box was larger than the actual path. Replay
   its clip once into alpha so holes and soft edges remain visible. */
void isim_host_gradient_cover(const cairo_rectangle_list_t *list, int masked, int vertical, int low,
                              const struct gradient_sample *ramp, int steps, double ax, double ay,
                              double origin, double ox, double oy) {
    cairo_surface_t *s = cairo_get_group_target(cr);
    struct wide_list *wide = cairo_surface_get_user_data(s, &wide_key);
    int panes = glass_ground.on == cr && glass_ground.n && s == cairo_get_target(cr);
    if (!panes && !(wide && wide->n)) return;
    double bx, by;
    cairo_surface_get_device_offset(s, &bx, &by);
    if (!(fabs(ox) < 1e6 && fabs(oy) < 1e6 && fabs(bx) < 1e6 && fabs(by) < 1e6)) return;
    cairo_rectangle_int_t *run = malloc(GradientSampleLimit * sizeof *run);
    if (!run) return;
    int n = 0, stride = 0;
    cairo_pattern_t *mask = NULL;
    const unsigned char *alpha = NULL;
    if (masked) {
        cairo_push_group_with_content(cr, CAIRO_CONTENT_ALPHA);
        cairo_set_source_rgba(cr, 0, 0, 0, 1);
        cairo_paint(cr);
        mask = cairo_pop_group(cr);
        cairo_surface_t *a = NULL;
        if (cairo_pattern_get_surface(mask, &a) || cairo_image_surface_get_format(a) != CAIRO_FORMAT_A8) goto done;
        double mx, my;
        cairo_surface_get_device_offset(a, &mx, &my);
        if (mx != ox || my != oy) goto done;
        cairo_surface_flush(a);
        stride = cairo_image_surface_get_stride(a);
        alpha = cairo_image_surface_get_data(a);
        if (!alpha || list->num_rectangles != 1 || list->rectangles[0].x != -ox || list->rectangles[0].y != -oy ||
            list->rectangles[0].width != cairo_image_surface_get_width(a) ||
            list->rectangles[0].height != cairo_image_surface_get_height(a)) goto done;
    }
    for (int k = 0; k < list->num_rectangles; k++) {
        cairo_rectangle_t box = list->rectangles[k];
        int l = (int)(box.x + ox), t = (int)(box.y + oy), r = l + (int)box.width, b = t + (int)box.height;
        for (int y = t; y < b; y++) {
            double line = origin + y * ay;
            int first = -1;
            for (int x = l; x <= r; x++) {
                if (x < r && (!alpha || alpha[(size_t)y * stride + x] == 255)) {
                    int j = steps ? (int)fmin(steps, fmax(0, line + x * ax + .5)) : (vertical ? y : x) - low;
                    if (!ramp[j].rest) {
                        if (first < 0) first = x;
                        continue;
                    }
                }
                if (first < 0) continue;
                if (n == GradientSampleLimit) goto done;
                run[n++] = (cairo_rectangle_int_t){first - (int)ox, y - (int)oy, x - first, 1};
                first = -1;
            }
        }
    }
    if (n) {
        cairo_region_t *px = cairo_region_create_rectangles(run, n);
        cairo_region_translate(px, (int)bx, (int)by);
        wide_hide(wide, px);
        cairo_region_translate(px, -(int)bx, -(int)by);
        if (panes) glass_ground_hide_pixels(px); else cairo_region_destroy(px);
    }
done:
    cairo_pattern_destroy(mask);
    free(run);
}

/* Only history underneath the fill is relevant. Use the original path
   rather than the damage clip so every repaint makes the same choice. */
int isim_host_has_gradient_history(int whole) {
    cairo_surface_t *s = cairo_get_group_target(cr);
    const struct wide_list *wide = cairo_surface_get_user_data(s, &wide_key);
    int panes = glass_ground.on == cr && s == cairo_get_target(cr) ? glass_ground.n : 0;
    if (!panes && !(wide && wide->n)) return 0;
    if (whole) return 1;
    double l, t, r, b, ox, oy;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_fill_extents(cr, &l, &t, &r, &b);
    cairo_restore(cr);
    l = floor(l); t = floor(t); r = ceil(r); b = ceil(b);
    for (int i = 0; i < panes; i++) {
        const double *box = glass_ground.pane[i].box;
        if (box[0] < r && box[1] < b && box[2] > l && box[3] > t) return 1;
    }
    cairo_surface_get_device_offset(s, &ox, &oy);
    for (int i = 0; wide && i < wide->n; i++) {
        const struct wide_gradient *w = &wide->at[i];
        if (w->x0 < r + ox && w->y0 < b + oy && w->x1 > l + ox && w->y1 > t + oy) return 1;
    }
    return 0;
}

/* Signed ramps have the same source-over history as a translucent fill.
   The clip is already the exact, whole-pixel draw in device coordinates.
   Wide patterns belong to the group surface. Pane history belongs to the
   context, so never mix the parent's glass into an isolated group. */
int isim_host_gradient_history(const cairo_rectangle_list_t *list, int whole, int vertical, int low, int count,
                               const struct gradient_sample *ramp) {
    cairo_surface_t *s = cairo_get_group_target(cr);
    struct wide_list *wide = cairo_surface_get_user_data(s, &wide_key);
    int panes = glass_ground.on == cr && glass_ground.n && s == cairo_get_target(cr);
    if (!panes && !(wide && wide->n)) return 0;
    double x0, y0, x1, y1;
    cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
    double ox, oy;
    cairo_surface_get_device_offset(s, &ox, &oy);
    int wide_hits = 0;
    for (int i = 0; wide && i < wide->n; i++) {
        const struct wide_gradient *p = &wide->at[i];
        wide_hits |= p->beyond && p->x0 < x1 + ox && p->x1 > x0 + ox && p->y0 < y1 + oy && p->y1 > y0 + oy;
    }
    /* When there is a choice of panes use the fill's path, independent
       of the damage clip. A paint has no path to disambiguate panes. */
    int on = panes && glass_ground.n == 1;
    if (panes && !on && !whole) {
        double l, t, r, b;
        cairo_path_extents(cr, &l, &t, &r, &b);
        on = glass_pane_at(l, t, r - l, b - t);
    }
    struct glass_past *past = glass_past_of(on);
    if (past) {
        const double *p = glass_ground.pane[on - 1].box;
        x0 = fmax(x0, ceil(p[0] - .5)); x1 = fmin(x1, ceil(p[2] - .5));
        y0 = fmax(y0, ceil(p[1] - .5)); y1 = fmin(y1, ceil(p[3] - .5));
        if (x0 >= x1 || y0 >= y1) past = NULL;
    }
    int mixed = 0;
    if (!past && !wide_hits) goto cover;
    int width, height, stride;
    uint32_t *pixels = surface_argb(s, &width, &height, &stride);
    if (!pixels) goto cover;
    cairo_region_t *hidden = NULL;
    uint32_t *before = NULL;
    int i0 = 0, i1 = 0, j0 = 0, j1 = 0;
    if (past) {
        /* Every pixel must read the old grid, even across neighbouring
           damage rectangles. Save only the destination at each grid node,
           and postpone the grid update until the entire draw is complete. */
        if (!(past->step > 0 && isfinite(past->step) && fabs(ox) < 1e6 && fabs(oy) < 1e6)) goto cover;
        i0 = glass_node(x0 - 1, past->x, past->step, past->w);
        i1 = glass_node(x1, past->x, past->step, past->w);
        j0 = glass_node(y0 - 1, past->y, past->step, past->h);
        j1 = glass_node(y1, past->y, past->step, past->h);
        size_t cells = (size_t)(i1 - i0) * (j1 - j0);
        if (cells > (GradientSampleLimit - count) * sizeof *ramp / sizeof *before) goto cover;
        if (cells && !(before = calloc(cells, sizeof *before))) goto cover;
        hidden = glass_hidden(on, x0, y0, x1, y1);
        if (hidden && cairo_region_status(hidden)) { cairo_region_destroy(hidden); free(before); goto cover; }
        x0 = fmax(0, x0 + ox); y0 = fmax(0, y0 + oy);
        x1 = fmin(width, x1 + ox); y1 = fmin(height, y1 + oy);
        for (int j = j0; j < j1; j++) for (int i = i0; i < i1; i++) {
            double x = round(past->x + i * past->step + ox), y = round(past->y + j * past->step + oy);
            if (!(x >= x0 && y >= y0 && x < x1 && y < y1) ||
                !cairo_in_clip(cr, x - ox + .5, y - oy + .5)) continue;
            int axis = (int)(vertical ? y : x);
            if (axis >= low && axis < low + count)
                before[(size_t)(j - j0) * (i1 - i0) + (i - i0)] = pixels[(size_t)y * stride + (int)x];
        }
    }
    for (int k = 0; k < list->num_rectangles; k++) {
        cairo_rectangle_t box = list->rectangles[k];
        int left = (int)(box.x + ox), top = (int)(box.y + oy);
        int right = left + (int)box.width, bottom = top + (int)box.height;
        /* Keep the coarse wide grid on the same four-pixel lattice across
           repaints. Include the neighbouring node at the edge of a tile. */
        for (int t = top; t < bottom; t += 512) for (int l = left; l < right; l += 512) {
            int gx = l & ~3, gy = t & ~3, r = MIN(right, l + 512), b = MIN(bottom, t + 512);
            struct glass_wide grid = {0};
            if (wide_hits) grid = glass_wide_grid(s, gx, gy, MIN(width, r + 4) - gx, MIN(height, b + 4) - gy, 1);
            for (int y = t; y < b; y++) for (int x = l; x < r; x++) {
                uint32_t *d = pixels + (size_t)y * stride + x;
                const struct gradient_sample *p = ramp + ((vertical ? y : x) - low);
                if (p->rest == 1) continue;
                uint32_t v = 0;
                if (*d >> 24 == 255 && p->rest > 0) {
                    double ink[3];
                    gradient_ink(p, ink);
                    if (past && x >= x0 && y >= y0 && x < x1 && y < y1 && !hidden_at(hidden, x - ox, y - oy))
                        v = glass_past_mix(past, x - ox, y - oy, *d, ink, p->rest);
                    else if (grid.at) {
                        v = wide_mix(&grid, x - gx, y - gy, *d, ink, p->rest);
                        /* glass_widen already checked visibility for a masked grid. */
                        if (v && !grid.masked && !gradient_wide_visible(wide, x, y)) v = 0;
                    }
                }
                *d = v ? v : gradient_over(*d, p);
            }
            free(grid.at);
        }
        cairo_surface_mark_dirty_rectangle(s, left, top, right - left, bottom - top);
    }
    if (past) {
        for (int j = j0; j < j1; j++) for (int i = i0; i < i1; i++) {
            size_t at = (size_t)(j - j0) * (i1 - i0) + (i - i0);
            if (before[at] >> 24 != 255) continue;
            int x = (int)lround(past->x + i * past->step + ox), y = (int)lround(past->y + j * past->step + oy);
            const struct gradient_sample *p = ramp + ((vertical ? y : x) - low);
            /* A covered node still supplies neighbouring, uncovered pixels. */
            if (p->rest == 1 || gradient_hides(p, 1)) continue;
            double ink[3];
            gradient_ink(p, ink);
            float *f = past->at + 3 * ((size_t)j * past->w + i);
            glass_past_update(f, hidden_at(hidden, x - ox, y - oy), before[at], ink, p->rest);
        }
        cairo_region_destroy(hidden);
        free(before);
    }
    mixed = 1;
cover:
    if (wide_hits) {
        cairo_region_t *px = gradient_opaque(list, vertical, low, ramp, ox, oy, 0);
        wide_hide(wide, px);
        cairo_region_destroy(px);
    }
    if (panes && fabs(ox) < 1e6 && fabs(oy) < 1e6) {
        cairo_region_t *px = gradient_opaque(list, vertical, low, ramp, ox, oy, mixed && past);
        if (px) {
            cairo_region_translate(px, -(int)ox, -(int)oy);
            glass_ground_hide_pixels(px);
        }
    }
    return mixed;
}

/* Blurs lines of `count` points of four numbers with a Gaussian; `across` is the step from one point of a line to the next and
 * `along` from one line to the next. Near the ends a point is the weighted mean of what there is of the line.
 * The final sample may cover only a fraction `last` of a block. Count that fraction in both the sum and its weight. */
typedef float glass_f4 __attribute__((vector_size(16)));
/* Identical neighbouring rows (or columns on the second pass) have identical
   normalized sums, including the clipped end taps. Test before writing either. */
static int gaussian_equal(const float *a, const float *b, int n, size_t step) {
    if (step == 4) return !memcmp(a, b, (size_t)n * sizeof(glass_f4));
    for (int i = 0; i < n; i++)
        if (memcmp(a + (size_t)i * step, b + (size_t)i * step, sizeof(glass_f4))) return 0;
    return 1;
}
static int gaussian_pass(float *px, int count, int lines, size_t across, size_t along, double sigma, float last) {
    int reach = (int)fmin(count - 1, ceil(3.5 * sigma));
    double *weight = malloc(((size_t)reach + 1) * sizeof *weight), *whole = malloc((size_t)count * sizeof *whole);
    /* Round only after normalizing. Float sums can move even a flat channel to opposite
       sides of a byte rounding threshold. Only the current line needs the extra precision. */
    typedef glass_four sample __attribute__((aligned(16)));
    sample *line = malloc((size_t)count * sizeof *line);
    int ok = weight && line && whole;
    double total = 0;
    for (int k = 0; ok && k <= reach; k++) {
        weight[k] = exp(-.5 * k * k / (sigma * sigma));
        total += weight[k];
    }
    /* Slide the kernel along the line. Update the full-block total only at its two edges. */
    for (int i = 0; ok && i < count; i++) {
        int right = count - 1 - i;
        whole[i] = 1 / (total - (right <= reach ? (1 - last) * weight[right] : 0));
        if (i < reach) total += weight[i + 1];
        if (right <= reach) total -= weight[right];
    }
    for (int j = 0; ok && j < lines; j++) {
        float *at = px + (size_t)j * along;
        int end = j + 1;
        while (end < lines && gaussian_equal(at, px + (size_t)end * along, count, across)) end++;
        for (int i = 0; i < count; i++) {
            glass_f4 v;
            memcpy(&v, at + (size_t)i * across, sizeof v);
            line[i] = __builtin_convertvector(v, sample);
        }
        line[count - 1] *= last;
        for (int i = 0; i < count; i++) {
            const sample *mid = line + i;
            int before = MIN(i, reach), after = MIN(count - 1 - i, reach), both = MIN(before, after);
            sample sum = mid[0];
            for (int k = 1; k <= both; k++) sum += (mid[-k] + mid[k]) * weight[k];
            for (int k = both + 1; k <= before; k++) sum += mid[-k] * weight[k];
            for (int k = both + 1; k <= after; k++) sum += mid[k] * weight[k];
            glass_f4 v = __builtin_convertvector(sum * whole[i], glass_f4);
            memcpy(at + (size_t)i * across, &v, sizeof v);
        }
        if (end > j + 1) {
            if (across == 4) {
                for (int k = j + 1; k < end; k++)
                    memcpy(px + (size_t)k * along, at, (size_t)count * sizeof(glass_f4));
            } else for (int i = 0; i < count; i++) {
                float *from = at + (size_t)i * across;
                for (int k = j + 1; k < end; k++)
                    memcpy(from + (size_t)(k - j) * along, from, sizeof(glass_f4));
            }
            j = end - 1;
        }
    }
    free(weight); free(line); free(whole);
    return ok;
}
/* For a wide blur, combine 2 by 2 toned blocks in place before the Gaussian passes.
 * Weight partial blocks on the right and bottom by the number of pixels they contain. */
static void material_reduce(float *px, double width, double height, int f) {
    int w = ((int)ceil(width) + f - 1) / f, h = ((int)ceil(height) + f - 1) / f;
    float *out = px;
    for (int y = 0; y < h; y += 2) {
        for (int x = 0; x < w; x += 2) {
            glass_four sum = { 0 };
            double count = 0;
            for (int j = y; j < MIN(y + 2, h); j++) {
                double rows = fmin((double)f, height - j * f);
                for (int i = x; i < MIN(x + 2, w); i++) {
                    double n = rows * fmin((double)f, width - i * f);
                    glass_f4 c;
                    memcpy(&c, px + 4 * ((size_t)j * w + i), sizeof c);
                    sum += __builtin_convertvector(c, glass_four) * n;
                    count += n;
                }
            }
            glass_f4 mean = __builtin_convertvector(sum / count, glass_f4);
            memcpy(out, &mean, sizeof mean);
            out += 4;
        }
    }
}

/* Sum pairs of BGRA pixels in parallel. Even the largest block (4 by 4) needs only 12 bits per channel. */
static inline glass_ints material_block(const unsigned char *p, int stride, int f) {
    if (f == 1) {
        glass_bytes v;
        memcpy(&v, p, sizeof v);
        return __builtin_convertvector(v, glass_ints);
    }
    glass_sums pair = { 0 };
    for (int j = 0; j < f; j++) {
        const unsigned char *row = p + (size_t)j * stride;
        pair += glass_channels(row);
        if (f == 4) pair += glass_channels(row + 8);
    }
    return __builtin_convertvector(__builtin_shufflevector(pair, pair, 0, 1, 2, 3)
                                 + __builtin_shufflevector(pair, pair, 4, 5, 6, 7), glass_ints);
}

/* Resolve the common part of a moving colour in display space. A
   component can move even when its own slope is small, because it
   depends on all three Display P3 components after quantization.
   Preserve neutral and unfiltered solids. Bias the display conversion
   only by the average share of one active component, then apply the
   balance on the individual channels as usual. */
static glass_ints material_display(glass_ints pixel, glass_ints drop) {
    const double unit = 255 * 4096.;
    int d = MAX(drop[0], MAX(drop[1], drop[2])) / 3;
    if (!d || (pixel[0] == pixel[1] && pixel[1] == pixel[2])) return pixel - drop;
    double p[3], rgb[3];
    int high = MAX(pixel[0], MAX(pixel[1], pixel[2]));
    int low = MIN(pixel[0], MIN(pixel[1], pixel[2]));
    double chroma = (high - low) / unit;
    glass_linear_p3(p, p3_decode(pixel[2] / unit), p3_decode(pixel[1] / unit), p3_decode(pixel[0] / unit));
    for (int k = 0; k < 3; k++) p[k] = p3_decode(dmax(0, p3_encode(p[k]) - d / unit));
    glass_linear_srgb(rgb, p[0], p[1], p[2]);
    for (int k = 0; k < 3; k++) {
        double u = clamp01(p3_encode(rgb[2-k]));
        /* Move together in saturated colours, independently near gray. */
        double bias = drop[k] + chroma * (3 * d - drop[k]) - d;
        pixel[k] = (int)dmin(unit, dmax(0, unit * u - bias + .5));
    }
    return pixel;
}
/* Vector comparisons produce a per-channel mask on both GCC and Clang.
   The blur grid holds bounded colour values, so negation cannot overflow. */
static inline glass_ints material_min(glass_ints a, glass_ints b) { return b ^ ((a ^ b) & (a < b)); }
static inline glass_ints material_max(glass_ints a, glass_ints b) { return a ^ ((a ^ b) & (a < b)); }
static inline glass_ints material_abs(glass_ints a) { return material_max(a, -a); }
/* Keep sub-byte precision until after reconstructing an opaque blur grid of
   `cell` by `cell` pixels (4 or 8). All taps and the interpolation weights fit
   in one signed 32-bit lane.
   A flat colour takes its nearest byte, a slope is rounded up only from 7/8.
   Move between the two with the slope at each grid point itself: the smaller
   step to either side, along the steeper axis. The offset never falls by more
   than the colour rises to the next point, so a ramp cannot dip on leaving a
   plateau, and no part of the surface depends on another. */
static cairo_surface_t *material_expand(const glass_ints *v, int w, int h, int cell, int width, int height, int display) {
    glass_ints *at = malloc((size_t)w * h * sizeof *at);
    cairo_surface_t *s = at ? cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height) : NULL;
    if (!s || cairo_surface_status(s)) { free(at); if (s) cairo_surface_destroy(s); return NULL; }
    const glass_ints none = { 0 }, most = none + 1536;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        const glass_ints *p = v + (size_t)j * w + i;
        /* Clamped samples beyond a boundary have zero slope. */
        glass_ints l = i ? material_abs(p[0] - p[-1]) : none, r = i < w - 1 ? material_abs(p[1] - p[0]) : none;
        glass_ints t = j ? material_abs(p[0] - p[-w]) : none, b = j < h - 1 ? material_abs(p[w] - p[0]) : none;
        glass_ints slope = material_max(material_min(l, r), material_min(t, b));
        glass_ints drop = material_min(slope, most);
        at[(size_t)j * w + i] = 2048 + (display ? material_display(p[0], drop) : p[0] - drop);
    }
    cairo_surface_flush(s);
    unsigned char *data = cairo_image_surface_get_data(s);
    int pitch = cairo_image_surface_get_stride(s), full = 2 * cell, shift = cell == 8 ? 20 : 18;
    for (int y = 0; y < height; y++) {
        int j = (y + cell / 2) / cell, fy = 2 * ((y + cell / 2) % cell) + 1;
        const glass_ints *a = at + (size_t)MIN(MAX(0, j - 1), h - 1) * w, *b = at + (size_t)MIN(j, h - 1) * w;     /* past the last cell its colour repeats */
        uint32_t *row = (uint32_t *)(data + (size_t)y * pitch);
        glass_ints left = a[0] * (full - fy) + b[0] * fy;
        for (int x = 0, i = 0; x < width; i++) {
            int r = MIN(i, w - 1), end = MIN(width, cell * i + cell / 2);
            glass_ints right = a[r] * (full - fy) + b[r] * fy, step = right - left;
            /* Even the unused last update is bounded by 17 * 16 * (255 * 4096 + 2048), safely below INT_MAX. */
            glass_ints u = left * full + step * (i ? 1 : cell + 1);
            typedef unsigned char material_pair __attribute__((vector_size(8)));
            for (; x + 1 < end; x += 2, u += step * 4) {
                glass_ints next = u + step * 2;
                material_pair pair = __builtin_convertvector(
                    __builtin_shufflevector(u >> shift, next >> shift, 0,1,2,3,4,5,6,7), material_pair);
                memcpy(row + x, &pair, sizeof pair);
            }
            if (x < end) {
                glass_bytes out = __builtin_convertvector(u >> shift, glass_bytes);
                memcpy(row + x, &out, sizeof out);
                x++;
            }
            left = right;
        }
    }
    free(at);
    cairo_surface_mark_dirty(s);
    return s;
}

static double smooth_down(double x, double lo, double hi) {
    if (x <= lo) return 1;
    if (x >= hi) return 0;
    double t = (x - lo) / (hi - lo);
    return 1 - t * t * (3 - 2 * t);
}

static void blend_tail(float *px, int count, int lines, size_t across, size_t along, double keep) {
    float k = (float)keep;
    for (int j = 0; j < lines; j++) {
        float *prev = px + (size_t)j * along + (size_t)(count - 2) * across;
        float *last = prev + across;
        for (int c = 0; c < 4; c++) last[c] = prev[c] + k * (last[c] - prev[c]);
    }
}

/* A phone's reduced texture has whole cells only: the pixels left over on the right and bottom of a large shape do not
   reach a wide blur, and the last cell is repeated under them. Smoothly retain that partial cell on tiny shapes (4 to 12
   complete cells) and below the wide-blur grid cutoff (4 to 8 cells of sigma) so neither transition jumps. */
static double partial_keep(int length, int cell, double sigma) {
    double by_len = smooth_down(length / cell * cell, 4 * cell, 12 * cell);
    double by_s = smooth_down(sigma, 4 * cell, 8 * cell);
    return 1 - (1 - by_len) * (1 - by_s);
}

/* A system material: downsample the backdrop, tone it, then blur by a Gaussian of `sigma` points. The blur sees only
 * what is behind the shape (near an edge it averages the part inside), so nothing outside bleeds in.
 * tone = { black, chroma gain, luma, luma^2, luma^3 }: out = black + chroma * c + (polynomial of c's luma).
 * Returns what to fill the shape with, in device space. 0 where the backdrop cannot be read (a PDF page) or there is no memory
 * for it; *none if nothing of the shape is on the surface. *solid reports a fully opaque backdrop. */
static cairo_pattern_t *toned_backdrop(double x, double y, double w, double h, double sigma, const double *tone, int *none, int *solid) {
    *none = 1;
    if (!(w > 0 && h > 0)) return 0;
    *none = 0;
    if (!(sigma > 0) || !isfinite(sigma) || !tone) return 0;
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    if (cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(tgt) != CAIRO_FORMAT_ARGB32) return 0;
    cairo_surface_flush(tgt);
    double bx0 = 1e18, by0 = 1e18, bx1 = -1e18, by1 = -1e18, ox, oy;
    for (int i = 0; i < 4; i++) {
        double px = i & 1 ? x + w : x, py = i & 2 ? y + h : y;
        cairo_user_to_device(cr, &px, &py);
        bx0 = fmin(bx0, px); by0 = fmin(by0, py); bx1 = fmax(bx1, px); by1 = fmax(by1, py);
    }
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    int sw = cairo_image_surface_get_width(tgt), sh = cairo_image_surface_get_height(tgt);
    int px0 = (int)floor(fmin(sw, fmax(0, bx0 + ox + .01))), py0 = (int)floor(fmin(sh, fmax(0, by0 + oy + .01)));
    int px1 = (int)ceil(fmin(sw, fmax(0, bx1 + ox - .01))), py1 = (int)ceil(fmin(sh, fmax(0, by1 + oy - .01)));
    if (px1 <= px0 || py1 <= py0) { *none = 1; return 0; }
    double s = fmin(sigma * sqrt(m.xx * m.xx + m.yx * m.yx), fmax(sw, sh));
    /* Fine stripes on a phone give a different colour from the mean of their tones.
       Average up to 4 by 4 pixels before the nonlinear tone, even for a much wider blur. */
    int f = s > 6 ? 4 : s > 2 ? 2 : 1;
    int W = (px1 - px0 + f - 1) / f, H = (py1 - py0 + f - 1) / f;
    int from = cairo_image_surface_get_stride(tgt), opaque = 1;
    const unsigned char *behind = cairo_image_surface_get_data(tgt) + (size_t)py0 * from + (size_t)px0 * 4;
    float *toned = malloc((size_t)W * H * 4 * sizeof *toned);
    if (!toned) return 0;
    for (int j = 0; j < H; j++) {
        int y1 = MIN((j + 1) * f, py1 - py0);
        int i = 0;
        if (y1 == (j + 1) * f) {
            const unsigned char *row = behind + (size_t)j * f * from;
            for (; i < (px1 - px0) / f; i++) {
                glass_ints sum = material_block(row + 4 * i * f, from, f);
                glass_f4 c = __builtin_convertvector(sum, glass_f4) / (float)(255 * f * f);
                memcpy(toned + 4 * ((size_t)j * W + i), &c, sizeof c);
                opaque &= sum[3] == 255 * f * f;
            }
        }
        for (; i < W; i++) {
            int x0 = i * f, x1 = MIN(x0 + f, px1 - px0);
            unsigned sum[4] = { 0 };
            for (int py = j * f; py < y1; py++) {
                const unsigned char *at = behind + (size_t)py * from + (size_t)x0 * 4;
                for (int px = x0; px < x1; px++, at += 4)
                    for (int k = 0; k < 4; k++) sum[k] += at[k];
            }
            int n = (x1 - x0) * (y1 - j * f);
            float *to = toned + 4 * ((size_t)j * W + i);
            for (int k = 0; k < 4; k++) to[k] = (float)sum[k] / (255.f * (float)n);
            opaque &= sum[3] == 255u * (unsigned)n;
        }
    }
    /* Over an opaque backdrop the toned colours are clipped after the blur. Otherwise (a transparency group) they are
       limited to their alpha before it. */
    *solid = opaque;
    struct glass_wide wide = { 0 };                             /* over a gradient beyond sRGB the colours keep their full range */
    if (opaque) wide = glass_wide_grid(tgt, px0, py0, px1 - px0, py1 - py0, sqrt(m.xx * m.xx + m.yx * m.yx));
    double pass = clamp01(tone[1] + tone[2] + tone[3] + tone[4]);        /* how much of the backdrop comes through */
    for (int j = 0; j < H; j++) {
        for (int i = 0; i < W; i++) {
            float *to = toned + 4 * ((size_t)j * W + i);
            double c[4] = { to[0], to[1], to[2], to[3] };
            if (wide.at) glass_widen(c, &wide, fmin((i + .5) * f, px1 - px0) - .5, fmin((j + .5) * f, py1 - py0) - .5);
            double l = .2126 * c[2] + .7152 * c[1] + .0722 * c[0];
            double lift = tone[0] + l * (tone[2] + l * (tone[3] + l * tone[4]));
            if (!opaque) c[3] = 1 - pass * (1 - c[3]);
            for (int k = 0; k < 3; k++) { double v = lift + tone[1] * c[k]; to[k] = (float)(opaque ? v : dmin(c[3], dmax(0, v))); }
            to[3] = (float)c[3];
        }
    }
    free(wide.at);
    int full_w = (px1 - px0) / f * f, rem_w = (px1 - px0) - full_w;
    int full_h = (py1 - py0) / f * f, rem_h = (py1 - py0) - full_h;
    double keep_x = opaque && f == 4 && rem_w ? partial_keep(px1 - px0, f, s) : 1;
    double keep_y = opaque && f == 4 && rem_h ? partial_keep(py1 - py0, f, s) : 1;
    double read_w = full_w + keep_x * rem_w, read_h = full_h + keep_y * rem_h;
    if (rem_w && read_w <= full_w) { keep_x = 0; read_w = full_w; }
    if (rem_h && read_h <= full_h) { keep_y = 0; read_h = full_h; }
    if (keep_x == 0 || keep_y == 0) {
        int kept_w = keep_x == 0 ? full_w / f : W, kept_h = keep_y == 0 ? full_h / f : H;
        for (int j = 1; kept_w < W && j < kept_h; j++)
            memmove(toned + 4 * (size_t)j * kept_w, toned + 4 * (size_t)j * W, 4 * (size_t)kept_w * sizeof *toned);
        W = kept_w; H = kept_h;
    }
    if (s > 8 * f) {                      /* keep at least four samples per sigma after halving the grid */
        material_reduce(toned, read_w, read_h, f);
        f *= 2; W = (W + 1) / 2; H = (H + 1) / 2;
    }
    double spread = sqrt(fmax(.04, s * s / (f * f) - .25));                       /* averaging and interpolating blur by the rest */
    float last_x = (float)((read_w - (W - 1) * f) / f), last_y = (float)((read_h - (H - 1) * f) / f);
    /* Blur the shorter axis first. Transposing the grid then preserves
       the order of the two passes and their intermediate float rounding. */
    for (int pass = 0; pass < 2; pass++) {
        int vertical = pass ^ (read_h < read_w);
        size_t across = vertical ? 4 * (size_t)W : 4, along = vertical ? 4 : 4 * (size_t)W;
        int count = vertical ? H : W, lines = vertical ? W : H;
        float last = vertical ? last_y : last_x;
        double keep = vertical ? keep_y : keep_x;
        int full = vertical ? full_h : full_w;
        if (!gaussian_pass(toned, count, lines, across, along, spread, last)) { free(toned); return 0; }
        if (keep > 0 && keep < 1 && count > 1 && full == (count - 1) * f)
            blend_tail(toned, count, lines, across, along, keep);
    }
    cairo_surface_t *small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    if (cairo_surface_status(small) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(small); free(toned); return 0; }
    cairo_surface_flush(small);
    uint32_t *data = (uint32_t *)cairo_image_surface_get_data(small);
    int stride = cairo_image_surface_get_stride(small) / 4;
    /* Bound the temporary image to 24 MiB. That covers the largest screen, so no size of a material crosses it. */
    int fine_grid = opaque && f >= 4 && ox == floor(ox) && oy == floor(oy) &&
                    (size_t)(px1 - px0) * (py1 - py0) <= 6144u * 1024;
    glass_ints *fine = fine_grid ? malloc((size_t)W * H * sizeof *fine) : NULL;
    int varying = 0;
    pthread_once(&p3_once, p3_tables);
    for (int j = 0; j < H; j++) {
        uint32_t *row = data + (size_t)j * stride;
        for (int i = 0; i < W; i++) {
            double c[4];
            for (int k = 0; k < 4; k++) c[k] = toned[4 * ((size_t)j * W + i) + (size_t)k];
            /* Clip the blurred colour at the Display P3 gamut before storing it in sRGB.
               Clipping an overbright green directly in sRGB loses some red and blue. */
            if (opaque && (c[0] > 1 || c[1] > 1 || c[2] > 1 || c[0] < 0 || c[1] < 0 || c[2] < 0) &&
                isfinite(c[0] + c[1] + c[2])) p3_clip(&c[2], &c[1], &c[0]);
            row[i] = glass_pack(c);
            if (fine) {
                glass_ints *fixed = fine + (size_t)j * W + i;
                for (int k = 0; k < 4; k++) (*fixed)[k] = (int)(clamp01(c[k]) * (255 * 4096));
                varying |= row[i] != data[0];
            }
        }
    }
    free(toned);
    cairo_surface_mark_dirty(small);
    if (varying) {
        int display = tone[2] || tone[3] || tone[4];
        cairo_surface_t *large = material_expand(fine, W, H, f, px1 - px0, py1 - py0, display);
        if (large) {
            cairo_surface_destroy(small);
            small = large;
            f = 1;
        }
    }
    free(fine);
    cairo_pattern_t *p = cairo_pattern_create_for_surface(small);
    cairo_matrix_t pm; cairo_matrix_init_scale(&pm, 1.0 / f, 1.0 / f); cairo_matrix_translate(&pm, ox - px0, oy - py0);
    cairo_pattern_set_matrix(p, &pm);
    cairo_pattern_set_filter(p, CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    cairo_surface_destroy(small);
    return p;
}
/* more: a second blur of the same backdrop, by more[0] points with the tone more + 1, that makes up the part `share` */
ISIM_GUEST_ABI int isim_gfx_backdrop_tones(double x, double y, double w, double h, double r, double sigma, const double *tone, double share, const double *more) {
    struct seen seen = sample_backdrop(x, y, w, h, 0, 0);
    int none, solid;
    cairo_pattern_t *p = toned_backdrop(x, y, w, h, sigma, tone, &none, &solid);
    cairo_pattern_t *q = p && share > 0 && more ? toned_backdrop(x, y, w, h, more[0], more + 1, &none, &solid) : NULL;
    if (p) {
        cairo_save(cr);
        cairo_new_path(cr);
        layer_rounded(x, y, w, h, r, NULL);               /* the same edge as the layer's own fill and clip */
        cairo_identity_matrix(cr);
        restore_before_fill(&seen);
        cairo_set_source(cr, p);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        if (q) {
            /* SOURCE mixes the premultiplied colours, including alpha. Apply partial coverage
               just once to the mix. A whole-pixel clip needs no intermediate surface. */
            cairo_clip(cr);
            cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
            int partial = clip->status != CAIRO_STATUS_SUCCESS;
            cairo_rectangle_list_destroy(clip);
            if (partial) { cairo_push_group(cr); cairo_reset_clip(cr); }
            cairo_paint(cr);
            cairo_set_source(cr, q);
            if (solid) cairo_set_operator(cr, CAIRO_OPERATOR_OVER);     /* equivalent fast path for an opaque second tone */
            cairo_paint_with_alpha(cr, share);
            if (partial) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
        } else cairo_fill(cr);
        cairo_restore(cr);
        cairo_pattern_destroy(p);
        if (q) cairo_pattern_destroy(q);
    }
    see_own(&seen);
    return p || none;
}
ISIM_GUEST_ABI int isim_gfx_backdrop_tone(double x, double y, double w, double h, double r, double sigma, const double *tone) {
    return isim_gfx_backdrop_tones(x, y, w, h, r, sigma, tone, 0, NULL);
}
/* Floating sheets spread the backdrop with the same round cell filter as
   large panes of glass. Its grid belongs to the drawing surface. A clipped
   redraw may be replaying this part at (origin_x, origin_y) offscreen. */
ISIM_GUEST_ABI int isim_gfx_sheet_material(double x, double y, double w, double h, double sigma,
                                           const double *tone, int origin_x, int origin_y) {
    cairo_surface_t *target = cairo_get_group_target(cr);
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    double ox, oy, box[4];
    cairo_surface_get_device_offset(target, &ox, &oy);
    double size = sigma * m.xx / 1.169;  /* Same spread as glass_cells() in the panel renderer. */
    if (!tone || !(w > 0 && h > 0 && size >= 2.5 && size <= 64) || m.xx != m.yy || m.xy || m.yx ||
        !isfinite(ox) || !isfinite(oy) || ox != floor(ox) || oy != floor(oy) || !surface_pixel_grid(target) ||
        cairo_surface_get_user_data(target, &wide_key)) goto fallback;
    int cell = (int)lround(size), sw, sh, stride;
    device_box(x, y, w, h, box);
    struct seen seen = sample_backdrop(x, y, w, h, 0, 0);
    const uint32_t *src = surface_argb(target, &sw, &sh, &stride);
    if (!src) goto restore;
    int left = (int)floor(fmin(sw, fmax(0, box[0] + ox))), top = (int)floor(fmin(sh, fmax(0, box[1] + oy)));
    int width = (int)ceil(fmin(sw, fmax(0, box[2] + ox))) - left;
    int height = (int)ceil(fmin(sh, fmax(0, box[3] + oy))) - top;
    if (width <= 0 || height <= 0 || (size_t)width * height > 6144u * 1024) goto restore;
    src += (size_t)top * stride + left;
    uint32_t opaque = 0xff000000u;
    for (int j = 0; j < height; ++j)
        for (int i = 0; i < width; ++i) opaque &= src[(size_t)j * stride + i];
    if (opaque != 0xff000000u) goto restore;     /* keep premultiplied transparency in the material path */
    int dx = ((int)fmod(left - ox + origin_x, cell) + cell) % cell;
    int dy = ((int)fmod(top - oy + origin_y, cell) + cell) % cell;
    int cols = (width + dx + cell - 1) / cell, rows = (height + dy + cell - 1) / cell;
    uint32_t *cells = glass_cells(src, stride, -dx, -dy, width, height, cell, cols, rows);
    if (!cells) goto restore;
    /* The nonlinear tone follows the filter. Interpolate before rounding to
       bytes, so a faint rule does not darken the entire area around it. */
    cairo_surface_t *large = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    uint32_t *dst = surface_argb(large, &sw, &sh, &stride);
    struct glass_line line = { malloc((size_t)cols * 2 * sizeof *line.at), cols };
    if (!dst || !line.at) { cairo_surface_destroy(large); free(line.at); free(cells); goto restore; }
    double (*first)[4] = line.at, (*prev)[4] = first + cols;
    pthread_once(&p3_once, p3_tables);
    for (int j = 0; j < height; ++j) {
        glass_line_fill(&line, cells, rows, (j + dy + .5) / cell - .5);
        uint32_t *row = dst + (size_t)j * stride;
        if (j && !memcmp(prev, line.at, (size_t)cols * sizeof *prev)) {
            memcpy(row, row - stride, (size_t)width * sizeof *row);
            continue;
        }
        for (int i = 0; i < width; ++i) {
            double c[4];
            glass_line_at(c, &line, (i + dx + .5) / cell - .5);
            double l = glass_luma(c);
            double lift = tone[0] + l * (tone[2] + l * (tone[3] + l * tone[4]));
            for (int k = 0; k < 3; ++k) c[k] = lift + tone[1] * c[k];
            if (c[0] > 1 || c[1] > 1 || c[2] > 1 || c[0] < 0 || c[1] < 0 || c[2] < 0)
                p3_clip(&c[2], &c[1], &c[0]);
            row[i] = glass_pack(c);
        }
        prev = line.at;
        line.at = prev == first ? first + cols : first;
    }
    free(first);
    free(cells);
    cairo_surface_mark_dirty(large);
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_rectangle(cr, x, y, w, h);
    cairo_identity_matrix(cr);
    restore_before_fill(&seen);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, large, left - ox, top - oy);
    cairo_fill(cr);
    cairo_restore(cr);
    cairo_surface_destroy(large);
    see_own(&seen);
    return 1;
restore:
    see_own(&seen);
fallback:
    return isim_gfx_backdrop_tone(x, y, w, h, 0, sigma, tone);
}
ISIM_GUEST_ABI void isim_gfx_glass(double x, double y, double w, double h, double r, const double *tint, int flags) {
    if (w <= 0 || h <= 0) return;
    double s[5] = { x, y, w, h, r };
    isim_gfx_glass_shapes(1, s, tint && tint[3] > 0 ? tint : NULL, NULL, 0, flags);
}
ISIM_GUEST_ABI double isim_gfx_get_alpha(void) { return 1; }
ISIM_GUEST_ABI void isim_gfx_push_group(void) { push_group(); }
void isim_host_effect_popped(cairo_pattern_t *pat, double alpha, int changed, cairo_pattern_t *mask);
/* two groups pushed (content, then mask): paints the content through the mask's alpha (SKCropNode) */
ISIM_GUEST_ABI void isim_gfx_pop_group_masked(double alpha) {
    cairo_pattern_t *mask = cairo_pop_group(cr);
    isim_host_effect_popped(mask, 0, 0, NULL);
    cairo_pattern_t *content = cairo_pop_group(cr);
    isim_host_effect_popped(content, alpha, 0, mask);
    cairo_save(cr);
    cairo_set_source(cr, content);
    if (alpha >= 0.999) cairo_mask(cr, mask);
    else { cairo_push_group(cr); cairo_mask(cr, mask); cairo_pop_group_to_source(cr); cairo_paint_with_alpha(cr, alpha); }
    cairo_restore(cr);
    cairo_pattern_destroy(mask); cairo_pattern_destroy(content);
}
/* compositing for the following draws (until restore): 0 over, 1 add, 2 subtract (difference), 3 multiply,
   4 screen, 5 replace (source) -- SpriteKit blend modes; 6 take away (never past black), for fills and groups only */
ISIM_GUEST_ABI void isim_gfx_set_blend(int mode) {
    static const cairo_operator_t ops[] = { CAIRO_OPERATOR_OVER, CAIRO_OPERATOR_ADD, CAIRO_OPERATOR_DIFFERENCE, CAIRO_OPERATOR_MULTIPLY,
                                            CAIRO_OPERATOR_SCREEN, CAIRO_OPERATOR_SOURCE, TAKES_AWAY };
    cairo_set_operator(cr, mode >= 0 && mode < 7 ? ops[mode] : CAIRO_OPERATOR_OVER);
}
/* Takes a group's colours away from what is under it. Where that is transparent, black covers what is not there yet, so
   the group then darkens whatever it is over. Returns 0 for other surfaces than images. */
static int take_away(cairo_surface_t *group, double alpha) {
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    int w, h, gs, tw, th, ts, ms;
    double gx, gy, ox, oy;
    const uint32_t *ink = surface_argb(group, &w, &h, &gs), *to = surface_argb(tgt, &tw, &th, &ts);
    if (!ink || !to) return 0;
    cairo_surface_t *mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    uint32_t *px = surface_argb(mixed, &w, &h, &ms);
    if (!px) { cairo_surface_destroy(mixed); return 0; }
    cairo_surface_get_device_offset(group, &gx, &gy); cairo_surface_get_device_offset(tgt, &ox, &oy);
    int dx = (int)lround(ox - gx), dy = (int)lround(oy - gy), part = (int)lround(255 * clamp01(alpha));
    for (int j = MAX(0, -dy); j < h && j + dy < th; j++)
        for (int i = MAX(0, -dx); i < w && i + dx < tw; i++) {
            uint32_t s = ink[(size_t)j * gs + i], v = to[(size_t)(j + dy) * ts + i + dx], out = 0;
            int more = 0;
            for (int k = 0; k < 24; k += 8) {
                int left = (int)(v >> k & 255) - ((int)(s >> k & 255) * part + 127) / 255;
                more = MAX(more, -left);
                out |= (uint32_t)MAX(0, left) << k;
            }
            px[(size_t)j * ms + i] = out | (uint32_t)MIN(255, (int)(v >> 24) + more) << 24;
        }
    cairo_surface_mark_dirty(mixed);
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_set_source_surface(cr, mixed, -gx, -gy);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);                               /* a group is as big as the clip */
    cairo_restore(cr);
    cairo_surface_destroy(mixed);
    return 1;
}
/* A group can be as big as the whole screen for one small view. Empty and fully covered
   pixels need no correction, and the first and last affected pixels suffice to bound a row. */
static inline int group_translucent(uint32_t pixel, double alpha) {
    if (!(pixel >> 24)) return 0;
    if (pixel >> 24 == 255) return alpha > 0 && alpha < 1;
    double a = (pixel >> 24) / 255. * alpha;
    return a > 0 && a < 1;
}
/* Restore the part of a glass highlight or shadow outside sRGB before
   applying group opacity. A channel that is no longer clipped, and a
   later opaque fill of any colour, have already replaced that part. */
static void glass_group_widen(const struct pane_history *history, int layer, double x, double y, double g[4],
                              const struct glass_subtraction *sub) {
    if (!(g[3] > 0) || (g[0] > 0 && g[0] < g[3] && g[1] > 0 && g[1] < g[3] && g[2] > 0 && g[2] < g[3])) return;
    for (int i = history->n - 1; i >= 0; i--) {
        const struct glass_pane *p = &history->pane[i];
        if (p->layer != layer || !glass_inside_pane(p, x + .5, y + .5, 0)) continue;
        if (p->opacity != (int)lround(255 * g[3])) return;
        const struct glass_past *past = p->past.at ? &p->past : glass_past_of(i + 1);
        int ink = sub && sub->batch == p->batch && sub->shown == glass_pack(g);
        double off[3] = { 0 };
        if ((!past || !glass_past_at(past, x, y, off)) && !ink) return;
        for (int j = 0; j < history->covers; j++) {
            const struct glass_cover *c = &history->cover[j];
            if (c->batch >= p->batch && hidden_at(c->px, x, y)) return;
        }
        if (ink) {
            double coverage = (sub->source >> 24) * (1. / 255);
            for (int k = 0; k < 3; k++)
                g[k] = (sub->source >> (8 * k) & 255) * (1. / 255) + off[k] - coverage;
            return;
        }
        for (int k = 0; k < 3; k++)
            if ((off[k] < 0 && !g[k]) || (off[k] > 0 && g[k] == g[3])) g[k] += off[k] * g[3];
        return;
    }
}
/* A glass group at partial opacity reveals the unblurred texture
   behind it. Resolve the combined colour to half-float Display P3 before
   converting the high bytes back to the output colour space. */
static uint32_t glass_group_sample(const struct wide_gradient *w, const cairo_matrix_t *user, int x, int y,
                                   uint32_t pixel, const double ink[3], double rest) {
    double px = x + .5, py = y + .5;
    if (pixel >> 24 != 255 || px < w->x0 || py < w->y0 || px >= w->x1 || py >= w->y1) return 0;
    if (w->covered) {
        double hx = px, hy = py;
        cairo_matrix_transform_point(&w->cover, &hx, &hy);
        if (!(hx >= INT32_MIN && hx <= INT32_MAX && hy >= INT32_MIN && hy <= INT32_MAX) ||
            cairo_region_contains_point(w->covered, (int)floor(hx), (int)floor(hy))) return 0;
    }
    double rgb[3], display[3];
    cairo_matrix_transform_point(user, &px, &py);
    if (!isim_host_gradient_sample(w->shown, px, py, rgb, 0)) return 0;
    for (int c = 0; c < 3; c++) {
        double shown = (pixel >> (16 - 8 * c) & 255) * (1. / 255);
        if (fabs(shown - clamp01(rgb[c])) > .04) return 0;
        rgb[c] = p3_decode(ink[2 - c] + rest * rgb[c]);
    }
    glass_linear_p3(display, rgb[0], rgb[1], rgb[2]);
    for (int c = 0; c < 3; c++) {
        double level = clamp01(p3_encode(display[c]));
#ifdef __FLT16_MANT_DIG__
        level = (_Float16)(float)level;
#endif
        display[c] = p3_decode(((int)(65535 * level + .5) >> 8) * (1. / 255));
    }
    glass_linear_srgb(rgb, display[0], display[1], display[2]);
    return glass_pack((double[]){ p3_encode(rgb[2]), p3_encode(rgb[1]), p3_encode(rgb[0]), 1 });
}

/* On a wide gradient, composite both colours in their original range.
   An ordinary sRGB surface mixes the group's displayed pixels as usual. */
static int over_wide(cairo_surface_t *group, double alpha) {
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    const struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    int beyond = 0, w, h, gs, tw, th, ts, ms;
    for (int i = 0; l && i < l->n; i++) beyond |= l->at[i].beyond != NULL;
    if (!beyond || !(alpha > 0) || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return 0;
    const uint32_t *ink = surface_argb(group, &w, &h, &gs), *to = surface_argb(tgt, &tw, &th, &ts);
    if (!ink || !to) return 0;
    double gx, gy, ox, oy;
    cairo_surface_get_device_offset(group, &gx, &gy); cairo_surface_get_device_offset(tgt, &ox, &oy);
    int dx = (int)lround(ox - gx), dy = (int)lround(oy - gy), l0 = w, t0 = h, r0 = 0, b0 = 0;
    if (dx <= -w || dx >= tw || dy <= -h || dy >= th) return 0;
    for (int j = MAX(0, -dy); j < h && j + dy < th; j++) {
        const uint32_t *row = ink + (size_t)j * gs;
        int left = MAX(0, -dx), right = MIN(w, tw - dx);
        for (uint64_t pair; left + 2 <= right && (memcpy(&pair, row + left, sizeof pair), !pair);) left += 2;
        while (left < right && !group_translucent(row[left], alpha)) left++;
        if (left >= right) continue;
        while (right > left + 1 && !group_translucent(row[right - 1], alpha)) right--;
        l0 = MIN(l0, left); r0 = MAX(r0, right); t0 = MIN(t0, j); b0 = j + 1;
    }
    struct glass_wide *wide = r0 > l0 && b0 > t0 ? wide_under(tgt, l0 + dx, t0 + dy, r0 - l0, b0 - t0) : NULL;
    if (!wide) return 0;
    int layer = glass_layer(group, 0);
    const struct pane_history *history = layer ? pane_history_current() : NULL;
    const struct wide_gradient *texture = NULL;
    cairo_matrix_t user;
    if (layer && alpha < 1 && l->n == 1 && l->at[0].beyond) {
        const struct wide_gradient *w = &l->at[0];
        double rgb[3];
        user = w->m;
        if (!cairo_matrix_invert(&user) && isim_host_gradient_sample(w->shown, 0, 0, rgb, 0)) {
            texture = w;
            pthread_once(&p3_once, p3_tables);
        }
    }
    struct glass_subtractions *sub = texture ? cairo_surface_get_user_data(group, &subtraction_key) : NULL;
    /* It is drawn as ever, and the pixels that differ are put over it. */
    cairo_surface_t *mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, r0 - l0, b0 - t0);
    int mw, mh;
    uint32_t *px = surface_argb(mixed, &mw, &mh, &ms);
    for (int j = 0; px && j < mh; j++) for (int i = 0; i < mw; i++) {
        double g[4];
        glass_unpack(g, ink[(size_t)(t0 + j) * gs + l0 + i]);
        if (g[3] * alpha > 0 && g[3] * alpha < 1) {
            if (layer) glass_group_widen(history, layer, l0 + i - gx, t0 + j - gy, g,
                                         sub ? glass_subtraction_at(sub, l0 + i, t0 + j, 0) : NULL);
            double c[3] = { g[0] * alpha, g[1] * alpha, g[2] * alpha };
            int x = l0 + i + dx, y = t0 + j + dy;
            uint32_t under = to[(size_t)y * ts + x];
            double rest = 1 - g[3] * alpha;
            uint32_t resolved = texture ? glass_group_sample(texture, &user, x, y, under, c, rest) : 0;
            px[(size_t)j * ms + i] = resolved ? resolved : wide_mix(wide, i, j, under, c, rest);
        }
    }
    wide_done(wide);
    if (px) {
        cairo_paint_with_alpha(cr, alpha);
        cairo_surface_mark_dirty(mixed);
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_set_source_surface(cr, mixed, l0 - gx, t0 - gy);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    cairo_surface_destroy(mixed);
    return px != NULL;
}
/* The opaque pixels of a group, translated to the caller's grid. */
static cairo_region_t *opaque_pixels(const uint32_t *pixels, int w, int h, int stride, int dx, int dy) {
    cairo_rectangle_int_t *runs = NULL;
    int n = 0, capacity = 0;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = pixels + (size_t)y * stride;
        for (int x = 0; x < w;) {
            while (x < w && row[x] >> 24 != 255) x++;
            if (x == w) break;
            int start = x++;
            while (x < w && row[x] >> 24 == 255) x++;
            if (n == capacity) {
                if (capacity == GradientSampleLimit) { free(runs); return NULL; }
                capacity = capacity ? capacity * 2 : 128;
                cairo_rectangle_int_t *more = realloc(runs, (size_t)capacity * sizeof *runs);
                if (!more) { free(runs); return NULL; }
                runs = more;
            }
            runs[n++] = (cairo_rectangle_int_t){ start + dx, y + dy, x - start, 1 };
        }
    }
    cairo_region_t *px = cairo_region_create_rectangles(runs, n);
    free(runs);
    return px;
}

/* Masks and filters can change the alpha of an originally opaque fill.
   Keep only the part still opaque, in device coordinates like glass_cover. */
static cairo_region_t *effect_opaque(cairo_pattern_t *pattern) {
    cairo_surface_t *s;
    if (cairo_pattern_get_surface(pattern, &s) || !surface_pixel_grid(s)) return NULL;
    double x, y;
    cairo_surface_get_device_offset(s, &x, &y);
    int w, h, stride;
    const uint32_t *px = surface_argb(s, &w, &h, &stride);
    if (!px || !(x == floor(x) && y == floor(y) && -x >= INT32_MIN && -y >= INT32_MIN &&
                 w - x <= INT32_MAX && h - y <= INT32_MAX)) return NULL;
    return opaque_pixels(px, w, h, stride, (int)-x, (int)-y);
}

/* Finish before destroying the popped pattern. A shadow stencil or a
   modified image no longer describes a pane's original colour. */
void isim_host_effect_popped(cairo_pattern_t *pat, double alpha, int changed, cairo_pattern_t *mask) {
    cairo_surface_t *group;
    if (!glass_ground.n || cairo_pattern_get_surface(pat, &group)) return;
    int layer = glass_layer(group, 0);
    int whole = alpha >= .999 && solid_cover((const double[]){ 0, 0, 0, 1 });
    cairo_region_t *opaque = NULL;
    if ((mask && layer && alpha > 0) || (whole && (mask || changed))) {
        int needed = mask && layer;
        for (int i = 0; !needed && i < glass_ground.covers; i++) needed = glass_ground.cover[i].group == group;
        if (needed) {
            cairo_matrix_t painted, pushed;
            cairo_get_matrix(cr, &painted);
            cairo_pattern_get_matrix(mask ? mask : pat, &pushed);
            if (!memcmp(&painted, &pushed, sizeof painted)) opaque = effect_opaque(mask ? mask : pat);
            else {
                /* A mask pushed under another transform is sampled on
                   the content's grid. Ask Cairo for that exact alpha. */
                cairo_push_group(cr);
                cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                cairo_set_source(cr, mask ? mask : pat);
                cairo_paint(cr);
                cairo_pattern_t *placed = cairo_pop_group(cr);
                opaque = effect_opaque(placed);
                cairo_pattern_destroy(placed);
            }
        }
        if (!opaque || cairo_region_status(opaque)) whole = 0;
    }
    int discard = changed || !(alpha > 0) || (mask && (!opaque || cairo_region_status(opaque)));
    glass_covers_popped(group, whole, layer, discard, opaque, alpha);
    cairo_region_destroy(opaque);
}

/* The same RGB bytes can mean either clipped colour or an opaque replacement.
   Once a full-strength OVER group has been painted, mask the parent's history
   where the group was opaque, then transfer the group's own retained colours.
   Work in surface pixels, accounting for the group's cropped origin. */
static void wide_group_painted(cairo_surface_t *group) {
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    struct wide_list *parent = cairo_surface_get_user_data(tgt, &wide_key);
    const struct wide_list *child = cairo_surface_get_user_data(group, &wide_key);
    if ((!parent || !parent->n) && (!child || !child->n)) return;
    if (group == tgt || !surface_pixel_grid(group) || !surface_pixel_grid(tgt)) return;
    int w, h, stride;
    const uint32_t *pixels = surface_argb(group, &w, &h, &stride);
    if (!pixels || cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE) return;
    double gx, gy, ox, oy, x0, y0, x1, y1;
    cairo_surface_get_device_offset(group, &gx, &gy);
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    /* A nonrectangular or fractional pop clip can apply a second mask. */
    cairo_save(cr);
    cairo_identity_matrix(cr);
    int box = wide_area(1, &x0, &y0, &x1, &y1);
    cairo_restore(cr);
    if (x0 + gx != 0 || y0 + gy != 0 || x1 + gx != w || y1 + gy != h ||
        !(ox >= gx && oy >= gy && ox - gx + w <= cairo_image_surface_get_width(tgt) &&
          oy - gy + h <= cairo_image_surface_get_height(tgt))) return;
    int dx = (int)(ox - gx), dy = (int)(oy - gy);
    if (dx != ox - gx || dy != oy - gy) return;
    cairo_region_t *gaps = NULL;
    if (!box) {
        /* A damage clip can be several whole rectangles. Its gaps stay
           with the parent even if the child reset its clip. */
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
        cairo_restore(cr);
        if (clip->status || !clip->num_rectangles) { cairo_rectangle_list_destroy(clip); return; }
        gaps = cairo_region_create_rectangle(&(cairo_rectangle_int_t){ dx, dy, w, h });
        for (int i = 0; i < clip->num_rectangles; i++) {
            cairo_rectangle_int_t area;
            if (!clip_pixels(clip->rectangles[i], ox, oy, &area)) {
                cairo_region_destroy(gaps);
                cairo_rectangle_list_destroy(clip);
                return;
            }
            cairo_region_subtract_rectangle(gaps, &area);
        }
        cairo_rectangle_list_destroy(clip);
        if (cairo_region_status(gaps)) { cairo_region_destroy(gaps); return; }
    }
    int overlap = 0;
    for (int i = 0; parent && i < parent->n; i++) {
        const struct wide_gradient *p = &parent->at[i];
        overlap |= p->beyond && p->x0 < dx + w && p->x1 > dx && p->y0 < dy + h && p->y1 > dy;
    }
    if (overlap) {
        cairo_region_t *px = opaque_pixels(pixels, w, h, stride, dx, dy);
        if (!px || (gaps && cairo_region_subtract(px, gaps))) {
            cairo_region_destroy(px);
            cairo_region_destroy(gaps);
            return;
        }
        for (int i = cairo_region_is_empty(px) ? -1 : parent->n - 1; i >= 0; i--) {
            struct wide_gradient *p = &parent->at[i];
            if (!p->beyond || p->x0 >= dx + w || p->x1 <= dx || p->y0 >= dy + h || p->y1 <= dy) continue;
            int l = (int)floor(p->x0), t = (int)floor(p->y0);
            cairo_rectangle_int_t bounds = { l, t, (int)ceil(p->x1) - l, (int)ceil(p->y1) - t };
            if (cairo_region_contains_rectangle(px, &bounds) == CAIRO_REGION_OVERLAP_IN) {
                wide_drop(parent, i);
                continue;
            }
            if (!p->covered) p->covered = cairo_region_create();
            if (cairo_region_union(p->covered, px)) wide_drop(parent, i);
        }
        cairo_region_destroy(px);
    }
    for (int i = 0; child && i < child->n; i++) {
        struct wide_gradient g = child->at[i];
        g.x0 += dx; g.x1 += dx; g.y0 += dy; g.y1 += dy;
        g.m.x0 += dx; g.m.y0 += dy;
        if (g.covered) {
            g.covered = cairo_region_copy(g.covered);
            cairo_region_translate(g.covered, dx, dy);
            if (cairo_region_status(g.covered)) { cairo_region_destroy(g.covered); continue; }
        }
        if (gaps) {
            if (!g.covered) g.covered = cairo_region_create();
            if (cairo_region_union(g.covered, gaps)) { cairo_region_destroy(g.covered); continue; }
        }
        wide_append(tgt, g);
    }
    if (gaps) cairo_region_destroy(gaps);
}
/* An opacity group can cover the whole window for one small control.
   OVER leaves all-zero source pixels alone, including at partial opacity.
   Use the pixels because drawing can extend past the layout rectangle. */
static int group_empty_row(const uint32_t *row, int w) {
    uint32_t any = 0;
    for (int i = 0; i < w; i++) any |= row[i];
    return !any;
}
static void group_clip_ink(cairo_t *ctx, const uint32_t *src, int w, int h, int stride, double gx, double gy) {
    int t = 0, b = h, l = w, r = 0;
    while (t < b && group_empty_row(src + (size_t)t * stride, w)) t++;
    if (t == b) { cairo_clip(ctx); return; }       /* path is empty */
    while (b > t && group_empty_row(src + (size_t)(b - 1) * stride, w)) b--;
    for (int j = t; j < b && (l || r < w); j++) {
        const uint32_t *row = src + (size_t)j * stride;
        if (l && !group_empty_row(row, l)) { l = 0; while (!row[l]) l++; }
        if (r < w && !group_empty_row(row + r, w - r)) { r = w; while (!row[r - 1]) r--; }
    }
    if (l || r < w || t || b < h) {
        cairo_rectangle(ctx, l - gx, t - gy, r - l, b - t);
        cairo_clip(ctx);
    }
}
/* A popped group normally maps one-to-one to device pixels. Leave other
   mappings and any path owned by the caller to Cairo. Keep the full paint
   for curved and fractional clips: rasterizing their mask at tighter bounds
   can change the antialiased coverage. */
static int group_mapped(cairo_t *ctx, cairo_surface_t *group, double *gx, double *gy) {
    cairo_surface_t *target = cairo_get_group_target(ctx);
    if (cairo_get_operator(ctx) != CAIRO_OPERATOR_OVER || cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE ||
        !surface_pixel_grid(group) || !surface_pixel_grid(target)) return 0;
    cairo_matrix_t m, pm;
    cairo_get_matrix(ctx, &m);
    cairo_pattern_get_matrix(cairo_get_source(ctx), &pm);
    double ox, oy;
    cairo_surface_get_device_offset(group, gx, gy);
    cairo_surface_get_device_offset(target, &ox, &oy);
    if (m.xx != pm.xx || m.yy != pm.yy || m.xy || m.yx || pm.xy || pm.yx ||
        m.x0 != pm.x0 || m.y0 != pm.y0 || *gx != round(*gx) || *gy != round(*gy) ||
        ox != round(ox) || oy != round(oy)) return 0;
    cairo_path_t *path = cairo_copy_path(ctx);
    int empty = !path->status && !path->num_data;
    cairo_path_destroy(path);
    return empty;
}
void isim_host_paint_group(cairo_t *ctx, cairo_surface_t *group, double alpha) {
    int w, h, stride;
    double gx, gy;
    const uint32_t *src = group && alpha > 0 && alpha <= 1 ? surface_argb(group, &w, &h, &stride) : NULL;
    if (src && stride >= w && (size_t)w * h >= 32768 && group_mapped(ctx, group, &gx, &gy)) {
        cairo_matrix_t m;
        cairo_get_matrix(ctx, &m);
        cairo_save(ctx);
        cairo_identity_matrix(ctx);
        cairo_rectangle_list_t *rects = cairo_copy_clip_rectangle_list(ctx);
        if (rects->status == CAIRO_STATUS_SUCCESS) group_clip_ink(ctx, src, w, h, stride, gx, gy);
        cairo_rectangle_list_destroy(rects);
        cairo_set_matrix(ctx, &m);
        cairo_paint_with_alpha(ctx, alpha);
        cairo_restore(ctx);
    } else cairo_paint_with_alpha(ctx, alpha);
}
ISIM_GUEST_ABI void isim_gfx_pop_group(double alpha) {
    cairo_surface_t *group = cairo_get_group_target(cr);
    int layer = glass_layer(group, 0);
    cairo_pop_group_to_source(cr);
    /* Keep the group's covers until over_wide has read the source. */
    cairo_surface_t *popped = group;
    int whole = solid_cover((const double[]){ 0, 0, 0, alpha });
    int takes = cairo_get_operator(cr) == TAKES_AWAY;
    if (takes && cairo_pattern_get_surface(cairo_get_source(cr), &group) == CAIRO_STATUS_SUCCESS && take_away(group, alpha)) {
        glass_covers_popped(popped, 0, layer, !(alpha > 0), NULL, 0);
        return;
    }
    if (cairo_pattern_get_surface(cairo_get_source(cr), &group) == CAIRO_STATUS_SUCCESS && !takes) {
        int painted = over_wide(group, alpha);
        if (!painted) isim_host_paint_group(cr, group, alpha);
        if (alpha >= 1 && cairo_get_operator(cr) == CAIRO_OPERATOR_OVER && !cairo_status(cr)) wide_group_painted(group);
    } else {
        if (takes) cairo_set_operator(cr, CAIRO_OPERATOR_DIFFERENCE);            /* a PDF: the nearest it has */
        cairo_paint_with_alpha(cr, alpha);
        if (takes) cairo_set_operator(cr, TAKES_AWAY);
    }
    glass_covers_popped(popped, whole, layer, !(alpha > 0), NULL, alpha);
}

/* path API for UIBezierPath / CGContext subset */
ISIM_GUEST_ABI void isim_path_begin(void) { cairo_new_path(cr); }
ISIM_GUEST_ABI void isim_path_move(double x, double y) { cairo_move_to(cr, x, y); }
ISIM_GUEST_ABI void isim_path_line(double x, double y) { cairo_line_to(cr, x, y); }
ISIM_GUEST_ABI void isim_path_curve(double x1, double y1, double x2, double y2, double x, double y) { cairo_curve_to(cr, x1, y1, x2, y2, x, y); }
ISIM_GUEST_ABI void isim_path_arc(double cx, double cy, double r, double a0, double a1, int cw) {
    if (cw) cairo_arc(cr, cx, cy, r, a0, a1); else cairo_arc_negative(cr, cx, cy, r, a0, a1);
}
ISIM_GUEST_ABI void isim_path_close(void) { cairo_close_path(cr); }
ISIM_GUEST_ABI void isim_path_rect(double x, double y, double w, double h, double r) { rounded(x, y, w, h, r); }
ISIM_GUEST_ABI void isim_path_fill(const double *rgba) {
    if (solid_cover(rgba)) { isim_host_wide_gradient(NULL, NULL, 0); glass_ground_hide(0); }
    fill_exact(rgba, 1);
}
ISIM_GUEST_ABI void isim_path_stroke(double lw, const double *rgba) {
    cairo_set_line_width(cr, lw);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    if (!stroke_polyline()) cairo_stroke_preserve(cr);
}

/* ---------------- text ---------------- */
static int pango_weight(double w) {
    if (w < -0.7) return 100;
    if (w < -0.5) return 200;
    if (w < -0.1) return 300;
    if (w < 0.1) return 400;
    if (w < 0.26) return 500;
    if (w < 0.35) return 600;
    if (w < 0.5) return 700;
    if (w < 0.6) return 800;
    return 900;
}
/* fonts: system UI font, or a family registered by the app (UIAppFonts) / installed on the host.
 * A missing glyph falls back to the system fonts, like iOS's font cascade. */
#define SYSTEM_SANS "Adwaita Sans,Inter,Noto Sans,sans-serif"
#define SYSTEM_MONO "Adwaita Mono,Noto Sans Mono,monospace"
/* A positive grade changes the outline, leaving the nominal face in charge of shaping,
   spacing and fallback. Only this face's own glyphs participate, within show_line. */
static _Thread_local struct ink_grade { PangoFont *nominal, *strong; } ink_grade;
enum { IsimBoxGrade = 1 << 25 };   /* UIKit draw_box alignment tag */
/* style: 1 monospaced, 2 italic, 4 tabular digits. These extra private
   style bits are shared with UIKit's text helpers. The bits above them
   hold a text style's extra leading, in 1/64 pt, with its sign. */
enum { Monospaced = 1, Italic = 2, TabularDigits = 4, BalanceLabel = 8, OpticalSizing = 16, RoundedDesign = 32,
       /* how a label ends or breaks its lines: an ellipsis at the end unless one of these is set. The markup functions take
          these and BalanceLabel along with the alignment. */
       TruncateHead = 64, TruncateMiddle = 128, BreakCharacters = 192, Hyphenates = 256,
       ExactSize = 512 };            /* in the alignment of isim_text_measure_markup: do not round up to pixels */
/* UIKit's private width is the horizontal scale in thousandths. No style bits are free (signed leading).
   Plain measurement passes a control-prefixed family token, markup a suffix on the existing system family.
   draw_box has no family parameter, so its alignment can carry the same number above all old flags. Only
   accept a complete tagged value from UIKit. See UIGraphicsBase.m and UITextDrawing.m. */
enum { IsimBoxStretch = 1 << 24, IsimStretchShift = 10, IsimStretchMask = 0x7ff };
static int valid_stretch(guint64 value) { return value >= 667 && value <= 1250 ? (int)value : 0; }
static int system_stretch(const char *family) {
    const char prefix[] = "system-ui wdth=";
    if (!family || !g_str_has_prefix(family, prefix)) return 0;
    const char *digits = family + sizeof prefix - 1;
    if (!g_ascii_isdigit(*digits)) return 0;
    char *end;
    guint64 value = g_ascii_strtoull(digits, &end, 10);
    return !*end ? valid_stretch(value) : 0;
}
static int plain_stretch(const char *family) {
    return family && *family == '\037' ? system_stretch(family + 1) : 0;
}
static int box_stretch(int align) {
    unsigned flags = (unsigned)align;
    if ((flags & 7u) > 2 || (flags & ~(7u | (IsimStretchMask << IsimStretchShift))) != IsimBoxStretch) return 0;
    return valid_stretch((flags >> IsimStretchShift) & IsimStretchMask);
}
/* isim's monospaced font is drawn at this size, relative to iOS's */
static const double MonoScale = .96;
/* Match Pango auto-dir, including directional marks and embeddings. Arabic
   numbers and vowel signs can precede a left-to-right paragraph.
   Pango's deprecated helper still exposes its own resolver without a second
   layout pass or an extra link-time dependency on FriBidi. */
static PangoDirection text_base_dir(const char *s) {
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    return s ? pango_find_base_dir(s, -1) : PANGO_DIRECTION_NEUTRAL;
    G_GNUC_END_IGNORE_DEPRECATIONS
}
static void set_visual_alignment(PangoLayout *l, int align) {
    align &= 7;
    PangoAlignment a = align == 1 ? PANGO_ALIGN_CENTER : align == 2 ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT;
    /* UIKit's left and right are visual. Undo Pango's swap in RTL paragraphs. */
    if (a != PANGO_ALIGN_CENTER && text_base_dir(pango_layout_get_text(l)) == PANGO_DIRECTION_RTL)
        a = a == PANGO_ALIGN_LEFT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT;
    pango_layout_set_alignment(l, a);
}
static void add_text_attr(PangoAttrList *list, PangoAttribute *attr, int start, int end) {
    attr->start_index = start; attr->end_index = end;
    pango_attr_list_insert(list, attr);
}
/* Extra spacing belongs to the scripts of the system face only. Keep a digit and its keycap, combining marks and joined
   emoji together. A later change of script must not reflow the Latin text before it. */
enum { TrackLatin = 1, TrackDigit = 2, TrackRaised = 4, UntrackedDigit = 8, UntrackedEmoji = 16 };
static int arabic_digit(gunichar c) { return c >= 0x0660 && c <= 0x0669; }
/* Spaces, punctuation and common currency signs keep their system
   tracking, including when a neighbouring number uses native digits. */
static int always_system(gunichar c, PangoScript script) {
    return c < 0x250 || (c >= 0x2010 && c < 0x2060) ||
           ((script == PANGO_SCRIPT_THAI || script == PANGO_SCRIPT_DEVANAGARI) && (c == 0x0e3f || c == 0x20b9));
}
/* Fullwidth forms and CJK punctuation have a cell of their own even in
   isolation, when the script iterator reports Common. */
static int ideographic_cell(gunichar c) {
    return (c >= 0x3000 && c <= 0x303f) || (c >= 0xff01 && c <= 0xff60) || (c >= 0xffe0 && c <= 0xffe6);
}
enum other_face { SystemFace, OtherScript, Emoji, Ideographs, Kana, Syllables, Arabic, Hebrew, Devanagari,
                  ArabicReh, ArabicDigit, ArabicNarrow, Thai, WideStop, OtherFaces };
static enum other_face cluster_presentation(gunichar c, const char *p, const char *end);
static int tracking_cluster(const char *p, const char *end, int tabular, PangoScript script) {
    gunichar c = g_utf8_get_char(p);
    if (end != p + 1 && cluster_presentation(c, p, end) == Emoji) return UntrackedEmoji;
    if (ideographic_cell(c)) return 0;
    /* Arabic-Indic figures can select tnum without Latin tracking. */
    if (tabular && arabic_digit(c)) return UntrackedDigit;
    if (always_system(c, script)) script = PANGO_SCRIPT_COMMON;
    if (script != PANGO_SCRIPT_LATIN && script != PANGO_SCRIPT_GREEK && script != PANGO_SCRIPT_CYRILLIC && script != PANGO_SCRIPT_COMMON)
        return tabular && end == p + 1 && g_ascii_isdigit(*p) ? TrackDigit : 0;
    if (end == p + 1) return tabular && g_ascii_isdigit(*p) ? TrackDigit : TrackLatin;
    if (g_unichar_type(c) == G_UNICODE_FORMAT || g_unichar_ismark(c)) return 0;
    /* Text arrows sit at the middle of a capital, like the font's case variants. */
    int raised = c >= 0x2190 && c <= 0x2199;
    if (g_utf8_next_char(p) < end) {
        if (g_ascii_isdigit(*p)) {
            /* An explicit text digit keeps both its normal tracking and
               tabular feature. A combining keycap has its own cell. */
            const char *q = g_utf8_next_char(p);
            if (g_utf8_get_char(q) == 0xfe0e && g_utf8_next_char(q) == end) return tabular ? TrackDigit : TrackLatin;
            return 0;
        }
        for (p = g_utf8_next_char(p); p < end; p = g_utf8_next_char(p)) {
            gunichar mark = g_utf8_get_char(p);
            if (!g_unichar_ismark(mark)) return 0;
        }
    }
    return raised ? TrackLatin | TrackRaised : TrackLatin;
}
/* A digit or capital raises the colon that follows it. A leading colon keeps its ordinary
   kerning with the next character, even when that character is a digit or capital. */
static int raises_colon(char c) { return g_ascii_isdigit(c) || g_ascii_isupper(c); }
#include "host_uifont.inc"             /* the system font's metrics on the bundled outlines */
/* Adwaita Sans has no wdth axis. Apply it in the same matrix as the slant, before Pango loads the
   face, so HarfBuzz, Cairo, caret positions and line breaking all use the same horizontal scale.
   A matrix on the face itself would silently override the one in the request. */
static void system_width_matrix(FcPattern *pattern, gpointer data) {
    FcChar8 *axes, *family;
    if (FcPatternGetString(pattern, FC_FONT_VARIATIONS, 0, &axes) != FcResultMatch) return;
    const char *width = strstr((const char *)axes, "wdth=");
    if (!width || FcPatternGetString(pattern, FC_FAMILY, 0, &family) != FcResultMatch) return;
    const char *name = (const char *)family;
    double scale = g_ascii_strtod(width + 5, NULL) / 100, slant = 0;
    if (!(scale >= .667 && scale <= 1.25)) return;
    if (g_str_has_prefix(name, "isim UI ") && g_ascii_isdigit(name[8])) {
        char *end;
        guint64 face = g_ascii_strtoull(name + 8, &end, 10);
        if (*end || face >= UIFaces) return;
        if (face >= UIUpright) slant = UISlant;
    } else if (strcmp(name, "Adwaita Sans")) return;
    FcMatrix matrix = { scale, slant * scale, 0, 1 };
    FcPatternAddMatrix(pattern, FC_MATRIX, &matrix);
}
/* The letter spacing of system text, in points; for iOS's monospaced font, what makes up its advance. */
static double system_spacing(double size, int style) {
    if (style & Monospaced) {
        /* A cell advances 1266/2048 em. Pango truncates the absolute size and the stretched em to
           whole Pango units before shaping. Subtract the resulting advance of the bundled face
           so repeated characters stay on the grid even when the scale rounds down. */
        if (!have_mono_faces) return (.6182 - .6 * MonoScale) * size;
        double em = floor(floor(size * MonoScale * PANGO_SCALE) * UIMonoWidth);
        return size * (1266 / 2048.) - round(.6 * em) / PANGO_SCALE;
    }
    return ui_spacing(size, style & RoundedDesign);
}
/* Pango keeps the features of a run in an array of 32 and does not check it for the last ones that it adds, so text with a
   colon in many times of day would end the process. This splits such text into more runs: a separate line height, although
   the same, starts one. After a line break or a space, where letters neither kern nor join, that changes nothing else. */
struct feature_runs { int from, used, line, line_used, space, space_used; double height; };
static void feature_run_end(struct feature_runs *f, PangoAttrList *al, int at, int used) {
    if (at > f->from) add_text_attr(al, pango_attr_line_height_new(f->height), f->from, at);
    f->from = at; f->used -= used; f->line_used -= used; f->space_used -= used;
}
/* features from there on */
static void feature_runs_add(struct feature_runs *f, PangoAttrList *al, int from, const char *features) {
    enum { MostFeatures = 24 };                     /* Pango adds four, and the font has its own */
    int more = 1;
    for (const char *p = features; *p; p++) more += *p == ',';
    while (f->used + more > MostFeatures && f->from < from)
        if (f->line > f->from) feature_run_end(f, al, f->line, f->line_used);
        else if (f->space > f->from) feature_run_end(f, al, f->space, f->space_used);
        else feature_run_end(f, al, from, f->used);
    f->used += more;
}
/* What other faces stand in for: how wide iOS's own one makes a sample, where the letters of `box` have their ink above the
   baseline and how thick its strokes are, across and up, in ems of the text; for letters in a square of their own also
   where that ink starts and ends on average. Without a box only the width counts. */
static const struct { const char *sample, *box; double advance, bottom, top, across, up, left, right; } other_faces[OtherFaces] = {
    [Emoji] = { "\U0001f600", NULL, 1.174, 0, 0, 0, 0, 0, 0 },
    [Ideographs] = { "\u6771\u4eac\u99c5\u90fd", "\u6771\u4eac\u99c5\u90fd", 4 * .9355, -.068, .772, .0703, .0646, .039, .879 },
    [WideStop] = { "\uff0c\uff0e", NULL, 2 * .965, 0, 0, 0, 0, 0, 0 },
    [Kana] = { "\u304b\u3089\u307e\u3067", "\u304b\u3089\u307e\u3067", 4 * .9355, -.037, .767, .083, .077, .095, .845 },
    [Syllables] = { "\ud55c\uac15\uc11c\uc6b8", "\ud55c\uac15\uc11c\uc6b8", 4 * .865, -.064, .799, .079, .064, .037, .827 },
    [Arabic] = { "\u0645\u062d\u0637\u0629\u0627\u0644\u0642\u0637\u0627\u0631\u0645\u062d\u0637\u0629\u0627\u0644\u0645\u064a\u0646\u0627\u0621", "\u0627", 9.557, .0425, .746, .0765, .0994, 0, 0 },
    /* Arabic-Indic figures sit up like the letters, but share the
       height of figures in the system face. The dot and stroke fit a
       narrower cell when proportional advances are requested. */
    [ArabicDigit] = { "\u0662\u0663\u0664\u0665\u0666\u0667\u0668\u0669", "\u0662", 8 * .54, .04, .735, .08, 0, 0, 0 },
    [ArabicNarrow] = { "\u0660\u0661", "\u0661", 2 * .28, .04, .735, .08, 0, 0, 0 },
    [ArabicReh] = { "\u0631", "\u0631", 1 / 3., -.165, .36, .08, .096, 0, 0 },
    /* Square final mem also supplies the average lateral bounds. */
    [Hebrew] = { "\u05d1\u05e8\u05d5\u05db\u05d9\u05dd\u05d4\u05d1\u05d0\u05d9\u05dd", "\u05dd", 5.4287, 0, .589, .0919, .0772, .074, .568 },
    /* Estimate the script's average advance on a range of consonants,
       independently of the ligatures the host font happens to form. */
    [Devanagari] = { "\u0915\u0916\u0917\u0918\u091a\u091c\u091f\u0921\u0924\u0926\u0928\u092a\u092c\u092e\u092f\u0930\u0932\u0935\u0938\u0939", "\u0928", 11.592, 0, .617, .077, .068, 0, 0 },
    /* Thai consonants without ascenders or descenders measure the body,
       leaving the vowel signs and tone marks room above and below. */
    [Thai] = { "\u0e01\u0e02\u0e04\u0e07\u0e08\u0e14\u0e15\u0e16\u0e17\u0e19\u0e1a\u0e1c\u0e1e\u0e21\u0e22\u0e23\u0e25\u0e27\u0e2a\u0e2b\u0e2d", "\u0e01\u0e19\u0e21\u0e17", 12.45, -.005, .57, .09, .077, 0, 0 },
};
/* A colour emoji occupies a fixed cell, proportionally wider at body
   sizes. Interpolate Core Text advances and measured mixed-run widths,
   including the 18–19 pt plateau. Preserve endpoint proportions. */
static double emoji_growth(double size) {
    static const struct { double size, advance; } cells[] = {
        { 13, 19 }, { 17, 23 }, { 18, 24 }, { 19, 24 }, { 23, 27 },
        { 28, 32 }, { 32, 36 }, { 40, 45 }
    };
    double at = CLAMP(size, cells[0].size, cells[G_N_ELEMENTS(cells) - 1].size);
    unsigned i = 1;
    while (i + 1 < G_N_ELEMENTS(cells) && at > cells[i].size) i++;
    double part = (at - cells[i - 1].size) / (cells[i].size - cells[i - 1].size);
    double points = cells[i - 1].advance + part * (cells[i].advance - cells[i - 1].advance);
    return points / at / other_faces[Emoji].advance;
}
/* Arabic gets a little narrower from text to display sizes, as Latin does.
   Condense the widest substitutes more than the isolated reh and narrow
   faces. show_letters restores the vertical metrics after shaping. */
static double arabic_growth(double size, int wide) {
    double from_text = fmax(0, size - 17);
    return 1.012 - (wide ? .055 * fmin(1, from_text / 18) : .0021 * fmin(10, from_text));
}
/* Unicode 17 Emoji_Presentation. East Asian Width also covers enclosed
   ideographs, and older hosts may not know a character their fonts have. */
struct emoji_range { gunichar from, to; };
static int emoji_in(gunichar c, const struct emoji_range *ranges, unsigned count) {
    if (c < ranges[0].from || c > ranges[count - 1].to) return 0;
    unsigned i = 0;
    while (i < count) {
        unsigned mid = i + (count - i) / 2;
        if (c < ranges[mid].from) count = mid;
        else if (c > ranges[mid].to) i = mid + 1;
        else return 1;
    }
    return 0;
}
static int is_emoji(gunichar c) {
    static const struct emoji_range ranges[] = {
        { 0x231a, 0x231b }, { 0x23e9, 0x23ec }, { 0x23f0, 0x23f0 }, { 0x23f3, 0x23f3 }, { 0x25fd, 0x25fe },
        { 0x2614, 0x2615 }, { 0x2648, 0x2653 }, { 0x267f, 0x267f }, { 0x2693, 0x2693 }, { 0x26a1, 0x26a1 },
        { 0x26aa, 0x26ab }, { 0x26bd, 0x26be }, { 0x26c4, 0x26c5 }, { 0x26ce, 0x26ce }, { 0x26d4, 0x26d4 },
        { 0x26ea, 0x26ea }, { 0x26f2, 0x26f3 }, { 0x26f5, 0x26f5 }, { 0x26fa, 0x26fa }, { 0x26fd, 0x26fd },
        { 0x2705, 0x2705 }, { 0x270a, 0x270b }, { 0x2728, 0x2728 }, { 0x274c, 0x274c }, { 0x274e, 0x274e },
        { 0x2753, 0x2755 }, { 0x2757, 0x2757 }, { 0x2795, 0x2797 }, { 0x27b0, 0x27b0 }, { 0x27bf, 0x27bf },
        { 0x2b1b, 0x2b1c }, { 0x2b50, 0x2b50 }, { 0x2b55, 0x2b55 }, { 0x1f004, 0x1f004 }, { 0x1f0cf, 0x1f0cf },
        { 0x1f18e, 0x1f18e }, { 0x1f191, 0x1f19a }, { 0x1f1e6, 0x1f1ff }, { 0x1f201, 0x1f201 }, { 0x1f21a, 0x1f21a },
        { 0x1f22f, 0x1f22f }, { 0x1f232, 0x1f236 }, { 0x1f238, 0x1f23a }, { 0x1f250, 0x1f251 }, { 0x1f300, 0x1f320 },
        { 0x1f32d, 0x1f335 }, { 0x1f337, 0x1f37c }, { 0x1f37e, 0x1f393 }, { 0x1f3a0, 0x1f3ca }, { 0x1f3cf, 0x1f3d3 },
        { 0x1f3e0, 0x1f3f0 }, { 0x1f3f4, 0x1f3f4 }, { 0x1f3f8, 0x1f43e }, { 0x1f440, 0x1f440 }, { 0x1f442, 0x1f4fc },
        { 0x1f4ff, 0x1f53d }, { 0x1f54b, 0x1f54e }, { 0x1f550, 0x1f567 }, { 0x1f57a, 0x1f57a }, { 0x1f595, 0x1f596 },
        { 0x1f5a4, 0x1f5a4 }, { 0x1f5fb, 0x1f64f }, { 0x1f680, 0x1f6c5 }, { 0x1f6cc, 0x1f6cc }, { 0x1f6d0, 0x1f6d2 },
        { 0x1f6d5, 0x1f6d8 }, { 0x1f6dc, 0x1f6df }, { 0x1f6eb, 0x1f6ec }, { 0x1f6f4, 0x1f6fc }, { 0x1f7e0, 0x1f7eb },
        { 0x1f7f0, 0x1f7f0 }, { 0x1f90c, 0x1f93a }, { 0x1f93c, 0x1f945 }, { 0x1f947, 0x1f9ff }, { 0x1fa70, 0x1fa7c },
        { 0x1fa80, 0x1fa8a }, { 0x1fa8e, 0x1fac6 }, { 0x1fac8, 0x1fac8 }, { 0x1facd, 0x1fadc }, { 0x1fadf, 0x1faea },
        { 0x1faef, 0x1faf8 },
    };
    return emoji_in(c, ranges, G_N_ELEMENTS(ranges));
}
/* the old symbols that iOS shows as emoji as well, unless a selector for text follows (Unicode's own default is text) */
static int is_symbol_emoji(gunichar c) {
    static const unsigned short some[][2] = {
        { 0x2600, 0x2604 }, { 0x260e, 0x260e }, { 0x2611, 0x2611 }, { 0x2618, 0x2618 }, { 0x261d, 0x261d }, { 0x2620,
        0x2620 }, { 0x2622, 0x2623 }, { 0x2626, 0x2626 }, { 0x262a, 0x262a }, { 0x262e, 0x262f }, { 0x2638, 0x263a },
        { 0x2640, 0x2640 }, { 0x2642, 0x2642 }, { 0x265f, 0x2660 }, { 0x2663, 0x2663 }, { 0x2665, 0x2666 }, { 0x2668,
        0x2668 }, { 0x267b, 0x267b }, { 0x267e, 0x267e }, { 0x2692, 0x2692 }, { 0x2694, 0x2697 }, { 0x2699, 0x2699 },
        { 0x269b, 0x269c }, { 0x26a0, 0x26a0 }, { 0x26a7, 0x26a7 }, { 0x26b0, 0x26b1 }, { 0x26c8, 0x26c8 }, { 0x26cf,
        0x26cf }, { 0x26d1, 0x26d1 }, { 0x26d3, 0x26d3 }, { 0x26e9, 0x26e9 }, { 0x26f0, 0x26f1 }, { 0x26f4, 0x26f4 },
        { 0x26f7, 0x26f9 }, { 0x2702, 0x2702 }, { 0x2708, 0x2709 }, { 0x270c, 0x270d }, { 0x270f, 0x270f }, { 0x2712,
        0x2712 }, { 0x2714, 0x2714 }, { 0x2716, 0x2716 }, { 0x271d, 0x271d }, { 0x2721, 0x2721 }, { 0x2733, 0x2734 },
        { 0x2744, 0x2744 }, { 0x2747, 0x2747 }, { 0x2763, 0x2764 } };
    if (c > some[G_N_ELEMENTS(some) - 1][1]) return 0;
    for (unsigned i = 0; i < G_N_ELEMENTS(some) && c >= some[i][0]; i++) if (c <= some[i][1]) return 1;
    return 0;
}
/* Unicode 17 Emoji characters that need an explicit selector here.
   The symbols from 2600 through 2764 already default to emoji above.
   An unrelated base followed by FE0F must keep its usual face and width. */
static int emoji_variant(gunichar c) {
    static const struct emoji_range ranges[] = {
        { 0x23, 0x23 }, { 0x2a, 0x2a }, { 0x30, 0x39 }, { 0xa9, 0xa9 }, { 0xae, 0xae },
        { 0x203c, 0x203c }, { 0x2049, 0x2049 }, { 0x2122, 0x2122 }, { 0x2139, 0x2139 }, { 0x2194, 0x2199 },
        { 0x21a9, 0x21aa }, { 0x2328, 0x2328 }, { 0x23cf, 0x23cf }, { 0x23ed, 0x23ef }, { 0x23f1, 0x23f2 },
        { 0x23f8, 0x23fa }, { 0x24c2, 0x24c2 }, { 0x25aa, 0x25ab }, { 0x25b6, 0x25b6 }, { 0x25c0, 0x25c0 },
        { 0x25fb, 0x25fc }, { 0x27a1, 0x27a1 }, { 0x2934, 0x2935 }, { 0x2b05, 0x2b07 }, { 0x3030, 0x3030 },
        { 0x303d, 0x303d }, { 0x3297, 0x3297 }, { 0x3299, 0x3299 }, { 0x1f170, 0x1f171 }, { 0x1f17e, 0x1f17f },
        { 0x1f202, 0x1f202 }, { 0x1f237, 0x1f237 }, { 0x1f321, 0x1f321 }, { 0x1f324, 0x1f32c }, { 0x1f336, 0x1f336 },
        { 0x1f37d, 0x1f37d }, { 0x1f396, 0x1f397 }, { 0x1f399, 0x1f39b }, { 0x1f39e, 0x1f39f }, { 0x1f3cb, 0x1f3ce },
        { 0x1f3d4, 0x1f3df }, { 0x1f3f3, 0x1f3f3 }, { 0x1f3f5, 0x1f3f5 }, { 0x1f3f7, 0x1f3f7 }, { 0x1f43f, 0x1f43f },
        { 0x1f441, 0x1f441 }, { 0x1f4fd, 0x1f4fd }, { 0x1f549, 0x1f54a }, { 0x1f56f, 0x1f570 }, { 0x1f573, 0x1f579 },
        { 0x1f587, 0x1f587 }, { 0x1f58a, 0x1f58d }, { 0x1f590, 0x1f590 }, { 0x1f5a5, 0x1f5a5 }, { 0x1f5a8, 0x1f5a8 },
        { 0x1f5b1, 0x1f5b2 }, { 0x1f5bc, 0x1f5bc }, { 0x1f5c2, 0x1f5c4 }, { 0x1f5d1, 0x1f5d3 }, { 0x1f5dc, 0x1f5de },
        { 0x1f5e1, 0x1f5e1 }, { 0x1f5e3, 0x1f5e3 }, { 0x1f5e8, 0x1f5e8 }, { 0x1f5ef, 0x1f5ef }, { 0x1f5f3, 0x1f5f3 },
        { 0x1f5fa, 0x1f5fa }, { 0x1f6cb, 0x1f6cb }, { 0x1f6cd, 0x1f6cf }, { 0x1f6e0, 0x1f6e5 }, { 0x1f6e9, 0x1f6e9 },
        { 0x1f6f0, 0x1f6f0 }, { 0x1f6f3, 0x1f6f3 },
    };
    return emoji_in(c, ranges, G_N_ELEMENTS(ranges));
}
/* Pango can leave half the tracking on the base of a trailing selector.
   The empty glyph records that half as an opposite offset. Include it in
   the edge spacing and in the advance used to reconcile exact pens. */
static int selector_bearing(const PangoLayoutLine *line) {
    if (line->length < 3 || !line->runs) return 0;
    const char *text = pango_layout_get_text(line->layout);
    const char *end = text + line->start_index + line->length;
    if ((unsigned char)end[-1] < 128) return 0;
    const char *p = g_utf8_prev_char(end);
    gunichar c = g_utf8_get_char(p);
    if (c != 0xfe0e && c != 0xfe0f) return 0;
    const PangoGlyphItem *run = g_slist_last(line->runs)->data;
    int i = run->glyphs->num_glyphs - 1;
    if (i < 0 || (run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS) ||
        run->item->offset + run->glyphs->log_clusters[i] != p - text) return 0;
    const PangoGlyphInfo *g = run->glyphs->glyphs + i;
    return g->glyph == PANGO_GLYPH_EMPTY && !g->geometry.width ? g->geometry.x_offset : 0;
}
/* A presentation selector overrides the base character's default. A symbol
   drawn as text may need another font, but keeps the system line height. */
static enum other_face cluster_presentation(gunichar c, const char *p, const char *end) {
    const char *q = g_utf8_next_char(p);
    if (q < end) {
        gunichar next = g_utf8_get_char(q);
        if (next == 0xfe0e) return is_emoji(c) || is_symbol_emoji(c) ? OtherScript : SystemFace;
        if (next == 0xfe0f && emoji_variant(c)) return Emoji;
        /* Keycaps, joined pictographs and skin-tone sequences also have
           spellings without the optional emoji selector. */
        if (next == 0x20e3 && (c == '#' || c == '*' || (c >= '0' && c <= '9'))) return Emoji;
        if (c >= 0x1f000 && (next == 0x200d || (next >= 0x1f3fb && next <= 0x1f3ff)) && emoji_variant(c)) return Emoji;
    }
    return is_emoji(c) || is_symbol_emoji(c) ? Emoji : SystemFace;
}
/* A text selector on a legacy BMP pictograph should keep the system
   face's weight, optical size and tracking if it has the glyph. */
static int text_symbol(const char *p, const char *end) {
    const char *q = g_utf8_next_char(p);
    return q < end && g_utf8_get_char(q) == 0xfe0e && g_utf8_next_char(q) == end &&
           g_utf8_get_char(p) <= 0xffff && cluster_presentation(g_utf8_get_char(p), p, end) == OtherScript;
}
/* Resolve the cascade lazily once per system_font call. Each fitted
   attribute copies the description at its own size. */
struct symbol_fonts {
    PangoFont *base;
    PangoFontDescription *desc;
    PangoFontset *fallback;
};
/* The fallback used for older technical and miscellaneous symbols has
   an untracked cell of roughly .60 em. Prefer a mono outline, then fit
   a proportional substitute only if its advance is close. Preserve the
   normal cascade if the only glyph available is a colour strike. */
static int symbol_cell(PangoAttrList *al, const PangoFontDescription *fd, struct symbol_fonts *fonts,
                       int at, int end, gunichar c, double size) {
    if (!((c >= 0x2300 && c <= 0x23ff) || (c >= 0x2600 && c <= 0x26ff))) return 0;
    if (!fonts->base) fonts->base = pango_context_load_font(optical_ctx, fd);
    /* Adwaita covers the sun at over one em but leaves the cloud to
       the mono fallback. Keep text-style weather symbols on one grid. */
    if ((c < 0x2600 || c > 0x2604) && fonts->base && pango_font_has_char(fonts->base, c)) return 0;

    if (!fonts->desc) {
        fonts->desc = pango_font_description_copy(fd);
        pango_font_description_set_family(fonts->desc, "DejaVu Sans Mono,FreeMono,FreeSerif");
        fonts->fallback = pango_context_load_fontset(optical_ctx, fonts->desc, pango_language_get_default());
    }
    PangoFont *font = fonts->fallback ? pango_fontset_get_font(fonts->fallback, c) : NULL;
    int fitted = 0;
    if (font) {
        hb_font_t *hb = pango_font_get_hb_font(font);
        hb_face_t *face = hb_font_get_face(hb);
        hb_codepoint_t glyph;
        if (hb_font_get_nominal_glyph(hb, c, &glyph) && !hb_ot_color_has_png(face) && !hb_ot_color_has_layers(face)) {
            double width = hb_font_get_glyph_h_advance(hb, glyph);
            double target = size * PANGO_SCALE * (1233. / 2048);
            if (width > .65 * target && width < 1.5 * target) {
                pango_font_description_set_absolute_size(fonts->desc, pango_font_description_get_size(fd) * target / width);
                add_text_attr(al, pango_attr_font_desc_new(fonts->desc), at, end);
                fitted = 1;
            }
        }
        g_object_unref(font);
    }
    return fitted;
}
static enum other_face other_face(PangoScript script, const char *p, const char *end) {
    gunichar c = g_utf8_get_char(p);
    enum other_face show = cluster_presentation(c, p, end);
    if (show != SystemFace) return show;
    /* Full-width stops and commas sit at the leading side of the
       cell. The Japanese cascade keeps them there, while some broad
       CJK faces place Western punctuation at the centre instead. */
    if (c == 0xff0c || c == 0xff0e) return WideStop;
    if (ideographic_cell(c)) return Ideographs;
    if (always_system(c, script)) return SystemFace;
    switch (script) {
    case PANGO_SCRIPT_LATIN: case PANGO_SCRIPT_GREEK: case PANGO_SCRIPT_CYRILLIC: case PANGO_SCRIPT_COMMON: case PANGO_SCRIPT_INHERITED: return SystemFace;
    case PANGO_SCRIPT_HAN: case PANGO_SCRIPT_BOPOMOFO: return Ideographs;
    case PANGO_SCRIPT_HIRAGANA: case PANGO_SCRIPT_KATAKANA: return Kana;
    case PANGO_SCRIPT_HANGUL: return Syllables;
    case PANGO_SCRIPT_ARABIC: return Arabic;
    case PANGO_SCRIPT_HEBREW: return Hebrew;
    case PANGO_SCRIPT_DEVANAGARI: return Devanagari;
    case PANGO_SCRIPT_THAI: return g_unichar_get_script(c) == G_UNICODE_SCRIPT_THAI ? Thai : OtherScript;
    default: return OtherScript;
    }
}
/* How the host's face is drawn to look like iOS's: that much larger, its letters then stretched by wide and tall, moved and
   their strokes made thicker, in ems of the text. The advances only have the scale.
   use_regular selects regular outlines for both measurement and shaping.
   serif_weight selects the centered Times fit at this weight.
   above and below stretch only ink outside the body. For a script
   with a high ascender, middle fits the shorter letters between
   the baseline and the ascender while preserving both endpoints. */
struct other_fit {
    double scale, wide, tall, side, rise, across, up;
    int use_regular, serif_weight;
    double body, above, below, base, middle, loma_vowel;
    double dal, hah, yeh;    /* Arabic terminal advances, before weight and optical adjustments */
};
/* Each upright Times substitute has its own row of outline fits.
   The narrow stems and open bowls in regular text need less expansion
   than shoulders. The bold face (also used for semibold) has narrower
   round counters, and both weights need the full spread of a double V. */
enum { SerifBody, SerifStem, SerifCompressed, SerifBowl, SerifRound, SerifWide, SerifNarrow, SerifCurve, SerifWideCap, SerifCap,
       SerifShapes = 10, SerifFits = OtherFaces * 10 };
static struct other_fit other_fits[OtherFaces + 3][10] = {
    [OtherFaces] = {
        [SerifBody]       = { 1.085, 1.13, .98,    0, 0, -.004, -.002, 0, .serif_weight = 400 },
        [SerifStem]       = { 1.085, 1,    .98,    0, 0,  .007,  .003, 0, .serif_weight = 400 },
        [SerifCompressed] = { 1.085,  .90, .98,    0, 0,  .012,  .001, 0, .serif_weight = 400 },
        [SerifBowl]       = { 1.085, 1.09, .98, .003, 0,     0, -.002, 0, .serif_weight = 400 },
        [SerifRound]      = { 1.085, 1.06, .98, .002, 0,  .001, -.002, 0, .serif_weight = 400 },
        [SerifWide]       = { 1.085, .965, .98,    0, 0,  .010,  .003, 0, .serif_weight = 400 },
        [SerifWideCap]    = { 1.085,  .95, .98,    0, 0,  .012,  .003, 0, .serif_weight = 400 },
        [SerifCap]        = { 1.085,  .90, .98, .008, 0,  .012,  .001, 0, .serif_weight = 400 },
        [SerifNarrow]     = { 1.085,  .91, .98, .006, 0,  .015,  .003, 0, .serif_weight = 400 },
        [SerifCurve]      = { 1.085, 1.10, .98, .002, 0,  .004,  .001, 0, .serif_weight = 400 },
    },
    [OtherFaces + 1] = {
        [SerifBody]       = { 1.085, 1.15, .98,    0, 0, -.012, -.005, 0, .serif_weight = 700 },
        [SerifStem]       = { 1.085, 1.02, .98, .010, 0,  .005,  .003, 0, .serif_weight = 700 },
        [SerifNarrow]     = { 1.085, 1.02, .98,    0, 0,  .005,  .003, 0, .serif_weight = 700 },
        [SerifCap]        = { 1.085,  .92, .98, .012, 0,  .009,  .006, 0, .serif_weight = 700 },
        [SerifCompressed] = { 1.085,  .92, .98,    0, 0,  .009,  .006, 0, .serif_weight = 700 },
        [SerifBowl]       = { 1.085, 1.06, .98,    0, 0,  .002, -.005, 0, .serif_weight = 700 },
        [SerifRound]      = { 1.085, 1.23, .98,    0, 0, -.025, -.006, 0, .serif_weight = 700 },
        [SerifWide]       = { 1.085, 1.06, .98,    0, 0,  .006,  .003, 0, .serif_weight = 700 },
        [SerifWideCap]    = { 1.085,  .98, .98,    0, 0,  .010,  .004, 0, .serif_weight = 700 },
    },
    [OtherFaces + 2] = {
        [SerifBody]       = { 1.085, 1.13, .98,    0, 0, -.022, -.013, 0, .serif_weight = 600 },
        [SerifStem]       = { 1.085, 1,    .98, .010, 0, -.009, -.006, 0, .serif_weight = 600 },
        [SerifNarrow]     = { 1.085, 1,    .98,    0, 0, -.009, -.006, 0, .serif_weight = 600 },
        [SerifCap]        = { 1.085,  .92, .98, .012, 0,     0,     0, 0, .serif_weight = 600 },
        [SerifCompressed] = { 1.085,  .92, .98,    0, 0,     0,     0, 0, .serif_weight = 600 },
        [SerifBowl]       = { 1.085, 1.06, .98,    0, 0, -.011, -.013, 0, .serif_weight = 600 },
        [SerifRound]      = { 1.085, 1.16, .98,    0, 0, -.026, -.013, 0, .serif_weight = 600 },
        [SerifWide]       = { 1.085, 1.04, .98,    0, 0, -.005, -.005, 0, .serif_weight = 600 },
        [SerifWideCap]    = { 1.085,  .98, .98,    0, 0, -.006, -.005, 0, .serif_weight = 600 },
    }
};
static int by_value(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}
/* A glyph's outline as FreeType has it, whose emboldening can differ across and up; in 1/1024 pt, y up. */
struct outline { int points, contours, room; float unslant; FT_Vector *at; unsigned char *tag; unsigned short *end; };
static void outline_add(struct outline *o, unsigned char tag, float x, float y) {
    if (o->points >= 32000) return;
    if (o->points == o->room) {
        o->room = o->room ? 2 * o->room : 256;
        o->at = g_renew(FT_Vector, o->at, o->room); o->tag = g_renew(unsigned char, o->tag, o->room); o->end = g_renew(unsigned short, o->end, o->room);
    }
    /* Undo HarfBuzz's synthetic shear before rounding, or a vertical side can
       pick up a one-unit step when we fit it in upright coordinates. */
    if (o->unslant) x -= y * o->unslant;
    o->at[o->points] = (FT_Vector){ lroundf(x), lroundf(y) }; o->tag[o->points++] = tag;
}
static void outline_point(hb_draw_funcs_t *d, void *o, hb_draw_state_t *st, float x, float y, void *u) { outline_add(o, FT_CURVE_TAG_ON, x, y); }
static void outline_conic(hb_draw_funcs_t *d, void *o, hb_draw_state_t *st, float ax, float ay, float x, float y, void *u) { outline_add(o, FT_CURVE_TAG_CONIC, ax, ay); outline_add(o, FT_CURVE_TAG_ON, x, y); }
static void outline_cubic(hb_draw_funcs_t *d, void *o, hb_draw_state_t *st, float ax, float ay, float bx, float by, float x, float y, void *u) {
    outline_add(o, FT_CURVE_TAG_CUBIC, ax, ay); outline_add(o, FT_CURVE_TAG_CUBIC, bx, by); outline_add(o, FT_CURVE_TAG_ON, x, y);
}
static void outline_close(hb_draw_funcs_t *d, void *to, hb_draw_state_t *st, void *u) {
    struct outline *o = to;
    int from = o->contours ? o->end[o->contours - 1] + 1 : 0, last = o->points - 1;
    if (last > from && o->at[last].x == o->at[from].x && o->at[last].y == o->at[from].y) last = --o->points - 1;      /* back at the start */
    if (last >= from && o->contours < o->room) o->end[o->contours++] = (unsigned short)last;
}
/* iOS's text is made of straight lines: a curve is halved until its middle is within a fifth of a pixel of the chord's, both
   across and up. The bundled faces' curves are others, and come nearest to iOS's letters with half of that. Then each pixel
   gets the share of it that the letter covers, once where parts of the letter overlap. */
static const double CurveNear = .1;
struct edge { double x0, y0, x1, y1; int way; };                 /* going down */
struct edges { GArray *all; double x, y, startx, starty, xx, yy, dx, dy; };
static void edge_to(struct edges *e, double x, double y) {
    if (y != e->y) {
        struct edge way = y > e->y ? (struct edge){ e->x, e->y, x, y, 1 } : (struct edge){ x, y, e->x, e->y, -1 };
        g_array_append_val(e->all, way);
    }
    e->x = x; e->y = y;
}
#define EDGE_X(p) ((double)(p)->x * e->xx + e->dx)
#define EDGE_Y(p) (e->dy - (double)(p)->y * e->yy)
enum { MostHalvings = 6 };
static void edge_conic(struct edges *e, double cx, double cy, double x, double y, int depth) {
    double x0 = e->x, y0 = e->y;
    if (depth < MostHalvings && fmax(fabs(x0 - 2 * cx + x), fabs(y0 - 2 * cy + y)) > 4 * CurveNear) {
        double ax = (x0 + cx) / 2, ay = (y0 + cy) / 2, bx = (cx + x) / 2, by = (cy + y) / 2;
        edge_conic(e, ax, ay, (ax + bx) / 2, (ay + by) / 2, depth + 1);
        edge_conic(e, bx, by, x, y, depth + 1);
    } else edge_to(e, x, y);
}
static void edge_cubic(struct edges *e, double ax, double ay, double bx, double by, double x, double y, int depth) {
    double x0 = e->x, y0 = e->y;
    double off = fmax(fmax(fabs(x0 - 2 * ax + bx), fabs(ax - 2 * bx + x)), fmax(fabs(y0 - 2 * ay + by), fabs(ay - 2 * by + y)));
    if (depth < MostHalvings && off * 3 / 4 > CurveNear) {
        double px = (x0 + ax) / 2, py = (y0 + ay) / 2, mx = (ax + bx) / 2, my = (ay + by) / 2, qx = (bx + x) / 2, qy = (by + y) / 2;
        double lx = (px + mx) / 2, ly = (py + my) / 2, rx = (mx + qx) / 2, ry = (my + qy) / 2;
        edge_cubic(e, px, py, lx, ly, (lx + rx) / 2, (ly + ry) / 2, depth + 1);
        edge_cubic(e, rx, ry, qx, qy, x, y, depth + 1);
    } else edge_to(e, x, y);
}
static int edges_move(const FT_Vector *p, void *to) {
    struct edges *e = to;
    edge_to(e, e->startx, e->starty);
    e->x = e->startx = EDGE_X(p); e->y = e->starty = EDGE_Y(p);
    return 0;
}
static int edges_line(const FT_Vector *p, void *to) { struct edges *e = to; edge_to(e, EDGE_X(p), EDGE_Y(p)); return 0; }
static int edges_conic(const FT_Vector *c, const FT_Vector *p, void *to) { struct edges *e = to; edge_conic(e, EDGE_X(c), EDGE_Y(c), EDGE_X(p), EDGE_Y(p), 0); return 0; }
static int edges_cubic(const FT_Vector *a, const FT_Vector *b, const FT_Vector *p, void *to) { struct edges *e = to; edge_cubic(e, EDGE_X(a), EDGE_Y(a), EDGE_X(b), EDGE_Y(b), EDGE_X(p), EDGE_Y(p), 0); return 0; }
/* Adds what is right of a piece of an edge within a row, from xa to xb and by high, to the row's changes of coverage. */
static void edge_cover(float *row, double xa, double xb, double high) {
    double from = fmin(xa, xb), to = fmax(xa, xb);
    int i = (int)floor(from), last = (int)floor(to);
    if (last <= i) { double left = high * (1 - ((from + to) / 2 - i)); row[i] += (float)left; row[i + 1] += (float)(high - left); return; }
    /* Two partial columns flank a linear ramp. Its first differences are
       constant except at the ends, where the uncovered pieces are triangles. */
    double each = high / (to - from), a = i + 1 - from, b = to - last;
    double left = each * a * a / 2, right = each * b * b / 2;
    row[i] += (float)left; row[last + 1] += (float)right;
    if (last == i + 1) row[last] += (float)(high - left - right);
    else {
        row[i + 1] += (float)(each * (a + .5) - left);
        for (int k = i + 2; k < last; k++) row[k] += (float)each;
        row[last] += (float)(each * (b + .5) - right);
    }
}
static double edge_at(const struct edge *e, double y) { return e->x0 + (e->x1 - e->x0) * (y - e->y0) / (e->y1 - e->y0); }
struct mask { int x, y, w, h; unsigned char px[]; };             /* x, y: its corner from the pen */
struct row_edge { double x; const struct edge *e; };
static int by_edge_x(const void *a, const void *b) {
    double x = ((const struct row_edge *)a)->x, y = ((const struct row_edge *)b)->x;
    return (x > y) - (x < y);
}
static struct mask *edges_mask(const struct edges *e) {
    enum { SmallRow = 64, MaxPairs = 200 * 199 / 2 };        /* pair budget of a 200-edge row */
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (guint i = 0; i < e->all->len; i++) {
        const struct edge *g = &g_array_index(e->all, struct edge, i);
        if (!(g->y0 < g->y1) || !isfinite(g->x0) || !isfinite(g->x1)) return g_malloc0(sizeof(struct mask));
        x0 = fmin(x0, fmin(g->x0, g->x1)); x1 = fmax(x1, fmax(g->x0, g->x1)); y0 = fmin(y0, g->y0); y1 = fmax(y1, g->y1);
    }
    if (!e->all->len || !(x1 - x0 < 8192) || !(y1 - y0 < 8192)) return g_malloc0(sizeof(struct mask));
    int left = (int)floor(x0), top = (int)floor(y0), w = (int)ceil(x1) - left, h = (int)ceil(y1) - top;
    struct mask *m = g_malloc0(sizeof *m + (size_t)MAX(1, w) * (size_t)h);
    *m = (struct mask){ .x = left, .y = top, .w = MAX(1, w), .h = h };
    float *row = g_new(float, m->w + 3);
    /* Bucket edges by their first row. The live edges sit immediately before
       the next bucket, so a tall glyph needn't rescan every edge on every row. */
    struct row_edge *queue = g_new(struct row_edge, e->all->len);
    guint *start = g_new0(guint, h + 1), first = 0;
    for (guint i = 0; i < e->all->len; i++) {
        const struct edge *g = &g_array_index(e->all, struct edge, i);
        start[(int)floor(g->y0) - top]++;
    }
    for (int y = 1; y <= h; y++) start[y] += start[y - 1];
    for (guint i = e->all->len; i; i--) {
        const struct edge *g = &g_array_index(e->all, struct edge, i - 1);
        queue[--start[(int)floor(g->y0) - top]].e = g;
    }
    GArray *stops = g_array_new(FALSE, FALSE, sizeof(float));
    for (int y = 0; y < h; y++) {
        double from = top + y, to = from + 1;
        memset(row, 0, (size_t)(m->w + 3) * sizeof *row);
        if (stops->len) g_array_set_size(stops, 0);
#define EDGE_STOP(v) do { float stop = (float)((v) - from); if (stop > 0 && stop < 1) g_array_append_val(stops, stop); } while (0)
        for (guint i = first; i < start[y + 1]; i++) {
            const struct edge *g = queue[i].e;
            if (g->y1 <= from) { queue[i].e = queue[first++].e; continue; }
            EDGE_STOP(g->y0); EDGE_STOP(g->y1);
        }
        struct row_edge *in = queue + first;
        int n = (int)(start[y + 1] - first);
        if (!n) continue;
        /* Only overlapping x ranges can cross. Sort busy rows by their left
           ends so disjoint strokes cost nothing against later ones. Bound the
           work for pathological outlines with many coincident strokes. */
        if (n > SmallRow) {
            for (int i = 0; i < n; i++) in[i].x = fmin(in[i].e->x0, in[i].e->x1);
            qsort(in, (size_t)n, sizeof *in, by_edge_x);
        }
        int pairs = 0;
        for (int i = 0; i < n && pairs < MaxPairs; i++) {
            const struct edge *p = in[i].e;
            double lo = fmin(p->x0, p->x1), hi = fmax(p->x0, p->x1);
            for (int j = i + 1; j < n && pairs < MaxPairs; j++) {
                const struct edge *q = in[j].e;
                if (fmin(q->x0, q->x1) >= hi) {
                    if (n > SmallRow) break;
                    continue;
                }
                if (fmax(q->x0, q->x1) <= lo) continue;
                pairs++;
                double a = fmax(from, fmax(p->y0, q->y0)), b = fmin(to, fmin(p->y1, q->y1));
                if (b <= a) continue;
                double before = edge_at(p, a) - edge_at(q, a), after = edge_at(p, b) - edge_at(q, b);
                if (before * after < 0) EDGE_STOP(a + (b - a) * before / (before - after));
            }
        }
        if (stops->len > 1) qsort(stops->data, stops->len, sizeof(float), by_value);
        double a = from;
        for (guint k = 0; k <= stops->len; k++) {
            double b = k < stops->len ? from + g_array_index(stops, float, k) : to, middle = (a + b) / 2;
            if (b - a < 1e-6) continue;
            /* Move this strip's edges to the front. A later strip in the row
               can still need the others. Use insertion sort for short lists. */
            int count = 0;
            for (int i = 0; i < n; i++) {
                const struct edge *g = in[i].e;
                if (g->y0 >= middle || g->y1 <= middle) continue;
                double x = edge_at(g, middle);
                in[i].e = in[count].e;
                int at = count++;
                if (n <= SmallRow) for (; at && in[at - 1].x > x; at--) in[at] = in[at - 1];
                in[at] = (struct row_edge){ x, g };
            }
            if (n > SmallRow) qsort(in, (size_t)count, sizeof *in, by_edge_x);
            for (int i = 0, inside = 0; i < count; i++) {
                int was = inside; inside += in[i].e->way;
                if (!was == !inside) continue;
                edge_cover(row, fmin(fmax(edge_at(in[i].e, a) - left, 0), m->w), fmin(fmax(edge_at(in[i].e, b) - left, 0), m->w), was ? a - b : b - a);
            }
            a = b;
        }
#undef EDGE_STOP
        double sum = 0;
        for (int x = 0; x < m->w; x++) { sum += row[x]; m->px[y * m->w + x] = (unsigned char)(255 * fmin(1, fmax(0, sum)) + .5); }
    }
    g_array_free(stops, TRUE); g_free(start); g_free(queue); g_free(row);
    return m;
}
static double font_points(PangoFont *font) { int wide, high; hb_font_get_scale(pango_font_get_hb_font(font), &wide, &high); return high / (double)PANGO_SCALE; }
/* The bundled face is resized one letter at a time. Restore common heights to the flat ends of stems, keeping
   the overshoot of round letters. Like ui_advances, the heights are in 1/2048 em, interpolated from iPhone text
   and display measurements. Lowercase ascenders meet the caps at display sizes. No rounding to pixels. */
static void align_stems(struct outline *o, int lower, double unit, double size, const double part[6]) {
    double display = ui_display(size);
    double black = part[2] + part[3], xheight = round(1078 - 38 * display + (48 + 16 * display) * black);
    double ascender = round(1443 + (63 + 32 * black) * (1 - display));
    int start = 0;
    for (int n = 0; n < o->contours; n++) {
        int last = o->end[n];
        for (int i = start; i <= last; i++) {
            int j = i == last ? start : i + 1, a = i == start ? last : i - 1, b = j == last ? start : j + 1;
            FT_Vector *p = o->at + i, *q = o->at + j;
            if (p->y != q->y || p->x == q->x || o->tag[i] != FT_CURVE_TAG_ON || o->tag[j] != FT_CURVE_TAG_ON ||
                o->tag[a] != FT_CURVE_TAG_ON || o->tag[b] != FT_CURVE_TAG_ON) continue;
            double y = p->y / unit, to;
            /* The bundled design's flat descenders end at about -400. Only long lowercase strokes
               reach up from the body of the letter to the ascender line, unlike a detached accent. */
            if (fabs(y) < 32) to = 0;
            else if (fabs(y - 1443) < 64) {
                if (lower && fmin(o->at[a].y, o->at[b].y) > xheight * unit) continue;
                to = lower ? ascender : 1443;
            } else if (lower && fabs(y - xheight) < 32) to = xheight;
            else if (lower && fabs(y + 400) < 32) to = round(-360 + 10 * display);
            else continue;
            /* Both sides must lead into the stem. Extend them along their own slopes, including the italic slant,
               so a diagonal doesn't change thickness along its length. Leave short or nearly horizontal sides alone. */
            FT_Pos height = lround(to * unit);
            double dy = height - p->y, direction = to > 0 ? 1 : -1;
            double py = p->y - o->at[a].y, qy = q->y - o->at[b].y;
            if (!dy || direction * py <= 2 * fabs(dy) || direction * qy <= 2 * fabs(dy)) continue;
            double ps = (p->x - o->at[a].x) / py, qs = (q->x - o->at[b].x) / qy;
            if (fabs(ps) > 2 || fabs(qs) > 2) continue;
            FT_Pos px = p->x + lround(ps * dy), qx = q->x + lround(qs * dy);
            if (p->x < q->x ? px >= qx : px <= qx) continue;
            p->x = px; q->x = qx;
            p->y = q->y = height;
        }
        start = last + 1;
    }
}
/* Resizing the bundled letters individually can leave some capital stems too
   thick. Measured system stems imply 40, 180 and 424 units in the lightest,
   regular and black designs, the same at text and display sizes. Trim excess
   evenly from both sides. Keep narrower strokes and the counters around them. */
static void trim_cap_stems(struct outline *o, double unit, const double part[6]) {
    double stem = (180 * (part[0] + part[1]) + 424 * (part[2] + part[3]) + 40 * (part[4] + part[5])) * unit;
    for (int n = 0, first = 0; n < o->contours; first = o->end[n++] + 1) {
        int last = o->end[n];
        /* The flat top or foot of a stem joins two long vertical edges. Keep
           the font's small variations (1%) and exclude broader shapes. */
        struct side { FT_Pos x, by; } sides[16];
        int count = 0;
        for (int i = first; i <= last; i++) {
            int j = i == last ? first : i + 1, a = i == first ? last : i - 1, b = j == last ? first : j + 1;
            FT_Vector p = o->at[i], q = o->at[j];
            if (p.y != q.y || p.x != o->at[a].x || q.x != o->at[b].x ||
                o->tag[i] != FT_CURVE_TAG_ON || o->tag[j] != FT_CURVE_TAG_ON ||
                o->tag[a] != FT_CURVE_TAG_ON || o->tag[b] != FT_CURVE_TAG_ON) continue;
            double direction = p.x < q.x ? 1 : -1;
            if (direction * ((double)p.y - o->at[a].y) < 384 * unit || direction * ((double)q.y - o->at[b].y) < 384 * unit) continue;
            double extra = fabs((double)p.x - q.x) - stem;
            if (extra < stem / 100 || extra > stem / 20) continue;
            int seen = 0;
            for (int k = 0; k < count; k++) if (sides[k].x == p.x || sides[k].x == q.x) seen = 1;
            if (seen || count == G_N_ELEMENTS(sides)) continue;
            FT_Pos by = lround(direction * extra / 2);
            sides[count++] = (struct side){ p.x, by };
            sides[count++] = (struct side){ q.x, -by };
        }
        /* A crossbar can interrupt a side. Keep all its segments collinear,
           including tangent controls where a side turns into a curve. */
        for (int i = first; i <= last; i++) for (int k = 0; k < count; k++) if (sides[k].x == o->at[i].x) {
            o->at[i].x += sides[k].by;
            break;
        }
    }
}
/* Moves the sides of a letter's straight strokes to where the system font has them (see ui_stems). A side is a long
   straight edge; its direction tells which way the ink lies, as the contours of TrueType outlines run clockwise. Every
   point on that line moves with it, including tangent controls. A slanted neighbour keeps its slope, so the diagonal
   does not change thickness. Strokes that are not close to the expected place stay as they are. */
static double fitted_side(const struct outline *o, int level, int ahead, double to, double reach, double least) {
    double best = HUGE_VAL;
    for (int n = 0, first = 0; n < o->contours; first = o->end[n++] + 1) for (int i = first; i <= o->end[n]; i++) {
        int j = i == o->end[n] ? first : i + 1;
        if (o->tag[i] != FT_CURVE_TAG_ON || o->tag[j] != FT_CURVE_TAG_ON) continue;
        FT_Pos at = level ? o->at[i].y : o->at[i].x, other = level ? o->at[j].y : o->at[j].x;
        double run = level ? (double)o->at[j].x - o->at[i].x : (double)o->at[j].y - o->at[i].y;
        if (at == other && fabs(run) >= least && (run > 0) == ahead && fabs(at - to) < fabs(best - to)) best = (double)at;
    }
    return fabs(best - to) <= reach ? best : HUGE_VAL;
}
static void move_side(struct outline *o, int level, FT_Pos from, FT_Pos to) {
    if (from == to) return;
#define ALONG(p) (level ? (p).y : (p).x)
#define ACROSS(p) (level ? (p).x : (p).y)
    for (int n = 0, first = 0; n < o->contours; first = o->end[n++] + 1) {
        int last = o->end[n];
        FT_Vector was = o->at[last], start = o->at[first];
        unsigned char before = o->tag[last];
        for (int i = first; i <= last; i++) {
            FT_Vector p = o->at[i], next = i == last ? start : o->at[i + 1], a = was;
            was = p;
            unsigned char tag = before, after = o->tag[i == last ? first : i + 1];
            before = o->tag[i];
            if (ALONG(p) != from) continue;
            double slide = 0;
            for (int side = 0; side < 2 && o->tag[i] == FT_CURVE_TAG_ON; side++) {
                FT_Vector q = side ? next : a;
                double away = (double)ALONG(p) - ALONG(q), across = (double)ACROSS(p) - ACROSS(q);
                if ((side ? after : tag) == FT_CURVE_TAG_ON && away && fabs(across) < 2 * fabs(away) && fabs(away) > 2 * labs(to - from))
                    slide = across / away * (double)(to - from);
            }
            if (level) { o->at[i].y = to; o->at[i].x += lround(slide); }
            else { o->at[i].x = to; o->at[i].y += lround(slide); }
        }
    }
#undef ALONG
#undef ACROSS
}
enum { StrokeReach = 24 };              /* in the units of the tables */
static int fit_strokes(struct outline *o, const struct ui_stroke *strokes, int count, int level, gunichar c, double unit, const double part[6]) {
    int fitted = 0;
    if (part[4] + part[5] > 0) return 0;                           /* nothing lighter than regular was measured */
    for (int i = 0; i < count; i++) {
        if (c > 0x7f || !strchr(strokes[i].letters, (int)c)) continue;
        double middle = 0, thick = 0;
        for (int p = 0; p < 4; p++) { middle += part[p] * strokes[i].middle[p]; thick += part[p] * strokes[i].thick[p]; }
        double low = (middle - thick / 2) * unit, high = (middle + thick / 2) * unit, least = (level ? 100 : 250) * unit;
        double a = fitted_side(o, level, !level, low, StrokeReach * unit, least), b = fitted_side(o, level, level, high, StrokeReach * unit, least);
        if (!isfinite(a) || !isfinite(b) || a >= b) continue;
        move_side(o, level, (FT_Pos)a, lround(low)); move_side(o, level, (FT_Pos)b, lround(high));
        fitted = 1;
    }
    return fitted;
}
static void fit_ends(struct outline *o, gunichar c, double unit, const double part[6]) {
    if (part[4] + part[5] > 0) return;
    for (unsigned i = 0; i < G_N_ELEMENTS(ui_ends); i++) if ((gunichar)ui_ends[i].letter == c) {
        double at = 0;
        for (int p = 0; p < 4; p++) at += part[p] * ui_ends[i].at[p] * unit;
        double from = fitted_side(o, ui_ends[i].level, ui_ends[i].ahead, at, StrokeReach * unit, 100 * unit);
        if (isfinite(from)) move_side(o, ui_ends[i].level, (FT_Pos)from, lround(at));
    }
}
/* Resizes a round dot about its centre. It has a contour of its own; a square or distant one is another design. */
static void fit_dot(struct outline *o, gunichar c, double unit, const double part[6]) {
    if (part[4] + part[5] > 0) return;
    for (unsigned i = 0; i < G_N_ELEMENTS(ui_dots); i++) if ((gunichar)ui_dots[i].letter == c) {
        double wide = 0, x = 0, y = 0;
        for (int p = 0; p < 4; p++) {
            wide += part[p] * ui_dots[i].wide[p] * unit; x += part[p] * ui_dots[i].x[p] * unit; y += part[p] * ui_dots[i].y[p] * unit;
        }
        for (int n = 0, first = 0; n < o->contours; first = o->end[n++] + 1) {
            FT_Vector low = o->at[first], high = low;
            int straight = 0, last = o->end[n];
            for (int k = first; k <= last; k++) {
                low.x = MIN(low.x, o->at[k].x); high.x = MAX(high.x, o->at[k].x);
                low.y = MIN(low.y, o->at[k].y); high.y = MAX(high.y, o->at[k].y);
                straight |= o->tag[k] == FT_CURVE_TAG_ON && o->tag[k == last ? first : k + 1] == FT_CURVE_TAG_ON;
            }
            double w = (double)high.x - low.x, h = (double)high.y - low.y, cx = (low.x + (double)high.x) / 2, cy = (low.y + (double)high.y) / 2;
            if (straight || !(w > 0 && h > 0) || fabs(w - h) > .05 * h || fabs(w - wide) > .15 * wide || hypot(cx - x, cy - y) > 2 * StrokeReach * unit) continue;
            for (int k = first; k <= last; k++) o->at[k] = (FT_Vector){ lround(x + (o->at[k].x - cx) * wide / w), lround(y + (o->at[k].y - cy) * wide / h) };
        }
    }
}
static void outline_free(struct outline *o) { g_free(o->at); g_free(o->tag); g_free(o->end); }
/* Outlines of variable fonts can overlap. Keep corners covered by another contour, including
   those on a shared edge, or a notch opens where the strokes meet. Test the control polygon. */
static int covered_corner(const struct outline *o, int first, FT_Vector p) {
    for (int c = 0, start = 0; c < o->contours; start = o->end[c++] + 1) {
        if (start == first) continue;
        int last = o->end[c], inside = 0;
        for (int i = start, j = last; i <= last; j = i++) {
            double x = o->at[j].x - p.x, y = o->at[j].y - p.y, u = o->at[i].x - p.x, v = o->at[i].y - p.y;
            double cross = x * v - y * u;
            if (!cross && x * u + y * v <= 0) return 1;
            if ((y > 0) != (v > 0) && (cross > 0) == (v > y)) inside ^= 1;
        }
        if (inside) return 1;
    }
    return 0;
}
struct ui_corner { double tangent; short before, after; int skip; };
/* Some terminals end in very short quadratics. Merge nearly straight subdivisions
   inside the cap so a tiny last control handle doesn't flatten it. */
static int ui_corner_side(const struct outline *o, struct ui_corner *corners, int first, int last, int i, int step, double reach) {
    int count = last - first + 1;
    int a = first + (i - first + step + count) % count;
    FT_Vector p = o->at[i];
    for (int n = 0; n < 2 && o->tag[a] == FT_CURVE_TAG_CONIC; n++) {
        int b = first + (a - first + step + count) % count;
        int c = first + (b - first + step + count) % count;
        if (o->tag[b] != FT_CURVE_TAG_ON || o->tag[c] != FT_CURVE_TAG_CONIC || corners[b].tangent || corners[c].skip) break;
        double x = o->at[b].x - p.x, y = o->at[b].y - p.y, dx = o->at[c].x - p.x, dy = o->at[c].y - p.y;
        double distance = hypot(x, y);
        if (distance >= reach || x * dx + y * dy < .97 * distance * hypot(dx, dy)) break;
        corners[a].skip = corners[b].skip = 1;
        a = c;
    }
    return a;
}
/* Adwaita Sans has square terminals. Round sharp outside corners of its clockwise TrueType
   outlines, using half a stem as the radius so the arcs meet on a flat end. */
static void round_stems(struct outline *o, double stem) {
    enum { Limit = 512 };           /* bound the overlap tests and the fourfold expansion */
    if (!o->contours || o->points > Limit || !(stem > 0)) return;
    struct ui_corner corners[Limit];
    memset(corners, 0, (size_t)o->points * sizeof *corners);
    struct outline rounded = { 0 };
    int first = 0;
    for (int c = 0; c < o->contours; c++) {
        int last = o->end[c];
        for (int i = first; i <= last; i++) {
            if (o->tag[i] != FT_CURVE_TAG_ON) continue;
            int a = i == first ? last : i - 1, b = i == last ? first : i + 1;
            FT_Vector p = o->at[i];
            double ax = o->at[a].x - p.x, ay = o->at[a].y - p.y, bx = o->at[b].x - p.x, by = o->at[b].y - p.y;
            double turn = ax * by - ay * bx;
            if (turn <= 0) continue;
            double dot = ax * bx + ay * by, uv = hypot(ax, ay) * hypot(bx, by);
            /* Ignore shallow bends and nearly doubled-back edges. */
            if (dot > -.9 * uv && dot < .8 * uv && !covered_corner(o, first, p))
                corners[i].tangent = turn / (uv - dot);
        }
        for (int i = first; i <= last; i++) if (corners[i].tangent) {
            int a = corners[i].before = ui_corner_side(o, corners, first, last, i, -1, stem / 2);
            int j = corners[i].after = ui_corner_side(o, corners, first, last, i, 1, stem / 2);
            int b = j == last ? first : j + 1;
            /* Overshoot the alignment lines by a tenth of the stroke, replacing the ink
               lost at a flat end. Extend both sides along their original slopes. */
            FT_Vector *p = o->at + i, *q = o->at + j;
            if (!corners[j].tangent || p->y != q->y || o->tag[a] != FT_CURVE_TAG_ON || o->tag[b] != FT_CURVE_TAG_ON) continue;
            double left = p->y - o->at[a].y, right = q->y - o->at[b].y, width = labs(q->x - p->x);
            if (fabs(left) < stem || fabs(right) < stem || width > 1.4 * stem) continue;
            double dy = copysign(round(.1 * fmin(width, stem)), left);
            p->x += lround((p->x - o->at[a].x) * dy / left);
            q->x += lround((q->x - o->at[b].x) * dy / right);
            p->y += (FT_Pos)dy; q->y += (FT_Pos)dy;
        }
        for (int i = first; i <= last; i++) {
            if (corners[i].skip) continue;
            FT_Vector p = o->at[i];
            double t = corners[i].tangent;
            if (!t) { outline_add(&rounded, o->tag[i], p.x, p.y); continue; }
            int a = corners[i].before, b = corners[i].after;
            double ax = o->at[a].x - p.x, ay = o->at[a].y - p.y, bx = o->at[b].x - p.x, by = o->at[b].y - p.y;
            double u = fmax(1, hypot(ax, ay)), v = fmax(1, hypot(bx, by));
            /* Tangency is r tan(turn/2) from the corner. Share each edge between the turns at its
               ends. The cubic's handles are 4r/3 tan(turn/4) back from those tangencies. */
            double radius = fmin(stem / 2, fmin(u / (corners[a].tangent + t), v / (corners[b].tangent + t)));
            double d = radius * t, h = d * (1 - 4 / (3 * (1 + sqrt(1 + t * t))));
            outline_add(&rounded, FT_CURVE_TAG_ON, p.x + d * ax / u, p.y + d * ay / u);
            outline_add(&rounded, FT_CURVE_TAG_CUBIC, p.x + h * ax / u, p.y + h * ay / u);
            outline_add(&rounded, FT_CURVE_TAG_CUBIC, p.x + h * bx / v, p.y + h * by / v);
            outline_add(&rounded, FT_CURVE_TAG_ON, p.x + d * bx / v, p.y + d * by / v);
        }
        outline_close(NULL, &rounded, NULL, NULL);
        first = last + 1;
    }
    outline_free(o);
    *o = rounded;
}
/* A full shear makes round letters look too oblique. To first order, rotating an upright ellipse by a small
   angle gives its horizontal slices a slope of angle * (1 - width²/height²). Go halfway between that and a
   shear, about the centre of the bowl. Its counters get the same transform. */
static void soften_italic(struct outline *o, double slant) {
    double bottom = 0, top = 0, width = 0, straight = 0;
    int first = 0;
    for (int n = 0; n < o->contours; n++) {
        int last = o->end[n];
        double left = HUGE_VAL, right = -HUGE_VAL, low = HUGE_VAL, high = -HUGE_VAL, side = 0;
        for (int i = first; i <= last; i++) {
            int j = i == last ? first : i + 1;
            double y = o->at[i].y, x = o->at[i].x - slant * y;
            left = fmin(left, x); right = fmax(right, x);
            low = fmin(low, y); high = fmax(high, y);
            if (o->tag[i] == FT_CURVE_TAG_ON && o->tag[j] == FT_CURVE_TAG_ON)
                side = fmax(side, fabs(y - o->at[j].y));
        }
        /* The tallest contour gives the body without a detached accent. */
        if (high - low > top - bottom) { bottom = low; top = high; width = right - left; straight = side; }
        first = last + 1;
    }
    /* Leave long straight sides alone. Fade out the correction as a side approaches half the body height. */
    double height = top - bottom;
    if (straight * 2 >= height) return;
    double aspect = fmin(1, width / height), stem = 2 * straight / height;
    double middle = (top + bottom) / 2, correction = slant * .5 * aspect * aspect * (1 - stem * stem);
    first = 0;
    for (int n = 0; n < o->contours; n++) {
        int last = o->end[n];
        double low = HUGE_VAL, high = -HUGE_VAL;
        for (int i = first; i <= last; i++) { low = fmin(low, o->at[i].y); high = fmax(high, o->at[i].y); }
        if (high >= bottom && low <= top)
            for (int i = first; i <= last; i++) o->at[i].x -= lround((o->at[i].y - middle) * correction);
        first = last + 1;
    }
}
/* Metric rows can be shared by several accented letters. Only grade the original outline.
   Tabular figures have the same outlines as the normal digits except for the foot of the 1. */
static const struct ui_curve *ui_curve_for(PangoFont *font, PangoGlyph glyph, gunichar c, int tabular) {
    if (!ui.graded) return NULL;
    for (unsigned i = 0; i < G_N_ELEMENTS(ui_curves); i++) {
        if ((gunichar)ui_curves[i].letter != c) continue;
        if (tabular) return &ui_curves[i];
        hb_codepoint_t base;
        if (hb_font_get_nominal_glyph(pango_font_get_hb_font(font), c, &base) && base == glyph) return &ui_curves[i];
        break;
    }
    return NULL;
}
/* Grade the bundled face without changing its advances. The letter's box runs from -1 to 1 on each axis.
   A change of span moves both sides out, a change along the normal thickens the ink (including the inside
   of a bowl). Vary both from the middle to the ends and across the letter to fit shoulders and joins. */
static double curve_shift(const double c[12], double u, double v, double normal) {
    return c[0] + c[1] * u + c[2] * normal + (1 - u * u) * (c[3] * u + c[4] * normal)
        + v * (c[5] + c[6] * u + c[7] * normal) + c[8] * u * u
        + v * v * (c[9] + c[10] * u + c[11] * normal);
}
struct ui_normal { double x, y; };
static struct ui_normal left_normal(FT_Vector a, FT_Vector b) {
    double x = (double)a.y - b.y, y = (double)b.x - a.x, length = sqrt(x * x + y * y);
    return length ? (struct ui_normal){ x / length, y / length } : (struct ui_normal){ 0, 0 };
}
/* Align a side as a unit. At narrow joins (e.g. the waist of an 8), the
   short edge between two sides must not shrink past zero and fold back. */
static int same_side(const struct outline *o, const FT_Vector *by, int i, int j, int level) {
    FT_Vector a = o->at[i], b = o->at[j];
    FT_Pos step = level ? b.y - a.y : b.x - a.x;
    if (!step) return 1;
    if (o->tag[i] != FT_CURVE_TAG_ON || o->tag[j] != FT_CURVE_TAG_ON || (level ? a.x != b.x : a.y != b.y)) return 0;
    FT_Pos move = level ? by[j].y - by[i].y : by[j].x - by[i].x;
    return step > 0 ? step + move <= 0 : step + move >= 0;
}
/* Give a whole straight run one offset. Include tangent controls in the move,
   but measure the run at its on-curve points. The seam can fall inside a run. */
static void keep_straight(const struct outline *o, FT_Vector *by, int first, int last, int level) {
    int count = last - first + 1;
    if (count < 2) return;
    int start = first;
    while (start < last && same_side(o, by, start == first ? last : start - 1, start, level)) start++;
    for (int left = count; left > 0; ) {
        int end = start, prev, on = 0, n = 0;
        double sum = 0;
        do {
            if (o->tag[end] == FT_CURVE_TAG_ON) {
                sum += level ? by[end].y : by[end].x;
                on++;
            }
            prev = end;
            end = end == last ? first : end + 1;
            n++;
        } while (n < left && same_side(o, by, prev, end, level));
        if (on > 1) {
            FT_Pos offset = lround(sum / on);
            for (int i = start, j = 0; j < n; j++, i = i == last ? first : i + 1) {
                if (level) by[i].y = offset;
                else by[i].x = offset;
            }
        }
        start = end;
        left -= n;
    }
}
/* The outline callbacks turn implied quadratic joins into explicit points.
   Interpolate the two handles' offsets at smooth joins so the adjusted curves
   still meet along one tangent. Leave intentional corners alone. */
static void keep_tangents(const struct outline *o, FT_Vector *offset, int first, int last) {
    for (int i = first; i <= last; i++) {
        int a = i == first ? last : i - 1, b = i == last ? first : i + 1;
        if (o->tag[i] != FT_CURVE_TAG_ON || o->tag[a] != FT_CURVE_TAG_CONIC || o->tag[b] != FT_CURVE_TAG_CONIC) continue;
        double ax = o->at[i].x - o->at[a].x, ay = o->at[i].y - o->at[a].y;
        double bx = o->at[b].x - o->at[i].x, by = o->at[b].y - o->at[i].y;
        double dot = ax * bx + ay * by;
        /* The cross product divided by the dot product is the tangent of the turn. */
        if (dot <= 0 || fabs(ax * by - ay * bx) > .05 * dot) continue;
        /* Avoid changing a join that is already smooth at the drawing precision. */
        double u = ax + offset[i].x - offset[a].x, v = ay + offset[i].y - offset[a].y;
        double x = bx + offset[b].x - offset[i].x, y = by + offset[b].y - offset[i].y;
        if (fabs(u * y - v * x) < .04 * (u * x + v * y)) continue;
        double t = fabs(ax) + fabs(ay);
        t /= t + fabs(bx) + fabs(by);
        offset[i].x = lround(offset[a].x + t * (offset[b].x - offset[a].x));
        offset[i].y = lround(offset[a].y + t * (offset[b].y - offset[a].y));
    }
}
/* Regular to bold, fading to zero toward light and black. */
static double curve_gain(const double part[6]) {
    double black = part[2] + part[3], light = part[4] + part[5];
    return fmax(0, 1 - 3 * light) * fmin(1, 2 * (1 - black));
}
static void fit_curves(struct outline *o, const struct ui_curve *curve, double unit, const double part[6]) {
    double black = part[2] + part[3], gain = curve_gain(part);
    FT_Vector by[128];  /* The largest calibrated outline has 94 points. */
    if (gain <= 0 || unit <= 0 || o->points < 3 || (unsigned)o->points > G_N_ELEMENTS(by)) return;
    double display = part[1] + part[3] + part[5], bold = fmin(1, 2 * black), c[2][12];
    for (int d = 0; d < 2; d++) for (int i = 0; i < 12; i++) {
        double a = (1 - display) * curve->by[0][d][i] + display * curve->by[1][d][i];
        double b = (1 - display) * curve->by[2][d][i] + display * curve->by[3][d][i];
        c[d][i] = (a + bold * (b - a)) * gain / 8;
    }
    double x0 = o->at[0].x, x1 = x0, y0 = o->at[0].y, y1 = y0;
    for (int i = 1; i < o->points; i++) {
        x0 = fmin(x0, o->at[i].x); x1 = fmax(x1, o->at[i].x);
        y0 = fmin(y0, o->at[i].y); y1 = fmax(y1, o->at[i].y);
    }
    double width = fmax(1, x1 - x0), height = fmax(1, y1 - y0);
    for (int n = 0, first = 0; n < o->contours; first = o->end[n++] + 1) {
        int last = o->end[n];
        struct ui_normal before = left_normal(o->at[last], o->at[first]);
        for (int i = first; i <= last; i++) {
            FT_Vector p = o->at[i];
            struct ui_normal after = left_normal(p, o->at[i == last ? first : i + 1]);
            /* Offset both adjoining edges. Limit the miter at acute corners. */
            double nx = before.x + after.x, ny = before.y + after.y;
            double scale = 1 / fmax(1, nx * after.x + ny * after.y);
            double x = (2.0 * p.x - x0 - x1) / width, y = (2.0 * p.y - y0 - y1) / height;
            double dx = curve_shift(c[0], x, y, nx * scale), dy = curve_shift(c[1], y, x, ny * scale);
            by[i].x = lround(unit * CLAMP(dx, -StrokeReach, StrokeReach));
            by[i].y = lround(unit * CLAMP(dy, -StrokeReach, StrokeReach));
            before = after;
        }
        keep_straight(o, by, first, last, 0);
        keep_straight(o, by, first, last, 1);
        keep_tangents(o, by, first, last);
    }
    for (int i = 0; i < o->points; i++) {
        o->at[i].x += by[i].x;
        o->at[i].y += by[i].y;
    }
}
static void shear_outline(struct outline *o, double slant, int soften) {
    for (int i = 0; i < o->points; i++) o->at[i].x += lround(o->at[i].y * slant);
    if (soften) soften_italic(o, slant);
}
/* Only the numbered families in our collection, with the face index set in ui_faces_from. */
static int ui_outline_face(FcPattern *pattern, PangoGlyph glyph) {
    int index;
    FcChar8 *family;
    if (!have_ui_faces || !pattern || glyph >= ui.glyphs ||
        FcPatternGetInteger(pattern, FC_INDEX, 0, &index) != FcResultMatch ||
        FcPatternGetString(pattern, FC_FAMILY, 0, &family) != FcResultMatch) return -1;
    int k = index & 0xffff;
    if (k >= UIFaces) return -1;
    char name[32]; snprintf(name, sizeof name, "isim UI %d", k);
    return strcmp(name, (const char *)family) ? -1 : k;
}

static void fit_ui_outline(struct outline *o, FcPattern *pattern, PangoFont *font, PangoGlyph glyph, double slant) {
    if (!o->contours) return;
    int k = ui_outline_face(pattern, glyph);
    if (k < 0) {
        if (slant) shear_outline(o, slant, 0);
        return;
    }
    int row = ui.row[glyph];
    /* Rows -1 to -10 are the tabular digits. */
    gunichar c = row > 0 ? ui_advances[row - 1].c : row < 0 && row > UIOther ? '0' + (gunichar)(UITabular - row) : 0;
    double size = ui.faces[k].size, unit = font_points(font) * PANGO_SCALE / (2048 * ui_scale(size)), part[6];
    int plain = !slant && ui.faces[k].kind == UIText;
    int italic = slant && ui.faces[k].kind == UIItalic && g_unichar_isalnum(c);
    ui_designs(size, ui.faces[k].weight, italic ? UIItalic : UIText, part);
    /* Horizontal stroke positions and curve fitting only apply at the font's normal width. */
    int across = 0;
    if (plain || italic) {
        int wide, high;
        hb_font_get_scale(pango_font_get_hb_font(font), &wide, &high);
        across = wide > 0 && high > 0 && abs(wide - high) <= high / 500;
    }
    const struct ui_curve *curve = across ? ui_curve_for(font, glyph, c, row < 0) : NULL;
    int strokes = unit > 0 && (plain || (curve && curve_gain(part) > 0));
    /* Leave ungraded italics on the original path: align their ends on
       the sloped outline. Only the calibrated shapes use upright targets. */
    if (italic && !strokes) {
        shear_outline(o, slant, 1);
        ui_designs(size, ui.faces[k].weight, UIText, part);
        if (unit > 0) align_stems(o, g_unichar_islower(c), unit, size, part);
        return;
    }
    /* ui_write_face centres the shear on the lowercase body and splits any
       change in advance between the two bearings. Fit the unsheared strokes
       relative to the upright origin, then put the italic bearing back. */
    FT_Pos bearing = 0;
    if (italic && row > 0) {
        double centre = ui.faces[k].italic_shift, upright[6];
        ui_designs(size, ui.faces[k].weight, UIText, upright);
        for (int p = 0; p < 6; p++)
            centre += (part[p] * ui_advances[row - 1].italic[p] - upright[p] * ui_advances[row - 1].text[p]) / 2;
        bearing = lround(centre * unit);
        for (int i = 0; i < o->points; i++) o->at[i].x -= bearing;
    }
    if (strokes && across && row > 0) { fit_ends(o, c, unit, part); fit_dot(o, c, unit, part); }
    if (unit > 0 && g_unichar_isalnum(c)) {
        align_stems(o, g_unichar_islower(c), unit, size, part);
        if (strokes) {
            int stems = across && row > 0 && fit_strokes(o, ui_stems, G_N_ELEMENTS(ui_stems), 0, c, unit, part);
            if (!stems && c >= 'A' && c <= 'Z') trim_cap_stems(o, unit, part);
            fit_strokes(o, ui_bars, G_N_ELEMENTS(ui_bars), 1, c, unit, part);
            if (curve) fit_curves(o, curve, unit, part);
        }
    }
    if (bearing) for (int i = 0; i < o->points; i++) o->at[i].x += bearing;
    if (ui.faces[k].kind == UIRounded) {
        /* Use the capital I to measure the stroke at this weight. */
        hb_font_t *hb = pango_font_get_hb_font(font);
        hb_codepoint_t stem;
        hb_glyph_extents_t ink;
        if (hb_font_get_nominal_glyph(hb, 'I', &stem) && hb_font_get_glyph_extents(hb, stem, &ink))
            round_stems(o, ink.width);
    }
    if (slant) shear_outline(o, slant, italic);
}
/* Give the upright Times fallback fuller feet and shoulders at the same
   baseline. Move the middle bar up a little, leaving the round overshoot
   below the baseline alone. The bold face needs a slightly taller body
   than regular. Above it, bring tall ascenders closer to the cap line.
   The mapping is continuous and increasing, in ems before rasterization. */
static double serif_ink_y(double y, int weight) {
    if (y <= 0) return y;
    double shoulder = weight == 400 ? -.016 : -.003;
    double body = weight == 400 ? -.005 : .007;
    double top = weight == 400 ? -.024 : -.010;
    if (y < .04) return y * 1.25;
    if (y < .25) return y + .010;
    if (y < .43) return y + .010 + (shoulder - .010) * (y - .25) / .18;
    if (y < .48) return y + shoulder + (body - shoulder) * (y - .43) / .05;
    return y + body + (top - body) * fmin(1, (y - .48) / .25);
}
/* The outline of a glyph, fitted. em: the text's size; its font may be larger. */
static void letter_outline(struct outline *o, PangoFont *font, PangoGlyph glyph, const struct other_fit *fit, double em) {
    static hb_draw_funcs_t *draw;
    if (!draw) {
        draw = hb_draw_funcs_create();
        hb_draw_funcs_set_move_to_func(draw, outline_point, NULL, NULL); hb_draw_funcs_set_line_to_func(draw, outline_point, NULL, NULL);
        hb_draw_funcs_set_quadratic_to_func(draw, outline_conic, NULL, NULL); hb_draw_funcs_set_cubic_to_func(draw, outline_cubic, NULL, NULL);
        hb_draw_funcs_set_close_path_func(draw, outline_close, NULL, NULL);
        hb_draw_funcs_make_immutable(draw);
    }
    hb_font_t *hb = pango_font_get_hb_font(font);
    FcPattern *is = !fit && PANGO_IS_FC_FONT(font) ? pango_fc_font_get_pattern(PANGO_FC_FONT(font)) : NULL;
    FcMatrix *turn = NULL;
    double slant = 0;
    if (is && FcPatternGetMatrix(is, FC_MATRIX, 0, &turn) == FcResultMatch && turn->yy > 0)
        slant = turn->xy / turn->yy;
    o->points = o->contours = 0;
    /* Some Pango versions already shear the HarfBuzz outline. Undo that before
       rounding the control points and apply the requested slant exactly once. */
    o->unslant = slant ? hb_font_get_synthetic_slant(hb) : 0;
    hb_font_draw_glyph(hb, glyph, draw, o);
    if (!fit) {                                                  /* what fontconfig adds to a face that has no such style */
        FcBool bold = FcFalse;
        if (is && FcPatternGetBool(is, FC_EMBOLDEN, 0, &bold) == FcResultMatch && bold && o->contours) {
            FT_Outline thin = { .n_contours = (__typeof__(thin.n_contours))o->contours, .n_points = (__typeof__(thin.n_points))o->points, .points = o->at, .tags = (void *)o->tag, .contours = (void *)o->end };
            FT_Outline_Embolden(&thin, lround(font_points(font) * PANGO_SCALE / 24));
        }
        fit_ui_outline(o, is, font, glyph, slant);
        return;
    }
    FT_Outline whole = { .n_contours = (__typeof__(whole.n_contours))o->contours, .n_points = (__typeof__(whole.n_points))o->points, .points = o->at, .tags = (void *)o->tag, .contours = (void *)o->end };
    double side = fit->side * em * PANGO_SCALE, wide = fit->wide;
    if (fit->serif_weight && wide != 1) {
        /* Keep the centre and limit the added ink so that neighbouring
           stems stay apart. The closed round bowl has wider bearings
           than the shoulders and can use the full expansion. */
        double advance = hb_font_get_glyph_h_advance(pango_font_get_hb_font(font), glyph);
        if (advance > 0 && fit != &other_fits[OtherFaces + 1][SerifRound])
            wide = fmin(wide, 1 + .075 * em * PANGO_SCALE / advance);
        side += (1 - wide) * .5 * advance;
    }
    /* Loma draws first-level vowels and tone marks closer to the body
       than the UI face. Reduce their depth around the middle of the
       vowel band, leaving stacked tones and below-base marks alone. */
    int vowel = 0;
    if (fit->loma_vowel && o->points && !hb_font_get_glyph_h_advance(pango_font_get_hb_font(font), glyph)) {
        double bottom = o->at[0].y;
        for (int i = 1; i < o->points; i++) bottom = fmin(bottom, o->at[i].y);
        vowel = bottom > .5 * em * PANGO_SCALE && bottom < .7 * em * PANGO_SCALE;
    }
    /* A wide letter hits the expansion limit first. Compensate for the
       reduced stretch so its vertical stems keep the weight of its peers.
       The scaled Times stems are about .084 em in regular and .150 em in
       bold, which also supplies the semibold outlines. */
    double strength = fit->across;
    if (fit->serif_weight && wide < fit->wide)
        strength += (fit->wide - wide) * (fit->serif_weight == 400 ? .084 : .150);
    FT_Pos across = lround(strength / wide * em * PANGO_SCALE), up = lround(fit->up / fit->tall * em * PANGO_SCALE);
    if (o->contours && (across || up)) FT_Outline_EmboldenXY(&whole, across, up);
    for (int i = 0; i < o->points; i++) {                         /* it has grown to the right and up */
        o->at[i].x = lround(((double)o->at[i].x - across / 2.) * wide + side);
        double y = ((double)o->at[i].y - up / 2.) * fit->tall + fit->rise * em * PANGO_SCALE;
        if (fit->serif_weight && em > 0) y = serif_ink_y(y / (em * PANGO_SCALE), fit->serif_weight) * em * PANGO_SCALE;
        if (fit->middle) {
            double inset = fmin(y - fit->base * em * PANGO_SCALE, fit->body * em * PANGO_SCALE - y);
            if (inset > 0) y += inset * fit->middle;
        }
        if (fit->above && y > fit->body * em * PANGO_SCALE)
            y += (y - fit->body * em * PANGO_SCALE) * fit->above;
        else if (fit->below && y < 0) y *= 1 + fit->below;
        if (vowel) y += .2 * (fit->loma_vowel * em * PANGO_SCALE - y);
        o->at[i].y = lround(y);
    }
}
/* px: how many pixels a point has; part: how far the pen is between two of them. */
static struct mask *letter_mask(PangoFont *font, PangoGlyph glyph, const struct other_fit *fit, double em, double px, double part) {
    static const FT_Outline_Funcs path = { edges_move, edges_line, edges_conic, edges_cubic, 0, 0 };
    struct outline o = { 0 };
    if (font == ink_grade.nominal && !fit) {
        hb_position_t advance = hb_font_get_glyph_h_advance(pango_font_get_hb_font(font), glyph);
        font = ink_grade.strong;
        hb_position_t wider = hb_font_get_glyph_h_advance(pango_font_get_hb_font(font), glyph);
        part += (advance - wider) * (.5 * px / PANGO_SCALE);
    }
    letter_outline(&o, font, glyph, fit, em);
    FT_Outline whole = { .n_contours = (__typeof__(whole.n_contours))o.contours, .n_points = (__typeof__(whole.n_points))o.points, .points = o.at, .tags = (void *)o.tag, .contours = (void *)o.end };
    struct edges e = { .all = g_array_sized_new(FALSE, FALSE, sizeof(struct edge), 32), .xx = px / PANGO_SCALE, .yy = px / PANGO_SCALE, .dx = part };
    if (o.contours) FT_Outline_Decompose(&whole, &path, &e);
    edge_to(&e, e.startx, e.starty);
    struct mask *m = edges_mask(&e);
    g_array_free(e.all, TRUE);
    outline_free(&o);
    return m;
}
/* show_letters borrows masks until its second pass. Evict only between runs. */
static GHashTable *font_masks(PangoFont *font) {
    static GQuark normal, graded;
    if (!normal) normal = g_quark_from_static_string("isim-masks");
    if (!graded) graded = g_quark_from_static_string("isim-graded-masks");
    GQuark kept = font == ink_grade.nominal ? graded : normal;
    GHashTable *all = g_object_get_qdata(G_OBJECT(font), kept);
    if (!all) g_object_set_qdata_full(G_OBJECT(font), kept, all = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free), (GDestroyNotify)g_hash_table_unref);
    if (g_hash_table_size(all) > 4000) g_hash_table_remove_all(all);
    return all;
}
static const struct mask *kept_mask(GHashTable *all, PangoFont *font, PangoGlyph glyph, const struct other_fit *fit, int part, unsigned style) {
    /* The style packs a fit index into ten bits, followed by an optional
       2.14 fixed-point adjustment for the optical size. */
    G_STATIC_ASSERT(G_N_ELEMENTS(other_fits) * G_N_ELEMENTS(other_fits[0]) <= (1 << 10));
    gint64 key = (gint64)glyph | (gint64)part << 32 | (gint64)style << 36;
    const struct mask *m = g_hash_table_lookup(all, &key);
    if (m) return m;
    m = letter_mask(font, glyph, fit, fit ? font_points(font) / fit->scale : 0, px_scale, part / 4.);
    gint64 *own = g_new(gint64, 1); *own = key;
    g_hash_table_insert(all, own, (gpointer)m);
    return m;
}
/* Adds a glyph's mask, its pen at x and the baseline at y, to an image; what overlaps adds up. */
static void add_mask(unsigned char *to, int stride, int w, int h, const struct mask *m, int x, int y) {
    x += m->x; y += m->y;
    int from = MAX(0, -x), n = MIN(m->w, w - x) - from;
    for (int j = MAX(0, -y); n > 0 && j < m->h && y + j < h; j++) {
        unsigned char *restrict row = to + (ptrdiff_t)(y + j) * stride + x + from;
        const unsigned char *restrict px = m->px + (size_t)j * (size_t)m->w + from;
        for (int i = 0; i < n; i++) { unsigned sum = (unsigned)row[i] + px[i]; row[i] = (unsigned char)(sum > 255 ? 255 : sum); }
    }
}
/* How thick the strokes of a line of text are: the middle one of all the stretches of ink across it, and of those up it. */
static void stroke_width(PangoLayout *l, double em, double width[2]) {
    enum { Em = 96 };
    PangoRectangle ink; pango_layout_get_extents(l, &ink, NULL);
    double k = Em / em, pen = 2 - ink.x * k / PANGO_SCALE, base = 2 - (ink.y - pango_layout_get_baseline(l)) * k / PANGO_SCALE;
    int w = (int)ceil(ink.width * k / PANGO_SCALE) + 5, h = (int)ceil(ink.height * k / PANGO_SCALE) + 5;
    width[0] = width[1] = 0;
    if (w < 6 || h < 6 || w > 32 * Em || h > 4 * Em) return;
    unsigned char *px = g_malloc0((size_t)w * (size_t)h);
    for (GSList *r = pango_layout_get_line_readonly(l, 0)->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        for (int i = 0; i < run->glyphs->num_glyphs; i++) {
            const PangoGlyphInfo *g = &run->glyphs->glyphs[i];
            double x = pen + g->geometry.x_offset * k / PANGO_SCALE, y = base + g->geometry.y_offset * k / PANGO_SCALE;
            struct mask *m = g->glyph == PANGO_GLYPH_EMPTY ? NULL : letter_mask(run->item->analysis.font, g->glyph, NULL, 0, k, x - floor(x));
            if (m) add_mask(px, w, w, h, m, (int)floor(x), (int)lround(y));
            g_free(m);
            pen += g->geometry.width * k / PANGO_SCALE;
        }
    }
    float *seen = g_new(float, (size_t)w * (size_t)h);
    for (int up = 0; up < 2; up++) {
        int n = 0;
        for (int i = 0; i < (up ? w : h); i++) {
            double sum = 0;
            for (int j = 0; j < (up ? h : w); j++) {              /* both end with an empty pixel */
                int v = up ? px[j * w + i] : px[i * w + j];
                if (v > 12) sum += v / 255.;
                else if (sum > 0) { seen[n++] = (float)sum; sum = 0; }
            }
        }
        if (n) { qsort(seen, (size_t)n, sizeof *seen, by_value); width[up] = seen[n / 2] / Em; }
    }
    g_free(seen); g_free(px);
}
static PangoLayout *sample_layout(const char *text, const char *family, int weight, double em) {
    PangoLayout *l = pango_layout_new(optical_ctx);              /* the one with exact advances */
    PangoFontDescription *fd = pango_font_description_new();
    pango_font_description_set_family(fd, family);
    pango_font_description_set_absolute_size(fd, em * PANGO_SCALE);
    pango_font_description_set_weight(fd, (PangoWeight)weight);
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);
    pango_layout_set_text(l, text, -1);
    return l;
}
/* an attribute that names a fit, and so how the run is drawn */
static PangoAttribute *fit_copy(const PangoAttribute *a) { return g_memdup2(a, sizeof(PangoAttrInt)); }
static void fit_free(PangoAttribute *a) { g_free(a); }
static gboolean fit_equal(const PangoAttribute *a, const PangoAttribute *b) { return ((const PangoAttrInt *)a)->value == ((const PangoAttrInt *)b)->value; }
static PangoAttrClass fit_class = { 0, fit_copy, fit_free, fit_equal };
static PangoAttrClass inset_class = { 0, fit_copy, fit_free, fit_equal };
/* Use the same cascade for measuring the fallback and shaping the label.
   Prefer faces with full-width kana and ideographs on a common grid, and
   a Hebrew sans with a similar x-height. Keep the Arabic and Devanagari
   joins and marks in a single family, and prefer looped Thai consonants.
   Pango still fills coverage gaps. */
static const char arabic_family[] = "DejaVu Sans,FreeSerif," SYSTEM_SANS;
static const char kana_family[] = "Noto Sans CJK JP,Source Han Sans JP,IPAGothic,Droid Sans Fallback," SYSTEM_SANS;
static const char *const other_families[OtherFaces] = {
    [Emoji] = "emoji",
    [Ideographs] = "Noto Sans CJK,Source Han Sans,Droid Sans Fallback,IPAGothic," SYSTEM_SANS,
    [Kana] = kana_family, [WideStop] = kana_family,
    [Arabic] = arabic_family, [ArabicReh] = arabic_family,
    [ArabicDigit] = arabic_family, [ArabicNarrow] = arabic_family,
    [Devanagari] = "FreeSans," SYSTEM_SANS,
    [Thai] = "Noto Sans Thai Looped,Loma,Noto Sans Thai," SYSTEM_SANS,
    [Hebrew] = "Noto Sans Hebrew,FreeSans,Liberation Sans," SYSTEM_SANS,
};
static int rtl_fit(enum other_face face) {
    return face == Arabic || face == ArabicReh || face == Hebrew || face == ArabicDigit || face == ArabicNarrow;
}
/* Ascenders and marks need not have the proportions of the body. Fit the
   extra space to an independent glyph in the same face. Skip missing glyphs
   and marks positioned relative to their bases instead of the baseline. */
static double script_extension(PangoFont *font, const struct other_fit *fit, gunichar probe, double start, double target) {
    hb_font_t *hb = pango_font_get_hb_font(font);
    hb_glyph_extents_t ext;
    hb_codepoint_t glyph;
    double em = font_points(font) * PANGO_SCALE;
    if (!(em > 0) || !hb_font_get_nominal_glyph(hb, probe, &glyph) || !hb_font_get_glyph_extents(hb, glyph, &ext)) return 0;
    double y = ext.y_bearing + (target < 0 ? (double)ext.height : 0);
    double end = y * fit->scale * fit->tall / em + fit->rise + (target < 0 ? -.5 : .5) * fit->up;
    if (target < 0 ? end > -.1 : end < start + .1) return 0;
    return CLAMP((target - end) / (end - start), -.2, .35);
}
/* Measure a terminal in the same face as the whole-script sample.
   Normalize both by the sample advance, before the weight adjustment. */
static double arabic_terminal(PangoLayout *sample, const char *text, int advance) {
    int width;
    pango_layout_set_text(sample, text, -1);
    pango_layout_get_size(sample, &width, NULL);
    if (pango_layout_get_unknown_glyphs_count(sample)) return 0;
    return other_faces[Arabic].advance * width / advance;
}
static const struct other_fit *other_fit(enum other_face face, int weight, int *index) {
    static const struct other_fit as_is = { .scale = 1, .wide = 1, .tall = 1 };
    int at = MIN(MAX(weight / 100, 1), 9);
    struct other_fit *fit = &other_fits[face][at];
    *index = 0;
    if (!other_faces[face].sample) return &as_is;
    if (!fit->scale) {
        enum { Em = 100 };
        *fit = as_is;
        __auto_type is = &other_faces[face];
        const char *family = other_families[face] ? other_families[face] : SYSTEM_SANS;
        int source = weight;
        PangoLayout *l = sample_layout(is->sample, family, source, Em);
        PangoRectangle ink;
        int advance;
        pango_layout_get_size(l, &advance, NULL);
        /* A missing intermediate weight often resolves to bold, with a
           much wider advance. Compressing that face pinches the counters
           and changes the relative widths of joined forms. In that case
           start from the regular outlines and add the weight below. */
        if ((rtl_fit(face) || face == Thai) && weight > 400 && weight < 700) {
            PangoLayout *normal = sample_layout(is->sample, family, 400, Em);
            int width;
            pango_layout_get_size(normal, &width, NULL);
            int replace = advance > 1.1 * width;
            if (face == Thai) {
                /* Thai's total advance can be unchanged even when the
                   bold face redistributes width between letters. Keep
                   real intermediate weights where available. */
                GSList *runs = pango_layout_get_line_readonly(l, 0)->runs;
                PangoFont *font = runs ? ((PangoGlyphItem *)runs->data)->item->analysis.font : NULL;
                if (font) {
                    PangoFontDescription *desc = pango_font_describe(font);
                    replace = pango_font_description_get_weight(desc) >= PANGO_WEIGHT_BOLD;
                    pango_font_description_free(desc);
                }
            }
            if (width > 0 && replace && !pango_layout_get_unknown_glyphs_count(normal)) {
                source = 400;
                g_object_unref(l);
                l = normal;
                advance = width;
            } else g_object_unref(normal);
        }
        double scale = is->advance * Em * PANGO_SCALE / MAX(1, advance);
        /* These fallback samples describe regular text. Give the wider stems
           of heavier designs some room before fitting the ink. Otherwise
           scaling bold outlines to the regular advance compresses them. */
        double heavy = 0;
        /* The system family's weight lookup can return regular stems for
           every request. Apply the requested weight to square cells too,
           keeping their advances fixed. */
        if (weight > 400 && (rtl_fit(face) || is->right > 0)) {
            double part[6];
            ui_designs(17, weight, UIText, part);
            heavy = part[2];     /* share of the black design in the text face */
            if (rtl_fit(face)) {
                double extra = face == ArabicDigit || face == ArabicNarrow ? .25 : .1;
                if (source != weight && face == Arabic) extra = .16;
                if (source != weight && face == Hebrew) extra = .11;
                scale *= 1 + extra * heavy;
            }
        }
        double semibold = CLAMP((at - 4) / 2., 0., 1.5);
        if (face == Devanagari) scale *= 1 + .08 * semibold;
        int whole = pango_layout_get_unknown_glyphs_count(l) == 0 && scale > (face == ArabicNarrow ? .4 : .5) && scale < 2;
        if (whole && face == Arabic && scale < 1 && advance > 0) {
            fit->dal = arabic_terminal(l, "\u062f", advance);
            fit->hah = arabic_terminal(l, "\u062d", advance);
            fit->yeh = arabic_terminal(l, "\u200d\u064a", advance);  /* ZWJ requests the final form */
        }
        g_object_unref(l);
        if (whole) {
            fit->scale = scale;
            fit->use_regular = source != weight;
        }
        if (whole && is->box) {
            /* The system sans may choose the same outlines for regular
               and semibold. Use the measured stroke growth of the two
               scripts with a known semibold design. */
            double own[2], up = is->up, across = is->across;
            if (face == Devanagari) {
                across += .034 * semibold;
                up += .022 * semibold;
            } else if (face == Thai) {
                /* Even expansion of regular outlines closes small loops
                   sooner than a drawn heavy design. Leave their counters open. */
                across += (fit->use_regular ? .021 : .025) * semibold;
                up += (fit->use_regular ? .012 : .025) * semibold;
            } else {
                double system[2][2];
                for (int k = 0; k < 2; k++) {
                    l = sample_layout("l", SYSTEM_SANS, k ? weight : 400, Em); stroke_width(l, Em, system[k]); g_object_unref(l);
                }
                double heavier = system[0][0] > 0 ? fmin(1.5, fmax(.4, system[1][0] / system[0][0])) : 1;
                if (heavy > 0) heavier = fmax(heavier, 1 + fmin(.5, heavy));
                up *= heavier;
                across *= heavier;
            }
            l = sample_layout(is->box, family, source, Em);
            pango_layout_get_extents(l, &ink, NULL);
            GSList *runs = pango_layout_get_line_readonly(l, 0)->runs;
            const PangoGlyphItem *first = runs ? runs->data : NULL;
            /* The vertical AA vowel sign measures the space from the
               rightmost stem to the end of the headline. Move the whole
               run together, preserving joins and mark attachments. */
            if (face == Devanagari && first) {
                hb_codepoint_t aa;
                hb_font_t *hb = pango_font_get_hb_font(first->item->analysis.font);
                if (hb_font_get_nominal_glyph(hb, 0x093e, &aa)) {
                    double half = hb_font_get_glyph_h_advance(hb, aa) * scale / (2 * Em * PANGO_SCALE);
                    if (half > 0) fit->side = CLAMP(half - .14, -.04, .04);
                }
            }
            double left = 0, right = 0;
            for (GSList *r = runs; r && is->right > 0; r = r->next) {
                const PangoGlyphItem *run = r->data;
                for (int i = 0; i < run->glyphs->num_glyphs; i++) {
                    PangoRectangle letter; pango_font_get_glyph_extents(run->item->analysis.font, run->glyphs->glyphs[i].glyph, &letter, NULL);
                    double part = scale / (Em * PANGO_SCALE) / (double)g_utf8_strlen(is->box, -1);
                    left += letter.x * part; right += (letter.x + letter.width) * part;
                }
            }
            double top = (pango_layout_get_baseline(l) - ink.y) * scale / (Em * PANGO_SCALE), bottom = top - ink.height * scale / (Em * PANGO_SCALE);
            PangoLayout *sample = sample_layout(is->sample, family, source, Em);
            stroke_width(sample, Em, own);
            g_object_unref(sample);
            double thick = own[1] * scale, stem = own[0] * scale;
            if ((face == ArabicDigit || face == ArabicNarrow) && top - bottom > .2) {
                /* Restore figure height independently of the cell width.
                   The near-vertical one has no crossbar to measure. */
                fit->tall = CLAMP((is->top - is->bottom) / (top - bottom), .75, 2.5);
                fit->rise = is->bottom - bottom * fit->tall;
                /* Condense the side bearings more than the ink. */
                if (face == ArabicNarrow && scale < 1) {
                    fit->wide = fmin(1.5, 1 / scale);
                    double cell = advance * scale / (2 * Em * PANGO_SCALE);
                    fit->side = .5 * cell * (1 - fit->wide);
                }
                fit->across = CLAMP(across - stem * fit->wide, -.02, .06);
            } else if (own[0] > 0 && own[1] > 0 && top - bottom > 2 * thick) {
                /* The lateral bounds describe a regular skeleton. Let bold
                   strokes grow out from it in both dimensions, keeping
                   counters open and the outer strokes in place. */
                double tall = (is->top - is->bottom - (is->right > 0 ? is->up : up)) / (top - bottom - thick);
                /* Arabic can have particularly different proportions in
                   serif fallbacks and in the detached reh forms. */
                fit->tall = (face == Arabic || face == ArabicReh) ? CLAMP(tall, 2 / 3., 1.5) : fmin(1.2, fmax(.85, tall));
                fit->up = fmin(.06, fmax(-.02, up - thick * fit->tall));
                if (right - left > 2 * stem) {
                    fit->wide = fmin(1.1, fmax(.9, (is->right - is->left - is->across) / (right - left - stem)));
                    fit->side = fmin(.1, fmax(-.1, (is->left + is->right - (left + right) * fit->wide) / 2));
                }
                fit->across = fmin(.06, fmax(-.02, across - stem * fit->wide));
                /* Emboldening a pointed alef can extend its tips much
                   farther than the nominal increase. Measure the overshoot
                   once per weight, allowing a rounded pixel at each end. */
                if (face == Arabic && fit->up > 0 && first && first->glyphs->num_glyphs == 1) {
                    struct mask *m = letter_mask(first->item->analysis.font, first->glyphs->glyphs[0].glyph, fit, Em / scale, scale, 0);
                    double excess = (m->h - 2.) / Em - (is->top - is->bottom);
                    if (excess > 0) fit->tall = fmax(2 / 3., fit->tall - excess / (top - bottom));
                    g_free(m);
                }
                fit->rise = fmin(.2, fmax(-.2, (is->top + is->bottom - (top + bottom) * fit->tall) / 2));
                if (first && (face == Hebrew || face == Thai || face == Devanagari || face == Arabic)) {
                    PangoFont *font = first->item->analysis.font;
                    fit->body = is->top;
                    if (face == Arabic) {
                        fit->base = is->bottom;
                        fit->middle = script_extension(font, fit, 0x0647, fit->base, .42);  /* heh */
                    } else if (face == Hebrew) {
                        fit->above = script_extension(font, fit, 0x05dc, fit->body, .784);  /* lamed */
                        fit->below = script_extension(font, fit, 0x05b8, 0, -.23);          /* qamats */
                    } else if (face == Thai) {
                        PangoFontDescription *desc = pango_font_describe(font);
                        if (!g_strcmp0(pango_font_description_get_family(desc), "Loma")) fit->loma_vowel = .75;
                        pango_font_description_free(desc);
                        fit->above = script_extension(font, fit, 0x0e35, fit->body, .895);  /* sara ii */
                    } else {
                        fit->above = script_extension(font, fit, 0x0908, fit->body, .87);   /* long i */
                        fit->below = script_extension(font, fit, 0x0941, 0, -.30);          /* vowel sign u */
                    }
                }
            }
            g_object_unref(l);
        }
    }
    if (other_faces[face].box) *index = face * 10 + at;
    return fit;
}
static void add_int_attr(PangoAttrList *al, PangoAttrClass *kind, int value, int from, int end) {
    PangoAttrInt *attr = g_new0(PangoAttrInt, 1);
    pango_attribute_init(&attr->attr, kind);
    attr->value = value;
    add_text_attr(al, &attr->attr, from, end);
}
static void add_fit(PangoAttrList *al, int value, int from, int end) {
    if (!fit_class.type) fit_class.type = pango_attr_type_register("isim-fit");
    add_int_attr(al, &fit_class, value, from, end);
}
static const PangoAttrInt *item_attr(const PangoItem *item, PangoAttrType type) {
    if (type) for (GSList *a = item->analysis.extra_attrs; a; a = a->next)
        if (((PangoAttribute *)a->data)->klass->type == type) return a->data;
    return NULL;
}
static int item_int(const PangoItem *item, PangoAttrType type) {
    const PangoAttrInt *attr = item_attr(item, type);
    return attr ? attr->value : 0;
}
static int item_fit(const PangoItem *item) { return item_int(item, fit_class.type); }
static const struct other_fit *run_fit(const PangoGlyphItem *run) {
    int i = item_fit(run->item);
    return i ? &other_fits[i / 10][i % 10] : NULL;
}
/* Whitespace, punctuation, digits, ZWNJ and common right-joining
   letters. Let the shaper handle anything uncertain as one run. */
static int arabic_join_break(gunichar c) {
    return g_unichar_isspace(c) || g_unichar_ispunct(c) || g_unichar_isdigit(c) || c == 0x200c ||
           (c >= 0x0621 && c <= 0x0625) || c == 0x0627 || c == 0x0629 || (c >= 0x062f && c <= 0x0632) ||
           c == 0x0648 || (c >= 0x0671 && c <= 0x0677) || (c >= 0x0688 && c <= 0x0699);
}
/* Wide faces give more space to the returning tail of final yeh and
   less to isolated dal and hah. Estimate the difference in ems, then
   scale the run as a unit to preserve joins, ligatures and mark anchors.
   The targets approximate the regular face in ems. Keep the existing
   fit for short joins and explicit elongation. */
static double arabic_run_growth(const char *p, const char *end, const struct other_fit *fit, double growth) {
    int joins = 0, medial = 0, letters = 0, connected = 0;
    gunichar last = 0;
    double extra = 0;
    for (; p < end; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_ismark(c)) continue;
        if (c == 0x200d || c == 0x0640) return growth;
        last = c;
        if (!g_unichar_isalpha(c) || c == 0x0621) { joins = 0; continue; }
        connected = joins > 0;
        if (joins >= 2) medial = 1;
        if (!connected && (c == 0x062f || c == 0x0630) && fit->dal) extra += .50 - fit->dal * growth;
        joins = arabic_join_break(c) ? 0 : joins + 1;
        letters++;
    }
    if (!medial) return growth * .985;
    if (!connected && last >= 0x062c && last <= 0x062e && fit->hah) extra += .75 - fit->hah * growth;
    if (connected && (last == 0x0649 || last == 0x064a || last == 0x06cc) && fit->yeh) extra += .69 - fit->yeh * growth;
    if (!extra) return growth;
    double mean = other_faces[Arabic].advance / g_utf8_strlen(other_faces[Arabic].sample, -1);
    /* Stay within the vertical restoration range in show_letters. */
    return CLAMP(growth + extra / (mean * letters), .91, 1.09);
}
/* In isolation the reh group has a short sweeping descender. It needs
   less width for its height than the rest of the Arabic alphabet. Only
   switch after a definite break in joining, never inside a connected word. */
static int isolated_reh(const char *text, const char *p) {
    gunichar c = g_utf8_get_char(p);
    if (c != 0x0631 && c != 0x0632 && !(c >= 0x0691 && c <= 0x0699)) return 0;
    while (p > text) {
        p = g_utf8_prev_char(p);
        c = g_utf8_get_char(p);
        if (g_unichar_ismark(c)) continue;
        return arabic_join_break(c);
    }
    return 1;
}
/* Font fallback runs before HarfBuzz composes modern Hangul. A font
   may have the whole syllable but none of its individual jamo, so choosing
   a face per character can split a single cell across three fonts. Use
   the composed character only for font selection. Keep the original bytes
   and cluster offsets for shaping, wrapping and hit testing. */
static PangoFont *hangul_font(PangoFontset **fonts, const PangoFontDescription *fd, const char *p,
                              const char *end, const char **covered) {
    gunichar c = g_utf8_get_char(p), composed;
    const char *second = g_utf8_next_char(p);
    p = second;
    while (p < end && g_unichar_compose(c, g_utf8_get_char(p), &composed)) {
        c = composed;
        p = g_utf8_next_char(p);
    }
    if (p == second || g_unichar_get_script(c) != G_UNICODE_SCRIPT_HANGUL) return NULL;
    if (!*fonts) *fonts = pango_context_load_fontset(optical_ctx, fd, pango_script_get_sample_language(PANGO_SCRIPT_HANGUL));
    PangoFont *font = *fonts ? pango_fontset_get_font(*fonts, c) : NULL;
    if (!font) return NULL;
    if (!pango_font_has_char(font, c)) { g_object_unref(font); return NULL; }
    /* Tone marks must reach the same shaper for reordering. Stop before
       a mark this face can't draw, and leave archaic jamo sequences alone. */
    for (; p < end; p = g_utf8_next_char(p)) {
        gunichar mark = g_utf8_get_char(p);
        if (!g_unichar_ismark(mark)) { g_object_unref(font); return NULL; }
        if (!pango_font_has_char(font, mark)) break;
    }
    *covered = p;
    return font;
}
/* A face can have a letter with an accent but no standalone glyph
   for the combining mark. Let HarfBuzz compose it before font fallback
   splits the cluster. Include the neighbouring covered text so that
   the fallback attribute does not break kerning on either side. */
static void compose_system_letters(PangoAttrList *al, const char *text, int from, int end, const PangoFontDescription *fd) {
    PangoFont *font = pango_context_load_font(optical_ctx, fd);
    if (!font) return;
    int needed = 0;
    for (const char *p = text + from; p < text + end; ) {
        gunichar c = g_utf8_get_char(p);
        const char *next = g_utf8_next_char(p);
        if (!pango_font_has_char(font, c)) {
            if (needed) add_text_attr(al, pango_attr_fallback_new(FALSE), from, (int)(p - text));
            from = (int)(next - text);
            needed = 0;
        } else if (g_unichar_isalpha(c)) {
            while (next < text + end) {
                gunichar mark = g_utf8_get_char(next), composed;
                if (!g_unichar_ismark(mark) || !g_unichar_compose(c, mark, &composed) || !pango_font_has_char(font, composed)) break;
                if (!pango_font_has_char(font, mark)) needed = 1;
                c = composed;
                next = g_utf8_next_char(next);
            }
        }
        p = next;
    }
    if (needed) add_text_attr(al, pango_attr_fallback_new(FALSE), from, end);
    g_object_unref(font);
}
/* A word attribute creates breaks at its own boundaries. Avoid
   inserting one on either side of nonbreaking glue and word joiners. */
static int joins_words(const char *p) {
    GUnicodeBreakType type = g_unichar_break_type(g_utf8_get_char(p));
    return type == G_UNICODE_BREAK_NON_BREAKING_GLUE || type == G_UNICODE_BREAK_WORD_JOINER;
}
/* Text that the system face has no glyphs for: other faces have other proportions, but a line of system text is as tall as any
   other on iOS. face: how large the system face is drawn. */
static void other_scripts(PangoAttrList *al, const char *text, int start, int end, double size, double face, int weight, int tabular,
                          const PangoLogAttr *breaks, const PangoFontDescription *fd, const char *ordinary_axes) {
    PangoFontset *fonts = NULL;
    PangoFont *pinned = NULL;
    const char *pin_end = NULL;
    int index = 0, from = start, marks = 0, korean = -1, korean_start = 0;
    PangoScriptIter *scripts = pango_script_iter_new(text + start, end - start);
    PangoScript script; const char *limit;
    pango_script_iter_get_range(scripts, NULL, &limit, &script);
    enum other_face was = SystemFace;
    double run_width = 1;
    for (int at = start; ; ) {
        int next = at;
        enum other_face is = SystemFace;
        int cluster = index;
        double cluster_width = 1;
        PangoFont *font = NULL;
        const char *covered = NULL;
        if (at < end) {
            while (text + at >= limit && pango_script_iter_next(scripts)) pango_script_iter_get_range(scripts, NULL, &limit, &script);
            do { next = (int)(g_utf8_next_char(text + next) - text); } while (!breaks[++index].is_cursor_position && next < end);
            is = other_face(script, text + at, text + next);
            if (is == Thai) {
                /* Loma's kho khai / kho khuat and short sara a are
                   broader than in the UI face, wo waen less so. Scale
                   whole clusters so vowels stay with their consonant. */
                int fitted;
                if (other_fit(Thai, weight, &fitted)->loma_vowel) {
                    gunichar c = g_utf8_get_char(text + at);
                    if (c == 0x0e02 || c == 0x0e03 || c == 0x0e30) cluster_width = .85;
                    else if (c == 0x0e27) cluster_width = .93;
                }
            }
            if (is == OtherScript && text_symbol(text + at, text + next)) {
                add_text_attr(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)), at, next);
                is = SystemFace;
            }
            if (is == Arabic) {
                gunichar c = g_utf8_get_char(text + at);
                if (arabic_digit(c)) is = !tabular && c <= 0x0661 ? ArabicNarrow : ArabicDigit;
                else if (isolated_reh(text, text + at)) is = ArabicReh;
            }
            if (is == Syllables) font = hangul_font(&fonts, fd, text + at, text + next, &covered);
        }
        /* Korean wraps at spaces first, unlike Chinese and Japanese.
           Mark syllable sequences as words, preserving character breaks
           for words wider than the line and explicit character wrapping. */
        if (is == Syllables && g_unichar_get_script(g_utf8_get_char(text + at)) == G_UNICODE_SCRIPT_HANGUL) {
            if (korean < 0) {
                korean = at;
                /* A word attribute forces a break even after an opening quote
                   or a marked no-break space. Require the original boundary.
                   A style span starting mid-label lacks its left context. */
                korean_start = !at || (at > start && breaks[cluster].is_line_break);
            }
        } else if (korean >= 0) {
            if (korean_start && text + at > g_utf8_next_char(text + korean) && !joins_words(text + at) &&
                (!korean || !joins_words(g_utf8_prev_char(text + korean))))
                add_text_attr(al, pango_attr_word_new(), korean, at);
            korean = -1;
        }
        if (is != was || cluster_width != run_width || font != pinned || (pinned && pin_end != text + at) || at == end) {
            if (was == SystemFace && marks) compose_system_letters(al, text, from, at, fd);
            marks = 0;
            if (was != SystemFace) {
                int fitted;
                if (ordinary_axes) {
                    /* A replacement script face has its own proportions. Preserve the other axes. */
                    PangoFontDescription *ordinary = pango_font_description_new();
                    pango_font_description_set_variations(ordinary, ordinary_axes);
                    pango_font_description_set_stretch(ordinary, PANGO_STRETCH_NORMAL);
                    add_text_attr(al, pango_attr_font_desc_new(ordinary), from, at);
                    pango_font_description_free(ordinary);
                }
                const struct other_fit *metrics = other_fit(was, weight, &fitted);
                if (metrics->use_regular) add_text_attr(al, pango_attr_weight_new(PANGO_WEIGHT_NORMAL), from, at);
                if (pinned) {
                    PangoFontDescription *desc = pango_font_describe(pinned);
                    int until = (int)(pin_end - text);
                    add_text_attr(al, pango_attr_family_new(pango_font_description_get_family(desc)), from, until);
                    add_text_attr(al, pango_attr_fallback_new(FALSE), from, until);
                    pango_font_description_free(desc);
                } else if (other_families[was]) add_text_attr(al, pango_attr_family_new(other_families[was]), from, at);
                double growth = was == Emoji ? emoji_growth(size) : run_width;
                /* The measured regular Devanagari advances widen by 4.4%
                   at body size and 6.8% at caption size. They reach the
                   unscaled fallback advance at 23 pt, earlier than Latin.
                   Keep conjuncts intact and heavy weights on their own fit. */
                if (was == Devanagari) {
                    double regular = CLAMP((600 - weight) / 200., 0, 1);
                    double caption = CLAMP((17 - size) / 4, 0, 1);
                    double body = fmax(0, 1 - ui_display(size) / ui_display(23));
                    growth += regular * (.044 * body + .024 * caption);
                }
                if (was == Arabic || was == ArabicReh) {
                    int wide = was == Arabic && metrics->scale < 1;
                    growth = arabic_growth(size, wide);
                    if (wide) growth = arabic_run_growth(text + from, text + at, metrics, growth);
                }
                double grow = metrics->scale * growth / face;
                if (was != OtherScript && fabs(grow - 1) > .001) add_text_attr(al, pango_attr_scale_new(grow), from, at);
                if (fitted) add_fit(al, fitted, from, at);
                add_text_attr(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)), from, at);
            }
            from = at; was = is; run_width = cluster_width;
        }
        if (pinned) g_object_unref(pinned);
        pinned = font; pin_end = covered;
        if (at == end) break;
        if (is == SystemFace && g_utf8_next_char(text + at) < text + next &&
            g_unichar_isalpha(g_utf8_get_char(text + at))) marks = 1;
        at = next;
    }
    pango_script_iter_free(scripts);
    if (fonts) g_object_unref(fonts);
}
/* Whether a line has nothing else than system text at that size. Pango puts the height of a run around the middle of its own face,
   which for another one is a little higher or lower and makes the line that much taller, more so for the emoji of small text. */
static int system_line(int height, double size) { double more = height / (double)PANGO_SCALE - 2444 / 2048. * size; return more > -.05 && more < fmax(.05, (.08 + .02 * fmax(0, 21 - size)) * size); }
/* The identity of the shape copy function distinguishes an isolated
   colour glyph from an attachment embedded by TextKit. */
static gpointer ref_emoji_cell(gconstpointer data) { return g_object_ref((PangoLayout *)data); }
/* Whether other_scripts gave a run of the line the height of system text at that size. A raised or lowered run makes a line
   taller on iOS too, so a line with one keeps its own metrics. */
static int fitted_line(PangoLayoutIter *it, double size) {
    int fitted = 0;
    for (GSList *r = pango_layout_iter_get_line_readonly(it)->runs; r; r = r->next)
        for (GSList *a = ((PangoGlyphItem *)r->data)->item->analysis.extra_attrs; a; a = a->next) {
            PangoAttribute *attr = a->data;
            switch ((int)attr->klass->type) {
            case PANGO_ATTR_RISE: if (((PangoAttrInt *)attr)->value) return 0; break;
            case PANGO_ATTR_SHAPE: if (((PangoAttrShape *)attr)->copy_func != ref_emoji_cell) return 0; break;
            case PANGO_ATTR_BASELINE_SHIFT: return 0;
            case PANGO_ATTR_ABSOLUTE_LINE_HEIGHT: fitted |= ((PangoAttrInt *)attr)->value == lround(2444 / 2048. * size * PANGO_SCALE); break;
            }
        }
    return fitted;
}
/* even: all of the text has this size. A face far above or below the system's makes a line any amount taller. */
static int plain_line(PangoLayoutIter *it, int height, double size, int even) {
    return system_line(height, size) || (even && height / (double)PANGO_SCALE > 2444 / 2048. * size && fitted_line(it, size));
}
static double line_excess(PangoLayoutIter *it, int height, double size, int even) {
    return size > 0 && plain_line(it, height, size, even) ? fmax(0, height / (double)PANGO_SCALE - 2444 / 2048. * size) : 0;
}
/* A line's baseline, from the layout's top. The other face's ascent does not move it from where system text has it. */
static double line_baseline(PangoLayoutIter *it, const PangoRectangle *line, double size, int even) {
    double baseline = pango_layout_iter_get_baseline(it) / (double)PANGO_SCALE;
    if (size > 0 && plain_line(it, line->height, size, even) && fitted_line(it, size)) baseline = line->y / (double)PANGO_SCALE + 1950 / 2048. * size;
    return baseline;
}
/* A plain label can share an advance only if all its line boxes and ascents
   agree. Check this during the height pass and leave fitted runs alone.
   For a caret, report the final line's top after removing prior excess heights. */
static double line_metrics(PangoLayout *l, double size, int even, double *advance, double *last_top) {
    int height = -1, ascent = 0;
    double sum = 0;
    PangoLayoutIter *it = pango_layout_get_iter(l);
    do {
        PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
        double extra = line_excess(it, line.height, size, even);
        if (last_top) *last_top = line.y / (double)PANGO_SCALE - sum;
        sum += extra;
        if (advance) {
            int above = pango_layout_iter_get_baseline(it) - line.y;
            if (height < 0) {
                height = line.height; ascent = above;
                *advance = height / (double)PANGO_SCALE - extra;
            }
            if (line.height != height || above != ascent || fitted_line(it, size)) {
                *advance = 0;
                advance = NULL;
            }
        }
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
    return sum;
}
static double lines_excess(PangoLayout *l, double size, int even) {
    return line_metrics(l, size, even, NULL, NULL);
}
/* The Japanese UI face supplies shared Han characters. Its Chinese
   fallback has wider cells. Use the real coverage of the two local
   cascades, leaving the grid alone if either face is missing. */
struct han_fonts { PangoFont *kana, *han; int loaded; };
static double han_tracking(struct han_fonts *fonts, const PangoFontDescription *fd, gunichar c, double size) {
    if (!fonts->loaded) {
        fonts->loaded = 1;
        PangoFontDescription *desc = pango_font_description_copy(fd);
        pango_font_description_set_family(desc, kana_family);
        fonts->kana = pango_context_load_font(optical_ctx, desc);
        pango_font_description_set_family(desc, other_families[Ideographs]);
        fonts->han = pango_context_load_font(optical_ctx, desc);
        pango_font_description_free(desc);
        if (fonts->kana && (!pango_font_has_char(fonts->kana, 0x3042) || !pango_font_has_char(fonts->kana, 0x4e00)))
            g_clear_object(&fonts->kana);
    }
    if (!fonts->kana || !fonts->han || pango_font_has_char(fonts->kana, c) || !pango_font_has_char(fonts->han, c)) return 0;
    /* Text cells are nearly square. Display adds about .4 pt.
       Interpolate the advance alone, leaving baselines and ink intact. */
    double display = CLAMP((size - 19) / 4, 0, 1);
    return (1 - display) * .05575 * size + display * .4;
}
/* A full-width letter and an adjacent Latin letter or number have a
   separation of one eighth em. Put the space on the ideographic cell so
   the Latin side keeps its shaping, including pairs of kerned figures. */
static int ideographic_letter(gunichar c) {
    if (!g_unichar_iswide(c) || !g_unichar_isalpha(c)) return 0;
    GUnicodeScript script = g_unichar_get_script(c);
    return script == G_UNICODE_SCRIPT_HAN || script == G_UNICODE_SCRIPT_HIRAGANA ||
           script == G_UNICODE_SCRIPT_KATAKANA || c == 0x30fc;
}
static int hidden_trim(const PangoLayoutLine *line);
/* Read through combining marks so decomposed kana behave like their
   precomposed forms. A paint boundary alone does not end the line. */
static int ideographic_end(const char *text, const char *at, const char *after) {
    if (*after) {
        GUnicodeBreakType kind = g_unichar_break_type(g_utf8_get_char(after));
        if (kind != G_UNICODE_BREAK_MANDATORY && kind != G_UNICODE_BREAK_CARRIAGE_RETURN &&
            kind != G_UNICODE_BREAK_LINE_FEED && kind != G_UNICODE_BREAK_NEXT_LINE) return 0;
    }
    while (at > text) {
        at = g_utf8_prev_char(at);
        gunichar base = g_utf8_get_char(at);
        if (!g_unichar_ismark(base)) return ideographic_letter(base);
    }
    return 0;
}
static double ideographic_space(PangoAttrList *al, const char *text, int start, int end, int at, int next,
                              const PangoLogAttr *after, double size) {
    /* A digit with a keycap or a selector is not a separate number. */
    int left = at > start && g_ascii_isalnum(text[at - 1]);
    int right = next < end && g_ascii_isalnum(text[next]) && after[1].is_cursor_position;
    gunichar c = g_utf8_get_char(text + at);
    int space;
    /* Terminal ideographic punctuation has no following cell to pad.
       Retain the original glyph and remove only the empty trailing half. */
    if ((c == 0x3002 || c == 0x3001) && ideographic_end(text, text + at, text + next)) {
        left = 0;
        right = -1;
        space = (int)lround(size * other_faces[Ideographs].advance / 8 * PANGO_SCALE);
    } else {
        if ((!left && !right) || !ideographic_letter(c)) return 0;
        space = (int)lround(size * PANGO_SCALE / 8);
    }
    /* Pango normally divides letter spacing evenly. For a whole
       point it rounds each half to whole points. Keep them even. */
    if (space > 0 && space % (2 * PANGO_SCALE) == PANGO_SCALE) space--;
    if (!inset_class.type) inset_class.type = pango_attr_type_register("isim-inset");
    add_int_attr(al, &inset_class, (left - right) * space / 2, at, next);
    return (left + right) * space / (double)PANGO_SCALE;
}
/* Relative to the fitted fallback, SF Hebrew has tighter bearings on
   open letters but more room for tav and narrow stems. Approximate the
   regular text advances in 2048ths of an em. The difference fades from
   body to title sizes and is absent in the semibold sample. */
static double hebrew_tracking(gunichar c, double size, int weight) {
    if (c < 0x05d0 || c > 0x05ea || size >= 23 || weight < 400 || weight >= 600) return 0;
    int delta = 0;
    switch (c) {
    case 0x05db: case 0x05e6: case 0x05e8: delta = -84; break; /* kaf, tsadi, resh */
    case 0x05d0: case 0x05d1: case 0x05d4: delta = -30; break; /* alef, bet, he */
    case 0x05d8: delta = 100; break;                          /* tet */
    case 0x05e4: case 0x05ea: delta = 54; break;              /* pe, tav */
    case 0x05d5: case 0x05df: delta = 28; break;              /* vav, final nun */
    }
    /* Below body size, each base letter gains the same tracking as
       system text relative to its 17 pt design. */
    double caption = size < 17 ? ui_spacing(size, 0) - size * ui_spacing(17, 0) / 17 : 0;
    double body = fmin(1, (23 - size) / 4) * ((600 - weight) / 200.);
    return body * (caption + size * delta / 2048);
}
/* A validated span of simple Latin letters, numbers and punctuation is
   one tracking run. Keep the general path for raised colons, soft hyphens,
   combining marks, selectors and anything needing a script fallback. */
static int uniform_latin(const char *p, const char *end) {
    while (p < end) {
        unsigned char c = *p;
        if (c < 128) {
            if (c == ':' || c < ' ') return 0;
            p++;
        } else {
            gunichar u = g_utf8_get_char(p);
            if (u < 0xa0 || u == 0xad || u >= 0x250) return 0;
            p = g_utf8_next_char(p);
        }
    }
    return 1;
}
/* The bundled Adwaita Sans is variable. Match the system font's outlines
   with its optical size and weight axes, independently of the output scale.
   Keep UIFont's public size unchanged. */
static void system_font(PangoFontDescription *fd, PangoAttrList *al, const char *text, int start, int end,
                        double size, int weight, int style, int stretch, double kern, const char *features) {
    char axes[48];
    double scale = MonoScale, line = 1.25;
    if (style & Monospaced) {
        pango_font_description_set_family(fd, have_mono_faces ? "isim UI Mono," SYSTEM_MONO : SYSTEM_MONO);
        pango_font_description_set_weight(fd, weight);
    } else {
        char varied[80], family[128];
        int optical, bold;
        double face = ui_face_size(size, style & RoundedDesign);
        ui_axes(face, weight, &optical, &bold);
        snprintf(axes, sizeof axes, "opsz=%d.%d,wght=%d", optical / 10, optical % 10, bold);
        if (stretch) {
            snprintf(varied, sizeof varied, "%s,wdth=%d.%d", axes, stretch / 10, stretch % 10);
            if (have_ui_faces && (style & Italic))
                pango_font_description_set_stretch(fd, stretch < 1000 ? PANGO_STRETCH_CONDENSED : PANGO_STRETCH_EXPANDED);
        }
        pango_font_description_set_family(fd, ui_family(size, weight, style & Italic ? UIItalic : style & RoundedDesign ? UIRounded : UIText, family, sizeof family));
        /* Select the weight on the variable face. Avoid fontconfig
           emboldening it a second time, but still request a bold fallback. */
        pango_font_description_set_weight(fd, weight > 600 ? 600 : weight);
        pango_font_description_set_variations(fd, stretch ? varied : axes);
        scale = ui_scale(face); line = 2478 / 2048.;
    }
    pango_font_description_set_absolute_size(fd, size * scale * PANGO_SCALE);

    /* UIFont's line height. Keep it relative to the bundled face's, so
       tall fallback glyphs can still grow the line. */
    struct feature_runs runs = { .from = start, .height = 2444 / 2048. / (scale * line) };
    double spacing = system_spacing(size, style);
    int tabular = (style & (TabularDigits | Monospaced)) == TabularDigits;
    /* Markup can mention tnum just to turn it off. In that case keep
       the proportional fallback cells as well as the feature setting. */
    int arabic_tabular = tabular && !(features && strstr(features, "tnum=0"));
    /* Leave kerning to the face (see ui_kern). Coalesce adjacent clusters with the same spacing:
       every separate attribute is another shaped run. */
    int length = end - start;
    PangoLogAttr *breaks = NULL;
    if (length && g_utf8_validate(text + start, length, NULL)) {
        if (!tabular && !features && uniform_latin(text + start, text + end)) {
            double extra = kern + spacing;
            if (extra) add_text_attr(al, pango_attr_letter_spacing_new((int)lround(extra * PANGO_SCALE)), start, end);
            feature_run_end(&runs, al, end, 0);
            return;
        }
        PangoScriptIter *scripts = NULL;
        PangoScript script = PANGO_SCRIPT_LATIN;
        const char *limit = NULL;
        int characters = (int)g_utf8_strlen(text + start, length);
        if (characters != length) {
            int count = characters + 1;
            breaks = g_new(PangoLogAttr, count);
            pango_get_log_attrs(text + start, length, -1, NULL, breaks, count);
            /* Let shared characters (spaces, tatweel, vowel extenders) follow the surrounding script.
               Splitting a cursive run at one of them can break the join. */
            scripts = pango_script_iter_new(text + start, length);
            pango_script_iter_get_range(scripts, NULL, &limit, &script);
        }
        struct symbol_fonts symbols = { 0 };
        struct han_fonts han = { 0 };
        int from = start, previous = -1, index = 0, spaced_from = start;
        double prior_spacing = 0;
        for (int at = start, next; ; at = next) {
            int kind = -1;
            if (at < end) {
                next = at + 1;
                if (breaks) {
                    while (text + at >= limit && pango_script_iter_next(scripts))
                        pango_script_iter_get_range(scripts, NULL, &limit, &script);
                    next = at;
                    do { next = (int)(g_utf8_next_char(text + next) - text); }
                    while (!breaks[++index].is_cursor_position && next < end);
                }
                kind = tracking_cluster(text + at, text + next, tabular, script);
                if (breaks && !(style & Monospaced) && text_symbol(text + at, text + next) &&
                    symbol_cell(al, fd, &symbols, at, next, g_utf8_get_char(text + at), size)) kind = 0;
                if (kind == UntrackedDigit && !arabic_tabular) kind = 0;
                if (text[at] == ':' && next == at + 1 && at > 0) {
                    const char *prev = g_utf8_prev_char(text + at);
                    if (prev > text && g_utf8_get_char(prev) == 0xfe0e) prev = g_utf8_prev_char(prev);
                    if (raises_colon(*prev)) kind |= TrackRaised;
                }
            }
            if (at != start && previous != kind) {
                /* Synthetic oblique must not shear a colour strike. */
                if (previous == UntrackedEmoji && (style & Italic))
                    add_text_attr(al, pango_attr_style_new(PANGO_STYLE_NORMAL), from, at);
                /* Mono retains its own grid instead of running other_scripts.
                   Its emoji still need the full cluster, including short keycaps,
                   in the same cascade and line box used by proportional labels. */
                if (previous == UntrackedEmoji && (style & Monospaced)) {
                    int index;
                    double grow = other_fit(Emoji, weight, &index)->scale * emoji_growth(size) / scale;
                    add_text_attr(al, pango_attr_family_new(other_families[Emoji]), from, at);
                    if (fabs(grow - 1) > .001) add_text_attr(al, pango_attr_scale_new(grow), from, at);
                    add_text_attr(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)), from, at);
                }
                int digit = previous == TrackDigit || previous == UntrackedDigit;
                /* Only digits are tabular: the face's tnum feature would widen spaces and punctuation too. Features, unlike
                   spacing, do not split the run. */
                const char *own = digit ? "tnum" : previous & TrackRaised ? tabular ? "tnum=0,case" : "case" : tabular ? "tnum=0" : NULL;
                if (own || features) {
                    char *all = own && features ? g_strconcat(features, ",", own, NULL) : NULL;
                    feature_runs_add(&runs, al, from, all ? all : own ? own : features);
                    add_text_attr(al, pango_attr_font_features_new(all ? all : own ? own : features), from, at);
                    g_free(all);
                }
                from = at;
            }
            /* the spacing is the same for most kinds, and the letters on either side of a colon kern with it */
            double tracking = (kind & (TrackLatin | TrackDigit)) ? spacing : 0;
            if (at < end && !kind && breaks && !(style & Monospaced)) {
                gunichar c = g_utf8_get_char(text + at);
                if (!kern) tracking = ideographic_space(al, text, start, end, at, next, breaks + index, size);
                if (g_unichar_get_script(c) == G_UNICODE_SCRIPT_HAN && g_unichar_isalpha(c))
                    tracking += han_tracking(&han, fd, c, size);
            }
            if (at < end && !kind && script == PANGO_SCRIPT_HEBREW && !(style & Monospaced))
                tracking = hebrew_tracking(g_utf8_get_char(text + at), size, weight);
            if (at != start && (at == end || prior_spacing != tracking)) {
                double extra = kern + prior_spacing;
                if (extra) add_text_attr(al, pango_attr_letter_spacing_new((int)lround(extra * PANGO_SCALE)), spaced_from, at);
                spaced_from = at;
            }
            prior_spacing = tracking;
            if (at == end) break;
            if (at > start && text[at - 1] == '\n') { runs.line = at; runs.line_used = runs.used; }
            if (at > start && text[at - 1] == ' ') { runs.space = at; runs.space_used = runs.used; }
            previous = kind;
        }
        g_clear_object(&han.kana); g_clear_object(&han.han);
        if (symbols.base) g_object_unref(symbols.base);
        if (symbols.fallback) g_object_unref(symbols.fallback);
        if (symbols.desc) pango_font_description_free(symbols.desc);
        if (scripts) pango_script_iter_free(scripts);
    }
    feature_run_end(&runs, al, end, 0);
    /* Fallback and tracking use exactly the same grapheme boundaries. */
    if (breaks && !(style & Monospaced)) other_scripts(al, text, start, end, size, scale, weight, arabic_tabular, breaks, fd, stretch ? axes : NULL);
    g_free(breaks);
}
/* A direction change inside a label can put a tracked run on a visual
   edge even though both logical ends use untracked scripts. Pango trims
   half the spacing from the outer runs after bidi reordering. */
static double visual_spacing(const PangoLayoutLine *line, double logical) {
    logical += (selector_bearing(line) + .5 * hidden_trim(line)) / PANGO_SCALE;
    if (!line->runs || !line->runs->next || !line->runs->next->next) return logical;
    const PangoItem *left = ((PangoGlyphItem *)line->runs->data)->item, *right = left;
    int joined = 0;
    for (GSList *r = line->runs; r; r = r->next) {
        right = ((PangoGlyphItem *)r->data)->item;
        if (right->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS) return logical;
        if (right->analysis.script == PANGO_SCRIPT_ARABIC || right->analysis.script == PANGO_SCRIPT_HEBREW ||
            right->analysis.script == PANGO_SCRIPT_DEVANAGARI) joined = 1;
    }
    int start = line->start_index, end = start + line->length;
    if (MIN(left->offset, right->offset) == start && MAX(left->offset + left->length, right->offset + right->length) == end) return logical;
    if (!joined && item_fit(left) < SerifFits && item_fit(right) < SerifFits) return logical;
    double sum = 0;
    for (int i = 0; i < 2; i++) {
        const PangoItem *item = i ? right : left;
        for (GSList *a = item->analysis.extra_attrs; a; a = a->next) {
            const PangoAttribute *attr = a->data;
            if (attr->klass->type == PANGO_ATTR_LETTER_SPACING) sum += ((const PangoAttrInt *)attr)->value;
        }
    }
    return .5 * sum / PANGO_SCALE;
}
/* Pango leaves out half the letter spacing at either end of a line; UIKit
   counts all of it. In points, for a layout of system text. */
static double end_spacing(PangoLayout *layout) {
    int last = (int)strlen(pango_layout_get_text(layout)) - 1;
    PangoAttrList *attrs = pango_layout_get_attributes(layout);
    if (last < 0 || !attrs) return 0;
    double sum = 0;
    PangoAttrIterator *it = pango_attr_list_get_iterator(attrs);
    do {
        int start, end; pango_attr_iterator_range(it, &start, &end);
        PangoAttrInt *spacing = (PangoAttrInt *)pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING);
        if (!spacing) continue;
        if (start <= 0) sum += spacing->value;
        if (start <= last && last < end) sum += spacing->value;
    } while (pango_attr_iterator_next(it));
    pango_attr_iterator_destroy(it);
    double logical = .5 * sum / PANGO_SCALE;
    return pango_layout_get_line_count(layout) == 1 ? visual_spacing(pango_layout_get_line_readonly(layout, 0), logical) : logical;
}
/* Advance one iterator through the attributed text as the lines are measured. */
static int spacing_at(PangoAttrIterator *it, int pos) {
    if (!it) return 0;
    do {
        int start, end; pango_attr_iterator_range(it, &start, &end);
        if (pos < start) return 0;
        if (pos < end) {
            PangoAttrInt *sp = (PangoAttrInt *)pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING);
            return sp ? sp->value : 0;
        }
    } while (pango_attr_iterator_next(it));
    return 0;
}
static int letter_spacing_at(PangoAttrList *attrs, int pos) {
    if (!attrs) return 0;
    PangoAttrIterator *it = pango_attr_list_get_iterator(attrs);
    int value = spacing_at(it, pos);
    pango_attr_iterator_destroy(it);
    return value;
}
/* UIKit aligns every paragraph to the same visual edge. Pango can swap left and right
   separately for each paragraph, so use the requested edge for both the line's position
   and its spacing adjustment. Keep Pango's rounding for centred lines. */
static double line_start(PangoLayout *l, const PangoLayoutLine *line, const PangoRectangle *box, double ahead) {
    int width = pango_layout_get_width(l);
    double x = box->x / (double)PANGO_SCALE;
    if (width >= 0 && ahead != .5) x = ahead * (width - box->width) / PANGO_SCALE;
    if (!ahead || !line->length) return x;
    x -= ahead * GPOINTER_TO_INT(g_object_get_data(G_OBJECT(l), "isim-wider")) / PANGO_SCALE;
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    if (!attrs) return x;
    int end = line->start_index + line->length - 1;
    while (end > line->start_index && pango_layout_get_text(l)[end] == ' ') end--;
    double spacing = .5 * (letter_spacing_at(attrs, line->start_index) + letter_spacing_at(attrs, end)) / PANGO_SCALE;
    if (end == line->start_index + line->length - 1) spacing = visual_spacing(line, spacing);
    return x - ahead * spacing;
}
/* UIKit / CoreText includes the trailing break space in a wrapped line's
   measured width (clamped to the offered width), whereas Pango replaces
   trailing break spaces with PANGO_GLYPH_EMPTY and zero advance. */
static double trailing_space_width(PangoLayoutLine *line, PangoAttrIterator *it, int last, int letter_spacing) {
    const char *text = pango_layout_get_text(line->layout);
    int end = line->start_index + line->length;
    /* Walk forwards with optical_width's iterator. On an all-space line
       the first space is itself the reference for the hanging spaces. */
    double total = 0;
    for (int pos = last + (text[last] != ' '); pos < end; pos++) {
        for (GSList *r = line->runs; r; r = r->next) {
            PangoGlyphItem *run = r->data;
            if (pos < run->item->offset || pos >= run->item->offset + run->item->length) continue;
            PangoGlyphString *gs = run->glyphs;
            for (int k = 0; k < gs->num_glyphs; k++) {
                if (run->item->offset + gs->log_clusters[k] != pos) continue;
                if (gs->glyphs[k].geometry.width == 0) {            /* Pango's own, or hang_spaces' */
                    hb_font_t *hb = pango_font_get_hb_font(run->item->analysis.font);
                    hb_codepoint_t gid = 0;
                    if (hb && hb_font_get_nominal_glyph(hb, ' ', &gid)) {
                        PangoRectangle glog;
                        pango_font_get_glyph_extents(run->item->analysis.font, gid, NULL, &glog);
                        int spacing = spacing_at(it, pos);
                        /* one that hang_spaces or balance_paragraph changed has the spacing of the letter before */
                        if (spacing <= -glog.width || spacing > glog.width * 4) spacing = letter_spacing;
                        total += fmax(0, (glog.width + spacing) / (double)PANGO_SCALE);
                    }
                }
                break;
            }
            break;
        }
    }
    return total;
}
static double pixels_up(double v);
static int pens_away(PangoLayoutLine *line, const struct ui_pens *pens, double *away);
static int style_pens(struct ui_pens *pens, double size, int weight, int style, int stretch);
enum { MostPens = 256 };
/* What a line of system text may be too wide for its layout, in Pango units: the faces hold whole units of the font, so that
   Pango's sum of the advances can be a little more than the exact one that labels measure. */
enum { WholeUnits = 16 };
/* First hidden byte, independent of how a forced break splits the runs. */
static int ellipsis_offset(const PangoLayoutLine *line) {
    for (GSList *r = line->runs; r; r = r->next) {
        PangoLayoutRun *run = r->data;
        if (run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS) return run->item->offset;
    }
    return -1;
}
/* Only terminal ideographic punctuation has both a negative advance
   adjustment and an inset. Neither belongs to a replacement ellipsis. */
static int terminal_trim(PangoLayout *l, int end) {
    if (!inset_class.type || end < 3) return 0;
    gunichar c = g_utf8_get_char(g_utf8_prev_char(pango_layout_get_text(l) + end));
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    if ((c != 0x3001 && c != 0x3002) || !attrs) return 0;
    PangoAttrIterator *it = pango_attr_list_get_iterator(attrs);
    int spacing = spacing_at(it, end - 1);
    int trim = spacing < 0 && pango_attr_iterator_get(it, inset_class.type) ? -spacing : 0;
    pango_attr_iterator_destroy(it);
    return trim;
}
static int hidden_trim(const PangoLayoutLine *line) {
    PangoLayout *l = line->layout;
    if (!inset_class.type || pango_layout_get_ellipsize(l) != PANGO_ELLIPSIZE_END ||
        !pango_layout_is_ellipsized(l) || ellipsis_offset(line) < 0) return 0;
    return terminal_trim(l, line->start_index + line->length);
}
/* Whether the layout has the same lines, and leaves out the same letters, in this width. */
static int same_lines(PangoLayout *l, double width) {
    PangoLayout *other = pango_layout_copy(l);
    pango_layout_set_width(other, (int)(width * PANGO_SCALE) + WholeUnits);
    int same = pango_layout_get_line_count(other) == pango_layout_get_line_count(l);
    for (GSList *a = pango_layout_get_lines_readonly(l), *b = pango_layout_get_lines_readonly(other); same && a && b; a = a->next, b = b->next) {
        PangoLayoutLine *x = a->data, *y = b->data;
        same = x->start_index == y->start_index && x->length == y->length;
        GSList *r = x->runs, *q = y->runs;
        for (; same && r && q; r = r->next, q = q->next) {
            const PangoItem *one = ((PangoGlyphItem *)r->data)->item, *two = ((PangoGlyphItem *)q->data)->item;
            same = one->offset == two->offset && one->length == two->length;
        }
        same = same && !r && !q;
    }
    g_object_unref(other);
    return same;
}
static double still_fits(double exact, double own) { double width = pixels_up(exact); return own * PANGO_SCALE > width * PANGO_SCALE + WholeUnits ? pixels_up(own) : width; }
/* When the entire string has known advances, it can be laid out in their sum even
   if rounding every glyph in the bundled face added up to more than WholeUnits.
   Check that the shaped line also agrees with that sum (see fit_single_line). */
static double single_line_pens(const char *text, const struct ui_pens *pens, int *advances) {
    if (!pens || !have_ui_faces || !(pens->size > 0) || !isfinite(pens->size) ||
        !text || !*text || strnlen(text, MostPens) >= MostPens || !g_utf8_validate(text, -1, NULL)) return -1;
    double width = 0;
    int pen = 0;
    gunichar before = 0;
    while (*text) {
        gunichar c = g_utf8_get_char(text);
        text = g_utf8_next_char(text);
        if (g_utf8_get_char(text) == 0xfe0e) {
            if (advances) return -1;       /* not one pen per code point */
            text = g_utf8_next_char(text);
        }
        double step = ui_step(pens, before, c, g_utf8_get_char(text));
        if (step < 0) return -1;
        width += step;
        if (advances) {
            /* Round cumulative positions, so errors do not grow with line length. */
            if (!(width * PANGO_SCALE <= G_MAXINT)) return -1;
            int next = (int)lround(width * PANGO_SCALE);
            *advances++ = next - pen;
            pen = next;
        }
        before = c;
    }
    return isfinite(width) ? width : -1;
}
static double single_line_width(const char *text, const struct ui_pens *pens) {
    return single_line_pens(text, pens, NULL);
}
/* Keep Core Text's font and glyphs. Only replace advances when every
   character has a known pen and its own glyph in logical order. */
void isim_ct_system_line(PangoLayout *l, double size, int weight, int italic) {
    PangoLayoutLine *line = pango_layout_get_line_readonly(l, 0);
    if (!line || line->length >= MostPens || !line->runs || line->runs->next || line->resolved_dir != PANGO_DIRECTION_LTR ||
        !have_ui_faces || isim_os_version() < 260000) return;
    PangoGlyphItem *run = line->runs->data;
    PangoGlyphString *gs = run->glyphs;
    if ((run->item->analysis.level & 1) || gs->num_glyphs != pango_layout_get_character_count(l)) return;
    const char *text = pango_layout_get_text(l), *at = text;
    for (int i = 0; i < gs->num_glyphs; i++, at = g_utf8_next_char(at)) {
        PangoGlyph g = gs->glyphs[i].glyph;
        if (gs->log_clusters[i] != at - text || g == PANGO_GLYPH_EMPTY || (g & PANGO_GLYPH_UNKNOWN_FLAG)) return;
    }
    /* Canonical decomposition can map a fallback symbol to a measured
       character (e.g. U+226E to '<'). Keep that font's own advance. */
    PangoFontDescription *desc = pango_font_describe(run->item->analysis.font);
    int system_face = !g_strcmp0(pango_font_description_get_family(desc), "Adwaita Sans");
    pango_font_description_free(desc);
    if (!system_face) return;
    struct ui_pens pens;
    int advances[MostPens];
    if (!style_pens(&pens, size, weight, italic ? Italic : 0, 0) || single_line_pens(text, &pens, advances) < 0) return;
    line = pango_layout_get_line(l, 0);     /* mutable line invalidates cached extents */
    gs = ((PangoGlyphItem *)line->runs->data)->glyphs;
    for (int i = 0; i < gs->num_glyphs; i++) gs->glyphs[i].geometry.width = advances[i];
}
/* The width of system text, in whole pixels unless `fine`: only strings measure themselves in fractions of one. */
static double optical_width(PangoLayout *l, double raw_w, double maxw, const struct ui_pens *pens, int fine) {
    if (!(raw_w > 0)) return 0;
    double rest = maxw > 0 && pango_layout_is_ellipsized(l) && (pango_layout_get_ellipsize(l) != PANGO_ELLIPSIZE_END || g_object_get_data(G_OBJECT(l), "isim-loose")) ? maxw : 0;
    /* A line is as wide as its exact pens make it, unless it would no longer fit in that width when it is laid out again. */
    double away[MostPens];
    int count;
    if (pango_layout_get_line_count(l) == 1) {
        count = pens_away(pango_layout_get_line_readonly(l, 0), pens, away);
        double own = raw_w + end_spacing(l), exact = fmax(0, own + (count ? away[count - 1] / PANGO_SCALE : 0));
        double width = fine ? fmax(exact, own - (WholeUnits - 1.) / PANGO_SCALE) : still_fits(exact, own);
        double natural = fine ? exact : pixels_up(exact);
        if (width > natural && count && !pango_layout_is_ellipsized(l) &&
            fabs(single_line_width(pango_layout_get_text(l), pens) - exact) < 1e-6) width = natural;
        if (maxw > 0) width = fmin(width, maxw);          /* (spaces at the end, a cut letter) */
        if (fine) return width;
        return !rest || (width < rest && same_lines(l, width)) ? width : rest;
    }
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    PangoAttrIterator *it = attrs ? pango_attr_list_get_iterator(attrs) : NULL;
    double best = 0, safe = 0, rtl_box = 0;
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) {
        PangoLayoutLine *line = r->data, *next = r->next ? r->next->data : NULL;
        if (!line->length) continue;
        int start = line->start_index;
        double first = spacing_at(it, start);
        int end = start + line->length - 1;
        while (end > start && pango_layout_get_text(l)[end] == ' ') end--;
        int last = spacing_at(it, end);
        double es = .5 * (first + last) / PANGO_SCALE;
        if (end == start + line->length - 1) es = visual_spacing(line, es);
        PangoRectangle box; pango_layout_line_get_extents(line, NULL, &box);
        count = pens_away(line, pens, away);
        double own = (double)box.width / PANGO_SCALE + es, width = fmax(0, own + (count ? away[count - 1] / PANGO_SCALE : 0));
        /* a word broken between two letters keeps their kerning */
        const char *text = pango_layout_get_text(l), *cut = next && !next->is_paragraph_start && next->start_index > start ? text + next->start_index : NULL;
        if (pens && cut && cut[-1] != ' ') width += ui_pen_kern(pens, g_utf8_get_char(g_utf8_prev_char(cut)), g_utf8_get_char(cut));
        if (fine) width = fmax(width, own - (WholeUnits - 1.) / PANGO_SCALE);
        double sure = !fine && still_fits(width, own) != pixels_up(width) ? own : width;
        if (next && !next->is_paragraph_start) {
            double trail = trailing_space_width(line, it, end, last);
            /* A soft break space on the visual left of an RTL label falls outside the label's width.
               Keep it in the safe width in case laying out again without it changes the breaks. */
            if (fine || line->resolved_dir != PANGO_DIRECTION_RTL)
                width += maxw > 0 ? fmin(trail, fmax(0, maxw - width)) : trail;
            else if (es < 0)
                rtl_box = fmax(rtl_box, (double)box.width / PANGO_SCALE);
            sure += maxw > 0 ? fmin(trail, fmax(0, maxw - sure)) : trail;
        }
        best = fmax(best, width); safe = fmax(safe, sure);
    }
    if (it) pango_attr_iterator_destroy(it);
    if (!fine) {
        best = pixels_up(best); safe = pixels_up(safe);
        if (safe > best && !same_lines(l, best)) {
            /* Negative tracking can leave the RTL line box slightly
               wider than its pens. Try the box before including the
               entire break space on the visual left. */
            double box = pixels_up(rtl_box);
            best = box > best && box < safe && same_lines(l, box) ? box : safe;
        }
    }
    if (maxw > 0) best = fmin(best, maxw);
    /* a truncated text is as wide as its lines (see fit_ellipsis for one that ends in an ellipsis), unless they would break
       elsewhere in that width when it is drawn */
    return !rest || (best < rest && same_lines(l, best)) ? best : rest;
}

/* A trailing emoji, even when followed by punctuation, does not count
   as a word when balancing short labels. Use graphemes so text selectors,
   keycaps, modifiers and joined sequences keep their normal presentation. */
static int pictograph_word(PangoLayout *layout, const char *text, const char *p, const char *end) {
    if (p >= end || cluster_presentation(g_utf8_get_char(p), p, end) != Emoji) return 0;
    if (g_utf8_next_char(p) == end) return 1;  /* no other clusters to inspect */
    int count;
    const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
    long at = g_utf8_strlen(text, p - text);
    while (p < end) {
        const char *q = p;
        do { q = g_utf8_next_char(q); at++; } while (q < end && at < count && !breaks[at].is_cursor_position);
        gunichar c = g_utf8_get_char(p);
        if (cluster_presentation(c, p, q) != Emoji) {
            GUnicodeType kind = g_unichar_type(c);
            if (kind != G_UNICODE_OTHER_PUNCTUATION && kind != G_UNICODE_CLOSE_PUNCTUATION &&
                kind != G_UNICODE_FINAL_PUNCTUATION) return 0;
        }
        p = q;
    }
    return 1;
}
static int clock_word(const char *tail, const char *limit) {
    const char *colon = tail;
    while (colon < limit && g_ascii_isdigit(*colon)) colon++;
    return colon > tail && colon - tail <= 2 && limit - colon >= 3 && *colon == ':' &&
           g_ascii_isdigit(colon[1]) && g_ascii_isdigit(colon[2]) &&
           (colon + 3 == limit || g_unichar_ispunct(g_utf8_get_char(colon + 3)));
}
/* The start of what iOS moves down to a short label's last line, or `end`: the word before a lone short one (one of 4.2 em
   gets it, one of 5.9 em does not), and in Chinese and Japanese the letter before the last one or two. */
static int lonely(PangoLayout *layout, const char *text, int begin, PangoLayoutLine *last, int *icon_tail) {
    int end = last->start_index, start = end;
    if (end < begin + 2) return end;
    if (text[end - 1] == ' ') {
        const PangoFontDescription *fd = pango_layout_get_font_description(layout);
        PangoRectangle word;
        int gap = end - 1;
        while (gap > begin && text[gap - 1] == ' ') gap--;
        if (gap == begin) return end;
        const char *tail = text + end, *limit = tail + last->length;
        const char *space = memchr(tail, ' ', last->length);
        if (space && !pictograph_word(layout, text, space + 1, limit)) return end;
        *icon_tail = space != NULL;
        if (pictograph_word(layout, text, tail, space ? space : limit)) return end;
        /* Pulling a word down before several independently breakable
           ideographs can add a line. */
        if (ideographic_letter(g_utf8_get_char(tail))) {
            int count;
            const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
            long at = g_utf8_strlen(text, end);
            for (const char *p = g_utf8_next_char(tail); p < limit; p = g_utf8_next_char(p)) {
                at++;
                if (g_unichar_ismark(g_utf8_get_char(p))) continue;
                if (!ideographic_letter(g_utf8_get_char(p))) break;
                if (at < count && breaks[at].is_line_break) return end;
            }
        }
        /* The numeric fields of a time have a word boundary at the colon.
           A final time can stand alone without pulling down the preceding word. */
        if (clock_word(tail, limit)) return end;
        pango_layout_line_get_extents(last, NULL, &word);
        if (fd && pango_font_description_get_size(fd) > 0 && word.width > 5 * pango_font_description_get_size(fd)) return end;
        /* If the preceding word ends in a wide letter, move just
           that letter at a legal break, leaving the rest in place. */
        const char *prior = g_utf8_prev_char(text + gap);
        while (prior > text + begin && g_unichar_ismark(g_utf8_get_char(prior))) prior = g_utf8_prev_char(prior);
        if (gap == end - 1 && prior > text + begin && ideographic_letter(g_utf8_get_char(prior))) {
            int count;
            const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
            long at = g_utf8_strlen(text, prior - text);
            if (at < count && breaks[at].is_line_break) return (int)(prior - text);
        }
        for (start = gap - 1; start > begin && text[start - 1] != ' ';) start--;
        if (gap < end - 1) {
            /* Repeated spaces between Latin words form a single break.
               Keep the whole gap when moving the pair to the last line. */
            for (const char *p = text + start; p < limit; p = g_utf8_next_char(p)) {
                gunichar c = g_utf8_get_char(p);
                if (c != ' ' && g_unichar_get_script(c) != G_UNICODE_SCRIPT_LATIN && !g_unichar_ismark(c)) return end;
            }
            if (strspn(text + begin, " ") >= (size_t)(start - begin)) return end;
        }
        if (pictograph_word(layout, text, text + start, text + gap)) return end;
        return start > begin ? start : end;
    }
    /* Count ideographic clusters, ignoring dakuten and variation selectors.
       A short run aims for two on the last line, a long run for three.
       Move only at legal boundaries, even across a Latin prefix. */
    if (last->length && ideographic_letter(g_utf8_get_char(text + end))) {
        int letters = 0;
        const char *p = text + end, *limit = p + last->length;
        for (; p < limit; p = g_utf8_next_char(p)) {
            if (g_unichar_ismark(g_utf8_get_char(p))) continue;
            if (!ideographic_letter(g_utf8_get_char(p))) break;
            if (++letters > 2) return end;
        }
        if (p == limit) {
            int count, two = end, three = end;
            const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
            long at = g_utf8_strlen(text, end);
            p = text + end;
            for (; letters < 6 && p > text + begin; letters++) {
                do { p = g_utf8_prev_char(p); at--; }
                while (p > text + begin && g_unichar_ismark(g_utf8_get_char(p)));
                if (!ideographic_letter(g_utf8_get_char(p))) break;
                if (p > text + begin && at < count && breaks[at].is_line_break) {
                    if (letters == 1) two = (int)(p - text);
                    if (letters == 2) three = (int)(p - text);
                }
            }
            return letters >= 6 && three != end ? three : two;
        }
    }
    long letters = g_utf8_strlen(text + end, last->length);
    if (letters < 1 || letters > 2) return end;
    for (const char *p = g_utf8_prev_char(text + end); p < text + end + last->length; p = g_utf8_next_char(p)) if (!g_unichar_iswide(g_utf8_get_char(p))) return end;
    int count;
    const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
    long at = g_utf8_strlen(text, end);
    do { start = (int)(g_utf8_prev_char(text + start) - text); at--; } while (start > begin && at < count && !breaks[at].is_line_break);
    /* With one wide letter left, moving just one more can trigger a
       second move when the label is drawn at its measured width.
       Form the three-letter line at once if that leaves at least
       three on the first line and the second break is allowed. */
    if (letters == 1 && text + start == g_utf8_prev_char(text + end) &&
        at > 0 && at <= count && breaks[at - 1].is_line_break &&
        g_utf8_strlen(text + begin, start - begin) >= 4) {
        const char *prior = g_utf8_prev_char(text + start);
        if (g_unichar_iswide(g_utf8_get_char(prior))) start = (int)(prior - text);
    }
    return start > begin ? start : end;
}
/* A layout in an app's own font can have no attributes at all; this gives it an empty list, for a copy to change. */
static void need_attrs(PangoLayout *l) {
    if (pango_layout_get_attributes(l)) return;
    PangoAttrList *none = pango_attr_list_new();
    pango_layout_set_attributes(l, none);
    pango_attr_list_unref(none);
}
/* Pango's negative height limits each paragraph separately. A second pass
   can exceed the label's total line limit without adding an ellipsis. */
static int exceeds_label_lines(PangoLayout *l) {
    int height = pango_layout_get_height(l);
    return height < 0 && pango_layout_get_ellipsize(l) != PANGO_ELLIPSIZE_NONE && pango_layout_get_line_count(l) > -height;
}
/* iOS keeps a short label's last line from being a lone short word.
   Leave the text and the number of lines as they are. Editable text keeps
   its original break and caret positions. */
static int balance_paragraph(PangoLayout *layout, const char *text, int index, int begin, PangoLayoutLine *last) {
    int icon_tail = 0;
    int end = last->start_index, start = lonely(layout, text, begin, last, &icon_tail);
    if (start == end) return 0;
    int lines = pango_layout_get_line_count(layout);
    PangoAttrList *original = pango_attr_list_ref(pango_layout_get_attributes(layout));
    PangoAttrList *attrs = pango_attr_list_copy(original);
    int repeated = text[end - 1] == ' ' && text[end - 2] == ' ';
    if (repeated) {
        /* hang_spaces may have collapsed all but the last space at the old break. */
        int gap = end - 1;
        while (gap > start && text[gap - 1] == ' ') gap--;
        add_text_attr(attrs, pango_attr_letter_spacing_new(letter_spacing_at(original, end - 1)), gap, end - 1);
    }
    add_text_attr(attrs, pango_attr_allow_breaks_new(FALSE), start, end + last->length);
    pango_layout_set_attributes(layout, attrs);
    int width;
    pango_layout_get_size(layout, &width, NULL);
    if (pango_layout_get_line_count(layout) != lines || pango_layout_is_ellipsized(layout) ||
        pango_layout_get_line_readonly(layout, index + 1)->start_index != start ||
        width + (int)lround(end_spacing(layout) * PANGO_SCALE) > pango_layout_get_width(layout)) {
        pango_layout_set_attributes(layout, original);
        /* iOS moves the word before it sees whether the two fit on a line. When they do not, there is one more line (or the
           second one of two is cut short). The space before the word is made too wide for anything to follow it. */
        /* A pictograph is optional for balancing. Never force its word
           down at the cost of another line or a new ellipsis. */
        if (!repeated && !icon_tail && text[end - 1] == ' ' && text[start - 1] == ' ') {
            pango_attr_list_unref(attrs);
            attrs = pango_attr_list_copy(original);
            add_text_attr(attrs, pango_attr_letter_spacing_new(pango_layout_get_width(layout)), start - 1, start);
            pango_layout_set_attributes(layout, attrs);
            if (exceeds_label_lines(layout) || pango_layout_get_line_readonly(layout, index)->start_index != begin ||
                pango_layout_get_line_readonly(layout, index + 1)->start_index != start)
                pango_layout_set_attributes(layout, original);
        }
    }
    pango_attr_list_unref(original);
    pango_attr_list_unref(attrs);
    return 1;
}
/* each paragraph of two lines on its own */
static void balance_label(PangoLayout *layout, const char *text) {
    if (strpbrk(text, "\r\t") || pango_layout_is_ellipsized(layout)) return;
    need_attrs(layout);
    /* Pango stores lines in a singly linked list. Restart only when a
       trial break has invalidated the list, keeping the original line limit. */
    int lines = pango_layout_get_line_count(layout);
    GSList *r = pango_layout_get_lines_readonly(layout);
    for (int i = 0, next; r && i < lines; i = next) {
        int begin = ((PangoLayoutLine *)r->data)->start_index;
        r = r->next;
        PangoLayoutLine *last = r ? r->data : NULL;
        for (next = i + 1; r && next < lines && !((PangoLayoutLine *)r->data)->is_paragraph_start; next++) r = r->next;
        if (next == i + 2 && balance_paragraph(layout, text, i, begin, last))
            r = g_slist_nth(pango_layout_get_lines_readonly(layout), next);
    }
}
static void join_bidi_emoji(PangoLayout *l);
static PangoLayout *ordered_label(PangoLayout *l);
/* Thai words usually have no intervening spaces. Use ICU's line
   dictionary where Pango's can treat a compound as indivisible. Only
   override spans of Thai letters, leaving punctuation, other scripts
   and fallback wrapping at grapheme boundaries to Pango. */
int host_thai_breaks(const uint16_t *text, int n, int *ends);
static void thai_words(PangoLayout *layout) {
    const char *text = pango_layout_get_text(layout);
    if (!strstr(text, "\xe0\xb8") && !strstr(text, "\xe0\xb9")) return;
    glong n;
    gunichar2 *units = g_utf8_to_utf16(text, -1, NULL, &n, NULL);
    if (!units || n > G_MAXINT) { g_free(units); return; }
    int *ends = g_new(int, n);
    int count = host_thai_breaks(units, (int)n, ends);
    PangoAttrList *old = pango_layout_get_attributes(layout);
    PangoAttrList *attrs = old ? pango_attr_list_copy(old) : pango_attr_list_new();
    const char *p = text;
    int pos = 0;
    for (int i = 0; i < count; i++) {
        const char *start = p;
        int thai = 1;
        while (pos < ends[i]) {
            gunichar c = g_utf8_get_char(p);
            if (g_unichar_get_script(c) != G_UNICODE_SCRIPT_THAI || !(g_unichar_isalpha(c) || g_unichar_ismark(c))) thai = 0;
            pos += c > 0xffff ? 2 : 1;
            p = g_utf8_next_char(p);
        }
        if (thai && (start == text || !joins_words(g_utf8_prev_char(start))) && !joins_words(p))
            add_text_attr(attrs, pango_attr_word_new(), start - text, p - text);
    }
    /* In a word too long for a line, avoid leaving a preposed vowel
       without its consonant. A leading ho hip can be silent before
       an unpaired low-class sonorant (ho nam). */
    for (p = text; *p; p = g_utf8_next_char(p)) {
        gunichar vowel = g_utf8_get_char(p);
        if (vowel < 0x0e40 || vowel > 0x0e44) continue;
        const char *q = g_utf8_next_char(p);
        gunichar first = g_utf8_get_char(q);
        if (first < 0x0e01 || first > 0x0e2e) continue;
        q = g_utf8_next_char(q);
        if (first == 0x0e2b && *q && g_utf8_strchr("\u0e07\u0e0d\u0e19\u0e21\u0e22\u0e23\u0e25\u0e27", -1, g_utf8_get_char(q))) q = g_utf8_next_char(q);
        add_text_attr(attrs, pango_attr_allow_breaks_new(FALSE), p - text, q - text);
    }
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
    g_free(ends);
    g_free(units);
}
/* Set the layout's wrap/ellipsize width. Pango compares shaped glyph advances
   (which already include full letter spacing before post-processing trims half
   at each line end) against this width, so maxw is passed directly. */
static void text_width(PangoLayout *layout, double maxw, int lines, int optical, int style) {
    if (optical) join_bidi_emoji(layout);
    if (!(maxw > 0)) return;
    int width = (int)fmin(G_MAXINT - WholeUnits, maxw * PANGO_SCALE) + (optical ? WholeUnits : 0);
    pango_layout_set_width(layout, width);
    if (optical) g_object_set_data(G_OBJECT(layout), "isim-wider", GINT_TO_POINTER(WholeUnits - 3));       /* (3 are pixels_up's tolerance) */
    int mode = style & BreakCharacters;
    if (optical && mode != BreakCharacters && lines != 1) thai_words(layout);
    pango_layout_set_wrap(layout, mode == BreakCharacters ? PANGO_WRAP_CHAR : PANGO_WRAP_WORD_CHAR);
    if (lines > 0) {
        pango_layout_set_height(layout, -lines);
        pango_layout_set_ellipsize(layout, mode == TruncateHead ? PANGO_ELLIPSIZE_START : mode == TruncateMiddle ? PANGO_ELLIPSIZE_MIDDLE : PANGO_ELLIPSIZE_END);
    }
}
/* Pango widens an ellipsis at the start or in the middle by the room that is left, which shows as a gap after it. Give it
   back its own width. One at the end follows the last word: iOS leaves out the spaces before it, moves it half of the
   last letter's tracking further than that and gives it none itself (measured on a phone: widths at eight sizes, places at
   19 points). */
static void close_ellipsis(PangoLayout *l) {
    if (!pango_layout_is_ellipsized(l)) return;
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    const char *text = pango_layout_get_text(l);
    int end = pango_layout_get_ellipsize(l) == PANGO_ELLIPSIZE_END;
    for (GSList *lines = pango_layout_get_lines(l); lines; lines = lines->next) {
        PangoLayoutLine *line = lines->data;          /* not the read-only one, whose extents are kept */
        PangoGlyphItem *run = NULL, *before;
        for (GSList *r = line->runs; r; r = r->next) {
            int closed = 0, letter = 0;                        /* letter: how wide an ideograph before the ellipsis is */
            before = run; run = r->data;
            if (!(run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)) continue;
            if (end && before && !(before->item->analysis.level & 1)) {
                PangoGlyphInfo *last = before->glyphs->glyphs + before->glyphs->num_glyphs - 1;
                const int *at = before->glyphs->log_clusters + before->glyphs->num_glyphs - 1;
                for (; last >= before->glyphs->glyphs && g_unichar_isspace(g_utf8_get_char(text + before->item->offset + *at)); last--, at--) last->geometry.width = 0;
                if (last >= before->glyphs->glyphs) {
                    last->geometry.width += letter_spacing_at(attrs, before->item->offset) / 2; closed = 1;
                    if (g_unichar_iswide(g_utf8_get_char(text + before->item->offset + *at))) letter = last->geometry.width;
                }
            }
            /* An ellipsis inherits the first hidden character's attributes.
               It is not an ideographic cell. Restore its own advance even
               when Pango trimmed the inherited gap at a line edge. */
            if (item_attr(run->item, inset_class.type)) closed = 1;
            int spacing = closed ? 0 : letter_spacing_at(attrs, run->item->offset);
            for (int k = 0; k < run->glyphs->num_glyphs; k++) {
                PangoGlyphInfo *g = &run->glyphs->glyphs[k];
                PangoRectangle own;
                pango_font_get_glyph_extents(run->item->analysis.font, g->glyph, NULL, &own);
                if (closed || g->geometry.width > own.width + spacing) {
                    g->geometry.width = own.width + spacing;
                    g->geometry.x_offset = 0;
                }
                /* after an ideograph iOS takes the ellipsis of its face, as wide as a letter */
                int dots = run->glyphs->num_glyphs;
                if (letter > own.width * dots) {
                    g->geometry.width = letter / dots + (k < letter % dots);
                    g->geometry.x_offset = (g->geometry.width - own.width) / 2;
                    g->geometry.y_offset = -letter / 3;        /* halfway up the letters */
                }
            }
        }
    }
}
/* Pango limits the lines of each paragraph, a label those of its whole text. When it has more, keep the paragraphs up to
   the last visible line, joined by line separators so that Pango counts their lines together, and end them with an
   ellipsis. The ellipsis looks like the text before it. */
static void limit_paragraphs(PangoLayout *l, int lines) {
    const char *text = pango_layout_get_text(l);
    if (lines <= 0 || !(strpbrk(text, "\r\n") || strstr(text, "\u2029")) || pango_layout_get_line_count(l) <= lines) return;
    const char *last = text + pango_layout_get_line_readonly(l, lines - 1)->start_index;
    int cut, next;
    pango_find_paragraph_boundary(last, -1, &cut, &next);
    cut += (int)(last - text);
    int more = 0;
    for (const char *p = text + cut; *p && !more; p = g_utf8_next_char(p)) more = *p != '\r' && *p != '\n' && g_utf8_get_char(p) != 0x2029;
    int *moved = g_new(int, cut + 1);
    GString *kept = g_string_sized_new((gsize)cut + 16);
    for (int at = 0; at < cut; ) {
        int end, start;
        pango_find_paragraph_boundary(text + at, cut - at, &end, &start);
        for (int i = 0; i < start; i++) moved[at + i] = (int)kept->len + MIN(i, end);
        g_string_append_len(kept, text + at, end);
        if (start > end) g_string_append(kept, "\u2028");
        at += start;
    }
    moved[cut] = (int)kept->len;
    if (more) g_string_append(kept, "\u2026");
    int trimmed = more && terminal_trim(l, cut);
    PangoAttrList *attrs = pango_attr_list_new();
    GSList *all = pango_layout_get_attributes(l) ? pango_attr_list_get_attributes(pango_layout_get_attributes(l)) : NULL;
    for (GSList *a = all; a; a = a->next) {
        PangoAttribute *attr = a->data;
        if (attr->start_index >= (guint)cut) { pango_attribute_destroy(attr); continue; }
        int end = attr->end_index >= (guint)cut ? (int)kept->len : moved[attr->end_index];
        /* The appended ellipsis inherits the face and colour, but has its own cell. */
        if (trimmed && attr->end_index >= (guint)cut &&
            (attr->klass == &inset_class || attr->klass->type == PANGO_ATTR_LETTER_SPACING)) end = moved[cut];
        add_text_attr(attrs, attr, moved[attr->start_index], end);
    }
    g_slist_free(all);
    pango_layout_set_text(l, kept->str, -1);
    pango_layout_set_attributes(l, attrs);
    pango_attr_list_unref(attrs);
    g_string_free(kept, TRUE);
    g_free(moved);
}
/* Where SwiftUI would hyphenate a Latin word: between syllables, which start with the last consonants that can start one; but st stays
   behind a long vowel (coast-al, east-ern). at gets the index of every letter that can start a line. */
static int syllables(const gunichar *w, int n, int *at) {
    static const char starts[] = " bl br ch cl cr dr fl fr gl gr ph pl pr qu sc sh sl sm sn sw th tr tw wh wr ";
    int found = 0, last = -1;
    #define VOWEL(i) (strchr("aeiouy", (int)w[i]) != NULL)
    for (int i = 0; i < n; i++) {
        if (!VOWEL(i) || (w[i] == 'e' && last >= 0 && i > last + 1 && (i == n - 1 || (i == n - 2 && w[i + 1] == 's')))) continue;     /* a final e is silent */
        int between = i - last - 1;
        if (last >= 0 && between > 0) {
            int cut = i - 1;
            if (between > 1) {
                char pair[] = { ' ', (char)w[i - 2], (char)w[i - 1], ' ', 0 };
                if (strstr(starts, pair)) cut--;
                else if (between == 2 && last > 0 && VOWEL(last - 1) && strchr("aeo", (int)w[last]) && w[i - 2] == 's' && w[i - 1] == 't') cut++;
            }
            if (cut >= 2 && n - cut >= 2) at[found++] = cut;
        }
        last = i;
    }
    #undef VOWEL
    return found;
}
/* The syllables of the Latin word around the byte cut of text: starts gets the bytes that can start a line, from and to where the
   word starts and ends. Returns how many there are, -1 outside of such a word. */
static int word_syllables(const char *text, int cut, int *starts, int *from, int *to) {
    const char *a = text + cut, *b = a;
    if (cut == 0 || !g_unichar_isalpha(g_utf8_get_char(b)) || !g_unichar_isalpha(g_utf8_get_char(g_utf8_prev_char(a)))) return -1;
    while (a > text && g_unichar_isalpha(g_utf8_get_char(g_utf8_prev_char(a)))) a = g_utf8_prev_char(a);
    while (g_unichar_isalpha(g_utf8_get_char(b))) b = g_utf8_next_char(b);
    *from = (int)(a - text); *to = (int)(b - text);
    gunichar word[64]; int at[64], n = 0;
    for (const char *p = a; p < b; p = g_utf8_next_char(p)) {
        gunichar c = g_unichar_tolower(g_utf8_get_char(p)), parts[2];
        if (g_unichar_get_script(c) != G_UNICODE_SCRIPT_LATIN) return -1;
        if (n == 64) return 0;
        while (c > 'z' && g_unichar_decompose(c, &parts[0], &parts[1])) c = parts[0];
        word[n++] = c > 'z' ? 'e' : c;
    }
    int cuts = syllables(word, n, at);
    for (int k = 0; k < cuts; k++) starts[k] = (int)(g_utf8_offset_to_pointer(a, at[k]) - text);
    return cuts;
}
/* A word that is wider than the text breaks after the last syllable that fits with its hyphen, or where none does after the last
   letter that fits, without one. (Pango would put a hyphen between any two letters. It asks a range of attributes about the
   places inside of it only: one that ends at a syllable leaves the break and the hyphen there.) */
struct broken_word { int from, end, cuts; };
static PangoLayoutLine *break_with(PangoLayout *l, PangoAttrList *attrs, const GArray *words, guint next, int i) {
    for (guint k = next; k < words->len; k++) {
        const struct broken_word *w = &g_array_index(words, struct broken_word, k);
        add_text_attr(attrs, pango_attr_insert_hyphens_new(FALSE), w->from, w->end);
    }
    pango_layout_set_attributes(l, attrs);
    pango_attr_list_unref(attrs);
    return pango_layout_get_line_readonly(l, i);
}
static void break_words(PangoLayout *l);
/* the words among the lines of l that break between two letters */
static GArray *broken_words(PangoLayout *l) {
    const char *text = pango_layout_get_text(l);
    /* Behind a no-break space Pango moves a word down that has room for its first letters but not for a hyphen as well: look for
       broken words without hyphens there, or the text gets other lines in the width it reports. */
    PangoLayout *bare = strstr(text, "\u00a0") || strstr(text, "\u202f") ? pango_layout_copy(l) : NULL;
    if (bare) { break_words(bare); l = bare; }
    GArray *words = g_array_new(FALSE, FALSE, sizeof(struct broken_word));
    /* Even a word outside Latin may span many lines. Its script and
       syllables are the same at every break inside it. */
    int through = 0;
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) {
        PangoLayoutLine *line = r->data;
        int cut = line->start_index + line->length, at[64];
        if (cut < through || !text[cut]) continue;
        struct broken_word w = { 0 };
        w.cuts = word_syllables(text, cut, at, &w.from, &w.end);
        through = w.end;
        if (w.cuts >= 0) g_array_append_val(words, w);
    }
    if (bare) g_object_unref(bare);
    return words;
}
/* Breaks the words of l, a run of text without spaces, and adds what that takes to all, the attributes of the whole text, in which
   the run starts at the byte `offset`. */
static void hyphenate_run(PangoLayout *l, PangoAttrList *all, int offset) {
    const char *text = pango_layout_get_text(l);
    GArray *words = broken_words(l);
    /* With no candidate syllables, every trial would just suppress the
       hyphen. Avoid a second layout and a scan of the word for each line. */
    if (words->len == 1 && !g_array_index(words, struct broken_word, 0).cuts) {
        const struct broken_word *w = &g_array_index(words, struct broken_word, 0);
        add_text_attr(all, pango_attr_insert_hyphens_new(FALSE), offset + w->from, offset + w->end);
        g_array_free(words, TRUE);
        return;
    }
    PangoAttrList *kept = pango_layout_get_attributes(l);
    kept = kept ? pango_attr_list_copy(kept) : pango_attr_list_new();
    #define KEEP(attr, from, to) (add_text_attr(kept, attr, from, to), add_text_attr(all, attr, (from) + offset, (to) + offset))
    /* without Pango's hyphens a line shows how many letters fit: only the syllables among them are worth a try */
    PangoLayoutLine *line = break_with(l, pango_attr_list_copy(kept), words, 0, 0);
    guint n = 0;
    for (int i = 0; n < words->len; line = pango_layout_get_line_readonly(l, i)) {
        struct broken_word *w = &g_array_index(words, struct broken_word, n);                /* from: where its last syllable's break is */
        if (!w->cuts || !line || line->start_index + line->length >= w->end) { KEEP(pango_attr_insert_hyphens_new(FALSE), w->from, w->end); n++; continue; }
        int start = line->start_index, cut = start + line->length, from = MAX(start, w->from), at[64], a, b, tried = 0;
        if (cut > from) for (int k = word_syllables(text, cut, at, &a, &b) - 1; k >= 0 && at[k] > from; k--) {
            if (at[k] > cut) continue;
            PangoAttrList *attrs = pango_attr_list_copy(kept);
            add_text_attr(attrs, pango_attr_allow_breaks_new(FALSE), from, at[k]);
            add_text_attr(attrs, pango_attr_allow_breaks_new(FALSE), at[k], w->end);
            add_text_attr(attrs, pango_attr_insert_hyphens_new(FALSE), w->from, at[k]);
            tried = 1;
            line = break_with(l, attrs, words, n + 1, i);
            if (!line || line->start_index != start || start + line->length != at[k]) continue;
            PangoRectangle box; pango_layout_line_get_extents(line, NULL, &box);
            int spacing = (letter_spacing_at(kept, start) + letter_spacing_at(kept, at[k] - 1)) / 2;
            if (box.width + spacing > pango_layout_get_width(l)) continue;         /* the hyphen has no room */
            /* (no more letters on this line; the rest of the word is as free as before) */
            int rest = cut < w->end ? (int)(g_utf8_next_char(text + cut) - text) : w->end, left, right;
            /* those letters cannot part on the next line either, so they have to fit there ("i-ling") */
            PangoLayoutLine *next = pango_layout_get_line_readonly(l, i + 1);
            if (next && g_utf8_next_char(text + at[k]) < text + rest) {
                pango_layout_line_index_to_x(next, at[k], FALSE, &left);
                pango_layout_line_index_to_x(next, rest, FALSE, &right);
                if (abs(right - left) > pango_layout_get_width(l)) continue;
            }
            KEEP(pango_attr_allow_breaks_new(FALSE), from, at[k]);
            KEEP(pango_attr_allow_breaks_new(FALSE), at[k], rest);
            KEEP(pango_attr_insert_hyphens_new(FALSE), w->from, at[k]);
            w->from = at[k];
            break;
        }
        if (tried) break_with(l, pango_attr_list_copy(kept), words, n, i);
        i++;
    }
    #undef KEEP
    pango_attr_list_unref(kept);
    g_array_free(words, TRUE);
}
/* a space a line can end at */
static int ends_run(const char *p) {
    gunichar c = g_utf8_get_char(p);
    return !c || (g_unichar_isspace(c) && c != 0xa0 && c != 0x202f && c != 0x2007);
}
static void hyphenate(PangoLayout *l) {
    if (pango_layout_get_width(l) <= 0) return;
    const char *text = pango_layout_get_text(l);
    GArray *words = broken_words(l);
    PangoAttrList *old = pango_layout_get_attributes(l), *all = NULL;
    const char *end = words->len ? text + strlen(text) : NULL;
    int done = 0, before_emoji = 0;
    for (guint k = 0; k < words->len; k++) {
        const struct broken_word *w = &g_array_index(words, struct broken_word, k);
        if (w->from < done) continue;
        /* such a word starts a line, so the text between the spaces around it breaks on its own as it does here: one short layout
           is tried again and again, not all of the text */
        const char *a = text + w->from, *b = text + w->end;
        while (a > text + done && !ends_run(g_utf8_prev_char(a))) a = g_utf8_prev_char(a);
        while (!ends_run(b)) b = g_utf8_next_char(b);
        int from = (int)(a - text);
        done = (int)(b - text);
        if (w->cuts && *b == ' ' && b[1] && cluster_presentation(g_utf8_get_char(b + 1), b + 1, end) == Emoji)
            before_emoji = 1;
        /* A single word already laid out on its own needs no substring layout. */
        if (!from && !text[done] && pango_layout_get_ellipsize(l) == PANGO_ELLIPSIZE_NONE && words->len == 1 && !w->cuts) {
            all = old ? pango_attr_list_copy(old) : pango_attr_list_new();
            add_text_attr(all, pango_attr_insert_hyphens_new(FALSE), w->from, w->end);
            break;
        }
        PangoLayout *run = pango_layout_copy(l);
        pango_layout_set_ellipsize(run, PANGO_ELLIPSIZE_NONE);
        pango_layout_set_height(run, -1);
        pango_layout_set_text(run, a, done - from);
        PangoAttrList *own = pango_attr_list_new();
        GSList *attrs = old ? pango_attr_list_get_attributes(old) : NULL;
        for (GSList *r = attrs; r; r = r->next) {
            PangoAttribute *at = r->data;
            if ((int)at->start_index >= done || at->end_index <= (guint)from) { pango_attribute_destroy(at); continue; }
            at->start_index = MAX(at->start_index, (guint)from) - from;
            if (at->end_index != PANGO_ATTR_INDEX_TO_TEXT_END) at->end_index = MIN(at->end_index, (guint)done) - from;
            pango_attr_list_insert(own, at);
        }
        g_slist_free(attrs);
        pango_layout_set_attributes(run, own);
        pango_attr_list_unref(own);
        if (!all) all = old ? pango_attr_list_copy(old) : pango_attr_list_new();
        hyphenate_run(run, all, from);
        g_object_unref(run);
    }
    if (all) {
        /* A syllable moved down can displace the following pictograph.
           Prefer ordinary character breaks if that saves a line in a
           single, unlimited paragraph. Keep explicit breaks and spacing. */
        PangoLayout *bare = NULL;
        if (before_emoji && pango_layout_get_ellipsize(l) == PANGO_ELLIPSIZE_NONE &&
            !strpbrk(text, "\r\n\t") && !strstr(text, "\u2028") && !strstr(text, "\u2029") &&
            !strstr(text, "  ") && !strstr(text, "\u00ad"))
            bare = pango_layout_copy(l);
        pango_layout_set_attributes(l, all);
        pango_attr_list_unref(all);
        if (bare) {
            break_words(bare);
            if (pango_layout_get_line_count(bare) < pango_layout_get_line_count(l))
                pango_layout_set_attributes(l, pango_layout_get_attributes(bare));
            g_object_unref(bare);
        }
    }
    g_array_free(words, TRUE);
}
/* In UIKit's labels such a word continues on the next line after as many letters as fit, without the hyphen Pango adds. Soft
   hyphens are still drawn. */
static void break_words(PangoLayout *l) {
    if (pango_layout_get_width(l) <= 0 || strstr(pango_layout_get_text(l), "\u00ad")) return;
    PangoAttrList *old = pango_layout_get_attributes(l), *attrs = old ? pango_attr_list_copy(old) : pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_insert_hyphens_new(FALSE));
    pango_layout_set_attributes(l, attrs);
    pango_attr_list_unref(attrs);
}
/* All the spaces at the end of a line may stand outside of it on iOS; Pango leaves out the last one only. Where a line could
   take one more word without the spaces behind it, those get no width. */
static void hang_spaces(PangoLayout *l) {
    const char *text = pango_layout_get_text(l);
    if (pango_layout_get_width(l) <= 0 || !strstr(text, "  ")) return;
    need_attrs(l);
    GSList *lines = pango_layout_get_lines_readonly(l);
    for (int i = 1; lines && lines->next; i++) {
        lines = lines->next;
        PangoLayoutLine *next = lines->data;
        int from = next->start_index, word = from, end = from + next->length;
        if (next->is_paragraph_start) continue;
        /* The first space must belong to a run on this line. Do not
           rescan the rest of a long word at every character break. */
        while (word < end && !strchr(" \r\n\t", text[word])) word++;
        if (word == from || word == end) continue;
        int behind = (int)strspn(text + word, " ");
        if (behind < 2) continue;
        const PangoLayoutRun *run = NULL;
        for (GSList *r = next->runs; r && !run; r = r->next) {
            const PangoItem *item = ((PangoLayoutRun *)r->data)->item;
            if (word >= item->offset && word < item->offset + item->length) run = r->data;
        }
        hb_codepoint_t space;
        PangoRectangle own = { 0 };
        if (run && hb_font_get_nominal_glyph(pango_font_get_hb_font(run->item->analysis.font), ' ', &space)) pango_font_get_glyph_extents(run->item->analysis.font, space, NULL, &own);
        if (own.width <= 0) continue;
        PangoAttrList *old = pango_attr_list_ref(pango_layout_get_attributes(l)), *attrs = pango_attr_list_copy(old);
        add_text_attr(attrs, pango_attr_letter_spacing_new(-own.width), word, word + behind - 1);
        pango_layout_set_attributes(l, attrs);
        lines = g_slist_nth(pango_layout_get_lines_readonly(l), i);
        if (lines && ((PangoLayoutLine *)lines->data)->start_index <= from) {
            pango_layout_set_attributes(l, old);
            lines = g_slist_nth(pango_layout_get_lines_readonly(l), i);
        }
        pango_attr_list_unref(attrs);
        pango_attr_list_unref(old);
    }
}
/* The width of a truncated text's last line, as close_ellipsis left it. */
static double last_line_width(PangoLayout *l, const struct ui_pens *pens) {
    PangoLayoutLine *line = pango_layout_get_line_readonly(l, pango_layout_get_line_count(l) - 1);
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    PangoRectangle box; pango_layout_line_get_extents(line, NULL, &box);
    double away[MostPens];
    int count = pens_away(line, pens, away);
    double spacing = letter_spacing_at(attrs, line->start_index) + letter_spacing_at(attrs, line->start_index + MAX(0, line->length - 1));
    return box.width + .5 * (spacing + hidden_trim(line)) + (count ? away[count - 1] : 0);
}
/* When the exact advances fit but Pango wrapped or truncated, measure the
   whole line once. Give it just the extra space its rounded advances need.
   A ligature, fallback or any other disagreement keeps the original break. */
static void fit_single_line(PangoLayout *l, const struct ui_pens *pens) {
    int width = pango_layout_get_width(l);
    if (width <= 0 || !pens || !have_ui_faces || !(pango_layout_is_wrapped(l) || pango_layout_is_ellipsized(l))) return;
    double exact = single_line_width(pango_layout_get_text(l), pens);
    /* A fractional device scale can round the measured width down, then
       Pango truncates it again. Honor the same grid as the measurement. */
    if (exact < 0 || (exact * PANGO_SCALE > width - WholeUnits + 3 &&
                      floor(pixels_up(exact) * PANGO_SCALE) > width - WholeUnits)) return;
    PangoLayout *one = pango_layout_copy(l);
    pango_layout_set_width(one, -1);
    pango_layout_set_ellipsize(one, PANGO_ELLIPSIZE_NONE);
    int own; pango_layout_get_size(one, &own, NULL);
    double room = own + end_spacing(one) * PANGO_SCALE;
    int agrees = pango_layout_get_line_count(one) == 1 && fabs(last_line_width(one, pens) / PANGO_SCALE - exact) < 1e-6;
    g_object_unref(one);
    if (!agrees || room <= width || room > G_MAXINT - WholeUnits) return;
    int more = (int)ceil(room) + 1 - width;
    pango_layout_set_width(l, width + more);
    if (pango_layout_is_wrapped(l) || pango_layout_is_ellipsized(l)) pango_layout_set_width(l, width);
    else g_object_set_data(G_OBJECT(l), "isim-wider", GINT_TO_POINTER(more + WholeUnits - 3));
}
/* Pango chooses the letters before an ellipsis with the spaces that close_ellipsis takes out. Where another letter fits
   without them, take it: a truncated text then has the same letters in the width it reports as in the one it was offered. */
static void fit_ellipsis(PangoLayout *l, const struct ui_pens *pens) {
    int width = pango_layout_get_width(l), room = width - WholeUnits + 3, lines = pango_layout_get_line_count(l);
    if (width <= 0 || pango_layout_get_ellipsize(l) != PANGO_ELLIPSIZE_END || !pango_layout_is_ellipsized(l)) return;
    PangoLayoutLine *last = pango_layout_get_line_readonly(l, lines - 1);
    int start = last->start_index, size = 0;
    /* in text from right to left and behind tabs what Pango chose stands: optical_width makes sure that it is the same in the width it reports */
    g_object_set_data(G_OBJECT(l), "isim-loose", GINT_TO_POINTER(1));
    if (last->resolved_dir == PANGO_DIRECTION_RTL || memchr(pango_layout_get_text(l) + start, '\t', last->length)) return;
    for (GSList *r = last->runs; r; r = r->next) {
        PangoRectangle own; PangoLayoutRun *run = r->data;
        hb_codepoint_t space;
        if (run->item->analysis.level & 1) return;
        if (hb_font_get_nominal_glyph(pango_font_get_hb_font(run->item->analysis.font), ' ', &space)) { pango_font_get_glyph_extents(run->item->analysis.font, space, NULL, &own); size = MAX(size, own.width); }
    }
    int wide = (int)ceil(last_line_width(l, pens) - room), tries[] = { size * 9 / 4, size + size / 4, size * 3 / 4, size / 4, 0, -wide - 1, -wide - size };
    for (int i = strstr(pango_layout_get_text(l) + start, "  ") ? 0 : 1; i < 7; i++) {      /* the first is for two spaces before the ellipsis */
        int more = tries[i];
        if (i > 4 && wide <= 0) break;
        pango_layout_set_width(l, width + more);
        close_ellipsis(l);
        if (pango_layout_is_ellipsized(l) && pango_layout_get_line_count(l) == lines && pango_layout_get_line_readonly(l, lines - 1)->start_index == start && last_line_width(l, pens) <= room) {
            g_object_set_data(G_OBJECT(l), "isim-wider", GINT_TO_POINTER(more + WholeUnits - 3));
            g_object_set_data(G_OBJECT(l), "isim-loose", NULL);
            return;
        }
    }
    pango_layout_set_width(l, width);
    close_ellipsis(l);
}
static void label_lines(PangoLayout *l, int lines, int style, const struct ui_pens *pens) {
    if (style & BalanceLabel) limit_paragraphs(l, lines);
    int letters = (style & BreakCharacters) == BreakCharacters;
    if (letters || !(style & Hyphenates)) break_words(l); else hyphenate(l);
    hang_spaces(l);
    fit_single_line(l, pens);
    if (!letters) { close_ellipsis(l); fit_ellipsis(l, pens); }
}
/* iOS's serif design has the line height of its other designs, whatever the host's serif face that stands in for it has. */
static int serif_design(const char *family, int style) { return (style & OpticalSizing) && family && !strncmp(family, "New York,", 9); }
/* Different fallback ascenders can enlarge a Pango line even with an absolute
   line height. A uniform label uses the UIFont box for every line, including
   an empty line after a paragraph break. Spacing only goes between lines. */
static double serif_top(PangoLayout *l, double size, int line) {
    return line * (2444 / 2048. * size + pango_layout_get_spacing(l) / (double)PANGO_SCALE);
}
static double serif_height(PangoLayout *l, double size) {
    return serif_top(l, size, pango_layout_get_line_count(l) - 1) + 2444 / 2048. * size;
}
/* Times is smaller than New York. At 108.5% of the size its cap height
   and x-height are close, but upright Latin needs wider lowercase letters. */
static double serif_scale(const char *family) {
    static double scale;
    if (!family || strncmp(family, "New York,", 9)) return 1;
    if (!scale) {
        PangoFontDescription *fd = pango_font_description_new();
        char *cascade = g_strconcat(family, "," SYSTEM_SANS, NULL);
        pango_font_description_set_family(fd, cascade);
        g_free(cascade);
        pango_font_description_set_absolute_size(fd, 17 * PANGO_SCALE);
        PangoFont *font = pango_context_load_font(pctx, fd);
        PangoFontDescription *is = font ? pango_font_describe(font) : NULL;
        const char *name = is ? pango_font_description_get_family(is) : NULL;
        scale = name && (!strcmp(name, "Liberation Serif") || !strcmp(name, "Tinos") || !strcmp(name, "Times New Roman")) ? 1.085 : 1;
        if (is) pango_font_description_free(is);
        if (font) g_object_unref(font);
        pango_font_description_free(fd);
    }
    return scale;
}
/* Give an accented letter the corrections of its base. */
static gunichar serif_base(const char *p) {
    gunichar c = g_utf8_get_char(p), base, mark;
    while (c >= 128 && g_unichar_decompose(c, &base, &mark)) c = base;
    return c;
}
/* Look past accents on either capital, whether precomposed or not.
   UTF-8 byte neighbours need not be the adjacent base characters. */
static int serif_next_to_capital(const char *text, int at) {
    const char *p = g_utf8_next_char(text + at);
    while (*p && g_unichar_ismark(g_utf8_get_char(p))) p = g_utf8_next_char(p);
    if (*p && g_unichar_isupper(g_utf8_get_char(p))) return 1;
    p = text + at;
    while ((p = g_utf8_find_prev_char(text, p))) {
        gunichar c = g_utf8_get_char(p);
        if (!g_unichar_ismark(c)) return g_unichar_isupper(c);
    }
    return 0;
}
/* Times at the right cap height leaves too much space between words and
   too little for the lowercase bowls and shoulders. Corrections in ems,
   estimated over Latin body and display text. Keep these in the Pango
   advances so wrapping, carets and hit testing see the same pens as drawing.
   The optical size of body text tightens the tracking slightly. */
static int serif_step(const char *text, int at, gunichar c, double size, int weight, double *extra) {
    if (c >= 128) return 0;
    int bold = weight >= 600, semi = weight == 600;
    int shape = SerifStem;
    if (g_ascii_isupper(c)) {
        if (c == 'W') { *extra = -.025; shape = SerifWideCap; }
        else if (strchr("AVXY", c)) { *extra = -.105; shape = SerifCap; }
        else if (strchr("EFPRT", c)) { *extra = bold ? -.072 : -.037; shape = SerifCap; }
        else *extra = semi ? -.062 : -.020;
        /* Both serifs need their side bearings between consecutive capitals. */
        if (serif_next_to_capital(text, at)) *extra = fmax(*extra, -.02);
    } else if (g_ascii_islower(c)) {
        /* In thousandths of an em. Letters with the same advance in
           Times can have different widths in the system serif. Semibold
           keeps its narrower spacing on the shared bold face. */
        static const struct { const char *letters; int regular, bold, semi; } steps[] = {
            { "vx",   -29, -15, -33 }, { "yz",  -38, -15, -33 },
            { "w",     -5,  55,  35 }, { "f",   -31,  20,  -6 },
            { "ilj",  -15,  20,  -6 }, { "hnm",  72,  55,  37 },
            { "a",     41,  27,   9 }, { "d",    49,  27,   9 },
            { "bq",    28,  45,  17 }, { "p",    35,  45,  17 },
            { "u",     45,  45,  17 }, { "g",     3,  27,  17 },
            { "k",     16,  27,   9 }, { "r",    46,   5,  -8 },
            { "t",     48,  20,  -8 }, { "e",    43,  60,  47 },
            { "o",     35,  65,  47 }, { "s",    49,  65,  47 },
            { "c",     15,  65,  47 },
        };
        /* The serifs on adjacent diagonals can touch at the tighter spacing. */
        if (c == 'w') shape = SerifWide;
        else if (strchr("vxy", c)) shape = SerifCompressed;
        else if (c == 'o') shape = SerifRound;
        else if (strchr(bold ? "bdgpqr" : "bcdegpq", c)) shape = SerifBowl;
        else if (strchr(bold ? "zfilj" : "ilj", c)) shape = SerifNarrow;
        else if (!bold && c == 's') shape = SerifCurve;
        else if (!strchr("zf", c)) shape = SerifBody;
        for (unsigned i = 0; i < G_N_ELEMENTS(steps); i++) {
            if (!strchr(steps[i].letters, c)) continue;
            *extra = (semi ? steps[i].semi : bold ? steps[i].bold : steps[i].regular) / 1000.;
            break;
        }
    } else if (c == ' ' || c == '.' || c == ',') {
        *extra = bold ? -.050 : c == ' ' ? -.040 : -.032;
        shape = -1;
    } else return 0;
    /* Fade the text spacing into the display fit from 23 to 32 pt.
       Semibold already uses the bold fallback's display spacing. */
    double display = CLAMP((size - 23.) / 9., 0., 1.);
    if (semi) {
        *extra += .0085 * (1 - display);
    } else if (!bold) {
        if (g_ascii_isupper(c)) *extra -= .008;
        /* Follow system tracking for body text but open up captions.
           Large titles keep tightening, except for the tips of a v. */
        double body = .0125 * (ui_display(fmin(size, 23.)) - .16) - .003 * CLAMP(18. - size, 0., 6.);
        double title = .0106;
        if (c != 'v') title += .0008 * CLAMP(size - 32., 0., 8.);
        *extra -= body * (1 - display) + title * display;
    }
    return shape < 0 ? 0 : SerifFits + (semi ? 2 : bold) * SerifShapes + shape;
}
/* Different tracking on neighbouring letters interrupts the fallback
   face's kerning. Space the top serifs of adjacent diagonals and pull
   round letters under overhanging shoulders. Apply
   the adjustment to the second cluster so the first bearing stays put. */
static double serif_pair(gunichar left, gunichar right) {
    if (!left || left >= 128 || !right || right >= 128) return 0;
    /* Adjacent diagonals have serifs at the same height. Keep their
       tips apart when the glyphs are rasterized at small text sizes. */
    if (strchr("vwxy", left) && strchr("vwxy", right)) return .040;
    if (!strchr("acdegoq", right)) return 0;
    if (strchr("rt", left)) return -.015;
    if (strchr("vw", left)) return -.020;
    if (strchr("FPTVWY", left)) return -.040;
    return 0;
}
/* Keep pairs together across colour and decoration changes. Different
   faces, sizes or weights interrupt kerning. A null run disables it. */
struct serif_run { int end, weight; double size; gunichar last; };
/* Coalesce identical attributes. A combining mark stays with its base.
   Explicit tracking is additional, including on the unadjusted scripts. */
static void serif_tracking(PangoAttrList *al, const char *text, int start, int end, double size, int weight,
                           int kern, int italic, struct serif_run *run) {
    if (start >= end || !g_utf8_validate(text + start, end - start, NULL)) return;
    gunichar previous = run && run->end == start && run->size == size && run->weight == weight ? run->last : 0;
    int from = start, spacing = 0, fit = 0, base = start;
    for (int i = start; ; ) {
        int value = 0, group = 0;
        if (i < end) {
            double extra = 0;
            gunichar c = serif_base(text + i);
            /* Times Italic has its own letter shapes and kerning, but shares
               the upright face's wide word spaces. */
            if (italic) {
                if (c == ' ') extra = weight >= 600 ? -.050 : -.040;
            } else {
                group = serif_step(text, i, c, size, weight, &extra);
                if (run) extra += serif_pair(previous, c);
            }
            previous = c;
            value = (int)lround(CLAMP(kern + size * extra * PANGO_SCALE, G_MININT, G_MAXINT));
        }
        if (value != spacing) {
            if (spacing) add_text_attr(al, pango_attr_letter_spacing_new(spacing), from, i);
            spacing = value; from = i;
        }
        if (group != fit) {
            if (fit) add_fit(al, fit, base, i);
            fit = group; base = i;
        }
        if (i == end) break;
        i = (int)(g_utf8_next_char(text + i) - text);
        while (i < end && g_unichar_ismark(g_utf8_get_char(text + i))) i = (int)(g_utf8_next_char(text + i) - text);
    }
    if (run) *run = (struct serif_run){ end, weight, size, italic ? 0 : previous };
}
/* Pango removes half the first letter's tracking. Restore its intrinsic
   side bearing on the visual left, leaving any explicit tracking alone. */
static double serif_lead(const PangoLayoutLine *line, double size) {
    if (!line->runs) return 0;
    PangoItem *item = ((PangoGlyphItem *)line->runs->data)->item;
    int fit = item_fit(item);
    if (fit < SerifFits || (item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)) return 0;
    int weight = (fit - SerifFits) / SerifShapes;
    double extra = 0;
    const char *text = pango_layout_get_text(line->layout);
    serif_step(text, item->offset, serif_base(text + item->offset), size, weight == 2 ? 600 : weight ? 700 : 400, &extra);
    return size * extra / 2;
}
/* The rounded advances in the bundled face can put a word (or the next
   letter of a long word) on the wrong line. For simple labels compare
   both breaks using the exact pens and adjust the rounding allowance once. */
static void fit_break(PangoLayout *l, const struct ui_pens *pens, double width) {
    if (!pens || !have_ui_faces || !pango_layout_is_wrapped(l)) return;
    const char *text = pango_layout_get_text(l);
    int index = 0, original = pango_layout_get_width(l);
    if (original > G_MAXINT - WholeUnits) return;
    for (GSList *r = pango_layout_get_lines_readonly(l); r && r->next; r = r->next, index++) {
        PangoLayoutLine *line = r->data, *next = r->next->data;
        int start = line->start_index, end = next->start_index;
        if (next->is_paragraph_start || end <= start || !g_ascii_isalnum(text[end])) continue;
        int space = text[end - 1] == ' ', more = end + 1;
        if (space && (end - start == 1 || text[end - 2] == ' ')) continue;
        if (space) while (more - start < MostPens && g_ascii_isalnum(text[more])) more++;
        if (more - start >= MostPens || (space && text[more] && text[more] != ' ')) continue;
        double here = 0, through = 0;
        int i = start;
        for (; i < more; i++) {
            if ((!g_ascii_isalnum(text[i]) && text[i] != ' ') || (unsigned char)text[i + 1] >= 128) break;
            through += ui_step(pens, i == start ? 0 : text[i - 1], text[i], text[i + 1]);
            if (i + 1 == end - space) here = through;
        }
        if (i != more) continue;
        int change = here * PANGO_SCALE > original ? -WholeUnits : through <= width ? WholeUnits : 0;
        if (!change) continue;
        /* Changing the width invalidates the lines. Keep it only if this
           break moved in the expected direction without truncating text. */
        pango_layout_set_width(l, original + change);
        line = pango_layout_get_line_readonly(l, index);
        if (line && line->start_index == start && !pango_layout_is_ellipsized(l) && !exceeds_label_lines(l) &&
            (change > 0 ? start + line->length >= more : start + line->length < end))
            g_object_set_data(G_OBJECT(l), "isim-wider", GINT_TO_POINTER(change + WholeUnits - 3));
        else pango_layout_set_width(l, original);
        return;
    }
}
/* The bundled face omits the raised colon's kern during wrapping.
   A final time can appear to fit when its exact pens overflow.
   Require agreement with drawing before retrying just below the
   shaped width, and reject a change to any earlier break. */
static void fit_final_time(PangoLayout *l, const struct ui_pens *pens) {
    if (!pens || pens->tabular || !have_ui_faces || !pango_layout_is_wrapped(l)) return;
    const char *text = pango_layout_get_text(l);
    int index = pango_layout_get_line_count(l) - 1, original = pango_layout_get_width(l);
    PangoLayoutLine *last = pango_layout_get_line_readonly(l, index);
    if (!last || last->length >= MostPens) return;
    int start = last->start_index;
    const char *tail = text + start;
    if (!memchr(tail, ':', last->length)) return;
    const char *limit = tail + last->length, *word = limit;
    while (word > tail && word[-1] != ' ') word--;
    if (word == tail || !clock_word(word, limit)) return;
    double exact = single_line_width(tail, pens) * PANGO_SCALE;
    if (exact <= original || fabs(exact - last_line_width(l, pens)) > .001) return;
    PangoRectangle box;
    pango_layout_line_get_extents(last, NULL, &box);
    double shaped = box.width + round(pens->tracking * PANGO_SCALE);
    if (shaped <= 1 || shaped > original) return;
    int narrower = (int)shaped - 1, at = 0;
    int *starts = g_new(int, index + 1);
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next)
        starts[at++] = ((PangoLayoutLine *)r->data)->start_index;
    pango_layout_set_width(l, narrower);
    int fits = pango_layout_get_line_count(l) == index + 2 && !pango_layout_is_ellipsized(l) &&
               !exceeds_label_lines(l) && pango_layout_get_line_readonly(l, index + 1)->start_index == word - text;
    at = 0;
    for (GSList *r = pango_layout_get_lines_readonly(l); fits && r && at <= index; r = r->next)
        fits = ((PangoLayoutLine *)r->data)->start_index == starts[at++];
    g_free(starts);
    if (fits) {
        int wider = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(l), "isim-wider"));
        g_object_set_data(G_OBJECT(l), "isim-wider", GINT_TO_POINTER(wider + narrower - original));
    } else pango_layout_set_width(l, original);
}
static PangoLayout *layout_for_family(const char *utf8, const char *family, double size, double weight, int style, double maxw, int lines, int align) {
    int stretch = plain_stretch(family);
    if (stretch) family = NULL;
    else if (!family) stretch = box_stretch(align);
    int mono = style & 1;
    int optical = (style & OpticalSizing) && (!family || !*family);
    int is_ui = optical && utf8 && *utf8;
    int serif = serif_design(family, style);
    double scale = serif_scale(family);
    int fitted = serif && scale != 1;
    PangoLayout *l = pango_layout_new(optical || fitted ? optical_ctx : pctx);
    PangoFontDescription *fd = pango_font_description_new();
    char fam[512];
    if (family && *family) snprintf(fam, sizeof fam, "%s,%s", family, mono ? SYSTEM_MONO : SYSTEM_SANS);
    else snprintf(fam, sizeof fam, "%s", mono ? SYSTEM_MONO : SYSTEM_SANS);
    pango_font_description_set_family(fd, fam);
    pango_font_description_set_absolute_size(fd, size * scale * PANGO_SCALE);
    pango_font_description_set_weight(fd, pango_weight(weight));
    if (style & 2) pango_font_description_set_style(fd, PANGO_STYLE_ITALIC);
    if (stretch && !is_ui) {
        char axes[24]; snprintf(axes, sizeof axes, "wdth=%d.%d", stretch / 10, stretch % 10);
        pango_font_description_set_variations(fd, axes);
    }
    if (is_ui || serif || (style & 4)) {
        PangoAttrList *al = pango_attr_list_new();
        if (serif) pango_attr_list_insert(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)));
        if (fitted && utf8) serif_tracking(al, utf8, 0, (int)strlen(utf8), size, pango_weight(weight), 0, style & Italic, &(struct serif_run){ 0 });
        if (is_ui) system_font(fd, al, utf8, 0, (int)strlen(utf8), size, pango_weight(weight), style, stretch, 0, NULL);
        else if (style & TabularDigits) pango_attr_list_insert(al, pango_attr_font_features_new("tnum"));
        pango_layout_set_attributes(l, al);
        pango_attr_list_unref(al);
    }
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);
    pango_layout_set_text(l, utf8 ? utf8 : "", -1);
    if (style >> 9) pango_layout_set_spacing(l, (style >> 9) * (PANGO_SCALE / 64));
    set_visual_alignment(l, align);
    if (is_ui) l = ordered_label(l);
    text_width(l, maxw, lines, is_ui || fitted, style);
    struct ui_pens pens;
    const struct ui_pens *exact = is_ui && style_pens(&pens, size, pango_weight(weight), style, stretch) ? &pens : NULL;
    label_lines(l, lines, style, exact);
    if (is_ui && (style & BalanceLabel) && (style & BreakCharacters) != BreakCharacters && lines != 1 &&
        pango_layout_get_width(l) > 0 && !pango_layout_is_ellipsized(l) && pango_layout_get_line_count(l) > 1) {
        if (!(style & Hyphenates)) fit_break(l, exact, maxw);
        fit_final_time(l, exact);
        balance_label(l, pango_layout_get_text(l));
        close_ellipsis(l); fit_ellipsis(l, exact);
    }
    return l;
}
static double pixels_up(double v) { return ceil(v * px_scale - .0025) / px_scale; }
static double pixel(double v) { return floor(v * px_scale + .501) / px_scale; }       /* halves up */
/* At 10 and 11 pt, system text uses a whole-pixel origin and half-pixel advances. Colour glyphs and decorated runs need Pango's own drawing. */
enum glyph_placement { GLYPH_WHOLE, GLYPH_HALF };
static enum glyph_placement glyph_placement(const PangoGlyphItem *run, int *fixed) {
    PangoFontDescription *desc = pango_font_describe(run->item->analysis.font);
    const char *family = pango_font_description_get_family(desc);
    *fixed = family && !strcmp(family, "isim UI Mono");
    enum glyph_placement between = GLYPH_WHOLE;
    if (pango_font_description_get_size(desc) < 11.5 * px_scale * PANGO_SCALE) between = GLYPH_HALF;
    pango_font_description_free(desc);
    if (!between) return 0;
    hb_face_t *face = hb_font_get_face(pango_font_get_hb_font(run->item->analysis.font));
    if (hb_ot_color_has_png(face) || hb_ot_color_has_layers(face) ||
        hb_ot_color_has_svg(face) || hb_ot_color_has_paint(face)) return GLYPH_WHOLE;
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) {
        PangoAttrType type = ((PangoAttribute *)a->data)->klass->type;
        if (type == PANGO_ATTR_UNDERLINE || type == PANGO_ATTR_STRIKETHROUGH || type == PANGO_ATTR_OVERLINE || type == PANGO_ATTR_BACKGROUND ||
            type == PANGO_ATTR_SHAPE || type == PANGO_ATTR_RISE) return 0;
    }
    return between;
}
/* a run's own colour; without one the source stays as it is */
static void run_colour(const PangoGlyphItem *run) {
    const PangoColor *colour = NULL; int alpha = -1;
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) {
        const PangoAttribute *at = a->data;
        if (at->klass->type == PANGO_ATTR_FOREGROUND) colour = &((const PangoAttrColor *)at)->color;
        if (at->klass->type == PANGO_ATTR_FOREGROUND_ALPHA) alpha = ((const PangoAttrInt *)at)->value;
    }
    if (colour) {
        cairo_set_source_rgba(cr, colour->red / 65535., colour->green / 65535., colour->blue / 65535.,
                              alpha < 0 ? 1 : alpha / 65535.);
    } else if (alpha >= 0) {
        double r, g, b, a;
        if (cairo_pattern_get_rgba(cairo_get_source(cr), &r, &g, &b, &a) == CAIRO_STATUS_SUCCESS)
            cairo_set_source_rgba(cr, r, g, b, alpha / 65535.);
    }
}
/* Whether a run's letters are drawn from their outlines: not colour or bitmap glyphs, nor the box for a missing one. */
static int has_outlines(const PangoGlyphItem *run) {
    static GQuark known;
    if (!known) known = g_quark_from_static_string("isim-outlines");
    for (int i = 0; i < run->glyphs->num_glyphs; i++) if (run->glyphs->glyphs[i].glyph != PANGO_GLYPH_EMPTY && (run->glyphs->glyphs[i].glyph & PANGO_GLYPH_UNKNOWN_FLAG)) return 0;
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) if (((PangoAttribute *)a->data)->klass->type == PANGO_ATTR_SHAPE) return 0;
    PangoFont *font = run->item->analysis.font;
    int is = GPOINTER_TO_INT(g_object_get_qdata(G_OBJECT(font), known));
    if (!is) {
        hb_face_t *face = hb_font_get_face(pango_font_get_hb_font(font));
        static const hb_tag_t outlines[] = { HB_TAG('g', 'l', 'y', 'f'), HB_TAG('C', 'F', 'F', ' '), HB_TAG('C', 'F', 'F', '2') };
        is = 1;
        for (int i = 0; i < 3; i++) {
            hb_blob_t *table = hb_face_reference_table(face, outlines[i]);
            if (hb_blob_get_length(table)) is = 2;
            hb_blob_destroy(table);
        }
        if (hb_ot_color_has_png(face) || hb_ot_color_has_layers(face) || hb_ot_color_has_svg(face) || hb_ot_color_has_paint(face)) is = 1;
        g_object_set_qdata(G_OBJECT(font), known, GINT_TO_POINTER(is));
    }
    return is == 2;
}
static int decorated(const PangoGlyphItem *run) {
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) {
        PangoAttrType type = ((PangoAttribute *)a->data)->klass->type;
        if (type == PANGO_ATTR_UNDERLINE || type == PANGO_ATTR_STRIKETHROUGH || type == PANGO_ATTR_OVERLINE || type == PANGO_ATTR_BACKGROUND || type == PANGO_ATTR_SHAPE) return 1;
    }
    return 0;
}
/* The letters of a run as iOS draws them (see struct edge), from a pen on, in pixels of the target. */
static void show_letters(const PangoGlyphItem *run, double pen, int base) {
    PangoFont *font = run->item->analysis.font;
    const struct other_fit *fit = run_fit(run);
    unsigned style = fit ? (unsigned)item_fit(run->item) : 0;
    struct other_fit adjusted;
    /* Pango scales both axes when condensing a script. Recover the
       original em from its line-height attribute and undo the change
       in height alone. Keep the same weight and baseline as at text
       sizes. The ratio is part of the cached mask's identity. */
    if (style / 10 == Arabic || style / 10 == ArabicReh || style / 10 == Devanagari || (style / 10 == Thai && fit->loma_vowel)) {
        double size = item_int(run->item, PANGO_ATTR_ABSOLUTE_LINE_HEIGHT) * (2048. / (2444 * PANGO_SCALE));
        double actual = font_points(font) / fit->scale;
        /* Correct height only where the fallback advance was actually scaled. */
        int restore_height = fit->loma_vowel ? actual > .8 * size && actual < .98 * size :
                             style / 10 == Devanagari ? actual > 1.001 * size && actual < 1.1 * size :
                             actual > .9 * size && actual < 1.1 * size;
        if (size > 0 && restore_height) {
            unsigned restore = (unsigned)lround(size / actual * 16384);
            double ratio = restore / 16384.;
            adjusted = *fit;
            adjusted.tall *= ratio;
            adjusted.rise *= ratio;
            adjusted.up *= ratio;
            adjusted.base *= ratio;
            adjusted.body *= ratio;
            adjusted.loma_vowel *= ratio;
            fit = &adjusted;
            style |= restore << 10;
        }
    }
    /* HarfBuzz mark anchors scale vertically along with their outlines. */
    double y_scale = px_scale;
    if (fit && (run->item->analysis.script == PANGO_SCRIPT_ARABIC || run->item->analysis.script == PANGO_SCRIPT_HEBREW ||
                run->item->analysis.script == PANGO_SCRIPT_DEVANAGARI || run->item->analysis.script == PANGO_SCRIPT_THAI))
        y_scale *= fit->tall;
    GHashTable *masks = font_masks(font);
    int n = run->glyphs->num_glyphs, x0 = G_MAXINT, y0 = G_MAXINT, x1 = G_MININT, y1 = G_MININT;
    struct { const struct mask *m; int x, y; } some[64], *all = n > 64 ? g_malloc((gsize)n * sizeof *some) : some;
    double cx0, cy0, cx1, cy1; cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1);       /* the matrix is the identity */
    for (int i = 0; i < n; i++) {
        const PangoGlyphInfo *g = &run->glyphs->glyphs[i];
        double at = pen + g->geometry.x_offset * px_scale / PANGO_SCALE;
        int quarters = (int)floor(at * 4 + .5), x = quarters >> 2;
        all[i].m = NULL;
        pen += g->geometry.width * px_scale / PANGO_SCALE;
        if (g->glyph == PANGO_GLYPH_EMPTY) continue;
        const struct mask *m = kept_mask(masks, font, g->glyph, fit, quarters & 3, style);
        int y = base + (int)lround(g->geometry.y_offset * y_scale / PANGO_SCALE);
        if (!m->h || x + m->x >= cx1 || x + m->x + m->w <= cx0 || y + m->y >= cy1 || y + m->y + m->h <= cy0) continue;
        all[i].m = m; all[i].x = x; all[i].y = y;
        x0 = MIN(x0, x + m->x); x1 = MAX(x1, x + m->x + m->w); y0 = MIN(y0, y + m->y); y1 = MAX(y1, y + m->y + m->h);
    }
    cairo_surface_t *s = x1 > x0 && y1 > y0 ? cairo_image_surface_create(CAIRO_FORMAT_A8, x1 - x0, y1 - y0) : NULL;
    if (s && cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) {
        unsigned char *px = cairo_image_surface_get_data(s);
        int stride = cairo_image_surface_get_stride(s);
        for (int i = 0; i < n; i++) if (all[i].m) add_mask(px, stride, x1 - x0, y1 - y0, all[i].m, all[i].x - x0, all[i].y - y0);
        cairo_surface_mark_dirty(s);
        cairo_mask_surface(cr, s, x0, y0);
    }
    if (s) cairo_surface_destroy(s);
    if (all != some) g_free(all);
}
static int emoji_lift(const PangoGlyphItem *run);
/* Only take a whole, fitted colour run. Let Pango handle embedded shapes,
   unknown glyphs, ellipses and mixed runs. Empty selectors carry no ink. */
static int colour_emoji(const PangoGlyphItem *run) {
    if (!run->glyphs->num_glyphs || !run->glyphs->glyphs[0].attr.is_color ||
        !item_attr(run->item, PANGO_ATTR_ABSOLUTE_LINE_HEIGHT) || item_attr(run->item, PANGO_ATTR_SHAPE) ||
        (run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)) return 0;
    for (int i = 1; i < run->glyphs->num_glyphs; i++) {
        const PangoGlyphInfo *g = run->glyphs->glyphs + i;
        if (!g->attr.is_color && g->glyph != PANGO_GLYPH_EMPTY) return 0;
    }
    return 1;
}
static int flag_cluster(const char *p, const char *end) {
    gunichar c = g_utf8_get_char(p);
    if (c == 0x1f3f3 || c == 0x1f3f4) return 1;  /* white and black flag sequences */
    if (c < 0x1f1e6 || c > 0x1f1ff) return 0;
    const char *next = g_utf8_next_char(p);
    if (next >= end) return 0;
    c = g_utf8_get_char(next);
    return c >= 0x1f1e6 && c <= 0x1f1ff;
}
/* A bitmap strike includes transparent margins. Fit its height to the
   measured cell. Landscape flags span about 78% of the advance. Square
   glyphs use about 88% plus the transparent margins.
   Work in layout coordinates, keeping Pango's glyph IDs and positions.
   Paint neighbours at the same scale together, with bounded scratch space. */
static void show_bitmap_emoji(const PangoGlyphItem *run, cairo_scaled_font_t *scaled, const char *text, double x, double y) {
    hb_font_t *hb = pango_font_get_hb_font(run->item->analysis.font);
    hb_font_extents_t e = { 0 };
    hb_font_get_h_extents(hb, &e);
    double height = e.ascender - (double)e.descender, centre = (e.ascender + (double)e.descender) / 2;
    cairo_glyph_t batch[32];
    int n = 0;
    double scale = 1, pen = 0;
    cairo_translate(cr, x, y);
    for (int i = 0; i < run->glyphs->num_glyphs; i++) {
        const PangoGlyphInfo *g = run->glyphs->glyphs + i;
        double left = pen + g->geometry.x_offset;
        pen += g->geometry.width;
        if (g->glyph == PANGO_GLYPH_EMPTY) continue;
        int flag = flag_cluster(text + run->glyphs->log_clusters[i], text + run->item->length);
        double advance = hb_font_get_glyph_h_advance(hb, g->glyph);
        double ratio = height > 0 && advance > 0 ? CLAMP((flag ? .78 : .92) * advance / height, .8, 1.) : 1;
        if (n && (scale != ratio || n == (int)G_N_ELEMENTS(batch))) {
            cairo_show_glyphs(cr, batch, n);
            n = 0;
        }
        if (!n) {
            cairo_scale(cr, ratio / scale, ratio / scale);
            cairo_set_scaled_font(cr, scaled);
            scale = ratio;
        }
        double unit = scale * PANGO_SCALE;
        batch[n++] = (cairo_glyph_t){ g->glyph, (left + (1 - scale) * advance / 2) / unit,
                                     (g->geometry.y_offset - (1 - scale) * centre) / unit };
    }
    if (n) cairo_show_glyphs(cr, batch, n);
}
static void show_emoji(const PangoGlyphItem *run, const char *text, double x, double y) {
    PangoFont *font = run->item->analysis.font;
    y -= (run->y_offset + (double)emoji_lift(run)) / PANGO_SCALE;
    /* Intrinsic colours bypass the source alpha. Composite the finished
       run once, including on faces with several overlapping colour layers. */
    double r, g, b, alpha;
    if (cairo_pattern_get_rgba(cairo_get_source(cr), &r, &g, &b, &alpha) != CAIRO_STATUS_SUCCESS) alpha = 1;
    if (alpha <= 0) return;
    if (alpha < 1 || vibrant_text) {
        PangoRectangle ink;
        pango_glyph_string_extents(run->glyphs, font, &ink, NULL);
        cairo_new_path(cr);
        cairo_rectangle(cr, x + ink.x / (double)PANGO_SCALE - 2, y + ink.y / (double)PANGO_SCALE - 2,
                        ink.width / (double)PANGO_SCALE + 4, ink.height / (double)PANGO_SCALE + 4);
        cairo_clip(cr);
        cairo_push_group(cr);
        if (alpha < 1) cairo_set_source_rgb(cr, r, g, b);
    }
    cairo_scaled_font_t *scaled = PANGO_IS_CAIRO_FONT(font) && hb_ot_color_has_png(hb_font_get_face(pango_font_get_hb_font(font)))
        ? pango_cairo_font_get_scaled_font(PANGO_CAIRO_FONT(font)) : NULL;
    if (scaled && cairo_scaled_font_status(scaled) == CAIRO_STATUS_SUCCESS) {
        show_bitmap_emoji(run, scaled, text + run->item->offset, x, y);
    } else {
        cairo_move_to(cr, x, y);
        pango_cairo_show_glyph_string(cr, font, run->glyphs);
    }
    if (alpha < 1 || vibrant_text) {
        cairo_pop_group_to_source(cr);
        mark_intrinsic_alpha(alpha);
        cairo_paint_with_alpha(cr, alpha);
    }
}
/* Old FriBidi tables treat unassigned pictographs as strong Latin letters.
   In RTL text this can divide a single emoji into several directional runs.
   Only when a level change bisects an actual joined colour glyph, ask Pango
   to shape it separately. Keep the original text, line breaks and indices. */
static PangoLayout *isolated_run(const PangoGlyphItem *run) {
    if (!run->glyphs->num_glyphs || run->glyphs->glyphs[0].glyph != PANGO_GLYPH_EMPTY) return NULL;
    const PangoAttrShape *a = (const PangoAttrShape *)item_attr(run->item, PANGO_ATTR_SHAPE);
    return a && a->copy_func == ref_emoji_cell && a->logical_rect.width ? a->data : NULL;
}
/* Read only the attributes overlapping this cell. Keep the iterator for
   the next one so an RTL paragraph with many emoji stays linear. */
static PangoLayout *isolated_emoji(PangoLayout *l, PangoAttrIterator *it, const char *text, int start, int end) {
    PangoAttrList *attrs = pango_attr_list_new();
    do {
        int a, b;
        pango_attr_iterator_range(it, &a, &b);
        if (b <= start) continue;
        if (a >= end) break;
        GSList *active = pango_attr_iterator_get_attrs(it);
        for (GSList *r = active; r; r = r->next) {
            PangoAttribute *attr = r->data;
            /* Carry an attribute through an intervening paint change once. */
            if (a > start && attr->start_index < (unsigned)a) pango_attribute_destroy(attr);
            else add_text_attr(attrs, attr, MAX((int)attr->start_index - start, 0), MIN(attr->end_index, (unsigned)end) - start);
        }
        g_slist_free(active);
        if (b >= end) break;
    } while (pango_attr_iterator_next(it));
    PangoLayout *cell = pango_layout_new(optical_ctx);
    pango_layout_set_font_description(cell, pango_layout_get_font_description(l));
    pango_layout_set_attributes(cell, attrs);
    pango_attr_list_unref(attrs);
    pango_layout_set_text(cell, text + start, end - start);
    return cell;
}
/* Bidi ordering restarts at a paragraph boundary. Keep the same character
   indices in the original and the neutralized caret representation, even
   when an object replacement occupies a different number of UTF-8 bytes. */
static guint8 *emoji_levels(PangoLayout *layout, const char *text) {
    int chars = pango_layout_get_character_count(layout);
    if (!chars) return NULL;
    guint8 *levels = g_new0(guint8, chars);
    PangoDirection context = pango_context_get_base_dir(pango_layout_get_context(layout));
    int rtl = context == PANGO_DIRECTION_RTL || context == PANGO_DIRECTION_WEAK_RTL;
    gboolean automatic = pango_layout_get_auto_dir(layout);
    const char *p = text;
    int offset = 0, remaining = (int)strlen(text);
    while (remaining) {
        int end, next;
        if (pango_layout_get_single_paragraph_mode(layout)) end = next = remaining;
        else pango_find_paragraph_boundary(p, remaining, &end, &next);
        if (next <= 0 || next > remaining || end < 0 || next < end) { g_free(levels); return NULL; }
        int count = (int)g_utf8_strlen(p, end);
        int separator = (int)g_utf8_strlen(p + end, next - end);
        if (count > chars - offset || separator > chars - offset - count) { g_free(levels); return NULL; }
        if (count) {
            PangoDirection base = automatic ? (rtl ? PANGO_DIRECTION_WEAK_RTL : PANGO_DIRECTION_WEAK_LTR)
                                            : (rtl ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
            G_GNUC_BEGIN_IGNORE_DEPRECATIONS
            guint8 *part = pango_log2vis_get_embedding_levels(p, end, &base);
            G_GNUC_END_IGNORE_DEPRECATIONS
            if (!part) { g_free(levels); return NULL; }
            memcpy(levels + offset, part, count);
            g_free(part);
            if (automatic) rtl = base == PANGO_DIRECTION_RTL;
        }
        offset += count + separator;
        p += next;
        remaining -= next;
    }
    if (offset != chars) { g_free(levels); return NULL; }
    return levels;
}
static int text_pictograph(gunichar c, const char *from, const char *to) {
    const char *second = g_utf8_next_char(from);
    return second < to && g_utf8_get_char(second) == 0xfe0e && g_utf8_next_char(second) == to && is_emoji(c);
}
static int shape_emoji(PangoLayout *l, PangoAttrIterator *it, const char *text, const char *from, const char *to, PangoAttrList **changed) {
    PangoLayout *cell = isolated_emoji(l, it, text, from - text, to - text);
    PangoLayoutLine *line = pango_layout_get_line_readonly(cell, 0);
    PangoGlyphItem *run = line && line->runs ? line->runs->data : NULL;
    int text_variant = text_pictograph(g_utf8_get_char(from), from, to);
    /* A text selector can still resolve to a colour strike when the
       installed fonts provide no monochrome glyph for this character. */
    if (!run || line->runs->next || !run->glyphs->num_glyphs ||
        (!colour_emoji(run) && !(text_variant && has_outlines(run)))) {
        g_object_unref(cell);
        return 0;
    }
    if (!*changed) *changed = pango_attr_list_copy(pango_layout_get_attributes(l));
    PangoRectangle ink, log;
    pango_glyph_string_extents(run->glyphs, run->item->analysis.font, &ink, &log);
    int second = g_utf8_next_char(from) - text;
    add_text_attr(*changed, pango_attr_shape_new_with_data(&ink, &log, cell, ref_emoji_cell, g_object_unref),
                  from - text, second);
    if (second < to - text) {
        if (text_variant) {
            /* The selector belongs to the base glyph's face and must
               not introduce a second advance or letter-spacing step. */
            PangoFontDescription *face = pango_font_describe(run->item->analysis.font);
            pango_font_description_unset_fields(face, PANGO_FONT_MASK_SIZE);
            add_text_attr(*changed, pango_attr_font_desc_new(face), second, to - text);
            pango_font_description_free(face);
            add_text_attr(*changed, pango_attr_letter_spacing_new(0), second, to - text);
        }
        ink = (PangoRectangle){0};
        log.width = 0;
        add_text_attr(*changed, pango_attr_shape_new_with_data(&ink, &log, g_object_ref(cell), ref_emoji_cell, g_object_unref),
                      second, to - text);
    }
    return 1;
}
/* Unassigned pictographs are strong L in older bidi tables. They can
   move past adjacent words, or set the direction of the entire paragraph.
   For itemization use a known neutral four-byte pictograph, and only when
   a shape supplies the entire original glyph. This substitution preserves
   character and UTF-8 offsets. It never reaches the caller's text. */
static int strong_pictograph(gunichar c) {
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    return c >= 0x1f300 && is_emoji(c) && pango_unichar_direction(c) == PANGO_DIRECTION_LTR;
    G_GNUC_END_IGNORE_DEPRECATIONS
}
static PangoLayout *emoji_display(PangoLayout *l) {
    const char *text = pango_layout_get_text(l);
    PangoAttrList *orig = pango_layout_get_attributes(l);
    if (!orig || pango_layout_get_context(l) != optical_ctx || !strstr(text, "\xf0\x9f")) return NULL;
    char *neutral = NULL;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        if (!strong_pictograph(g_utf8_get_char(p))) continue;
        if (!neutral) neutral = g_strdup(text);
        g_unichar_to_utf8(0x1f44b, neutral + (p - text));
    }
    if (!neutral) return NULL;
    /* Pango gives the paragraphs before the first directional letter the
       direction of that later letter. If it is right to left, their own
       pictographs keep them left to right, so leave those in place. */
    int lead = 0, length = (int)strlen(text);
    PangoDirection first = PANGO_DIRECTION_NEUTRAL;
    if (!pango_layout_get_single_paragraph_mode(l)) while (lead < length) {
        int end, next;
        pango_find_paragraph_boundary(text + lead, length - lead, &end, &next);
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        first = pango_find_base_dir(neutral + lead, end);
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (first != PANGO_DIRECTION_NEUTRAL || next <= 0) break;
        lead += next;
    }
    if (first == PANGO_DIRECTION_RTL) memcpy(neutral, text, lead);
    else lead = 0;
    guint8 *levels = emoji_levels(l, text), *after = emoji_levels(l, neutral);
    const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(l, NULL);
    int different = 0, count = pango_layout_get_character_count(l);
    if (levels && after) for (int i = 0; i < count; i++) {
        if (levels[i] == after[i]) continue;
        /* Reversing a single grapheme between runs at lower levels
           leaves it in the same place relative to the words around it. */
        int low = MIN(levels[i], after[i]), next = i + 1;
        while (next < count && !breaks[next].is_cursor_position &&
               levels[next] == levels[i] && after[next] == after[i]) next++;
        if (!breaks[i].is_cursor_position || !breaks[next].is_cursor_position ||
            (i && MAX(levels[i - 1], after[i - 1]) > low) ||
            (next < count && MAX(levels[next], after[next]) > low)) {
            different = 1;
            break;
        }
        i = next - 1;
    }
    g_free(levels);
    g_free(after);
    if (!different) { g_free(neutral); return NULL; }

    PangoAttrList *changed = NULL;
    PangoAttrIterator *it = pango_attr_list_get_iterator(orig);
    int i = 0, replaced = 0;
    for (const char *p = text; *p; i++, p = g_utf8_next_char(p)) {
        if (p < text + lead || !strong_pictograph(g_utf8_get_char(p))) continue;
        const char *from = p, *to = p;
        int left = i;
        while (left && !breaks[left].is_cursor_position) { from = g_utf8_prev_char(from); left--; }
        do { to = g_utf8_next_char(to); i++; } while (*to && !breaks[i].is_cursor_position);
        p = g_utf8_prev_char(to);
        i--;
        int a, b;
        do {
            pango_attr_iterator_range(it, &a, &b);
            if (b > from - text) break;
        } while (pango_attr_iterator_next(it));
        const PangoAttrShape *shape = (const PangoAttrShape *)pango_attr_iterator_get(it, PANGO_ATTR_SHAPE);
        int fitted = shape ? shape->copy_func == ref_emoji_cell : shape_emoji(l, it, text, from, to, &changed);
        if (fitted) replaced = 1;
        else memcpy(neutral + (from - text), from, to - from);
    }
    pango_attr_iterator_destroy(it);
    PangoLayout *out = NULL;
    if (replaced) {
        out = pango_layout_copy(l);
        pango_layout_set_text(out, neutral, -1);
        if (changed) pango_layout_set_attributes(out, changed);
        if ((text_base_dir(text) == PANGO_DIRECTION_RTL) != (text_base_dir(neutral) == PANGO_DIRECTION_RTL)) {
            PangoAlignment align = pango_layout_get_alignment(l);
            if (align != PANGO_ALIGN_CENTER) pango_layout_set_alignment(out, align == PANGO_ALIGN_LEFT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
        }
        g_object_set_data(G_OBJECT(out), "isim-wider", g_object_get_data(G_OBJECT(l), "isim-wider"));
    }
    if (changed) pango_attr_list_unref(changed);
    g_free(neutral);
    return out;
}
/* Labels own a transient layout. TextKit instead keeps the original
   layout and caches its visual counterpart by layout and context serial. */
static PangoLayout *ordered_label(PangoLayout *l) {
    PangoLayout *out = emoji_display(l);
    if (!out) return l;
    g_object_unref(l);
    return out;
}
static void join_bidi_emoji(PangoLayout *l) {
    const char *text = pango_layout_get_text(l);
    if (!strstr(text, "\xf0\x9f") || (!strstr(text, "\u200d") && !strstr(text, "\xf0\x9f\x8f"))) return;
    guint serial = pango_layout_get_serial(l);
    if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(l), "isim-joined-emoji")) == serial) return;
    guint8 *levels = emoji_levels(l, text);
    if (!levels) return;
    PangoAttrList *orig = pango_layout_get_attributes(l), *changed = NULL;
    const PangoLogAttr *breaks = NULL;
    PangoAttrIterator *it = NULL;
    const char *p = text;
    for (int i = 0; *p; i++, p = g_utf8_next_char(p)) {
        if (!i || levels[i] == levels[i - 1]) continue;
        if (!breaks) breaks = pango_layout_get_log_attrs_readonly(l, NULL);
        if (breaks[i].is_cursor_position) continue;
        const char *from = p, *to = p;
        int left = i, right = i;
        while (left && !breaks[left].is_cursor_position) { from = g_utf8_prev_char(from); left--; }
        while (*to && !breaks[right].is_cursor_position) { to = g_utf8_next_char(to); right++; }
        if (cluster_presentation(g_utf8_get_char(from), from, to) != Emoji || !orig) continue;
        p = g_utf8_prev_char(to);
        i = right - 1;
        if (!it) it = pango_attr_list_get_iterator(orig);
        shape_emoji(l, it, text, from, to, &changed);
    }
    if (it) pango_attr_iterator_destroy(it);
    g_free(levels);
    if (changed) {
        pango_layout_set_attributes(l, changed);
        pango_attr_list_unref(changed);
    }
    g_object_set_data(G_OBJECT(l), "isim-joined-emoji", GUINT_TO_POINTER(pango_layout_get_serial(l)));
}
static int own_paint(const PangoGlyphItem *run, int normal, int optical) {
    return (normal && has_outlines(run)) || (optical && (colour_emoji(run) || isolated_run(run)));
}
static void offset_emoji(PangoLayoutLine *line, int direction);
/* Keep Pango in charge of decorations, unsupported faces and transformed
   outlines. Position fitted strikes in the layout's coordinate system. */
static void show_line(PangoLayoutLine *line, double x, double y) {
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    int letters = 0, rest = 0;
    int optical = pango_layout_get_context(line->layout) == optical_ctx;
    int normal = cairo_surface_get_type(cairo_get_group_target(cr)) == CAIRO_SURFACE_TYPE_IMAGE &&
                 !m.xy && !m.yx && fabs(m.xx - px_scale) < 1e-6 && fabs(m.yy - px_scale) < 1e-6;
    if (normal || optical)
        for (GSList *r = line->runs; r; r = r->next) {
            int own = own_paint(r->data, normal, optical);
            if (own) letters += ((PangoGlyphItem *)r->data)->glyphs->num_glyphs;
            if (!own || decorated(r->data)) rest = 1;
        }
    if (rest || !letters) {
        PangoGlyph *kept = letters ? g_new(PangoGlyph, letters) : NULL;
        int n = 0;
        for (GSList *r = line->runs; kept && r; r = r->next) if (own_paint(r->data, normal, optical)) {
            PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < s->num_glyphs; i++) { kept[n++] = s->glyphs[i].glyph; s->glyphs[i].glyph = PANGO_GLYPH_EMPTY; }
        }
        cairo_move_to(cr, x, y);
        /* Emoji alignment is in layout coordinates, even when a transform rules out pixel snapping. */
        if (optical) offset_emoji(line, -1);
        pango_cairo_show_layout_line(cr, line);
        if (optical) offset_emoji(line, 1);
        n = 0;
        for (GSList *r = line->runs; kept && r; r = r->next) if (own_paint(r->data, normal, optical)) {
            PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < s->num_glyphs; i++) s->glyphs[i].glyph = kept[n++];
        }
        g_free(kept);
    }
    if (!letters) return;
    double pen = x * m.xx + m.x0, emoji_x = x;
    int base = (int)lround(y * m.yy + m.y0);
    for (GSList *r = line->runs; r; r = r->next) {
        const PangoGlyphItem *run = r->data;
        PangoLayout *cell = optical ? isolated_run(run) : NULL;
        if (normal && has_outlines(run)) {
            cairo_save(cr);
            run_colour(run);
            cairo_identity_matrix(cr);
            show_letters(run, pen, base);
            cairo_restore(cr);
        } else if (optical && (cell || colour_emoji(run))) {
            const PangoGlyphItem *ink = cell ? pango_layout_get_line_readonly(cell, 0)->runs->data : run;
            cairo_save(cr);
            run_colour(run);
            /* A separately shaped glyph inherits the snapped pen of its
               layout cell. Its own glyph offsets still belong to the ink. */
            double dx = cell ? run->glyphs->glyphs[0].geometry.x_offset : 0;
            double x0 = emoji_x + (run->start_x_offset + dx) / PANGO_SCALE;
            if (cell && !colour_emoji(ink)) {
                if (normal) {
                    cairo_identity_matrix(cr);
                    show_letters(ink, pen + dx * px_scale / PANGO_SCALE, base);
                } else {
                    cairo_move_to(cr, x0, y);
                    pango_cairo_show_layout_line(cr, pango_layout_get_line_readonly(cell, 0));
                }
            } else show_emoji(ink, pango_layout_get_text(cell ? cell : line->layout), x0, y);
            cairo_restore(cr);
        }
        int width = pango_glyph_string_get_width(run->glyphs);
        pen += width * px_scale / PANGO_SCALE;
        emoji_x += (width + (double)run->start_x_offset + run->end_x_offset) / PANGO_SCALE;
    }
}
/* Centre colour ink on the capitals. A bitmap strike can sit high in
   small text and low in display text. Adjust both directions without
   moving the baseline, caret or fitted line box. */
static int emoji_lift(const PangoGlyphItem *run) {
    if (!run->glyphs->num_glyphs || !run->glyphs->glyphs[0].attr.is_color) return 0;
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) {
        PangoAttribute *attr = a->data;
        if (attr->klass->type != PANGO_ATTR_ABSOLUTE_LINE_HEIGHT) continue;
        hb_font_extents_t ext;
        if (!hb_font_get_h_extents(pango_font_get_hb_font(run->item->analysis.font), &ext)) break;
        double em = ((PangoAttrInt *)attr)->value * (2048. / 2444);
        return (int)lround((em * (1443. / 2048) - ext.ascender - ext.descender) / 2);
    }
    return 0;
}
static void offset_emoji(PangoLayoutLine *line, int direction) {
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        int dy = direction * emoji_lift(run);
        if (!dy) continue;
        for (int i = 0; i < run->glyphs->num_glyphs; i++) run->glyphs->glyphs[i].geometry.y_offset += dy;
    }
}
/* iOS draws each glyph of system text from a whole pixel (see glyph_placement), rounding its position down. x: the line's position in the
   text's own coordinates; ahead: how much of the line's width is before x (0 at the left, .5 centred, 1 at the right).
   The advances Pango adds up are rounded, which can put a letter on the wrong side of a pixel: with pens their exact sum
   decides, as long as it is about the same. Only the drawing offsets change, so lines measure and hit-test as before.
   Layouts are kept and drawn again: snap_undo puts the offsets back once the line is drawn. */
static _Thread_local struct { int n, room, *by; } snapped;
static void snap_undo(PangoLayoutLine *line) {
    int n = 0;
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
        for (int i = 0; i < s->num_glyphs && n < snapped.n; i++) s->glyphs[i].geometry.x_offset -= snapped.by[n++];
    }
    snapped.n = 0;
}
static int style_pens(struct ui_pens *pens, double size, int weight, int style, int stretch) {
    if (style & Monospaced) return 0;
    ui_pens_for(pens, size, weight, style & Italic ? UIItalic : style & RoundedDesign ? UIRounded : UIText, (style & TabularDigits) != 0);
    /* Scale only the em used for advances and kerning. Keep optical size and point tracking. */
    if (stretch) pens->size *= stretch / 1000.;
    return 1;
}
/* How far each letter's exact pen is from where the layout has it, in Pango units: the faces hold whole units of the font.
   Returns one offset per glyph and, when the entire line is known, one for its end after the last glyph. */
static int pens_away(PangoLayoutLine *line, const struct ui_pens *pens, double *away) {
    if (!pens || line->length >= MostPens) return 0;
    const char *text = pango_layout_get_text(line->layout);
    double at = 0, exact = 0, last = 0;
    gunichar earlier = 0, before = 0;
    int count = 0, complete = 1;
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        for (int i = 0; i < run->glyphs->num_glyphs && count < MostPens; i++) {
            const PangoGlyphInfo *g = &run->glyphs->glyphs[i];
            gunichar c = run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS ? 0x2026 : g_utf8_get_char(text + run->item->offset + run->glyphs->log_clusters[i]);
            /* An invisible selector has no pen of its own. Keep the base
               for the next kerning pair, retaining one offset per glyph. */
            if (g->glyph == PANGO_GLYPH_EMPTY && !g->geometry.width && (c == 0xfe0e || c == 0xfe0f)) {
                if (!r->next && i + 1 == run->glyphs->num_glyphs) at += selector_bearing(line);
                away[count] = count ? away[count - 1] : 0;
                count++;
                continue;
            }
            double now = at + g->geometry.x_offset, step = before ? ui_step(pens, earlier, before, c) * PANGO_SCALE : -1;
            double kern = !pens->tabular && ui_raised_colon(earlier, before, c) ? ui_raised_kern(pens, c) * PANGO_SCALE : 0, off = fabs(step - (now - last));
            /* a letter of another font, or with spacing of its own, is where the layout puts it */
            int known = step >= 0 && fmin(off, fabs(step - kern - (now - last))) <= .1 * PANGO_SCALE / px_scale;
            if (count && !known) complete = 0;
            exact += known ? step : now - last;
            last = now;
            away[count++] = exact - now;
            at += g->geometry.width;
            earlier = before; before = c;
        }
    }
    /* The last glyph has no following origin to compare against. Pango omitted half
       the tracking at either end, which the caller puts back when measuring. As
       between letters, keep the layout's advance for a different face or spacing. */
    if (complete && count && count < MostPens && line->resolved_dir == PANGO_DIRECTION_LTR) {
        double step = ui_step(pens, earlier, before, 0) * PANGO_SCALE;
        double own = at - last + round(pens->tracking * PANGO_SCALE);
        if (step >= 0 && fabs(step - own) <= .1 * PANGO_SCALE / px_scale)
            away[count++] = exact - last + step - own;
    }
    return count;
}
/* Square fallback faces keep their original cell advance when we add
   weight. Alternating rounded advances can close the smaller gaps
   between the thicker stems. Snap the start once and let the quarter-
   pixel masks in show_letters preserve the spacing of the whole run. */
static int expanded_cells(const PangoGlyphItem *run) {
    int id = item_fit(run->item), face = id / 10;
    if (id % 10 <= 4 || (face != Ideographs && face != Kana && face != Syllables)) return 0;
    const struct other_fit *fit = run_fit(run);
    return (fit->across > 0 || fit->up > 0) && has_outlines(run);
}
static void snap_glyphs(PangoLayoutLine *line, double x, double ahead, const struct ui_pens *pens) {
    double unit = PANGO_SCALE / px_scale, pen = x * PANGO_SCALE, away[MostPens];
    int count = pens_away(line, pens, away);
    double error = count ? away[count - 1] : 0, lean = 0;
    int n = 0, all = 0;
    snapped.n = 0;
    for (GSList *r = line->runs; r; r = r->next) all += ((PangoGlyphItem *)r->data)->glyphs->num_glyphs;
    /* A fully measured line starting at the left edge has no Pango rounding in
       its pen positions. Even a fraction just below a pixel belongs to its left. */
    int precise = count > all && !ahead;
    if (all > snapped.room) {
        int *by = realloc(snapped.by, 2 * (size_t)all * sizeof *by);
        if (!by) return;
        snapped.by = by; snapped.room = 2 * all;
    }
    int cells = 0;
    double cell_offset = 0;
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        int fixed;
        enum glyph_placement between = glyph_placement(run, &fixed);
        /* Pango divides a cell's extra space between both bearings.
           Shift its ink to put the gap on the requested side, unless
           the line break already removed the leading half. */
        int inset = run->item->offset == line->start_index || (run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)
            ? 0 : item_int(run->item, inset_class.type);
        /* Fixed cells have an integral advance in Pango units at integral point sizes. They can
           land just below a pixel, so skip the tolerance used for rounded proportional advances. */
        double tolerance = precise || fixed ? 1e-8 : .02;
        int next_cells = between == GLYPH_WHOLE && expanded_cells(run);
        if (next_cells && !cells) cell_offset = floor(pen / unit + tolerance) * unit - pen;
        cells = next_cells;
        for (int i = 0; i < run->glyphs->num_glyphs; i++, n++) {
            PangoGlyphGeometry *g = &run->glyphs->glyphs[i].geometry;
            double at = pen + g->x_offset, real = n < count ? at + away[n] - ahead * error : at;
            real += inset;
            double target = real;
            if (cells) target += cell_offset;
            else if (between == GLYPH_HALF) {
                if (!n) lean = floor(real / unit + .02) * unit - real;
                target = floor((real + lean) / unit * 2 + tolerance) * unit / 2;
            } else if (between == GLYPH_WHOLE) {
                target = floor(real / unit + (n < count && !precise ? .002 : tolerance)) * unit;
            }
            snapped.by[n] = (int)lround(target - at);
            g->x_offset += snapped.by[n];
            pen += g->width;
        }
    }
    snapped.n = n;
}
/* text is measured with the screen's pixel scale, as it will be drawn: glyph advances differ at 1x, 2x and 3x
   (hinting, optical sizes), and a line measured at another scale can wrap or truncate when drawn */
/* A translation alone changes Pango's context serial and forces every retained
   layout to reshape. The screen and measurement surfaces share font options.
   Always resync offscreen targets and nonstandard transforms in both directions. */
static int sync_optical_context(cairo_t *target, int measuring) {
    static int standard;
    cairo_matrix_t m;
    cairo_get_matrix(target, &m);
    int normal = (measuring || target == screen_cr) && m.xx == px_scale && m.yy == px_scale &&
                 !m.xy && !m.yx && cairo_surface_get_type(cairo_get_group_target(target)) == CAIRO_SURFACE_TYPE_IMAGE &&
                 cairo_image_surface_get_format(cairo_get_group_target(target)) == CAIRO_FORMAT_ARGB32;
    const PangoMatrix *prev = pango_context_get_matrix(optical_ctx);
    if (normal && standard && prev && prev->xx == m.xx && prev->yy == m.yy && !prev->xy && !prev->yx)
        return 0;
    pango_cairo_update_context(target, optical_ctx);
    standard = normal;
    return 1;
}
static void measure_context(void) {
    static cairo_t *mcr;
    if (!mcr) { cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1); mcr = cairo_create(s); cairo_surface_destroy(s); }
    cairo_identity_matrix(mcr); cairo_scale(mcr, px_scale, px_scale);
    prepare_text(mcr);
    pango_cairo_update_context(mcr, pctx);
    sync_optical_context(mcr, 1);
}
/* After the slots fill, a later face can change the nearest match for an
   intermediate optical size without necessarily changing Pango's serial. */
static int ui_label_stable(double size, int style) {
    if (size <= 17 || size >= 28 || (style & Monospaced) ||
        (style & (Italic | RoundedDesign)) == RoundedDesign) return 1;
    int italic = !!(style & Italic);
    pthread_mutex_lock(&ui_lock);
    int room = ui.between[italic] < (italic ? UIItalicBetween : UIBetween);
    pthread_mutex_unlock(&ui_lock);
    return room;
}
struct label_size {
    guint serial;
    double scale, size, maxw, width, height;
    int weight, style, lines;
    char text[128];
};
ISIM_GUEST_ABI void isim_text_measure_f(const char *utf8, const char *family, double size, double weight, int mono, double maxw, int lines, double *w, double *h) {
    /* A single FIFO misses every label on repeated passes over a long
       list. Group by text, retaining the full key comparison on a hit. */
    enum { Sets = 61 };
    static GPrivate cache = G_PRIVATE_INIT(g_free);
    struct label_set {
        struct label_size labels[8];
        unsigned next;
        guint16 hits, misses;
    } *set = NULL;
    measure_context();
    guint serial = 0;
    if ((mono & OpticalSizing) && (!family || !*family) && utf8 && *utf8 && w != h && strnlen(utf8, sizeof set->labels[0].text) < sizeof set->labels[0].text) {
        struct label_set *sets = g_private_get(&cache);
        if (!sets) {
            sets = g_try_new0(struct label_set, Sets);
            if (sets) g_private_set(&cache, sets);
        }
        if (sets) {
            serial = pango_context_get_serial(optical_ctx);      /* includes changes to the font map */
            guint64 width_bits, size_bits;
            memcpy(&width_bits, &maxw, sizeof width_bits);
            memcpy(&size_bits, &size, sizeof size_bits);
            guint hash = g_str_hash(utf8) + mono + lines + pango_weight(weight);
            set = &sets[(hash + (width_bits >> 32) + (size_bits >> 32)) % Sets];
        }
        for (unsigned i = 0; set && i < G_N_ELEMENTS(set->labels); i++) {
            const struct label_size *v = &set->labels[i];
            if (v->serial == serial && v->scale == px_scale && v->size == size && v->maxw == maxw &&
                v->weight == pango_weight(weight) && v->style == mono && v->lines == lines && !strcmp(v->text, utf8)) {
                if (++set->hits == G_N_ELEMENTS(set->labels)) set->misses = 0;
                *w = v->width; *h = v->height;
                return;
            }
        }
    }
    PangoLayout *l = layout_for_family(utf8, family, size, weight, mono, maxw, lines, 0);
    PangoRectangle log; pango_layout_get_extents(l, NULL, &log);
    *w = (double)log.width / PANGO_SCALE; *h = (double)log.height / PANGO_SCALE;
    if (serif_design(family, mono)) {
        *w = optical_width(l, *w, maxw, NULL, 0);
        *h = pixels_up(serif_height(l, size));
    } else if (pango_layout_get_context(l) == optical_ctx) {          /* UIKit rounds up to whole pixels */
        struct ui_pens pens;
        *w = optical_width(l, *w, maxw, utf8 && *utf8 && style_pens(&pens, size, pango_weight(weight), mono, plain_stretch(family)) ? &pens : NULL, 0); *h = pixels_up(*h - lines_excess(l, size, 1));
        /* Balancing can force a break that disappears at the measured width.
           Rebuild without that break: a copy would retain its space attribute.
           Keep the offered width if drawing would hide different letters. */
        if (lines > 1 && (mono & BalanceLabel) && *w < maxw && pango_layout_is_ellipsized(l) &&
            pango_layout_get_ellipsize(l) == PANGO_ELLIPSIZE_END) {
            PangoLayout *again = layout_for_family(utf8, family, size, weight, mono, *w, lines, 0);
            GSList *a = pango_layout_get_lines_readonly(l), *b = pango_layout_get_lines_readonly(again);
            for (; a && b; a = a->next, b = b->next) {
                PangoLayoutLine *x = a->data, *y = b->data;
                if (x->start_index != y->start_index || ellipsis_offset(x) != ellipsis_offset(y)) break;
            }
            if (a || b) *w = maxw;
            g_object_unref(again);
        }
    } else { *w = ceil(*w); *h = ceil(*h); }
    if (serial && ui_label_stable(size, mono) && g_utf8_validate(utf8, -1, NULL)) {
        /* Fill at full speed after a run of hits or a context change. On
           sustained overflow rotate once per set of misses, so a repeated
           scan can reuse most entries before they're replaced. */
        unsigned ways = G_N_ELEMENTS(set->labels);
        set->hits = 0;
        if (set->labels[set->next].serial != serial) set->misses = 0;
        unsigned n = set->misses++;
        if (n < ways || !(n % ways)) set->next = (set->next + 1) % ways;
        struct label_size *v = &set->labels[set->next];
        *v = (struct label_size){ serial, px_scale, size, maxw, *w, *h, pango_weight(weight), mono, lines, { 0 } };
        g_strlcpy(v->text, utf8, sizeof v->text);
    }
    g_object_unref(l);
}
ISIM_GUEST_ABI void isim_text_end_point_f(const char *utf8, const char *family, double size, double weight, int mono, double maxw, double *x, double *y) {
    measure_context();
    PangoLayout *l = layout_for_family(utf8, family, size, weight, mono, maxw, 0, 0);
    PangoRectangle pos; pango_layout_index_to_pos(l, (int)strlen(utf8), &pos);
    *x = pos.x / (double)PANGO_SCALE; *y = pos.y / (double)PANGO_SCALE;
    /* Pango leaves half of the letter spacing out at each end of a line; the next letter starts after all of it. */
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    if ((mono & OpticalSizing) && attrs) {
        int line, line_x, end = (int)strlen(utf8);
        pango_layout_index_to_line_x(l, end, 0, &line, &line_x);
        /* Like line_start, draw_box places every left-aligned line at zero in a fixed width.
           index_to_pos includes Pango's paragraph offset when the direction changes. */
        int serif = serif_design(family, mono);
        if ((serif || pango_layout_get_context(l) == optical_ctx) && pango_layout_get_width(l) >= 0) *x = line_x / (double)PANGO_SCALE;
        if (serif) *y = serif_top(l, size, line);
        else if (pango_layout_get_context(l) == optical_ctx) {
            if (line) line_metrics(l, size, 1, NULL, y);
            else *y = 0;
        }
        const PangoLayoutLine *last = pango_layout_get_line_readonly(l, line);
        if (*x > 0 && last && last->length) {
            double spacing = .5 * (letter_spacing_at(attrs, last->start_index) + letter_spacing_at(attrs, end - 1)) / PANGO_SCALE;
            *x += visual_spacing(last, spacing);
        }
    }
    g_object_unref(l);
}
/* iOS draws a label into its layer's own bitmap, at the screen's scale and from the bitmap's corner, and then places that
   bitmap. In a view between two pixels, or a scaled one (a sheet over which another opened, a pressed button), the text's
   pixels are thus mixes of the bitmap's. For a view on whole pixels, which most are, the text is drawn directly. */
struct text_bitmap { cairo_surface_t *surface; cairo_t *outer; double left, top, corner, tall; };
/* x, y: the layer's corner; moved to a whole pixel where the text is drawn directly. room: how far outside of the box,
   which is w by h, glyphs may reach. All in points. tall: the layer's height as part of its bitmap's, which has whole
   pixels and is squeezed into the layer. */
static void text_bitmap_begin(struct text_bitmap *t, double *x, double *y, double w, double h, double tall, double room) {
    *t = (struct text_bitmap){ .corner = *y, .tall = tall };
    /* Keep native glyphs and selectable text on vector output. */
    if (cairo_surface_get_type(cairo_get_group_target(cr)) != CAIRO_SURFACE_TYPE_IMAGE) return;
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    int turned = m.xy || m.yx || m.xx <= 0 || m.yy <= 0;
    if (!(hypot(m.xx, m.yx) > .05 * px_scale && hypot(m.xy, m.yy) > .05 * px_scale)) return;
    double left = *x * m.xx + m.x0, top = *y * m.yy + m.y0, dx = left - floor(left + .5), dy = top - floor(top + .5);
    int same = !turned && fabs(m.xx / px_scale - 1) < 1e-6 && fabs(m.yy / px_scale - 1) < 1e-6;
    if (same && fabs(dx) < .1 && fabs(dy) < .1 && h * (1 - tall) * px_scale < .02) {
        *x -= dx / m.xx; *y -= dy / m.yy;
        return;
    }
    double x0, y0, x1, y1;                      /* only what can be seen */
    cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
    double away = 2 / px_scale;
    x0 = floor((fmax(x0 - away, *x - room) - *x) * px_scale); y0 = floor((fmax(y0 - away, *y - room) - *y) * px_scale);
    x1 = ceil((fmin(x1 + away, *x + w + room) - *x) * px_scale); y1 = ceil((fmin(y1 + away, *y + h + room) - *y) * px_scale);
    if (!(x1 > x0 && y1 > y0) || x1 - x0 > 8192 || y1 - y0 > 8192) return;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)(x1 - x0), (int)(y1 - y0));
    cairo_t *c = cairo_create(s);
    if (cairo_status(c) != CAIRO_STATUS_SUCCESS) { cairo_destroy(c); cairo_surface_destroy(s); return; }
    cairo_font_options_t *options = cairo_font_options_create();
    cairo_surface_get_font_options(cairo_get_target(cr), options);
    cairo_set_font_options(c, options);
    cairo_font_options_destroy(options);
    cairo_set_source(c, cairo_get_source(cr));
    t->left = *x + x0 / px_scale; t->top = *y + y0 / px_scale;
    cairo_scale(c, px_scale, px_scale);
    cairo_translate(c, -t->left, -t->top);
    t->surface = s; t->outer = thread_cr;
    thread_cr = c;
}
static void text_bitmap_end(struct text_bitmap *t) {
    if (!t->surface) return;
    cairo_destroy(thread_cr);
    thread_cr = t->outer;
    cairo_save(cr);
    cairo_translate(cr, t->left, t->corner + t->tall * (t->top - t->corner));
    cairo_scale(cr, 1 / px_scale, t->tall / px_scale);
    /* Move colour coverage with a scaled, rotated or subpixel text layer. */
    cairo_surface_t *mask = vibrant_text ? isim_host_intrinsic_mask(t->surface) : NULL;
    if (mask) {
        cairo_set_source_surface(cr, mask, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        mark_intrinsic();
    }
    cairo_set_source_surface(cr, t->surface, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(t->surface);
}
/* text on glass goes through a group; room as above */
static int text_ink_begin(double x, double y, double w, double h, double room, const double *rgba) {
    int on = isim_host_on_glass(x, y, w, h);
    if (!on) return 0;
    cairo_save(cr);
    cairo_new_path(cr);
    cairo_rectangle(cr, x - room, y - room, w + 2 * room, h + 2 * room);
    cairo_clip(cr);
    cairo_push_group(cr);
    return on | isim_host_bar_ink(rgba);
}
static void text_ink_end(int ink) {
    if (!ink) return;
    isim_host_pop_ink(ink);
    cairo_restore(cr);
}
/* Place the baseline at UIFont's ascent, independent of the substitute face. */
static double serif_baseline(PangoLayout *l, double size, int line) {
    /* With explicit line spacing, each line is offset from the first
       snapped baseline. Rounding the cumulative offset up once prevents
       downward drift in a long paragraph. */
    double top = serif_top(l, size, line), ascent = 1950 / 2048. * size;
    return pango_layout_get_spacing(l) > 0 ? pixel(ascent) + pixels_up(top) : pixel(top + ascent);
}
static void draw_serif(PangoLayout *l, double x, double y, double size, int align) {
    PangoLayoutIter *it = pango_layout_get_iter(l);
    double ahead = align == 1 ? .5 : align == 2;
    int n = 0;
    do {
        PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
        PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
        double left = x + line_start(l, line, &box, ahead), baseline = y + serif_baseline(l, size, n++);
        if (pango_layout_get_context(l) == optical_ctx) show_line(line, left + serif_lead(line, size), baseline);
        else {
            cairo_move_to(cr, left, baseline);
            pango_cairo_show_layout_line(cr, line);
        }
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
}
/* Direct system text can contain a colour symbol or an isolated
   emoji cell as well. Give those the same ink and alpha as TextKit. */
static int has_colour_run(PangoLayout *l) {
    if (pango_layout_get_context(l) != optical_ctx) return 0;
    for (GSList *p = pango_layout_get_lines_readonly(l); p; p = p->next)
        for (GSList *r = ((PangoLayoutLine *)p->data)->runs; r; r = r->next)
            if (colour_emoji(r->data) || isolated_run(r->data)) return 1;
    return 0;
}
ISIM_GUEST_ABI void isim_tl_draw(void *t, double x, double y, const double *rgba);
ISIM_GUEST_ABI void isim_text_draw_f(const char *utf8, const char *family, double x, double y, double w, double size, double weight, int mono, int align, int lines, const double *rgba) {
    prepare_text(cr);
    pango_cairo_update_context(cr, pctx);
    if (mono & OpticalSizing) sync_optical_context(cr, 0);
    PangoLayout *l = layout_for_family(utf8, family, size, weight, mono, w, lines, align);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    if (serif_design(family, mono)) draw_serif(l, x, y, size, align);
    else if (has_colour_run(l)) isim_tl_draw(l, x, y, rgba);
    else {
        cairo_move_to(cr, x, y);
        pango_cairo_show_layout(cr, l);
    }
    g_object_unref(l);
}
static double snapped_baseline(double y) { return floor(y * px_scale + .5065) / px_scale; }
/* The system's heavier title stroke is about three fifths of a weight step.
   Use the same variable face so the shaped glyph indices remain valid. */
static void show_graded_line(PangoLayoutLine *line, double x, double y, double size, int weight) {
    PangoContext *ctx = pango_layout_get_context(line->layout);
    g_autoptr(PangoFont) nominal = pango_context_load_font(ctx, pango_layout_get_font_description(line->layout));
    g_autoptr(PangoFontDescription) fd = pango_font_description_new();
    g_autoptr(PangoAttrList) attrs = pango_attr_list_new();
    system_font(fd, attrs, "", 0, 0, size, weight + 60, OpticalSizing, 0, 0, NULL);
    g_autoptr(PangoFont) strong = pango_context_load_font(ctx, fd);
    struct ink_grade saved = ink_grade;
    if (nominal && strong && nominal != strong &&
        hb_face_get_glyph_count(hb_font_get_face(pango_font_get_hb_font(nominal))) ==
        hb_face_get_glyph_count(hb_font_get_face(pango_font_get_hb_font(strong))))
        ink_grade = (struct ink_grade){ nominal, strong };
    show_line(line, x, y);
    ink_grade = saved;
}
/* Measure and draw a centered UIKit system line box with a single Pango
   layout. Measure at the drawing transform, including scaled sheets, and
   use the actual line height for fallback scripts and emoji. */
ISIM_GUEST_ABI void isim_text_draw_box(const char *text, const double box[4], double size, double weight,
                                       int style, int align, int lines, const double *rgba) {
    prepare_text(cr);
    struct text_bitmap bitmap = { 0 };
    int grade = (unsigned)align - IsimBoxGrade <= 2;
    if (grade) align &= 7;
    double x = box[0], y = box[1], room = box[3];
    int ink = text_ink_begin(x, y, box[2], box[3], size, rgba);
    if (style & OpticalSizing) {
        room = pixels_up(box[3]);
        text_bitmap_begin(&bitmap, &x, &y, box[2], room, room > 0 ? box[3] / room : 1, size);
        sync_optical_context(cr, 0);
    } else pango_cairo_update_context(cr, pctx);
    PangoLayout *l = layout_for_family(text, NULL, size, weight, style, box[2], lines, align);
    /* UIKit rounds the text's height up to whole pixels, half of the space
       left over and the ascender to the nearest pixel. Later baselines go on
       the pixel nearest to where they are without that rounding, or follow
       at whole pixels where lines are spaced (as SwiftUI spaces them). A line that a
       fallback font made taller keeps the extra room above its baseline. */
    int logical;
    pango_layout_get_size(l, NULL, &logical);
    int label = (style & BalanceLabel) && !(style & Hyphenates) && !pango_layout_get_spacing(l);
    int gaps = label ? pango_layout_get_line_count(l) - 1 : 0;
    double advance = 0;
    if (style & OpticalSizing) logical -= (int)(line_metrics(l, size, 1, gaps > 1 ? &advance : NULL, NULL) * PANGO_SCALE);
    double height = pixels_up(logical / (double)PANGO_SCALE);
    if (style & Hyphenates) room = fmin(room, height);        /* SwiftUI text starts at the top of its frame */
    double top = pixel(.5 * fmax(0, room - height));
    PangoLayoutIter *it = pango_layout_get_iter(l);
    PangoRectangle own; pango_layout_iter_get_line_extents(it, NULL, &own);
    int plain = plain_line(it, own.height, size, style & OpticalSizing);
    double first = line_baseline(it, &own, style & OpticalSizing ? size : 0, 1);
    double origin = top + (plain ? pixel(.952 * size) : pixel(first));
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    struct ui_pens pens;
    int stretch = box_stretch(align);
    if (stretch) align &= 7;
    int exact_pens = style_pens(&pens, size, pango_weight(weight), style, stretch);
    int n = 0;
    double excess = 0, spacing = pango_layout_get_spacing(l) / (double)PANGO_SCALE;
    /* Centre a UIKit label once. All its lines share the same pixel-aligned top.
       SwiftUI places text in its own measured frame. */
    double exact = (style & Hyphenates ? .5 * fmax(0, room - logical / (double)PANGO_SCALE) : top) + 1950 / 2048. * size;
    /* A text style's own leading makes its lines a whole number of points apart; spacing asked for comes on top of a line
       height in whole pixels. */
    double pitch = 2444 / 2048. * size + spacing;
    if (fabs(pitch - round(pitch)) > .01) pitch = pixels_up(2444 / 2048. * size) + spacing;
    int evenly = plain && spacing != 0;
    /* Spread the pixel distance between a uniform UILabel's first and last
       baselines over its gaps. Round each offset once, not each advance. */
    if (plain && advance > 0 && logical / (double)PANGO_SCALE <= room) {
        double last = snapped_baseline(exact + gaps * advance);
        pitch = (last - origin) / gaps;
        evenly = 1;
    }
    do {
        PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
        double baseline = line_baseline(it, &line, style & OpticalSizing ? size : 0, 1);
        if (n) {
            baseline -= excess;
            /* A blank or tall fallback line breaks the regular pitch. Keep its
               measured offset, and carry the difference through later lines. */
            if (evenly && spacing && !plain_line(it, line.height, size, style & OpticalSizing)) evenly = 0;
            if (evenly) baseline = first + pixel(n * pitch);
            else if (plain && logical / (double)PANGO_SCALE <= room) baseline = snapped_baseline(exact + baseline - first) - origin + first;
            else baseline = floor((origin + baseline - first) * px_scale + .2) / px_scale - origin + first;
        }
        n++;
        if (style & OpticalSizing) excess += line_excess(it, line.height, size, 1);
        double from = line.x / (double)PANGO_SCALE;
        if (style & OpticalSizing) {
            double ahead = align == 1 ? .5 : align == 2;
            from = line_start(l, pango_layout_iter_get_line_readonly(it), &line, ahead);
            snap_glyphs(pango_layout_iter_get_line(it), from, ahead, exact_pens ? &pens : NULL);
        }
        PangoLayoutLine *row = pango_layout_iter_get_line_readonly(it);
        if (grade && style == OpticalSizing) show_graded_line(row, x + from, y + origin + baseline - first, size, pango_weight(weight));
        else show_line(row, x + from, y + origin + baseline - first);
        if (style & OpticalSizing) snap_undo(pango_layout_iter_get_line(it));
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
    g_object_unref(l);
    text_bitmap_end(&bitmap);
    text_ink_end(ink);
}
ISIM_GUEST_ABI void isim_text_measure(const char *utf8, double size, double weight, int mono, double maxw, int lines, double *w, double *h) { isim_text_measure_f(utf8, NULL, size, weight, mono, maxw, lines, w, h); }
ISIM_GUEST_ABI void isim_text_end_point(const char *utf8, double size, double weight, int mono, double maxw, double *x, double *y) { isim_text_end_point_f(utf8, NULL, size, weight, mono, maxw, x, y); }
ISIM_GUEST_ABI void isim_text_draw(const char *utf8, double x, double y, double w, double size, double weight, int mono, int align, int lines, const double *rgba) { isim_text_draw_f(utf8, NULL, x, y, w, size, weight, mono, align, lines, rgba); }

/* UIFont weights (-1...1) <-> OpenType weights (100...900) */
static double uifont_weight(int ot) {
    static const struct { int ot; double w; } t[] = { {100, -0.8}, {200, -0.6}, {300, -0.4}, {400, 0}, {500, 0.23}, {600, 0.3}, {700, 0.4}, {800, 0.56}, {900, 0.62} };
    double best = 0; int bd = 10000;
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) { int d = abs(t[i].ot - ot); if (d < bd) { bd = d; best = t[i].w; } }
    return best;
}
/* isim's own UI fonts (fonts/: Adwaita Sans and Mono, OFL), installed next to the runtime in ../share/fonts, so text
   looks and measures the same on every distribution; host fonts stay the fallback (emoji, other scripts). */
#ifdef __GLIBC__
/* The launcher first runs --os-check in a separate process. glibc passes
   argv to constructors, so the version check can skip loading fonts. */
__attribute__((constructor)) static void bundled_fonts(int argc, char **argv, char **envp) {
    if (argc == 2 && !strcmp(argv[1], "--os-check")) return;
#else
__attribute__((constructor)) static void bundled_fonts(void) {
#endif
    char self[PATH_MAX]; int n = isim_self_path(self, sizeof self);
    if (n <= 0) return;
    self[n] = 0;
    char *slash = strrchr(self, '/'); if (!slash) return;
    *slash = 0;
    char dir[PATH_MAX + 32]; snprintf(dir, sizeof dir, "%s/../share/fonts", self);
    struct stat st; if (stat(dir, &st) || !S_ISDIR(st.st_mode)) return;
    if (FcConfigAppFontAddDir(FcConfigGetCurrent(), (const FcChar8 *)dir)) add_ui_faces(dir);
}
/* Adds a font file for this process (UIAppFonts / CTFontManagerRegisterFontsForURL). */
static struct { char family[128], ps[128]; } app_faces[128];
static int napp_faces;
static unsigned font_generation;
ISIM_GUEST_ABI unsigned isim_font_generation(void) {
    return __atomic_load_n(&font_generation, __ATOMIC_ACQUIRE);
}
ISIM_GUEST_ABI int isim_font_register_listed(const char *path, int listed);
ISIM_GUEST_ABI int isim_font_register(const char *path) { return isim_font_register_listed(path, 1); }
/* listed 0: the file's fonts are usable by name, but not among the app's registered faces (CTFontManager's fonts from
 * data that were not registered) */
ISIM_GUEST_ABI int isim_font_register_listed(const char *path, int listed) {
    if (!FcConfigAppFontAddFile(FcConfigGetCurrent(), (const FcChar8 *)path)) return 0;
    int count = 0;                                     /* the file's faces, for UIFont.familyNames / fontNames(forFamilyName:) */
    for (int face = 0; listed && napp_faces < 128; face++) {
        FcPattern *p = FcFreeTypeQuery((const FcChar8 *)path, face, NULL, &count);
        if (!p) break;
        FcChar8 *fam = NULL, *ps = NULL;
        FcPatternGetString(p, FC_FAMILY, 0, &fam); FcPatternGetString(p, FC_POSTSCRIPT_NAME, 0, &ps);
        if (fam) {
            snprintf(app_faces[napp_faces].family, sizeof app_faces[0].family, "%s", (const char *)fam);
            snprintf(app_faces[napp_faces].ps, sizeof app_faces[0].ps, "%s", ps ? (const char *)ps : (const char *)fam);
            napp_faces++;
        }
        FcPatternDestroy(p);
        if (face + 1 >= count) break;
    }
    PangoFontMap *fm = pango_cairo_font_map_get_default();
    if (PANGO_IS_FC_FONT_MAP(fm)) pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(fm));
    if (fm != local_layout_map) __atomic_store_n(&fonts_pending, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&font_generation, 1, __ATOMIC_RELEASE);
    return 1;
}
/* the i-th face registered by isim_font_register (family and PostScript name); 0 past the end */
ISIM_GUEST_ABI int isim_font_app_face(int i, char *family, int famlen, char *ps, int pslen) {
    if (i < 0 || i >= napp_faces) return 0;
    snprintf(family, famlen, "%s", app_faces[i].family); snprintf(ps, pslen, "%s", app_faces[i].ps);
    return 1;
}
/* Resolves a PostScript name ("Silkscreen-Bold") or a family name ("Sora") to family + UIFont weight.
 * Returns 0 when no such font is available. */
ISIM_GUEST_ABI int isim_font_lookup(const char *name, char *family, int famlen, double *weight, int *italic) {
    const char *keys[] = { FC_POSTSCRIPT_NAME, FC_FULLNAME, FC_FAMILY };
    for (int k = 0; k < 3; k++) {
        FcPattern *p = FcPatternCreate();
        FcPatternAddString(p, keys[k], (const FcChar8 *)name);
        FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, FC_WEIGHT, FC_SLANT, FC_POSTSCRIPT_NAME, (char *)0);
        FcFontSet *fs = FcFontList(FcConfigGetCurrent(), p, os);
        int found = 0;
        if (fs && fs->nfont > 0) {
            /* for a family name prefer the regular style */
            FcPattern *best = fs->fonts[0];
            if (k == 2) {
                int bestd = 1 << 30;
                for (int i = 0; i < fs->nfont; i++) {
                    int w = FC_WEIGHT_REGULAR, sl = FC_SLANT_ROMAN;
                    FcPatternGetInteger(fs->fonts[i], FC_WEIGHT, 0, &w);
                    FcPatternGetInteger(fs->fonts[i], FC_SLANT, 0, &sl);
                    int d = abs(w - FC_WEIGHT_REGULAR) + (sl != FC_SLANT_ROMAN ? 1000 : 0);
                    if (d < bestd) { bestd = d; best = fs->fonts[i]; }
                }
            }
            FcChar8 *fam = NULL; int w = FC_WEIGHT_REGULAR, sl = FC_SLANT_ROMAN;
            double wr;
            FcPatternGetString(best, FC_FAMILY, 0, &fam);
            if (FcPatternGetInteger(best, FC_WEIGHT, 0, &w) != FcResultMatch && FcPatternGetDouble(best, FC_WEIGHT, 0, &wr) == FcResultMatch) w = (int)wr;
            FcPatternGetInteger(best, FC_SLANT, 0, &sl);
            if (fam) {
                snprintf(family, famlen, "%s", (const char *)fam);
                /* variable fonts list a weight range; a PostScript name like "Sora-Bold" names the instance */
                int ot = (int)FcWeightToOpenType(w);
                const char *dash = strrchr(name, '-');
                if (dash && k < 2) {
                    static const struct { const char *s; int ot; } styles[] = { {"Thin", 100}, {"ExtraLight", 200}, {"UltraLight", 200}, {"Light", 300},
                        {"Regular", 400}, {"Medium", 500}, {"SemiBold", 600}, {"Semibold", 600}, {"DemiBold", 600}, {"Bold", 700},
                        {"ExtraBold", 800}, {"UltraBold", 800}, {"Black", 900}, {"Heavy", 900} };
                    for (unsigned i = 0; i < sizeof styles / sizeof *styles; i++) if (!strncmp(dash + 1, styles[i].s, strlen(styles[i].s))) ot = styles[i].ot;
                }
                if (weight) *weight = uifont_weight(ot ? ot : 400);
                if (italic) *italic = sl != FC_SLANT_ROMAN;
                found = 1;
            }
        }
        if (fs) FcFontSetDestroy(fs);
        FcObjectSetDestroy(os);
        FcPatternDestroy(p);
        if (found) return 1;
    }
    /* families typed as "Sora Variable"/"Sora-VariableFont_wght" etc. are not guessed */
    return 0;
}
/* Whether the given family (exactly, not a fallback) has a glyph for the code point. */
ISIM_GUEST_ABI int isim_font_has_char(const char *family, unsigned cp) {
    FcPattern *p = FcPatternCreate();
    FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)family);
    FcObjectSet *os = FcObjectSetBuild(FC_CHARSET, (char *)0);
    FcFontSet *fs = FcFontList(FcConfigGetCurrent(), p, os);
    int has = 0;
    if (fs) {
        for (int i = 0; i < fs->nfont && !has; i++) {
            FcCharSet *cs = NULL;
            if (FcPatternGetCharSet(fs->fonts[i], FC_CHARSET, 0, &cs) == FcResultMatch && cs) has = FcCharSetHasChar(cs, cp);
        }
        FcFontSetDestroy(fs);
    }
    FcObjectSetDestroy(os);
    FcPatternDestroy(p);
    return has;
}

/* ---------------- system chrome (drawn by the "device", not the app) ---------------- */
static int status_dark_content = 1, status_hidden;
ISIM_GUEST_ABI void isim_set_status_bar_style(int dark_content) { status_dark_content = dark_content; }
ISIM_GUEST_ABI void isim_set_status_bar_hidden(int hidden) { status_hidden = hidden; }
/* persistentSystemOverlays(.hidden) / prefersHomeIndicatorAutoHidden: the home indicator fades out 2 s after the
   last touch and comes back on the next one; defersSystemGestures / preferredScreenEdgesDeferringSystemGestures: the
   shell asks for a second swipe from a deferred edge (the first goes to the app) */
static int home_autohide, home_drawn, deferred_edges = -1;
static double home_touch_t;
static double now(void);
ISIM_GUEST_ABI void isim_set_home_indicator_autohide(int hide) { if (hide != home_autohide) { home_autohide = hide; home_touch_t = now(); } }
static void send_deferred_edges(void);
ISIM_GUEST_ABI void isim_set_deferred_system_edges(int edges) { if (edges != deferred_edges) { deferred_edges = edges; send_deferred_edges(); } }

/* Settings > General > Date & Time for the status bar clock: 24-hour time (forced, or the region's default,
 * as isim Foundation decides) and the time zone. Re-read when the global preferences file changes. */
static struct { int hour24; char tz[128]; int tz_set; struct timespec mtime; double checked; char locale[32]; } clock_prefs;
static int plist_bool(const char *xml, const char *key) {
    char k[96]; snprintf(k, sizeof k, "<key>%s</key>", key);
    const char *p = strstr(xml, k); if (!p) return -1;
    p += strlen(k); while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return !strncmp(p, "<true/>", 7) ? 1 : !strncmp(p, "<false/>", 8) ? 0 : -1;
}
static int plist_string(const char *xml, const char *key, char *out, size_t n) {
    char k[96]; snprintf(k, sizeof k, "<key>%s</key>", key);
    const char *p = strstr(xml, k); if (!p) return 0;
    p = strstr(p + strlen(k), "<string>"); if (!p) return 0;
    p += 8; const char *e = strstr(p, "</string>"); if (!e) return 0;
    size_t l = (size_t)(e - p); if (l >= n) l = n - 1;
    memcpy(out, p, l); out[l] = 0; return 1;
}
static void load_clock_prefs(void);
ISIM_GUEST_ABI int isim_icu_date_format(const char *, const char *, const char *, double, char *, int);
ISIM_GUEST_ABI int isim_icu_date_pattern(const char *, const char *, int, int, char *, int);
/* the date in the locale of Settings > General > Language & Region (AppleLocale): the best pattern for an ICU skeleton,
 * without commas when nocomma (the iPad status bar's "Mon Jun 10", "Mo. 10. Juni"). The pattern choice is adapted from
 * CLDR, not measured against iPadOS in every locale. English names when ICU is missing. */
static void sys_date_string(const struct tm *tm, const char *skeleton, int nocomma, char *out, size_t n) {
    load_clock_prefs();
    char pat[64]; struct tm u = *tm;
    double ms = ((double)timegm(&u)) * 1000;                  /* the wall time, formatted in UTC */
    if (!strcmp(skeleton, "EEEd") && !strncmp(clock_prefs.locale, "en", 2))   /* iOS's "Mon 10", where CLDR says "10 Mon" */
        snprintf(pat, sizeof pat, "EEE d");
    else if (isim_icu_date_pattern(clock_prefs.locale, skeleton, 0, 0, pat, sizeof pat) <= 0) *pat = 0;
    if (*pat) {
        if (nocomma) {
            char *w = pat;
            for (const char *r = pat; *r; r++) if (*r != ',') *w++ = *r;
            *w = 0;
        }
        if (isim_icu_date_format(clock_prefs.locale, "UTC", pat, ms, out, (int)n) > 0) return;
    }
    static const char *wd[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *mo[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September",
                                "October", "November", "December" };
    if (!strcmp(skeleton, "EEEd")) snprintf(out, n, "%.3s %d", wd[tm->tm_wday % 7], tm->tm_mday);
    else if (strlen(skeleton) > 6) snprintf(out, n, "%s, %s %d", wd[tm->tm_wday % 7], mo[tm->tm_mon % 12], tm->tm_mday);
    else snprintf(out, n, "%.3s %.3s %d", wd[tm->tm_wday % 7], mo[tm->tm_mon % 12], tm->tm_mday);
}
static void load_clock_prefs(void) {
    double now = isim_time();
    if (clock_prefs.checked && now - clock_prefs.checked < 1) return;      /* at most once a second */
    clock_prefs.checked = now;
    char path[1024]; const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(path, sizeof path, "%s/Library/Preferences/.GlobalPreferences.plist", data);
    else snprintf(path, sizeof path, "%s/.local/share/isim/Library/Preferences/.GlobalPreferences.plist", home ? home : "");
    struct stat st;
    if (stat(path, &st) != 0) { st.st_mtim.tv_sec = 0; st.st_mtim.tv_nsec = 0; }
    if (clock_prefs.mtime.tv_sec == st.st_mtim.tv_sec && clock_prefs.mtime.tv_nsec == st.st_mtim.tv_nsec && clock_prefs.checked != now) return;
    clock_prefs.mtime = st.st_mtim;
    char *xml = NULL; gsize len = 0;
    if (!st.st_mtim.tv_sec || !g_file_get_contents(path, &xml, &len, NULL)) xml = g_strdup("");
    const char *hc = getenv("ISIM_HOUR_CYCLE");
    int f24 = plist_bool(xml, "AppleICUForce24HourTime"), f12 = plist_bool(xml, "AppleICUForce12HourTime");
    char locale[32] = "en_US"; plist_string(xml, "AppleLocale", locale, sizeof locale);
    snprintf(clock_prefs.locale, sizeof clock_prefs.locale, "%s", locale);
    /* regions whose default clock is 12-hour (isim Foundation's region table) */
    static const char *twelve[] = { "en_US", "en_CA", "en_AU", "en_IN", "ar_SA" };
    int region12 = 0; for (size_t i = 0; i < sizeof twelve / sizeof *twelve; i++) if (!strcmp(locale, twelve[i])) region12 = 1;
    clock_prefs.hour24 = hc && !strcmp(hc, "24") ? 1 : hc && !strcmp(hc, "12") ? 0 : f24 == 1 ? 1 : f12 == 1 ? 0 : !region12;
    char tz[128] = "";
    plist_string(xml, "TimeZone", tz, sizeof tz);
    if (!getenv("ISIM_KEEP_TZ") && strcmp(tz, clock_prefs.tz)) {
        if (*tz) { setenv("TZ", tz, 1); clock_prefs.tz_set = 1; }
        else if (clock_prefs.tz_set) { setenv("TZ", ":/etc/localtime", 1); clock_prefs.tz_set = 0; }   /* "Set Automatically":
                                                         the host zone; TZ is never removed (loader.c, issue #437) */
        tzset();
        snprintf(clock_prefs.tz, sizeof clock_prefs.tz, "%s", tz);
    }
    g_free(xml);
}

/* The status bar's content. SB_APP: over apps and in the app switcher (the clock in the left ear). SB_LOCK: the lock
 * screen and Notification Center (no clock, the big lock-screen clock replaces it; the carrier name up to iOS 18).
 * SB_CC: Control Center (the carrier name and the battery percentage; on iPhones with the Dynamic Island or a notch
 * the row moves below the cutout, where there is room for both). */
enum { SB_APP, SB_LOCK, SB_CC };
#define SB_CARRIER "Carrier"                                    /* the carrier name Apple's Simulator shows */
static const double sb_battery = 0.8;                           /* the charge the battery icon shows */
static int la_detached_shown(void);                       /* shell_system.inc: the island reaches the cellular bars */
static int sb_cell_covered;                               /* an app under the shell: told by "statusbar-cellular 0|1" */
/* iPhones with a Home button (iPhone SE): the classic 20 pt bar. The cellular bars, the carrier name and Wi-Fi at the
   left, the time centred (a padlock on the lock screen, under the big clock's own time), the battery at the right (with
   its percentage in Control Center). The 6 pt insets, the 12 pt semibold text and the smaller icons are estimated from
   Apple's Simulator (iPhone SE, 3rd generation), not measured. */
static void draw_classic_status_bar(int style, const double *fg) {
    double c = fg[0], cy = 10;
    double dim[4] = { c, c, c, .4 };
    /* left: cellular bars, carrier, Wi-Fi */
    double x = 6;
    for (int i = 0; i < 4; i++) isim_gfx_fill_rounded(x + i * 4, cy + 4 - (3 + i * 2.2), 2.6, 3 + i * 2.2, 0.8, fg);
    x += 4 * 4 + 3;
    double tw, th; isim_text_measure(SB_CARRIER, 12, 0.3, 0, 0, 1, &tw, &th);
    isim_text_draw(SB_CARRIER, x, cy - th / 2, 0, 12, 0.3, 0, 0, 1, fg);
    x += tw + 5;
    double wx = x + 7, wy = cy + 4;
    cairo_set_source_rgba(cr, c, c, c, 1);
    for (int i = 0; i < 3; i++) {
        cairo_new_path(cr);
        cairo_arc(cr, wx, wy, 2.5 + i * 3, -M_PI * 0.75, -M_PI * 0.25);
        cairo_set_line_width(cr, 1.7); cairo_stroke(cr);
    }
    /* centre: the time, or a padlock on the lock screen */
    if (style == SB_LOCK) {
        double lw = 8, lh = 6, lx = dev.width / 2 - lw / 2, ly = cy - 1;
        isim_gfx_fill_rounded(lx, ly, lw, lh, 1.2, fg);
        cairo_set_source_rgba(cr, c, c, c, 1);
        cairo_new_path(cr); cairo_arc(cr, dev.width / 2, ly, 2.6, M_PI, 0); cairo_set_line_width(cr, 1.4); cairo_stroke(cr);
    } else {
        load_clock_prefs();
        time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
        char clock[16];
        if (clock_prefs.hour24) snprintf(clock, sizeof clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
        else snprintf(clock, sizeof clock, "%d:%02d %s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
        double cw, ch; isim_text_measure(clock, 12, 0.3, 0, 0, 1, &cw, &ch);
        isim_text_draw(clock, dev.width / 2 - cw / 2, cy - ch / 2, 0, 12, 0.3, 0, 0, 1, fg);
    }
    /* right: the battery (and its percentage in Control Center) */
    double bw = 22, bh = 10.5, bx = dev.width - 6 - 2.5 - bw, by = cy - bh / 2;
    isim_gfx_stroke_rounded(bx, by, bw, bh, 3, 1, dim);
    isim_gfx_fill_rounded(bx + 2, by + 2, (bw - 4) * sb_battery, bh - 4, 1.8, fg);
    isim_gfx_fill_rounded(bx + bw + 1, by + 3.5, 1.5, 3.5, 0.75, dim);
    if (style == SB_CC) {
        char pct[8]; snprintf(pct, sizeof pct, "%d%%", (int)lround(sb_battery * 100));
        double pw, ph; isim_text_measure(pct, 12, 0.3, 0, 0, 1, &pw, &ph);
        isim_text_draw(pct, bx - 4 - pw, cy - ph / 2, 0, 12, 0.3, 0, 0, 1, fg);
    }
}
/* a status bar down the right edge (iPhone Duo's cover, the safe area's side strip): the time at the top, Wi-Fi and the
   battery under it, centred in the strip. The layout is estimated, not from the device. */
static void draw_strip_status_bar(int style, const double *fg) {
    double c = fg[0], sw = dev.safe_right, cx = dev.width - sw / 2, y = 18;
    double dim[4] = { c, c, c, .4 };
    if (style != SB_LOCK) {
        load_clock_prefs();
        time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
        char clock[16];
        if (clock_prefs.hour24) snprintf(clock, sizeof clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
        else snprintf(clock, sizeof clock, "%d:%02d", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min);
        double cw, ch; isim_text_measure(clock, 17, 0.3, 0, 0, 1, &cw, &ch);
        isim_text_draw(clock, cx - cw / 2, y - ch / 2, 0, 17, 0.3, 0, 0, 1, fg);
    }
    y += 26;
    cairo_set_source_rgba(cr, c, c, c, 1);                  /* Wi-Fi */
    for (int i = 0; i < 3; i++) {
        cairo_new_path(cr); cairo_arc(cr, cx, y + 5, 3 + i * 3.6, -M_PI * 0.75, -M_PI * 0.25);
        cairo_set_line_width(cr, 2); cairo_stroke(cr);
    }
    y += 16;
    double bw = 25, bh = 12, bx = cx - bw / 2 - 1, by = y;    /* the battery */
    isim_gfx_stroke_rounded(bx, by, bw, bh, 3.5, 1, dim);
    isim_gfx_fill_rounded(bx + 2, by + 2, (bw - 4) * sb_battery, bh - 4, 2, fg);
    isim_gfx_fill_rounded(bx + bw + 1, by + 4, 1.5, 4, 0.75, dim);
    if (style == SB_CC) {
        char pct[8]; snprintf(pct, sizeof pct, "%d%%", (int)lround(sb_battery * 100));
        double pw, ph; isim_text_measure(pct, 12, 0.3, 0, 0, 1, &pw, &ph);
        isim_text_draw(pct, cx - pw / 2, by + bh + 6, 0, 12, 0.3, 0, 0, 1, fg);
    }
}
static void draw_status_bar(int style, const double *fg) {
    double c = fg[0];
    if ((dev.orientation == 3 || dev.orientation == 4) && !dev_is_pad()) return;  /* iPhones hide it in landscape */
    if (dev.orientation <= 1 && dev.safe_right >= 60) { draw_strip_status_bar(style, fg); return; }
    if (!dev_is_pad() && !dev.has_island && portrait_dev.safe_bottom == 0) { draw_classic_status_bar(style, fg); return; }
    double sb = dev.safe_top >= 44 ? 54 : dev.safe_top;   /* status bar band height */
    double cy = dev.has_island ? 18 + 11 : sb / 2;          /* text baseline centre */
    double lx = dev.has_island ? 51 + 26 : -1;               /* centre of the left ear (-1: left-aligned) */
    /* iPads (the 24 pt band): the time and the date at the leading edge, Wi-Fi and the battery at the trailing edge, no
       cellular bars (the presets are Wi-Fi models). The 20 pt edge insets and the 14 pt text are estimated from iPadOS
       screenshots, not measured. */
    int pad = dev_is_pad();
    double rx = dev.width - (dev.has_island ? 34 : pad ? 20 : 10), left0 = pad ? 20 : 8;
    if (!pad && !dev.has_island && dev.corner_radius > 40 && sb < 30) { left0 = 30; rx = dev.width - 30; }   /* a thin band under
                                                                     round corners (iPhone Duo's inner display, estimated) */
    if (style == SB_CC && dev.has_island) { cy = dev.safe_top - 4; lx = -1; left0 = 30; rx = dev.width - 30; }
    char left[16] = "", date[64] = ""; double lsize = 17;
    if (style == SB_APP) {
        load_clock_prefs();
        time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
        if (clock_prefs.hour24) snprintf(left, sizeof left, "%02d:%02d", tm.tm_hour, tm.tm_min);
        else snprintf(left, sizeof left, "%d:%02d%s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min,
                      pad ? (tm.tm_hour < 12 ? " AM" : " PM") : "");   /* iPadOS keeps AM / PM; iPhones drop it */
        if (pad) {                         /* "9:41 AM  Mon Jun 10": short weekday, short month, day, in the locale */
            sys_date_string(&tm, "EEEMMMd", 1, date, sizeof date);
            lsize = 14;
        }
    } else if (style == SB_CC || isim_os_version() / 10000 <= 18) { snprintf(left, sizeof left, SB_CARRIER); lsize = 15; }
    if (*left) {
        double tw, th; isim_text_measure(left, lsize, 0.3, 0, 0, 1, &tw, &th);
        double x0 = lx >= 0 ? lx - tw / 2 : left0;
        isim_text_draw(left, x0, cy - th / 2, 0, lsize, 0.3, 0, 0, 1, fg);
        if (*date) {                                         /* the date after the time, in the same weight */
            double dw, dh; isim_text_measure(date, lsize, 0.3, 0, 0, 1, &dw, &dh);
            isim_text_draw(date, x0 + tw + 6, cy - dh / 2, 0, lsize, 0.3, 0, 0, 1, fg);
        }
    }
    /* battery */
    double bw = 25, bh = 12, bx = rx - bw, by = cy - bh / 2;
    double dim[4] = { c, c, c, .4 };
    isim_gfx_stroke_rounded(bx, by, bw, bh, 3.5, 1, dim);
    isim_gfx_fill_rounded(bx + 2, by + 2, (bw - 4) * sb_battery, bh - 4, 2, fg);
    isim_gfx_fill_rounded(bx + bw + 1, by + 4, 1.5, 4, 0.75, dim);
    double ax = bx;                                         /* the next icon's right anchor */
    if (style == SB_CC) {                                   /* the percentage, left of the battery */
        char pct[8]; snprintf(pct, sizeof pct, "%d%%", (int)lround(sb_battery * 100));
        double pw, ph; isim_text_measure(pct, 13, 0.3, 0, 0, 1, &pw, &ph);
        isim_text_draw(pct, bx - 4 - pw, cy - ph / 2, 0, 13, 0.3, 0, 0, 1, fg);
        ax = bx - 4 - pw - 3;
    }
    /* wifi (three arcs) */
    double wx = ax - 16, wy = cy + 4.5;
    cairo_set_source_rgba(cr, c, c, c, 1);
    for (int i = 0; i < 3; i++) {
        cairo_new_path(cr);
        cairo_arc(cr, wx, wy, 3 + i * 3.6, -M_PI * 0.75, -M_PI * 0.25);
        cairo_set_line_width(cr, 2.0); cairo_stroke(cr);
    }
    /* cellular bars (not on the Wi-Fi iPads) */
    double cx0 = wx - 30;
    int covered = style == SB_APP && dev.has_island == 1 && (sb_cell_covered || la_detached_shown());   /* under the island's compact / detached parts */
    for (int i = 0; i < 4 && !pad && !covered; i++) isim_gfx_fill_rounded(cx0 + i * 4.5, cy + 5 - (4 + i * 2.6), 3, 4 + i * 2.6, 1, fg);
}

/* the hardware: the Dynamic Island or the notch, and (home) the home indicator */
static void draw_hardware(int home, const double *fg) {
    int landscape = dev.orientation == 3 || dev.orientation == 4;
    if (landscape) {                   /* the sensor housing is on the side the device's top edge points to */
        double k[4] = { 0, 0, 0, 1 }; int left = dev.orientation == 3;
        if (dev.has_island == 1) isim_gfx_fill_rounded(left ? 11 : dev.width - 11 - 37, dev.height / 2 - 62.5, 37, 125, 18.5, k);
        if (dev.has_island == 2) isim_gfx_fill_rounded(left ? -20 : dev.width - 32, dev.height / 2 - 81, 52, 162, 20, k);
    } else {
        if (dev.has_island == 1) { double k[4] = { 0, 0, 0, 1 }; isim_gfx_fill_rounded(dev.width / 2 - 62.5, 11, 125, 37, 18.5, k); }
        if (dev.has_island == 2) {                                 /* notch: flat top, rounded bottom corners */
            double k[4] = { 0, 0, 0, 1 };
            isim_gfx_fill_rounded(dev.width / 2 - 81, -20, 162, 52, 20, k);
        }
    }
    if (home && dev.safe_bottom > 0) { double hw = landscape ? 208 : 134; isim_gfx_fill_rounded(dev.width / 2 - hw / 2, dev.height - 8 - 5, hw, 5, 2.5, fg); }
}

static void draw_chrome(void) {
    double c = status_dark_content ? 0 : 1;
    double fg[4] = { c, c, c, 1 };
    if (!status_hidden) draw_status_bar(SB_APP, fg);
    home_drawn = dev.safe_bottom > 0 && !(home_autohide && now() - home_touch_t > 2.0);
    draw_hardware(home_drawn, fg);                                 /* island, notch and home indicator stay */
}

static void apply_corner_mask(void) {
    /* The bezel belongs to the displayed device, outside the rectangular
       screen image captured by a standalone headless run. The shell and
       its clients still draw a device, even when running headless. */
    if (dev.corner_radius <= 0 || (headless && !shell_mode && client_sock < 0)) return;
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, dev.width, dev.height);
    rounded_panel(0, 0, dev.width, dev.height, dev.corner_radius);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_set_source_rgb(cr, 0.09, 0.09, 0.1);
    cairo_fill(cr);
    cairo_restore(cr);
}

/* MetricKit's display metric: the screen's average pixel luminance (APL, 0-100), sampled about once a second */
static void sample_luminance(void) {
    static double last;
    double t = now();
    if (t - last < 1) return;
    last = t;
    const uint8_t *px = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);
    if (!px || surf_w <= 0 || surf_h <= 0) return;
    double sum = 0; int n = 0;
    for (int y = surf_h / 64; y < surf_h; y += surf_h / 32 + 1)
        for (int x = surf_w / 64; x < surf_w; x += surf_w / 32 + 1) {
            const uint8_t *p = px + (size_t)y * stride + (size_t)x * 4;          /* BGRA */
            sum += (0.2126 * p[2] + 0.7152 * p[1] + 0.0722 * p[0]) / 255.0; n++;
        }
    if (n) { isim_metric_add("apl.sum", 100 * sum / n); isim_metric_add("apl.n", 1); }
}
ISIM_GUEST_ABI void isim_frame_end(void) {
    cairo_identity_matrix(cr); cairo_reset_clip(cr); cairo_scale(cr, px_scale, px_scale);
    draw_chrome();
    apply_corner_mask();
    cairo_surface_flush(surf);
    isim_diag_frame();
    sample_luminance();
    if (client_sock >= 0) {
        memcpy(client_pixels, cairo_image_surface_get_data(surf), (size_t)surf_w * surf_h * 4);
        struct shell_msg m = { .type = SM_FRAME }; send(client_sock, &m, sizeof m, MSG_NOSIGNAL); return;
    }
    window_show(surf);
}

static void screenshot(const char *path) {
    if (!surf) { fprintf(stderr, "isim host: screenshot %s: no frame yet\n", path); return; }
    cairo_surface_flush(surf);
    char tmp[1100];                       /* whole or not at all: a reader polling for the file never sees half of it */
    snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid());
    cairo_status_t st = cairo_surface_write_to_png(surf, tmp);
    if (st == CAIRO_STATUS_SUCCESS) rename(tmp, path); else unlink(tmp);
    fprintf(stderr, "isim host: screenshot %s (%dx%d px): %s\n", path, surf_w, surf_h, cairo_status_to_string(st));
}

/* ---------------- events ---------------- */
static char held_id[64]; static double held_until;
/* live control: ISIM_CONTROL names a FIFO; lines written to it are appended to the script while isim runs */
static int ctl_fd = -2;
static size_t script_len;
/* hang diagnostics: a watchdog thread notices commands waiting in the control FIFO that the main thread has not read
   for ISIM_HANG_DUMP seconds (default 8 x ISIM_WAIT_SCALE; 0: off) and prints every thread's stack once per stall */
static long long ctl_progress_ms;                 /* last control poll or completed command, in monotonic ms */
static void *ctl_watchdog(void *arg) {
    double limit = *(double *)arg; int reported = 0; long long seen = 0;
    pthread_setname_np(pthread_self(), "isim-watchdog");
    for (;;) {
        sleep(1);
        long long last = __atomic_load_n(&ctl_progress_ms, __ATOMIC_ACQUIRE);
        if (last != seen) { seen = last; reported = 0; }
        double idle = now() - last / 1e3;
        struct pollfd p = { ctl_fd, POLLIN, 0 };
        if (reported || idle < limit || poll(&p, 1, 0) != 1) continue;
        reported = 1;
        fprintf(stderr, "isim: the main thread has not read the control FIFO for %.0f s (commands are waiting): hung or starved\n", idle);
        void isim_dump_all_threads(void);
        isim_dump_all_threads();
    }
    return NULL;
}
static char ctl_auto_path[1024];
static pid_t ctl_auto_pid;
static void ctl_auto_unlink(void) { if (getpid() == ctl_auto_pid) unlink(ctl_auto_path); }
static void control_poll(void) {
    if (ctl_fd == -2) {
        const char *p = getenv("ISIM_CONTROL");
        ctl_fd = p && *p ? open(p, O_RDWR | O_NONBLOCK) : -1;     /* O_RDWR: no EOF when writers come and go */
        script_len = script ? strlen(script) : 0;                  /* (first call: nothing consumed yet) */
        if (p && *p && ctl_fd < 0) fprintf(stderr, "isim: cannot open control FIFO %s\n", p);
        if (ctl_fd >= 0 && getenv("ISIM_CONTROL_AUTO")) {          /* the default FIFO the isim CLI made: gone with us */
            snprintf(ctl_auto_path, sizeof ctl_auto_path, "%s", p); ctl_auto_pid = getpid();
            atexit(ctl_auto_unlink);
        }
        static double limit = 8;
        const char *h = getenv("ISIM_HANG_DUMP"), *ws = getenv("ISIM_WAIT_SCALE");
        if (h && *h) limit = atof(h); else if (ws && atof(ws) > 0) limit *= atof(ws);
        pthread_t t;
        if (ctl_fd >= 0 && limit > 0 && !pthread_create(&t, NULL, ctl_watchdog, &limit)) pthread_detach(t);
    }
    if (ctl_fd < 0) return;
    char buf[4096]; ssize_t n;
    while ((n = read(ctl_fd, buf, sizeof buf)) > 0) {
        size_t off = script_pos ? (size_t)(script_pos - script) : script_len;
        script = realloc(script, script_len + n + 3);
        /* a separator first: the ISIM_SCRIPT text has none at its end, and commands that arrive before its last
           command ran (a test sending `dump FILE` while a starved app is still launching) would otherwise be glued
           to it ("wait 0dump FILE": the dump was lost and the test waited forever) */
        script[script_len++] = ';';
        memcpy(script + script_len, buf, n); script_len += n;
        script[script_len++] = ';'; script[script_len] = 0;     /* a line always ends a command */
        script_pos = script + off;
    }
}
/* Features > Location: the simulated location lives in the device data, where Core Location (isim's CoreLocation
 * module, in every app process) reads it: $ISIM_DATA/Library/isim/SimulatedLocation = "LAT LON" or "none" */
static void set_simulated_location(const char *arg) {
    double lat, lon; char line[96];
    if (sscanf(arg, "%lf %lf", &lat, &lon) == 2 || sscanf(arg, "%lf,%lf", &lat, &lon) == 2) snprintf(line, sizeof line, "%.6f %.6f", lat, lon);
    else if (!strncmp(arg, "none", 4)) snprintf(line, sizeof line, "none");
    else { fprintf(stderr, "isim host: location expects LAT LON or none\n"); return; }
    char path[1024]; const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(path, sizeof path, "%s/Library", data);
    else snprintf(path, sizeof path, "%s/.local/share/isim/Library", home ? home : "");
    mkdir(path, 0755); strncat(path, "/isim", sizeof path - strlen(path) - 1); mkdir(path, 0755);
    strncat(path, "/SimulatedLocation", sizeof path - strlen(path) - 1);
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "isim host: cannot write %s\n", path); return; }
    fprintf(f, "%s\n%.3f\n", line, isim_time());          /* the second line makes every command a change */
    fclose(f);
    fprintf(stderr, "isim host: simulated location %s\n", line);
}
/* simulated iBeacons in range (Core Location ranging, beacon regions, CLMonitor): "beacon UUID MAJOR MINOR
   [immediate|near|far] [RSSI]" adds or updates one, "beacon off UUID MAJOR MINOR" removes it, "beacon none" removes
   all. The app reads $ISIM_DATA/Library/isim/SimulatedBeacons (one beacon a line) */
static void set_simulated_beacon(const char *arg) {
    char path[1024], tmp[1100]; const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(path, sizeof path, "%s/Library", data);
    else snprintf(path, sizeof path, "%s/.local/share/isim/Library", home ? home : "");
    mkdir(path, 0755); strncat(path, "/isim", sizeof path - strlen(path) - 1); mkdir(path, 0755);
    strncat(path, "/SimulatedBeacons", sizeof path - strlen(path) - 1);
    char lines[32][160]; int n = 0;
    FILE *f = fopen(path, "r");
    if (f) { char l[160]; while (n < 32 && fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; if (strlen(l) > 30) snprintf(lines[n++], sizeof lines[0], "%s", l); } fclose(f); }
    char uuid[64], prox[16] = "near"; unsigned major, minor; int rssi = 0, off = 0;
    if (!strncmp(arg, "none", 4)) n = 0;
    else {
        if (!strncmp(arg, "off ", 4)) { off = 1; arg += 4; }
        if (sscanf(arg, "%63s %u %u %15s %d", uuid, &major, &minor, prox, &rssi) < 3) {
            fprintf(stderr, "isim host: beacon expects UUID MAJOR MINOR [immediate|near|far] [RSSI], off UUID MAJOR MINOR, or none\n"); return;
        }
        char key[96]; snprintf(key, sizeof key, "%s %u %u ", uuid, major, minor);
        for (int i = 0; i < n; i++) if (!strncasecmp(lines[i], key, strlen(key))) { memmove(lines[i], lines[i + 1], (size_t)(n - i - 1) * sizeof lines[0]); n--; i--; }
        if (!off && n < 32) {
            if (!rssi) rssi = !strcmp(prox, "immediate") ? -40 : !strcmp(prox, "far") ? -85 : -65;
            snprintf(lines[n++], sizeof lines[0], "%s %u %u %s %d", uuid, major, minor, prox, rssi);
        }
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w"))) { fprintf(stderr, "isim host: cannot write %s\n", path); return; }
    for (int i = 0; i < n; i++) fprintf(f, "%s\n", lines[i]);
    fprintf(f, "# %.3f\n", isim_time());                     /* every command is a change */
    fclose(f); rename(tmp, path);
    fprintf(stderr, "isim host: %d simulated beacon(s) in range\n", n);
}
/* Debug > Simulate MetricKit Payloads: apps with an MXMetricManager subscriber watch this file (isim's MetricKit) */
/* "metrickit": Debug > Simulate MetricKit Payloads (sample data); "metrickit deliver": the payloads MetricKit has
   measured so far, now (what iOS delivers about once a day) */
static void simulate_metrickit(int deliver) {
    char path[1024]; const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(path, sizeof path, "%s/Library", data);
    else snprintf(path, sizeof path, "%s/.local/share/isim/Library", home ? home : "");
    mkdir(path, 0755); strncat(path, "/isim", sizeof path - strlen(path) - 1); mkdir(path, 0755);
    strncat(path, "/MetricKitTrigger", sizeof path - strlen(path) - 1);
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "isim host: cannot write %s\n", path); return; }
    fprintf(f, "%s%.6f\n", deliver ? "deliver " : "", isim_time()); fclose(f);
    fprintf(stderr, deliver ? "isim host: deliver measured MetricKit payloads\n" : "isim host: simulate MetricKit payloads\n");
}
/* "drag x1 y1 x2 y2 seconds": a timed drag, one move per ~16 ms */
static struct { int on; double a, b, c, d, t0, dur, last, hold, hold_end, p; } sdrag;   /* hold: seconds held at the end before lifting */
/* hang diagnostics (printed with the thread stacks, loader.c): where the script / control commands stand */
void isim_control_state(void) {
    char next[81] = ""; size_t pos = script && script_pos ? (size_t)(script_pos - script) : 0;
    if (script_pos) for (int i = 0; i < 80 && script_pos[i]; i++) next[i] = script_pos[i] == '\n' ? '|' : script_pos[i];
    fprintf(stderr, "isim: control state: fifo %d, script %zu bytes, at %zu (%s), next \"%s\", resume in %.2f s, %d pending, drag %d, "
            "last control progress %.2f s ago, client %d\n", ctl_fd, script_len, pos, script_pos ? "set" : "null", next,
            script_resume - now(), npending, sdrag.on, now() - __atomic_load_n(&ctl_progress_ms, __ATOMIC_ACQUIRE) / 1e3, client_sock >= 0);
}
static int script_pop(struct isim_event *ev) {
    if (!npending) return 0;
    *ev = pending[0];
    memmove(pending, pending + 1, --npending * sizeof *pending);
    if (!ev->timestamp) ev->timestamp = isim_time();
    return 1;
}
static int script_step(struct isim_event *ev) {
    control_poll();
next_command:
    /* A long script can make progress without reading the FIFO. Leave new
       requests in the pipe until the event loop checks its deadline. */
    if (ctl_fd >= 0) __atomic_store_n(&ctl_progress_ms, (long long)(now() * 1e3), __ATOMIC_RELEASE);
    if (ld.on && !npending) {                 /* scripted long-press drag (host_input.inc) */
        ld_tick();
        return script_pop(ev);
    }
    if (sc.on && !npending) {                 /* scripted trackpad scroll (host_input.inc) */
        sc_tick();
        return script_pop(ev);
    }
    if (mt.on && !npending) {                 /* scripted two-finger gesture (host_input.inc) */
        mt_tick();
        return script_pop(ev);
    }
    if (sdrag.on && !npending) {
        double t = now();
        if (t >= sdrag.t0 && t - sdrag.last >= 0.016) {      /* (before t0: pressed at the start, not moving yet) */
            double p = fmin(1, (t - sdrag.t0) / sdrag.dur);
            /* Interpolate the sample times too, as for swipeid. Stamping a late batch
               at dequeue can turn a slow drag into a flick in the pan velocity window. */
            double prev = sdrag.last - t0, stamp = t - t0;
            sdrag.last = t;
            int was_holding = sdrag.hold_end > 0;
            /* at most an eighth of the drag per move: when the CPU is starved this runs late, and one big jump would
               only get a pan recognised (its translation starts there), so the content would not follow the drag */
            for (int n = (int)ceil((p - sdrag.p) * 8 - 1e-9), j = 1; j < n && npending < 12; j++) {
                double q = sdrag.p + (p - sdrag.p) * j / n;
                pending[npending++] = (struct isim_event){ .type = EV_TOUCH_MOVE, .timestamp = prev + (stamp - prev) * j / n,
                    .x = sdrag.a + (sdrag.c - sdrag.a) * q, .y = sdrag.b + (sdrag.d - sdrag.b) * q };
            }
            sdrag.p = p;
            pending[npending++] = (struct isim_event){ .type = EV_TOUCH_MOVE, .timestamp = stamp,
                .x = sdrag.a + (sdrag.c - sdrag.a) * p, .y = sdrag.b + (sdrag.d - sdrag.b) * p };
            if (p >= 1 && sdrag.hold > 0 && !sdrag.hold_end) sdrag.hold_end = t + sdrag.hold;     /* stay down at the end */
            if (p >= 1 && (!sdrag.hold_end || t >= sdrag.hold_end)) { pending[npending++] = (struct isim_event){ .type = EV_TOUCH_UP, .timestamp = stamp, .x = sdrag.c, .y = sdrag.d }; sdrag.on = 0; }
            else if (was_holding) npending--;                              /* holding: no repeated moves */
        }
        return script_pop(ev);
    }
    if (held_until && now() >= held_until) {
        held_until = 0; pending[npending++] = (struct isim_event){ .type = EV_ID_UP };
        snprintf(pending[npending - 1].text, sizeof pending->text, "%s", held_id);
    }
    if (npending) return script_pop(ev);
    if (!script_pos) return 0;
    if (now() < script_resume) return 0;
    while (*script_pos == ' ' || *script_pos == ';' || *script_pos == '\n' || *script_pos == '\r') script_pos++;
    if (!*script_pos) { if (ctl_fd < 0) script_pos = NULL; return 0; }
    char cmd[32] = {0}, arg[512] = {0}; double a, b, c, d; int n = 0;
    char *cmd_start = script_pos;
    sscanf(script_pos, "%31[^;\n ]%n", cmd, &n);
    char *args = script_pos + n;
    char *end = script_pos;                 /* the separator: ';' or a newline; "\;" is a literal ';' (in `type`) */
    while ((end = strpbrk(end, ";\n")) && *end == ';' && end > script_pos && end[-1] == '\\') end++;
    if (end) *end = 0;                      /* arguments end at the separator */
    script_pos = end ? end + 1 : script_pos + strlen(script_pos);
    if (!strcmp(cmd, "wait") && sscanf(args, "%lf", &a) == 1) {
        /* ISIM_WAIT_SCALE=2 doubles every script wait (slow machines, e.g. CI runners) */
        static double scale = -1;
        if (scale < 0) { const char *e = getenv("ISIM_WAIT_SCALE"); scale = e && atof(e) > 0 ? atof(e) : 1; }
        script_resume = now() + a * scale;
    }
    else if (!strcmp(cmd, "tap") && sscanf(args, "%lf %lf", &a, &b) == 2) {
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .x = a, .y = b };
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_UP, .x = a, .y = b };
        script_resume = now() + 0.05;
    } else if (!strcmp(cmd, "drag") && sscanf(args, "%lf %lf %lf %lf %lf", &a, &b, &c, &d, &sdrag.dur) == 5 && sdrag.dur > 0) {
        /* "drag x1 y1 x2 y2 secs [hold [press]]": a timed drag, optionally held at the end for hold seconds before
           lifting, and pressed at the start for press seconds before moving (XCUITest's press(forDuration:thenDragTo:)) */
        double h = 0, pr = 0; sscanf(args, "%*f %*f %*f %*f %*f %lf %lf", &h, &pr);
        if (pr < 0) pr = 0;
        double down = now();
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .timestamp = down - t0, .x = a, .y = b };
        sdrag.on = 1; sdrag.a = a; sdrag.b = b; sdrag.c = c; sdrag.d = d; sdrag.p = 0; sdrag.t0 = sdrag.last = down + pr; sdrag.hold = h > 0 ? h : 0; sdrag.hold_end = 0;
        script_resume = now() + pr + sdrag.dur + sdrag.hold + 0.02;
    } else if (!strcmp(cmd, "drag") && sscanf(args, "%lf %lf %lf %lf", &a, &b, &c, &d) == 4) {
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .x = a, .y = b };
        for (int i = 1; i <= 5; i++) pending[npending++] = (struct isim_event){ .type = EV_TOUCH_MOVE, .x = a + (c - a) * i / 5, .y = b + (d - b) * i / 5 };
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_UP, .x = c, .y = d };
    } else if (!strcmp(cmd, "tapid") && sscanf(args, " %63[^;]", arg) == 1) {
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;   /* the rest: ids may have spaces */
        pending[npending++] = (struct isim_event){ .type = EV_ID_DOWN }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        pending[npending++] = (struct isim_event){ .type = EV_ID_UP }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        script_resume = now() + 0.05;
    } else if (!strcmp(cmd, "swipeid") && sscanf(args, " %63[^; ] %lf %lf %lf", arg, &a, &b, &c) == 4) {
        /* drag from the view's centre by (dx, dy) over c seconds; the app side runs the moves (mods = 1) */
        pending[npending++] = (struct isim_event){ .type = EV_ID_DOWN, .mods = 1, .x = a, .y = b, .key = (int)(c * 1000) };
        snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        script_resume = now() + c + 0.05;
    } else if (!strcmp(cmd, "holdid") && sscanf(args, " %63[^; ] %lf", arg, &a) == 2) {
        pending[npending++] = (struct isim_event){ .type = EV_ID_DOWN }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        snprintf(held_id, sizeof held_id, "%s", arg); held_until = now() + a; script_resume = held_until + 0.05;
    } else if (!strcmp(cmd, "type") && (args += strspn(args, " \t"), *args)) {
        /* "type TEXT": the rest of the command; "\;" types ';' (a bare ';' ends the command) */
        size_t k = 0;
        for (const char *s = args; *s && k < sizeof arg - 1; s++) { if (s[0] == '\\' && s[1] == ';') s++; arg[k++] = *s; }
        arg[k] = 0;
        for (char *t = arg; *t && npending < 8; t += strlen(pending[npending - 1].text)) {
            pending[npending++] = (struct isim_event){ .type = EV_TEXT };
            snprintf(pending[npending - 1].text, 32, "%s", t);       /* 31-byte chunks (ASCII-safe) */
        }
        script_resume = now() + 0.05;
    } else if (!strcmp(cmd, "key") && sscanf(args, " %63[^; ]", arg) == 1) {
        int k = !strcmp(arg, "backspace") ? 8 : !strcmp(arg, "return") ? 13 : !strcmp(arg, "tab") ? 9 : !strcmp(arg, "escape") ? 27 : 0;
        if (k) pending[npending++] = (struct isim_event){ .type = EV_KEY, .key = k };
        else fprintf(stderr, "isim host: unknown key '%s'\n", arg);
    } else if ((!strcmp(cmd, "keydown") || !strcmp(cmd, "keyup")) && sscanf(args, " %63[^; ]", arg) == 1) {
        /* hardware key press/release by name (GameController's GCKeyboard): a-z, 0-9, space, return, escape, tab,
           backspace, up, down, left, right, home, end, pageup, pagedown, f1-f12, shift, ctrl, alt, cmd. pad = USB HID usage, key = SDL keycode */
        static const struct { const char *n; int hid, key; } names[] = {
            { "space", 44, ' ' }, { "return", 40, 13 }, { "escape", 41, 27 }, { "tab", 43, 9 }, { "backspace", 42, 8 },
            { "right", 79, 0x4000004f }, { "left", 80, 0x40000050 }, { "down", 81, 0x40000051 }, { "up", 82, 0x40000052 },
            { "home", 74, 0x4000004a }, { "pageup", 75, 0x4000004b }, { "end", 77, 0x4000004d }, { "pagedown", 78, 0x4000004e },
            { "ctrl", 224, 0x400000e0 }, { "shift", 225, 0x400000e1 }, { "alt", 226, 0x400000e2 }, { "cmd", 227, 0x400000e3 } };
        int hid = 0, key = 0;
        if (!arg[1] && arg[0] >= 'a' && arg[0] <= 'z') { hid = 4 + arg[0] - 'a'; key = arg[0]; }
        else if (!arg[1] && arg[0] >= '1' && arg[0] <= '9') { hid = 30 + arg[0] - '1'; key = arg[0]; }
        else if (!strcmp(arg, "0")) { hid = 39; key = '0'; }
        else if ((arg[0] == 'f' || arg[0] == 'F') && atoi(arg + 1) >= 1 && atoi(arg + 1) <= 12) { hid = 0x3A + atoi(arg + 1) - 1; key = 0x4000003A + atoi(arg + 1) - 1; }
        else for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(arg, names[i].n)) { hid = names[i].hid; key = names[i].key; }
        if (hid) pending[npending++] = (struct isim_event){ .type = cmd[3] == 'd' ? EV_KEY : EV_KEY_UP, .pad = hid, .key = key };
        else fprintf(stderr, "isim host: unknown key '%s'\n", arg);
        script_resume = now() + 0.02;
    } else if (!strcmp(cmd, "rotate") && sscanf(args, " %63[^; ]", arg) == 1) {
        /* turn the device: portrait, upsidedown, landscapeleft, landscaperight, or left/right (90 degrees) */
        static const int ccw[5] = { 0, 3, 4, 2, 1 }, cw[5] = { 0, 4, 3, 1, 2 };
        int o = !strcmp(arg, "portrait") ? 1 : !strcmp(arg, "upsidedown") ? 2 : !strcmp(arg, "landscapeleft") ? 3 : !strcmp(arg, "landscaperight") ? 4
              : !strcmp(arg, "left") ? ccw[device_orient] : !strcmp(arg, "right") ? cw[device_orient] : 0;
        if (o) { device_orient = o; pending[npending++] = (struct isim_event){ .type = EV_DEVICE_ORIENTATION, .key = o }; script_resume = now() + 0.5; }
        else fprintf(stderr, "isim host: unknown orientation '%s'\n", arg);
    } else if (!strcmp(cmd, "fold") && !shell_mode && sscanf(args, " %63[^;]", arg) == 1) {
        /* the app alone (isim run): a foldable folds or unfolds (`fold open|closed|toggle|angle N`); under the shell, shell_fold */
        double angle = fold_parse(arg);
        int open = angle < 0 ? -1 : angle >= FOLD_INNER_MIN;
        if (fold_inner < 0) fprintf(stderr, "isim host: fold: %s does not fold\n", portrait_dev.name);
        else if (open < 0) fprintf(stderr, "isim host: fold: open, closed, toggle or angle N, not '%s'\n", arg);
        else if (open != fold_open && fold_letterboxed_app()) {   /* keeps the cover's size (no compositor to letterbox it) */
            fold_letterbox = open; fold_set(open);
            fprintf(stderr, "isim host: %s; the app keeps the cover display's size (linked against the iOS %u.%u SDK)\n",
                    open ? "unfolded" : "folded", isim_main_executable_sdk() >> 16, (isim_main_executable_sdk() >> 8) & 0xff);
        } else if (open != fold_open) {
            fold_set(open);
            if (screen_cr) make_surface();
            window_resize();
            struct isim_event e = { .type = EV_SYSTEM }; snprintf(e.text, sizeof e.text, "fold %s", open ? "open" : "closed");
            pending[npending++] = e;
            fprintf(stderr, "isim host: %s, %s display (%gx%g)\n", open ? "unfolded" : "folded", open ? "inner" : "cover", dev.width, dev.height);
            script_resume = now() + 0.5;
        }
        if (fold_inner >= 0 && open >= 0 && angle != fold_angle) {   /* the hinge moved: apps hear of it (UIHingeInteraction, onHingeChange) */
            struct isim_event e = { .type = EV_SYSTEM }; snprintf(e.text, sizeof e.text, "hinge %g %g", angle, fold_angle);   /* new, old */
            fold_angle = angle;
            pending[npending++] = e;
            fprintf(stderr, "isim host: hinge %g degrees\n", angle);
            script_resume = now() + 0.5;
        }
    } else if (!strcmp(cmd, "shake")) {          /* Device > Shake (motion event) */
        pending[npending++] = (struct isim_event){ .type = EV_KEY, .key = 0x7fff0001 };
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "location") && sscanf(args, " %511[^;]", arg) == 1) {
        set_simulated_location(arg);             /* Features > Location: "location LAT LON" or "location none" */
    } else if (!strcmp(cmd, "beacon") && sscanf(args, " %511[^;]", arg) == 1) {
        set_simulated_beacon(arg);               /* simulated iBeacons in range (Core Location) */
    } else if (!strcmp(cmd, "metrickit")) {
        char mode[32] = "";
        sscanf(args, " %31[^; ]", mode);
        simulate_metrickit(!strcmp(mode, "deliver"));   /* Debug > Simulate MetricKit Payloads; "deliver": measured */
    } else if (!strcmp(cmd, "signposts")) {           /* signposts [SUBSYSTEM|CATEGORY]: Points of Interest as text */
        char filter[256] = "";
        sscanf(args, " %255[^; ]", filter);
        void isim_signposts_summary(const char *); isim_signposts_summary(filter);
    } else if ((!strcmp(cmd, "appearance") || !strcmp(cmd, "contrast") || !strcmp(cmd, "boldtext") || !strcmp(cmd, "glasstint"))
               && sscanf(args, " %63[^; ]", arg) == 1) {
        /* "appearance light|dark", "contrast on|off", "boldtext on|off", "glasstint 0..1": the device setting (like Settings or
           Control Center), applied live; the app (or the home screen) writes it and every app follows */
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s %s", cmd, arg);
        script_resume = now() + 0.3;
    } else if (is_app_verb(cmd)) {               /* commands the app handles itself (UISystemIntegration.m isim_sys_event) */
        size_t n = strcspn(args, ";");
        char cwd[512]; const char *a1 = args; while (*a1 == ' ') a1++;
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM };
        if (!strcmp(cmd, "fullpage") && *a1 && *a1 != '/' && getcwd(cwd, sizeof cwd))     /* a relative PATH is resolved here */
            snprintf(pending[npending - 1].text, sizeof pending->text, "%s %s/%.*s", cmd, cwd, (int)strcspn(a1, ";"), a1);
        else snprintf(pending[npending - 1].text, sizeof pending->text, "%s%.*s", cmd, (int)n, args);
        for (char *e = pending[npending - 1].text + strlen(pending[npending - 1].text) - 1; e >= pending[npending - 1].text && *e == ' '; e--) *e = 0;
        script_resume = now() + 0.2;
    } else if (!strcmp(cmd, "keyboard") && sscanf(args, " %63[^; ]", arg) == 1) {   /* iPad: "keyboard floating|docked|toggle" */
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "keyboard %s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "sysevent") && sscanf(args, " %511[^;]", arg) == 1) {   /* a system event for the app (its text; the shell drives extension helpers with it) */
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
    } else if (!strcmp(cmd, "memorywarning")) {  /* Debug > Simulate Memory Warning: "memorywarning [warn|critical|normal]" */
        if (sscanf(args, " %63[^; ]", arg) != 1) strcpy(arg, "warn");
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "memory-warning %s", arg);
        script_resume = now() + 0.2;
    } else if (!strcmp(cmd, "display") && sscanf(args, " %511[^;]", arg) == 1) {
        /* a simulated external display (UISceneAccessories.m): "display connect [WxH]", "display disconnect",
           "display shot PATH" (a PNG of what it shows; a relative PATH is resolved here) */
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        char cwd[512];
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM };
        if (!strncmp(arg, "shot ", 5) && arg[5] != '/' && getcwd(cwd, sizeof cwd)) snprintf(pending[npending - 1].text, sizeof pending->text, "display shot %s/%s", cwd, arg + 5);
        else snprintf(pending[npending - 1].text, sizeof pending->text, "display %s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "carplay") && sscanf(args, " %511[^;]", arg) == 1) {
        /* the simulated CarPlay screen (the CarPlay overlay): "carplay connect [WxH]", "carplay tap ID", "carplay shot PATH"
           (a relative PATH is resolved here), ... */
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        char cwd[512];
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM };
        if (!strncmp(arg, "shot ", 5) && arg[5] != '/' && getcwd(cwd, sizeof cwd)) snprintf(pending[npending - 1].text, sizeof pending->text, "carplay shot %s/%s", cwd, arg + 5);
        else snprintf(pending[npending - 1].text, sizeof pending->text, "carplay %s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "mainmenu")) {       /* the app's main menu: "mainmenu" logs it, "mainmenu show|hide" the keyboard shortcuts (iPad: hold Command) */
        if (sscanf(args, " %63[^; ]", arg) != 1) arg[0] = 0;
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "mainmenu %s", arg);
        script_resume = now() + 0.2;
    } else if (!strcmp(cmd, "closescene")) {     /* the user closes a window (iPad, multiple scenes): "closescene [SESSION-ID]" */
        if (sscanf(args, " %63[^; ]", arg) != 1) arg[0] = 0;
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "closescene %s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "shot") && sscanf(args, " %511[^;]", arg) == 1) {
        if (!surf) {                         /* the shell has not composed its first frame yet: try again shortly */
            if (end) *end = ';';
            script_pos = cmd_start; script_resume = now() + 0.05;
            return 0;
        }
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        screenshot(arg);
    } else if (!strcmp(cmd, "taptext") && sscanf(args, " %63[^;]", arg) == 1) {
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        pending[npending++] = (struct isim_event){ .type = EV_TEXT_DOWN }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        pending[npending++] = (struct isim_event){ .type = EV_TEXT_UP }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        script_resume = now() + 0.05;
    } else if (!strcmp(cmd, "home")) {
        /* under the shell (isim boot): the home screen. The app alone (isim run, XCUITest): it goes to the
           background (no home screen to show); `activate` brings it back, like tapping its icon */
        pending[npending++] = (struct isim_event){ .type = shell_mode ? EV_HOME : EV_BACKGROUND }; script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "activate") && !shell_mode) {
        pending[npending++] = (struct isim_event){ .type = EV_FOREGROUND }; script_resume = now() + 0.3;
    }
    else if (!strcmp(cmd, "launch") && sscanf(args, " %63[^; ]", arg) == 1) {
        pending[npending++] = (struct isim_event){ .type = EV_LAUNCH_ID }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        script_resume = now() + 0.5;
    } else if (!strcmp(cmd, "remote") && !shell_mode && sscanf(args, " %63[^;]", arg) == 1) {    /* MPRemoteCommandCenter: remote play|pause|toggle|next|previous|seek S|skipforward|skipback */
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        void isim_media_remote_post(const char *cmd);
        isim_media_remote_post(arg);
    } else if (!strcmp(cmd, "volume") && !shell_mode && sscanf(args, " %63[^;]", arg) == 1 && capture_buttons
               && (!strncmp(arg, "up", 2) || !strncmp(arg, "down", 4))) {
        /* an AVCaptureEventInteraction is active (isim_capture_buttons): the buttons capture instead of changing the volume */
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM };
        snprintf(pending[npending - 1].text, sizeof pending->text, "capturebutton %s press", !strncmp(arg, "up", 2) ? "volumeup" : "volumedown");
        script_resume = now() + 0.2;
    } else if (!strcmp(cmd, "volume") && !shell_mode && sscanf(args, " %63[^;]", arg) == 1) {    /* the volume buttons (the app alone): up|down|0...1 */
        double isim_device_volume(void); void isim_device_volume_set(double v, int save);
        double v = isim_device_volume();
        if (!strncmp(arg, "up", 2)) v += 1.0 / 16; else if (!strncmp(arg, "down", 4)) v -= 1.0 / 16; else v = atof(arg);
        v = fmin(1, fmax(0, round(v * 16) / 16));
        isim_device_volume_set(v, 1);
        fprintf(stderr, "isim: volume %d%%\n", (int)lround(v * 100));
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "volume %.4f", v);
    } else if (!strcmp(cmd, "audio") && sscanf(args, " %63[^;]", arg) == 1) {     /* AVAudioSession: audio interrupt begin|end [resume], audio route NAME */
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        void isim_audio_session_post(const char *ev);
        isim_audio_session_post(arg);
    } else if ((!strcmp(cmd, "standby") || !strcmp(cmd, "lockscreen")) && shell_mode) {
        /* WidgetKit system UI (shell_system.inc): "standby on|off" (StandBy: charging, landscape), "lockscreen customize|done"
           (the Lock Screen editor: accessory widgets) */
        for (char *e = args + strlen(args) - 1; e >= args && *e == ' '; e--) *e = 0;
        while (*args == ' ') args++;
        pending[npending++] = (struct isim_event){ .type = EV_SHELL_CMD };
        snprintf(pending[npending - 1].text, sizeof pending->text, "%s%s%s", cmd, *args ? " " : "", args);
        script_resume = now() + 0.4;
    } else if (!strcmp(cmd, "lock") || !strcmp(cmd, "unlock") || !strcmp(cmd, "switcher") || !strcmp(cmd, "notifications") || !strcmp(cmd, "controlcenter")
               || !strcmp(cmd, "remote") || !strcmp(cmd, "volume") || !strcmp(cmd, "bgtask") || (!strcmp(cmd, "openurl") && shell_mode) || (!strcmp(cmd, "handoff") && shell_mode) || (!strcmp(cmd, "appclip") && shell_mode) || !strcmp(cmd, "spotlight") || !strcmp(cmd, "island") || !strcmp(cmd, "homepage") || !strcmp(cmd, "iconstyle")
               || (!strcmp(cmd, "focus") && shell_mode && args[strspn(args, " ")] && args[strspn(args, " ")] != ';')   /* `focus MODE`; bare `focus`: the window */
               || !strcmp(cmd, "actionbutton") || !strcmp(cmd, "lockcontrol") || (!strcmp(cmd, "silent") && shell_mode) || (!strcmp(cmd, "fold") && shell_mode)
               || (!strcmp(cmd, "push") && shell_mode) || (!strcmp(cmd, "terminate") && shell_mode) || (!strcmp(cmd, "siri") && shell_mode) || (!strcmp(cmd, "visualintelligence") && shell_mode)) {
        /* system UI and integration (shell_system.inc): lock/unlock, app switcher, Notification Center, Control Center,
           "bgtask BUNDLE-ID TASK-ID" (like Xcode's _simulateLaunchForTaskWithIdentifier), "island" (expand),
           "push BUNDLE-ID FILE" (a remote notification payload, like `xcrun simctl push`);
           "openurl URL" under the shell: the home screen opens it in the app that handles it;
           "handoff TYPE [URL] [TITLE]" under the shell: an activity handed off from another device;
           "terminate BUNDLE-ID" under the shell: the system ends the app (as iOS does to reclaim memory) */
        for (char *e = args + strlen(args) - 1; e >= args && *e == ' '; e--) *e = 0;
        while (*args == ' ') args++;
        pending[npending++] = (struct isim_event){ .type = EV_SHELL_CMD };
        snprintf(pending[npending - 1].text, sizeof pending->text, "%s%s%s", cmd, *args ? " " : "", args);
        script_resume = now() + 0.4;
    } else if (!strcmp(cmd, "push") && sscanf(args, " %*[^; ] %511[^;]", arg) == 1) {   /* the app alone (isim run): the payload goes straight to it */
        for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0;
        pending[npending++] = (struct isim_event){ .type = EV_SYSTEM }; snprintf(pending[npending - 1].text, sizeof pending->text, "remote-notification %s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "openurl") && sscanf(args, " %511[^; ]", arg) == 1) {   /* the app alone (isim run): open the URL in it (custom schemes, universal links) */
        pending[npending++] = (struct isim_event){ .type = EV_OPEN_URL }; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg);
        script_resume = now() + 0.3;
    } else if (!strcmp(cmd, "mouse") && sscanf(args, " %511[^;]", arg) == 1) {      /* the host mouse as GCMouse sees it */
        void isim_mouse_script(const char *args);
        isim_mouse_script(arg);
    } else if (!strcmp(cmd, "gamepad") && sscanf(args, " %511[^;]", arg) == 1) {    /* virtual SDL gamepad (host_gamepad.c) */
        void isim_gamepad_script(const char *args);
        isim_gamepad_script(arg);
    } else if (!strcmp(cmd, "swipehome") && sscanf(args, " %63[^; ]", arg) == 1) {
        /* "swipehome left|right": a quick horizontal swipe across the home screen (left: the next page) */
        int left = !strcmp(arg, "left");
        double y = dev.height * 0.45, x0 = left ? dev.width * 0.8 : dev.width * 0.2, x1 = left ? dev.width * 0.2 : dev.width * 0.8;
        double down = now();
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .timestamp = down - t0, .x = x0, .y = y };
        sdrag.on = 1; sdrag.a = x0; sdrag.b = y; sdrag.c = x1; sdrag.d = y; sdrag.p = 0; sdrag.dur = 0.18; sdrag.t0 = sdrag.last = down; sdrag.hold = sdrag.hold_end = 0;
        script_resume = now() + 0.25;
    } else if (!strcmp(cmd, "dump")) {        /* "dump": view tree on stderr; "dump FILE": accessibility snapshot (XCUITest) */
        pending[npending++] = (struct isim_event){ .type = EV_DUMP };
        if (sscanf(args, " %511[^;]", arg) == 1) { for (char *e = arg + strlen(arg) - 1; e >= arg && *e == ' '; e--) *e = 0; snprintf(pending[npending - 1].text, sizeof pending->text, "%s", arg); }
    }
    else if (!strcmp(cmd, "focus")) {         /* bring the window to the front (`isim open` on a running device) */
        if (win) {
            SDL_RestoreWindow(win);
            SDL_RaiseWindow(win);              /* best effort: a Wayland compositor may flag the window instead */
            fprintf(stderr, "isim host: focus\n");
        } else fprintf(stderr, "isim host: focus: no window (headless)\n");
    }
    else if (!strcmp(cmd, "quit")) { pending[npending++] = (struct isim_event){ .type = EV_QUIT }; }
    else if (input_script_cmd(cmd, args)) {}
    else if (chrome_script_cmd(cmd, args)) {}
    else fprintf(stderr, "isim host: bad script command near '%s'\n", cmd);
    goto next_command;
}

static int button_down;
static volatile int wakeup_pending;
/* thread-safe: makes a pending isim_next_event return early (no event) so the app loop runs */
/* opens a URL on the host desktop when ISIM_OPEN_URLS=1 (the desktop's handler); returns 1 if launched */
ISIM_GUEST_ABI int isim_open_url(const char *url) {
    const char *e = getenv("ISIM_OPEN_URLS");
    if (!e || strcmp(e, "1") || !url) return 0;
    return isim_open_on_desktop(url);
}
ISIM_GUEST_ABI void isim_post_wakeup(void) {
    if (client_sock >= 0) { if (write(client_wake[1], "w", 1) < 0) {} return; }
    if (win) { SDL_Event e; SDL_zero(e); e.type = SDL_EVENT_USER; SDL_PushEvent(&e); }
    else __atomic_store_n(&wakeup_pending, 1, __ATOMIC_RELEASE);
}
static int next_event(struct isim_event *ev, double timeout);
ISIM_GUEST_ABI int isim_next_event(struct isim_event *ev, double timeout) {
    if (home_autohide && home_drawn && now() - home_touch_t > 2.05) {   /* the auto-hidden home indicator goes away */
        memset(ev, 0, sizeof *ev); ev->type = EV_REDRAW; home_drawn = 0; return 1;
    }
    if (home_autohide && home_drawn && timeout > 0) timeout = fmin(timeout, fmax(0, home_touch_t + 2.06 - now()));
    isim_diag_beat(1);                                      /* the hang watchdog: the main thread is waiting */
    int r = next_event(ev, timeout);
    isim_diag_beat(0);
    if (r && (ev->type == EV_TOUCH_DOWN || ev->type == EV_ID_DOWN)) home_touch_t = now();
    return r;
}
/* ---- the host pointer as a mouse (GameController's GCMouse): relative motion, buttons and the scroll wheel since
   the last poll. The window's mouse counts once it moved over the device; the `mouse` script command drives it too:
   mouse move DX DY | mouse button left|right|middle 0|1 | mouse scroll DX DY ---- */
static struct { double dx, dy, sx, sy; unsigned buttons; int present; } host_mouse;
static void mouse_buttons(int sdl_button, int down) {
    unsigned bit = sdl_button == SDL_BUTTON_LEFT ? 1 : sdl_button == SDL_BUTTON_RIGHT ? 2 : sdl_button == SDL_BUTTON_MIDDLE ? 4
                 : sdl_button == SDL_BUTTON_X1 ? 8 : sdl_button == SDL_BUTTON_X2 ? 16 : 0;
    if (down) host_mouse.buttons |= bit; else host_mouse.buttons &= ~bit;
    host_mouse.present = 1;
}
/* 1 while there is a mouse; the deltas (points, y down) and scroll since the last call, the pressed buttons
   (1 left, 2 right, 4 middle, 8 / 16 the side buttons) */
ISIM_GUEST_ABI int isim_mouse_poll(double *dx, double *dy, double *sx, double *sy, unsigned *buttons) {
    if (dx) *dx = host_mouse.dx;
    if (dy) *dy = host_mouse.dy;
    if (sx) *sx = host_mouse.sx;
    if (sy) *sy = host_mouse.sy;
    if (buttons) *buttons = host_mouse.buttons;
    host_mouse.dx = host_mouse.dy = host_mouse.sx = host_mouse.sy = 0;
    return host_mouse.present;
}
void isim_mouse_script(const char *args) {
    char verb[16] = {0}, name[16] = {0}; double a = 0, b = 0;
    if (sscanf(args, " %15s", verb) != 1) return;
    host_mouse.present = 1;
    if (!strcmp(verb, "move") && sscanf(args, " %*s %lf %lf", &a, &b) == 2) { host_mouse.dx += a; host_mouse.dy += b; }
    else if (!strcmp(verb, "scroll") && sscanf(args, " %*s %lf %lf", &a, &b) == 2) { host_mouse.sx += a; host_mouse.sy += b; }
    else if (!strcmp(verb, "button") && sscanf(args, " %*s %15s %lf", name, &a) == 2) {
        int bt = !strcmp(name, "left") ? SDL_BUTTON_LEFT : !strcmp(name, "right") ? SDL_BUTTON_RIGHT : !strcmp(name, "middle") ? SDL_BUTTON_MIDDLE : 0;
        if (bt) mouse_buttons(bt, a != 0); else fprintf(stderr, "isim host: mouse: bad button '%s'\n", name);
    } else fprintf(stderr, "isim host: bad mouse command '%s'\n", args);
}

static int next_event(struct isim_event *ev, double timeout) {
    memset(ev, 0, sizeof *ev);
    double deadline = now() + timeout;
    if (client_sock >= 0) {
        struct pollfd p[2] = { { client_sock, POLLIN, 0 }, { client_wake[0], POLLIN, 0 } };
        int r = poll(p, 2, timeout <= 0 ? 0 : (int)(timeout * 1000) + 1);
        if (r <= 0) return 0;
        if (p[1].revents) { char buf[64]; while (read(client_wake[0], buf, sizeof buf) > 0) {} if (!p[0].revents) return 0; }
        struct shell_msg m;
        ssize_t n = recv(client_sock, &m, sizeof m, 0);
        if (n <= 0) { ev->type = EV_QUIT; return 1; }        /* the shell went away */
        *ev = m.ev; ev->timestamp = isim_time();
        if (ev->type == EV_SYSTEM && !strncmp(ev->text, "hinge ", 6)) fold_angle = atof(ev->text + 6);   /* UIKit hears of it too */
        if (ev->type == EV_SYSTEM && !strncmp(ev->text, "fold ", 5) && !client_fold(!strncmp(ev->text + 5, "open", 4))) {
            memset(ev, 0, sizeof *ev); ev->type = EV_REDRAW;   /* nothing changed for the app (UIKit hears of a change) */
        }
        if (ev->type == EV_SYSTEM && !strncmp(ev->text, "statusbar-cellular ", 19)) {   /* the status bar we draw */
            sb_cell_covered = atoi(ev->text + 19) != 0;
            memset(ev, 0, sizeof *ev); ev->type = EV_REDRAW;
        }
        return 1;
    }
    for (;;) {
        chrome_tick();
        if (script_step(ev)) return 1;
        if (headless || !win) {
            double left = deadline - now();
            if (left <= 0) return 0;
            double step = script_pos && script_resume > now() ? fmin(left, script_resume - now()) : fmin(left, 0.01);
            if (__atomic_exchange_n(&wakeup_pending, 0, __ATOMIC_ACQ_REL)) return 0;
            if (step > 0.002) step = 0.002;           /* poll the wakeup flag */
            struct timespec ts = { 0, (long)(fmax(step, 0.0005) * 1e9) }; nanosleep(&ts, NULL);
            if (!script_pos && !npending && ctl_fd < 0 && now() >= deadline) return 0;
            continue;
        }
        SDL_Event e;
        double left = deadline - now();
        int wait_ms = left <= 0 ? 0 : (int)(left * 1000);
        if ((script_pos || ctl_fd >= 0) && wait_ms > 10) wait_ms = 10;
        wait_ms = chrome_wait_ms(wait_ms);
        if (!SDL_WaitEventTimeout(&e, wait_ms)) { if (now() >= deadline) return 0; continue; }
        ev->timestamp = isim_time();
        int ch = chrome_sdl_event(&e, ev);      /* the toolbar, bezel, menus; else window points become screen points */
        if (ch == 2) return 1;
        if (ch == 1) continue;
        if (input_sdl_event(&e, ev)) return 1;
        switch (e.type) {                         /* GCMouse sees every pointer event over the device (as well as the touches) */
        case SDL_EVENT_MOUSE_MOTION: host_mouse.dx += e.motion.xrel / zoom; host_mouse.dy += e.motion.yrel / zoom; host_mouse.present = 1; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: mouse_buttons(e.button.button, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN); break;
        case SDL_EVENT_MOUSE_WHEEL: host_mouse.sx += e.wheel.x; host_mouse.sy += e.wheel.y; host_mouse.present = 1; break;
        default: break;
        }
        switch (e.type) {
        case SDL_EVENT_USER: return 0;
        case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: ev->type = EV_QUIT; return 1;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button != SDL_BUTTON_LEFT) break;
            button_down = 1; ev->type = EV_TOUCH_DOWN; ev->x = e.button.x / zoom; ev->y = e.button.y / zoom; return 1;
        case SDL_EVENT_MOUSE_MOTION:
            if (!button_down) break;
            ev->type = EV_TOUCH_MOVE; ev->x = e.motion.x / zoom; ev->y = e.motion.y / zoom; return 1;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button != SDL_BUTTON_LEFT || !button_down) break;
            button_down = 0; ev->type = EV_TOUCH_UP; ev->x = e.button.x / zoom; ev->y = e.button.y / zoom; return 1;
        case SDL_EVENT_KEY_DOWN:
            if (e.key.key == SDLK_F12) { screenshot("isim-screenshot.png"); break; }
            if ((e.key.mod & SDL_KMOD_CTRL) && (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT)) {   /* Device > Rotate Left/Right */
                static const int ccw[5] = { 0, 3, 4, 2, 1 }, cw[5] = { 0, 4, 3, 1, 2 };
                device_orient = e.key.key == SDLK_LEFT ? ccw[device_orient] : cw[device_orient];
                ev->type = EV_DEVICE_ORIENTATION; ev->key = device_orient; return 1;
            }
            ev->type = EV_KEY; ev->key = (int)e.key.key; ev->mods = e.key.mod; ev->pad = (int)e.key.scancode; return 1;   /* pad: USB HID usage */
        case SDL_EVENT_KEY_UP:
            ev->type = EV_KEY_UP; ev->key = (int)e.key.key; ev->mods = e.key.mod; ev->pad = (int)e.key.scancode; return 1;
        case SDL_EVENT_TEXT_INPUT:
            ev->type = EV_TEXT; snprintf(ev->text, sizeof ev->text, "%s", e.text.text); return 1;
        case SDL_EVENT_DROP_FILE:                 /* a .apns file dropped on the device: a remote notification (like the Simulator) */
            if (!e.drop.data) break;
            if (shell_mode) { ev->type = EV_SHELL_CMD; snprintf(ev->text, sizeof ev->text, "push-drop %s", e.drop.data); return 1; }
            fprintf(stderr, "isim host: dropped %s (drop .apns files on a device started with `isim boot`)\n", e.drop.data);
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: case SDL_EVENT_WINDOW_EXPOSED:
            if (e.type != SDL_EVENT_WINDOW_EXPOSED) {
                double ps = SDL_GetWindowPixelDensity(win) * zoom;
                if (fabs(ps - px_scale) > 1e-6) { px_scale = ps; make_surface(); }   /* a new density; not a new window size */
            }
            ev->type = EV_REDRAW; return 1;
        default: break;
        }
    }
}

/* AVKit's AVCaptureEventInteraction: while on, the volume buttons send capture events to the app (`capturebutton ...`) */
ISIM_GUEST_ABI void isim_capture_buttons(int on) { capture_buttons = on; }
ISIM_GUEST_ABI void isim_text_input(int on) { text_input_on = on; if (win) { if (on) SDL_StartTextInput(win); else SDL_StopTextInput(win); } }

/* main bundle path = directory of the main executable */
ISIM_GUEST_ABI const char *isim_bundle_path(void) {
    static char *p;
    if (!p) { char *e = strdup(isim_main_executable_path()); p = strdup(dirname(e)); free(e); }
    return p;
}

cairo_t *isim_host_cairo(void) { return cr; }
double isim_host_device_scale(void) { if (!dev.width) device_from_env(); return dev.scale; }
/* host_cg.c: makes another cairo context this thread's drawing target (bitmap/PDF contexts; NULL: the screen);
   returns the previous one */
cairo_t *isim_host_swap_cairo(cairo_t *n) { cairo_t *o = thread_cr; thread_cr = n; return o; }

/* ---- offscreen drawing (UIGraphicsBeginImageContext / UIGraphicsImageRenderer): a stack of image surfaces
   that temporarily replace the screen as the drawing target, one stack per thread ---- */
static _Thread_local cairo_t *cr_stack[16]; static _Thread_local int cr_depth;
int isim_image_from_surface(cairo_surface_t *src);
ISIM_GUEST_ABI int isim_gfx_offscreen_begin(double w, double h, double scale, int opaque) {
    if (cr_depth >= 16 || w <= 0 || h <= 0) return 0;
    int pw = (int)ceil(w * scale), ph = (int)ceil(h * scale);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    cr_stack[cr_depth++] = thread_cr;
    thread_cr = cairo_create(s); cairo_surface_destroy(s);
    if (opaque) { cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr); }
    cairo_scale(cr, scale, scale);
    return 1;
}
ISIM_GUEST_ABI int isim_gfx_offscreen_snapshot(void) { return cr_depth ? isim_image_from_surface(cairo_get_target(cr)) : 0; }
ISIM_GUEST_ABI void isim_gfx_offscreen_end(void) {
    if (!cr_depth) return;
    cairo_destroy(thread_cr);
    thread_cr = cr_stack[--cr_depth];
}
ISIM_GUEST_ABI int isim_gfx_offscreen_depth(void) { return cr_depth; }

/* ---- attributed text: Pango markup (spans carry font, colour, kerning, underline, strike, rise) ---- */
/* even: all text uses the system line box at this size. same: it can also
   share the bundled face's pens. ui and serif count only surviving spans. */
struct optical { double largest; int even, same, weight, style, stretch, spacing, ui, serif, fitted; };
static int uniform_serif(const struct optical *found) { return found->serif && found->even && !found->ui; }
static int markup_pens(struct ui_pens *pens, const struct optical *found) {
    if (!found->same || !style_pens(pens, found->largest, found->weight, found->style, found->stretch)) return 0;
    pens->tracking += found->spacing / (double)PANGO_SCALE;
    return 1;
}
/* Colour changes may split a cursive join or a conjunct. Keep one set of
   font attributes across them so Pango shapes the syllable before dividing
   it into runs to paint. Inherited marks and join controls need the same
   script context as the base, even when coloured separately. */
static enum other_face joined_script_part(gunichar c) {
    GUnicodeScript script = g_unichar_get_script(c);
    if (script == G_UNICODE_SCRIPT_DEVANAGARI) return Devanagari;
    if (script == G_UNICODE_SCRIPT_HEBREW) return Hebrew;
    if (script == G_UNICODE_SCRIPT_THAI) return Thai;
    if (script == G_UNICODE_SCRIPT_ARABIC || c == 0x0640 || (c >= 0x0600 && c <= 0x06ff && g_unichar_ismark(c))) return Arabic;
    if (c == 0x200c || c == 0x200d) return OtherScript;
    return SystemFace;
}
static int inherited_mark(gunichar c) {
    return g_unichar_ismark(c) && g_unichar_get_script(c) == G_UNICODE_SCRIPT_INHERITED;
}
/* Colour changes cannot split a join, selector, modifier, flag tag or
   keycap. These cluster boundaries also apply to monospaced text. */
static int joined_emoji(gunichar a, gunichar b) {
    if (a == 0x200d || b == 0x200d || b == 0xfe0e || b == 0xfe0f || b == 0x20e3 ||
        (b >= 0xe0020 && b <= 0xe007f)) return 1;
    GUnicodeBreakType next = g_unichar_break_type(b);
    return next == G_UNICODE_BREAK_EMOJI_MODIFIER ||
           (next == G_UNICODE_BREAK_REGIONAL_INDICATOR && g_unichar_break_type(a) == next);
}
static int inside_joined_script(const char *start, const char *p, enum other_face *base, int mono) {
    /* Ending a spacing run on a selector gives its invisible glyph one
       extra half-bearing. Carry the spacing through to the next character. */
    if ((unsigned char)p[-1] >= 128) {
        gunichar prev = g_utf8_get_char(g_utf8_prev_char(p));
        if (prev == 0xfe0e || prev == 0xfe0f) return 1;
    }
    if (mono) return (unsigned char)*p >= 128 && joined_emoji(g_utf8_get_char(g_utf8_prev_char(p)), g_utf8_get_char(p));
    /* A change of ink must not remove the space at either edge of
       an ideographic letter, including before a Latin character. */
    if (g_ascii_isalnum(*p) && (unsigned char)p[-1] >= 128) {
        const char *q = g_utf8_prev_char(p);
        while (q > start && g_unichar_ismark(g_utf8_get_char(q))) q = g_utf8_prev_char(q);
        if (ideographic_letter(g_utf8_get_char(q))) return 1;
    }
    if ((unsigned char)*p < 128) return 0;
    gunichar a = g_utf8_get_char(g_utf8_prev_char(p)), b = g_utf8_get_char(p);
    if (ideographic_letter(b) && (g_ascii_isalnum(p[-1]) || ideographic_letter(a))) return 1;
    /* Keep one shaper across jamo, kana voicing marks (including
       halfwidth) and inherited accents such as the Vedic stress marks.
       Shape Thai across colour changes too, including the spacing letter
       SARA AM which reorders with preceding marks. */
    GUnicodeScript script = g_unichar_get_script(a);
    if (script == G_UNICODE_SCRIPT_HANGUL && g_unichar_get_script(b) == script) return 1;
    if ((script == G_UNICODE_SCRIPT_HIRAGANA || script == G_UNICODE_SCRIPT_KATAKANA) &&
        (b == 0x3099 || b == 0x309a || b == 0xff9e || b == 0xff9f)) return 1;
    enum other_face left = joined_script_part(a), right = joined_script_part(b);
    /* An entire stack can be coloured one mark at a time. Look back
       within this span only, carrying its base across paint boundaries. */
    if (inherited_mark(a)) {
        const char *q = g_utf8_prev_char(p);
        while (q > start) {
            q = g_utf8_prev_char(q);
            gunichar c = g_utf8_get_char(q);
            if (!inherited_mark(c)) { *base = joined_script_part(c); break; }
        }
        if (*base == Devanagari || *base == Thai || *base == Arabic || *base == Hebrew) left = *base;
    }
    *base = left;
    /* The fallback face and tracking belong to the whole cluster. Keep an inherited mark or selector
       with its base (even an ASCII keycap), and colour joined emoji only after shaping. */
    if (inherited_mark(b) || joined_emoji(a, b)) return 1;
    /* Shape accents across paint boundaries, including stacks of marks.
       A variation selector has combining class zero. */
    if (inherited_mark(b) && g_unichar_combining_class(b) && (inherited_mark(a) ||
        (g_unichar_isalpha(a) && (script == G_UNICODE_SCRIPT_LATIN || script == G_UNICODE_SCRIPT_GREEK ||
                                 script == G_UNICODE_SCRIPT_CYRILLIC)))) return 1;
    return left && right && (left != OtherScript || right != OtherScript) &&
           (left == right || left == OtherScript || right == OtherScript);
}
struct system_span {
    int start, end, weight, style, stretch, spacing, slant;
    double size;
    const char *features;
};
static void shape_span(PangoAttrList *result, const char *text, const struct system_span *s) {
    PangoFontDescription *desc = pango_font_description_new();
    system_font(desc, result, text, s->start, s->end, s->size, s->weight, s->style, s->stretch,
                s->spacing / (double)PANGO_SCALE, s->features);
    /* Keep slant on the shaped span. Repeating an identical style at
       every ink change can split a keycap, modifier or joiner sequence.
       An upright colour face can still override the surrounding slant. */
    if (s->slant != PANGO_STYLE_NORMAL) pango_font_description_set_style(desc, s->slant);
    /* A fallback family may start at the first byte of this span.
       Give it precedence over the span's default family there too. */
    PangoAttribute *font = pango_attr_font_desc_new(desc);
    font->start_index = s->start; font->end_index = s->end;
    pango_attr_list_insert_before(result, font);
    pango_font_description_free(desc);
}
/* Match UIKit's attributed system text to the plain-text shaper. Flatten
   overlapping span ranges first so named faces and explicit kerning win.
   Pango offsets refer to decoded UTF-8, independent of the markup tags. */
static PangoAttrList *optical_spans(PangoAttrList *input, const char *text, struct optical *found, int modern) {
    if (!input || !*text) return NULL;
    int length = (int)strlen(text), adjusted = 0;
    found->even = found->same = 1;
    PangoAttrList *result = pango_attr_list_new();
    struct system_span pending = { 0 };
    struct serif_run previous = { 0 };
    enum other_face base = SystemFace;
    PangoAttrIterator *iter = pango_attr_list_get_iterator(input);
    do {
        int start, end; pango_attr_iterator_range(iter, &start, &end);
        if (start >= length) break;
        end = MIN(end, length);
        PangoAttrString *family = (PangoAttrString *)pango_attr_iterator_get(iter, PANGO_ATTR_FAMILY);
        PangoAttrSize *size = (PangoAttrSize *)pango_attr_iterator_get(iter, PANGO_ATTR_SIZE);
        int adjust = family && g_str_has_prefix(family->value, "system-ui") && size;
        /* Scale the effective size once, including inherited sizes and spans split by
           decorations. Only UIKit's modern markup identifies its system default. */
        int serif = family && size && g_str_has_prefix(family->value, "New York,");
        PangoAttrInt *slant = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_STYLE);
        PangoAttrInt *w = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_WEIGHT);
        PangoAttrInt *kern = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_LETTER_SPACING);
        PangoAttrString *features = (PangoAttrString *)pango_attr_iterator_get(iter, PANGO_ATTR_FONT_FEATURES);
        int fitted = serif && modern && serif_scale(family->value) != 1;
        if (serif) {
            double points = size->size / (double)PANGO_SCALE;
            if (fitted) {
                found->fitted = 1;
                serif_tracking(result, text, start, end, points, w ? w->value : 400, kern ? kern->value : 0,
                               slant && slant->value != PANGO_STYLE_NORMAL,
                               features && strstr(features->value, "kern=0") ? NULL : &previous);
            }
            if (!modern || (adjusted && points != found->largest)) found->even = 0;
            found->same = 0;
            found->serif = adjusted = 1;
            found->largest = fmax(found->largest, points);
            if (modern) {
                int height = (int)lround(fmin(G_MAXINT, 2444 / 2048. * size->size));
                add_text_attr(result, pango_attr_line_height_new_absolute(height), start, end);
            }
        } else if (!adjust) found->even = found->same = 0;
        else {
            found->ui = 1;
            int style = (strstr(family->value, " mono") ? Monospaced : 0) | (strstr(family->value, " rounded") ? RoundedDesign : 0) |
                        (slant && slant->value != PANGO_STYLE_NORMAL ? Italic : 0) | (features && strstr(features->value, "tnum") ? TabularDigits : 0);
            double points = size->size / (double)PANGO_SCALE;
            int weight = w ? w->value : 400;
            int stretch = system_stretch(family->value);
            if (adjusted && points != found->largest) found->even = 0;
            int spacing = kern ? kern->value : 0;
            /* Uniform letter spacing adds to every step. Explicitly disabled pair
               kerning and spans with different settings still use the shaped layout. */
            if ((features && strstr(features->value, "kern=0")) ||
                (adjusted && (points != found->largest || weight != found->weight || style != found->style ||
                              stretch != found->stretch || spacing != found->spacing))) found->same = 0;
            found->spacing = spacing; found->stretch = stretch;
            adjusted = 1; found->largest = fmax(found->largest, points); found->weight = weight; found->style = style;
            const char *settings = features ? features->value : NULL;
            int face_style = slant ? slant->value : PANGO_STYLE_NORMAL;
            if (pending.end && pending.end == start && pending.size == points && pending.weight == weight &&
                pending.style == style && pending.slant == face_style && pending.stretch == stretch &&
                pending.spacing == spacing && !g_strcmp0(pending.features, settings))
                pending.end = end;
            else {
                if (pending.end) shape_span(result, text, &pending);
                pending = (struct system_span){ start, end, weight, style, stretch, spacing, face_style, points, settings };
                base = SystemFace;
            }
            if (end <= start || end == length || !inside_joined_script(text + start, text + end, &base, style & Monospaced)) {
                shape_span(result, text, &pending);
                pending.end = 0;
            }
        }
        GSList *attrs = pango_attr_iterator_get_attrs(iter);
        for (GSList *p = attrs; p; p = p->next) {
            PangoAttribute *attr = p->data;
            PangoAttrType type = attr->klass->type;
            if (serif) {
                /* Match layout_for_family even on a host with only the bundled fonts. An unresolved
                   generic serif can otherwise pick a monospace face instead of the system fallback. */
                if (type == PANGO_ATTR_FAMILY) {
                    char *cascade = g_strconcat(family->value, "," SYSTEM_SANS, NULL);
                    pango_attribute_destroy(attr);
                    attr = pango_attr_family_new(cascade);
                    g_free(cascade);
                }
                /* Match the truncation in pango_font_description_set_absolute_size. */
                if (type == PANGO_ATTR_SIZE) ((PangoAttrSize *)attr)->size = (int)fmin(G_MAXINT, size->size * serif_scale(family->value));
                if (type == PANGO_ATTR_RISE || type == PANGO_ATTR_BASELINE_SHIFT || type == PANGO_ATTR_SHAPE ||
                    type == PANGO_ATTR_LINE_HEIGHT || type == PANGO_ATTR_ABSOLUTE_LINE_HEIGHT) found->even = 0;
            }
            if ((fitted && type == PANGO_ATTR_LETTER_SPACING) ||
                (adjust && (type == PANGO_ATTR_FAMILY || type == PANGO_ATTR_SIZE || type == PANGO_ATTR_WEIGHT ||
                            type == PANGO_ATTR_LETTER_SPACING || type == PANGO_ATTR_FONT_FEATURES || type == PANGO_ATTR_STYLE)))
                pango_attribute_destroy(attr);
            else add_text_attr(result, attr, start, end);
        }
        g_slist_free(attrs);
    } while (pango_attr_iterator_next(iter));
    pango_attr_iterator_destroy(iter);
    if (pending.end) shape_span(result, text, &pending);
    if (adjusted) return result;
    pango_attr_list_unref(result);
    return NULL;
}
static PangoLayout *layout_markup_storage(const char *markup, double maxw, int lines, int align, double spacing, struct optical *found, int retained) {
    *found = (struct optical){ 0 };
    /* The outer default font may be overridden for every character.
       Only surviving system or fitted serif runs need fractional advances. */
    PangoAttrList *attrs = NULL, *optical = NULL;
    char *text = NULL;
    GError *error = NULL;
    if (!pango_parse_markup(markup ? markup : "", -1, 0, &attrs, &text, NULL, &error)) {
        g_warning("Invalid text markup: %s", error->message);
        g_error_free(error);
    } else if (markup) {
        int modern = strstr(markup, "font_family=\"system-ui") != NULL;
        if (modern || strstr(markup, "font_family=\"New York,")) optical = optical_spans(attrs, text, found, modern);
    }
    int use_optical = found->ui || found->fitted;
    PangoLayout *l = layout_for_family("", NULL, 17, 400, use_optical ? OpticalSizing : 0, 0, 0, align & 7);
    pango_layout_set_text(l, text ? text : "", -1);
    pango_layout_set_attributes(l, optical ? optical : attrs);
    if (optical) pango_attr_list_unref(optical);
    if (attrs) pango_attr_list_unref(attrs);
    g_free(text);
    set_visual_alignment(l, align);
    if (spacing > 0) pango_layout_set_spacing(l, (int)(spacing * PANGO_SCALE));
    if (!retained && use_optical) l = ordered_label(l);
    text_width(l, maxw, lines, use_optical, align);
    struct ui_pens pens;
    label_lines(l, lines, align, markup_pens(&pens, found) ? &pens : NULL);
    return l;
}
static PangoLayout *layout_markup_size(const char *markup, double maxw, int lines, int align, double spacing, struct optical *found) {
    return layout_markup_storage(markup, maxw, lines, align, spacing, found, 0);
}
static PangoLayout *layout_markup(const char *markup, double maxw, int lines, int align, double spacing) {
    struct optical ignored;
    return layout_markup_size(markup, maxw, lines, align, spacing, &ignored);
}
ISIM_GUEST_ABI void isim_text_measure_markup(const char *markup, double maxw, int lines, int align, double spacing, double *w, double *h) {
    measure_context();
    struct optical found;
    PangoLayout *l = layout_markup_size(markup, maxw, lines, align, spacing, &found);
    PangoRectangle log; pango_layout_get_extents(l, NULL, &log);
    *w = (double)log.width / PANGO_SCALE; *h = (double)log.height / PANGO_SCALE;
    if (uniform_serif(&found)) {
        *w = optical_width(l, *w, maxw, NULL, align & ExactSize);
        *h = serif_height(l, found.largest);
        if (!(align & ExactSize)) *h = pixels_up(*h);
    } else if (pango_layout_get_context(l) == optical_ctx) {
        struct ui_pens pens;
        *w = optical_width(l, *w, maxw, markup_pens(&pens, &found) ? &pens : NULL, align & ExactSize);
        *h -= lines_excess(l, found.largest, found.even);
        if (!(align & ExactSize)) *h = pixels_up(*h);
    } else { *w = ceil(*w - .02); *h = ceil(*h - .02); }
    g_object_unref(l);
}
/* how far the glyphs' ink reaches above the layout's top and below its bottom (tall scripts, stacked marks) */
ISIM_GUEST_ABI void isim_text_ink_markup(const char *markup, double maxw, int lines, int align, double spacing, double *above, double *below) {
    measure_context();
    struct optical found;
    PangoLayout *l = layout_markup_size(markup, maxw, lines, align, spacing, &found);
    if (uniform_serif(&found)) {
        double height = serif_height(l, found.largest);
        *above = *below = 0;
        int n = 0;
        for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) {
            PangoRectangle ink; pango_layout_line_get_extents(r->data, &ink, NULL);
            double top = serif_baseline(l, found.largest, n++) + ink.y / (double)PANGO_SCALE;
            *above = fmax(*above, ceil(-top));
            *below = fmax(*below, ceil(top + ink.height / (double)PANGO_SCALE - height));
        }
    } else {
        PangoRectangle ink, log; pango_layout_get_extents(l, &ink, &log);
        *above = fmax(0, ceil((double)(log.y - ink.y) / PANGO_SCALE));
        *below = fmax(0, ceil((double)((ink.y + ink.height) - (log.y + log.height)) / PANGO_SCALE));
    }
    g_object_unref(l);
}
ISIM_GUEST_ABI void isim_text_draw_markup(const char *markup, double x, double y, double w, int lines, int align, double spacing, const double *rgba) {
    prepare_text(cr);
    pango_cairo_update_context(cr, pctx);
    sync_optical_context(cr, 0);
    struct optical found;
    PangoLayout *l = layout_markup_size(markup, w, lines, align, spacing, &found);
    double markup_size = found.largest;
    if (uniform_serif(&found)) {
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
        draw_serif(l, x, y, markup_size, align & 7);
        g_object_unref(l);
        return;
    }
    if (pango_layout_get_context(l) != optical_ctx && w > 0) {     /* legacy drawing-metrics tolerance */
        PangoLayout *one = layout_markup(markup, 0, 1, align & BalanceLabel, spacing);
        PangoRectangle log; pango_layout_get_extents(one, NULL, &log); g_object_unref(one);
        if ((double)log.width / PANGO_SCALE <= w + 2) pango_layout_set_width(l, (int)(fmax(w, (double)log.width / PANGO_SCALE + 1) * PANGO_SCALE));
    }
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    if (pango_layout_get_context(l) == optical_ctx) {
        /* the same pixel rules as isim_text_draw_box */
        struct text_bitmap bitmap;
        struct ui_pens pens;
        int exact = markup_pens(&pens, &found), to = align & 7;
        PangoRectangle all; pango_layout_get_extents(l, NULL, &all);
        double wide = fmax(w, all.width / (double)PANGO_SCALE);
        int ink = text_ink_begin(x, y, wide, all.height / (double)PANGO_SCALE, markup_size, rgba);
        text_bitmap_begin(&bitmap, &x, &y, wide, all.height / (double)PANGO_SCALE, 1, markup_size);
        if (bitmap.surface) {
            sync_optical_context(cr, 0);
            pango_layout_context_changed(l);
            /* Reshaping discards the ellipsis advances adjusted in label_lines.
               Keep the chosen wrap width and restore them on the new surface. */
            if ((align & BreakCharacters) != BreakCharacters) close_ellipsis(l);
        }
        PangoLayoutIter *it = pango_layout_get_iter(l);
        PangoRectangle own; pango_layout_iter_get_line_extents(it, NULL, &own);
        double first = line_baseline(it, &own, markup_size, found.even), origin = 0;
        int n = 0, evenly = 0;
        double excess = 0;
        do {
            PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
            double baseline = line_baseline(it, &line, markup_size, found.even);
            if (n) baseline -= excess;
            if (evenly && !plain_line(it, line.height, markup_size, found.even)) evenly = 0;
            excess += line_excess(it, line.height, markup_size, found.even);
            if (!n++) {
                int plain = plain_line(it, line.height, markup_size, found.even);
                baseline = origin = plain ? pixel(.952 * markup_size) : pixel(first);
                evenly = plain && found.even && pango_layout_get_spacing(l) > 0;
            } else if (evenly) baseline = origin + pixel((n - 1) * (pixels_up(2444 / 2048. * markup_size) + pango_layout_get_spacing(l) / (double)PANGO_SCALE));
            else baseline = floor((origin + baseline - first) * px_scale + .2) / px_scale;
            double ahead = to == 1 ? .5 : to == 2;
            double from = line_start(l, pango_layout_iter_get_line_readonly(it), &line, ahead);
            snap_glyphs(pango_layout_iter_get_line(it), from, ahead, exact ? &pens : NULL);
            show_line(pango_layout_iter_get_line_readonly(it), x + from, y + baseline);
            snap_undo(pango_layout_iter_get_line(it));
        } while (pango_layout_iter_next_line(it));
        pango_layout_iter_free(it);
        text_bitmap_end(&bitmap);
        text_ink_end(ink);
    } else {
        cairo_move_to(cr, x, y);
        pango_cairo_show_layout(cr, l);
    }
    g_object_unref(l);
}

/* ---- text layouts kept for queries (TextKit: line fragments, character <-> point); byte offsets are into the
   layout's UTF-8 text (the markup's text without its tags) ---- */
/* shapes: n inline boxes (text attachments) at byte offsets, each x y w h relative to the baseline (y up negative),
   that replace the character there; indent: the first line's indent (negative: the other lines') */
ISIM_GUEST_ABI void *isim_tl_create(const char *markup, double maxw, int align, double spacing, double indent, int n, const int *bytes, const double *boxes) {
    measure_context();
    /* Attachment shapes, tab stops and indents can change the line
       length after shaping. Only apply the fit check to ordinary text. */
    struct optical found;
    PangoLayout *l = layout_markup_storage(markup, 0, 0, align, spacing, &found, 1);
    int optical = pango_layout_get_context(l) == optical_ctx && !n && !indent;
    text_width(l, maxw, 0, optical, 0);
    struct ui_pens pens;
    if (optical && markup_pens(&pens, &found)) fit_single_line(l, &pens);
    if (indent != 0) pango_layout_set_indent(l, (int)(indent * PANGO_SCALE));
    if (n > 0) {
        PangoAttrList *old = pango_layout_get_attributes(l);
        PangoAttrList *al = old ? pango_attr_list_copy(old) : pango_attr_list_new();
        const char *text = pango_layout_get_text(l);
        for (int i = 0; i < n; i++) {
            const double *b = boxes + 4 * i;
            PangoRectangle r = { (int)(b[0] * PANGO_SCALE), (int)(b[1] * PANGO_SCALE), (int)(b[2] * PANGO_SCALE), (int)(b[3] * PANGO_SCALE) };
            PangoAttribute *a = pango_attr_shape_new(&r, &r);
            a->start_index = (guint)bytes[i];
            a->end_index = (guint)(g_utf8_next_char(text + bytes[i]) - text);
            pango_attr_list_insert(al, a);
        }
        pango_layout_set_attributes(l, al);
        pango_attr_list_unref(al);
    }
    return l;
}
/* tab stops (NSTextTab): n positions from the layout's left edge, each aligned 0 left, 1 right, 2 center, 3 decimal;
   Pango spaces the stops after the last one like the last two */
ISIM_GUEST_ABI void isim_tl_set_tabs(void *t, int n, const double *pos, const int *align) {
    if (n <= 0) return;
    PangoTabArray *ta = pango_tab_array_new(n, FALSE);
    for (int i = 0; i < n; i++) {
        int a = align[i];
        pango_tab_array_set_tab(ta, i, a == 1 ? PANGO_TAB_RIGHT : a == 2 ? PANGO_TAB_CENTER : a == 3 ? PANGO_TAB_DECIMAL : PANGO_TAB_LEFT,
                                (int)(fmax(0, pos[i]) * PANGO_SCALE));
        if (a == 3) pango_tab_array_set_decimal_point(ta, i, '.');
    }
    pango_layout_set_tabs((PangoLayout *)t, ta);
    pango_tab_array_free(ta);
}
ISIM_GUEST_ABI void isim_tl_free(void *t) { if (t) g_object_unref((PangoLayout *)t); }
static PangoLayout *display_text(PangoLayout *l);
ISIM_GUEST_ABI void isim_tl_size(void *t, double *w, double *h) {
    t = display_text(t);
    PangoRectangle log; pango_layout_get_extents((PangoLayout *)t, NULL, &log);
    *w = (double)log.width / PANGO_SCALE; *h = (double)log.height / PANGO_SCALE;
}
ISIM_GUEST_ABI int isim_tl_line_count(void *t) { return pango_layout_get_line_count(display_text(t)); }
/* TextKit asks for each line in turn. A new Pango iterator per line
   recomputes extents and walks the list from the start each time. Keep
   the borrowed lines only for their layout serial, never the iterator
   (it owns a ref). Track UTF-8 character offsets lazily for selections. */
struct tl_line { PangoLayoutLine *line; int char_start, x, y0, width, y1, baseline; };
struct tl_lines { guint serial; int indexed; struct tl_line line[]; };
static struct tl_line tl_cached_line(PangoLayout *l, struct tl_lines *all, int i, int selection) {
    if (selection && all->indexed < i) {
        const char *text = pango_layout_get_text(l);
        while (all->indexed < i) {
            struct tl_line *prev = &all->line[all->indexed++];
            struct tl_line *next = prev + 1;
            const char *begin = text + prev->line->start_index;
            next->char_start = prev->char_start + g_utf8_pointer_to_offset(begin, text + next->line->start_index);
        }
    }
    return all->line[i];
}
static struct tl_line tl_metrics(PangoLayoutIter *it) {
    PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
    PangoRectangle log; pango_layout_iter_get_line_extents(it, NULL, &log);
    int y0, y1; pango_layout_iter_get_line_yrange(it, &y0, &y1);
    return (struct tl_line){ line, 0, log.x, y0, log.width, y1, pango_layout_iter_get_baseline(it) };
}
static struct tl_line tl_line_at(PangoLayout *l, int i, int selection) {
    int count = pango_layout_get_line_count(l);                   /* sync any changes to the context first */
    if (selection && (i < 0 || i >= count)) return (struct tl_line){0};
    i = CLAMP(i, 0, count - 1);
    struct tl_lines *all = g_object_get_data(G_OBJECT(l), "isim-lines");
    guint serial = pango_layout_get_serial(l);
    if (all && all->serial == serial) return tl_cached_line(l, all, i, selection);
    if (all) g_object_set_data(G_OBJECT(l), "isim-lines", NULL);
    PangoLayoutIter *it = pango_layout_get_iter(l);
    /* First-line probes and layouts too large to cache use the iterator directly. */
    gsize bytes;
    if (!i || !g_size_checked_mul(&bytes, (gsize)count, sizeof *all->line) ||
        !g_size_checked_add(&bytes, bytes, sizeof *all) || !(all = g_try_malloc(bytes))) {
        for (int k = 0; k < i && pango_layout_iter_next_line(it); k++) {}
        struct tl_line one = tl_metrics(it);
        if (selection && i) {
            const char *text = pango_layout_get_text(l);
            one.char_start = g_utf8_pointer_to_offset(text, text + one.line->start_index);
        }
        pango_layout_iter_free(it);
        return one;
    }
    all->serial = serial;
    all->indexed = 0;
    int n = 0;
    do { all->line[n++] = tl_metrics(it); } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
    g_object_set_data_full(G_OBJECT(l), "isim-lines", all, g_free);
    return tl_cached_line(l, all, i, selection);
}
/* line i: its byte range, its logical rect (x y w h, layout coordinates) and baseline */
ISIM_GUEST_ABI void isim_tl_line(void *t, int i, int *start, int *len, double *r, double *baseline) {
    struct tl_line row = tl_line_at(display_text(t), i, 0);
    *start = row.line->start_index; *len = row.line->length;
    r[0] = (double)row.x / PANGO_SCALE; r[1] = (double)row.y0 / PANGO_SCALE;
    r[2] = (double)row.width / PANGO_SCALE; r[3] = (double)(row.y1 - row.y0) / PANGO_SCALE;
    *baseline = (double)row.baseline / PANGO_SCALE;
}
/* Negative tracking can reverse a glyph's advance. Accumulate the full
   excursion of the pen for a connected selection of single-glyph cells.
   Return -1 for disjoint spans or complex shaping, which need the guest's
   individual character rectangles. */
ISIM_GUEST_ABI int isim_tl_tight_range(void *t, int i, int first, int last, int *rtl, double *x) {
    PangoLayout *l = display_text(t);
    struct tl_line row = tl_line_at(l, i, 1);
    PangoLayoutLine *line = row.line;
    *rtl = line && pango_layout_line_get_resolved_direction(line) == PANGO_DIRECTION_RTL;
    if (!line || first < line->start_index || last < first || last >= line->start_index + line->length) return -1;
    const char *text = pango_layout_get_text(l);
    /* As in isim_tl_ranges, a byte inside a scalar selects that scalar.
       Start the cursor walk at its lead byte to keep the attribute index in sync. */
    while (first > line->start_index && (text[first] & 0xc0) == 0x80) first--;
    const PangoLogAttr *attrs = pango_layout_get_log_attrs_readonly(l, NULL);
    int j = row.char_start + g_utf8_pointer_to_offset(text + line->start_index, text + first);
    for (const char *p = text + first; p <= text + last; p = g_utf8_next_char(p))
        if (!attrs[j++].is_cursor_position) return -1;
    if (!attrs[j].is_cursor_position) return -1;
    int64_t pen = row.x, lo = INT64_MAX, hi = INT64_MIN;
    for (GSList *node = line->runs; node; node = node->next) {
        PangoGlyphItem *run = node->data;
        PangoGlyphString *g = run->glyphs;
        int start = run->item->offset, stop = start + run->item->length;
        if (stop <= first || start > last) {
            /* Pango's int run width can wrap. Keep the same 64-bit pen across skipped runs. */
            for (int k = 0; k < g->num_glyphs; k++) pen += g->glyphs[k].geometry.width;
            continue;
        }
        if (g->num_glyphs != run->item->num_chars) return -1;
        int reverse = run->item->analysis.level & 1, previous = reverse ? stop : start - 1;
        for (int k = 0; k < g->num_glyphs; k++) {
            int at = start + g->log_clusters[k];
            int64_t next = pen + g->glyphs[k].geometry.width;
            if (reverse ? at >= previous : at <= previous) return -1;
            previous = at;
            if (at >= first && at <= last) {
                int64_t a = MIN(pen, next), b = MAX(pen, next);
                if (lo <= hi && (a > hi || b < lo)) return -1;
                lo = MIN(lo, a); hi = MAX(hi, b);
            }
            pen = next;
        }
    }
    if (lo > hi) return -1;
    x[0] = (double)lo / PANGO_SCALE; x[1] = (double)hi / PANGO_SCALE;
    return 1;
}
/* Include the full cursor cells touched by a selection, even when a UTF-16
   endpoint splits a surrogate pair or a combining sequence. The guest passes
   the byte offsets of the first and last selected code units (inclusive). */
ISIM_GUEST_ABI int isim_tl_ranges(void *t, int i, int first, int last, int *rtl, double *x, int cap) {
    PangoLayout *l = display_text(t);
    struct tl_line row = tl_line_at(l, i, cap > 0);
    PangoLayoutLine *line = row.line;
    *rtl = line && pango_layout_line_get_resolved_direction(line) == PANGO_DIRECTION_RTL;
    if (cap <= 0 || !line || first < line->start_index || last < first || last >= line->start_index + line->length) return 0;
    const char *text = pango_layout_get_text(l);
    const char *begin = text + line->start_index, *end = begin + line->length;
    const char *a = text + first, *b = text + last;
    while (a > begin && (*a & 0xc0) == 0x80) a--;
    do { b++; } while (b < end && (*b & 0xc0) == 0x80);
    const PangoLogAttr *attrs = pango_layout_get_log_attrs_readonly(l, NULL);
    if (a > begin) {
        int j = row.char_start + g_utf8_pointer_to_offset(begin, a);
        while (a > begin && !attrs[j--].is_cursor_position) a = g_utf8_prev_char(a);
    }
    if (b < end) {
        int j = row.char_start + g_utf8_pointer_to_offset(begin, b);
        while (b < end && !attrs[j++].is_cursor_position) b = g_utf8_next_char(b);
    }
    /* Walk visual runs. Pango's x_ranges uses the trailing caret of the
       last character of each run, which can omit fallback glyphs in an
       unligated emoji sequence. Use the run's full advance at its edges,
       and the leading caret of the next cell for an interior end. */
    int origin = row.x, count = 0;
    int64_t pen = 0, right = 0;
    for (GSList *node = line->runs; node; node = node->next) {
        PangoGlyphItem *run = node->data;
        int start = run->item->offset, stop = start + run->item->length;
        int64_t lo = pen, hi = pen + pango_glyph_string_get_width(run->glyphs);
        pen = hi;
        if (stop <= a - text || start >= b - text) continue;
        int reverse = run->item->analysis.level & 1;
        int caret;
        if (a - text > start) {
            pango_layout_line_index_to_x(line, a - text, FALSE, &caret);
            if (reverse) hi = caret; else lo = caret;
        }
        if (b - text < stop) {
            pango_layout_line_index_to_x(line, b - text, FALSE, &caret);
            if (reverse) lo = caret; else hi = caret;
        }
        if (count && lo <= right) right = MAX(right, hi);
        else {
            if (count < cap) x[2*count] = (double)(origin + lo) / PANGO_SCALE;
            count++;
            right = hi;
        }
        if (count <= cap) x[2*count-1] = (double)(origin + right) / PANGO_SCALE;
    }
    return count;
}
/* TextKit asks for several glyphs in the same layout. Invalidate both
   the byte length and any resolved directions when the layout changes. */
struct emoji_indices {
    PangoLayout *display;
    int checked;
    guint layout, context;
    int bytes;
    guint8 *levels;
};
static void release_emoji_indices(gpointer value) {
    struct emoji_indices *cache = value;
    g_free(cache->levels);
    g_clear_object(&cache->display);
    g_free(cache);
}
static struct emoji_indices *layout_indices(PangoLayout *l) {
    guint serial = pango_layout_get_serial(l);
    guint context = pango_context_get_serial(pango_layout_get_context(l));
    struct emoji_indices *cache = g_object_get_data(G_OBJECT(l), "isim-emoji-indices");
    if (cache && cache->layout == serial && cache->context == context) return cache;
    if (!cache) {
        cache = g_new0(struct emoji_indices, 1);
        g_object_set_data_full(G_OBJECT(l), "isim-emoji-indices", cache, release_emoji_indices);
    }
    g_clear_pointer(&cache->levels, g_free);
    g_clear_object(&cache->display);
    *cache = (struct emoji_indices){ .layout = serial, .context = context, .bytes = (int)strlen(pango_layout_get_text(l)) };
    return cache;
}
static PangoLayout *display_text(PangoLayout *l) {
    /* A retained layout may be queried after worker font registration and before the next draw. */
    prepare_text(cr);
    struct emoji_indices *cache = layout_indices(l);
    if (!cache->checked) {
        cache->display = emoji_display(l);
        cache->checked = 1;
    }
    return cache->display ? cache->display : l;
}
/* Old bidi tables can also assign a strong direction to the first
   pictograph itself. Resolve those as neutral objects for caret queries.
   This is a direction-only scratch buffer, never a shaping or paint input. */
static int emoji_caret_rtl(PangoLayout *l, const char *text, int index, const char *from, const char *to) {
    const char *p = from;
    for (; p < to; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (strong_pictograph(c)) break;
    }
    if (p == to) return 0;
    struct emoji_indices *cache = layout_indices(l);
    if (!cache->levels) {
        char *neutral = g_strdup(text), *out = neutral;
        for (const char *p = text; *p; p = g_utf8_next_char(p)) {
            gunichar ch = g_utf8_get_char(p);
            if (ch >= 0x1f300 && is_emoji(ch)) ch = 0xfffc;
            out += g_unichar_to_utf8(ch, out);
        }
        *out = 0;
        cache->levels = emoji_levels(l, neutral);
        g_free(neutral);
    }
    return cache->levels && (cache->levels[index] & 1);
}
/* A single grapheme may span several bidi items or fallback glyphs.
   Return its full signed advance for every byte queried within the cell. */
static int emoji_index_rect(PangoLayout *l, int *byte, PangoRectangle *pos) {
    int length = layout_indices(l)->bytes;
    *byte = CLAMP(*byte, 0, length);
    if (*byte == length) return 0;
    const char *text = pango_layout_get_text(l), *from = text + *byte;
    while (from > text && ((unsigned char)*from & 0xc0) == 0x80) from--;
    *byte = (int)(from - text);
    if ((unsigned char)*from < 128 && (unsigned char)from[1] < 128) return 0;
    const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(l, NULL);
    int first = g_utf8_pointer_to_offset(text, from);
    while (first && !breaks[first].is_cursor_position) { from = g_utf8_prev_char(from); first--; }
    const char *to = g_utf8_next_char(from);
    int last = first + 1;
    while (*to && !breaks[last].is_cursor_position) { to = g_utf8_next_char(to); last++; }
    gunichar c = g_utf8_get_char(from);
    if (cluster_presentation(c, from, to) != Emoji && !text_pictograph(c, from, to)) return 0;
    *byte = from - text;
    pango_layout_index_to_pos(l, *byte, pos);
    if (last - first > 1) {
        /* Without a ligature Pango can return only the first component's
           width, even for a selection. Count all advances in the cluster. */
        int line, x, width = 0;
        pango_layout_index_to_line_x(l, *byte, FALSE, &line, &x);
        PangoLayoutLine *row = pango_layout_get_line_readonly(l, line);
        for (GSList *p = row ? row->runs : NULL; p; p = p->next) {
            PangoGlyphItem *run = p->data;
            int at = run->item->offset;
            if (at >= to - text || at + run->item->length <= *byte) continue;
            for (int i = 0; i < run->glyphs->num_glyphs; i++) {
                int cluster = at + run->glyphs->log_clusters[i];
                if (cluster >= *byte && cluster < to - text) width += run->glyphs->glyphs[i].geometry.width;
            }
        }
        if (width > abs(pos->width)) pos->width = pos->width < 0 ? -width : width;
    }
    if (pos->width > 0 && emoji_caret_rtl(l, text, first, from, to)) {
        pos->x += pos->width;
        pos->width = -pos->width;
    }
    return last - first;
}
/* the rect of the character at a byte offset (its leading edge for an insertion point) */
ISIM_GUEST_ABI void isim_tl_index_rect(void *t, int byte, double *r) {
    t = display_text(t);
    PangoRectangle pos;
    if (!emoji_index_rect(t, &byte, &pos)) pango_layout_index_to_pos(t, byte, &pos);
    r[0] = (double)pos.x / PANGO_SCALE; r[1] = (double)pos.y / PANGO_SCALE; r[2] = (double)pos.width / PANGO_SCALE; r[3] = (double)pos.height / PANGO_SCALE;
}
/* the byte offset of the character under a point; trailing: how far past it (in characters) the point is */
ISIM_GUEST_ABI int isim_tl_index_at(void *t, double x, double y, int *trailing) {
    t = display_text(t);
    int idx = 0, tr = 0;
    pango_layout_xy_to_index((PangoLayout *)t, (int)(x * PANGO_SCALE), (int)(y * PANGO_SCALE), &idx, &tr);
    PangoRectangle r;
    int count = emoji_index_rect(t, &idx, &r);
    if (count) tr = r.width && (x * PANGO_SCALE - r.x) / r.width >= .5 ? count : 0;
    if (trailing) *trailing = tr;
    return idx;
}
ISIM_GUEST_ABI void isim_tl_draw(void *t, double x, double y, const double *rgba) {
    PangoLayout *l = (PangoLayout *)t;
    prepare_text(cr);
    PangoContext *context = pango_layout_get_context(l);
    if (context != optical_ctx) {
        pango_cairo_update_context(cr, context);
        pango_layout_context_changed(l);
    } else if (sync_optical_context(cr, 0)) {
        pango_layout_context_changed(l);
    }
    l = display_text(l);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    if (context != optical_ctx) {
        cairo_move_to(cr, x, y);
        pango_cairo_show_layout(cr, l);
        return;
    }
    /* letters and baselines on whole pixels as in labels, unless the view is scaled or turned */
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    int straight = !m.xy && !m.yx && m.xx == px_scale && m.yy == px_scale && cairo_surface_get_type(cairo_get_group_target(cr)) == CAIRO_SURFACE_TYPE_IMAGE;
    double left = straight ? floor(x * m.xx + m.x0 + .5) / m.xx - x - m.x0 / m.xx : 0;
    PangoLayoutIter *it = pango_layout_get_iter(l);
    do {
        PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
        PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
        double from = box.x / (double)PANGO_SCALE, base = y + pango_layout_iter_get_baseline(it) / (double)PANGO_SCALE;
        if (straight) {
            base = (floor(base * m.yy + m.y0 + .5) - m.y0) / m.yy;
            snap_glyphs(line, from, 0, NULL);
        }
        show_line(line, x + left + from, base);
        if (straight) snap_undo(line);
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
}

ISIM_GUEST_ABI int isim_image_load(const char *path, double *w, double *h);
ISIM_GUEST_ABI long isim_image_encode(int hd, int fmt, double quality, unsigned char **out);
ISIM_GUEST_ABI void isim_image_bytes_free(unsigned char *p);
ISIM_GUEST_ABI int isim_image_load_data(const void *data, unsigned long len, double *w, double *h);
ISIM_GUEST_ABI int isim_image_symbol(const char *name, double *w, double *h);
ISIM_GUEST_ABI int isim_image_symbol_variable(const char *name, double value, double *w, double *h);
ISIM_GUEST_ABI void isim_image_draw(int hd, double x, double y, double w, double h, const double *tint, double alpha);
ISIM_GUEST_ABI void isim_image_draw_symbol(int hd, double x, double y, double w, double h, const double *tint, double alpha, int weight);
ISIM_GUEST_ABI int isim_image_symbol_layers(int hd);
ISIM_GUEST_ABI int isim_image_symbol_size(int hd, double pt, int weight, int scale, double size[3]);
ISIM_GUEST_ABI void isim_image_draw_symbol_layered(int hd, double x, double y, double w, double h, const double *rgba2, double alpha, int weight);
ISIM_GUEST_ABI void isim_image_draw_symbol_palette(int hd, double x, double y, double w, double h, const double *rgba3, double alpha, int weight);
ISIM_GUEST_ABI int isim_image_is_template(int hd);
ISIM_GUEST_ABI void isim_image_free(int hd);
ISIM_GUEST_ABI void isim_image_draw_part(int hd, double sx, double sy, double sw, double sh, double x, double y, double w, double h, int nearest, const double *blend, double factor, double alpha);
ISIM_GUEST_ABI void isim_image_pixel_size(int hd, double *w, double *h);
ISIM_GUEST_ABI int isim_audio_available(void);
ISIM_GUEST_ABI int isim_audio_buffer_create(const float *pcm, long frames, int channels, double rate);
ISIM_GUEST_ABI void isim_audio_buffer_release(int b);
ISIM_GUEST_ABI long isim_audio_play(int b, double volume, int loops);
ISIM_GUEST_ABI void isim_audio_stop(long h);
ISIM_GUEST_ABI void isim_audio_pause(long h, int paused);
ISIM_GUEST_ABI void isim_audio_set_volume(long h, double volume);
ISIM_GUEST_ABI int isim_audio_is_playing(long h);
ISIM_GUEST_ABI double isim_audio_position(long h);
ISIM_GUEST_ABI void isim_audio_seek(long h, double seconds);
ISIM_GUEST_ABI void isim_audio_suspend(int s); int isim_audio_active(void);
ISIM_GUEST_ABI void isim_path_set_line_style(int cap, int join, double miter, const double *dash, int ndash, double phase);
ISIM_GUEST_ABI void isim_path_set_fill_rule(int even_odd);
ISIM_GUEST_ABI void isim_path_gradient(int mode, int kind, const double *geom, int n, const double *locs, const double *rgba, int extend, double lw, const double *matrix);
ISIM_GUEST_ABI int isim_audio_decode_file(const char *path, float **out, long *frames, int *channels, double *rate);
ISIM_GUEST_ABI void isim_audio_free(float *pcm);
struct isim_http; struct isim_ws;
ISIM_GUEST_ABI struct isim_http *isim_http_start(const char *method, const char *url, const char *headers, const void *body, long body_len, double timeout, double resource_timeout, int flags);
ISIM_GUEST_ABI int isim_http_response(struct isim_http *h, long *status, char **url, char **headers);
ISIM_GUEST_ABI long isim_http_read(struct isim_http *h, void *buf, long cap);
ISIM_GUEST_ABI const char *isim_http_error_message(struct isim_http *h);
ISIM_GUEST_ABI void isim_http_cancel(struct isim_http *h);
ISIM_GUEST_ABI void isim_http_close(struct isim_http *h);
ISIM_GUEST_ABI void isim_http_metrics(struct isim_http *h, double *t, long *ints, char *remote, int rlen, char *local, int llen);
ISIM_GUEST_ABI struct isim_ws *isim_ws_open(const char *url, const char *headers, double timeout, int *err);
ISIM_GUEST_ABI struct isim_ws *isim_ws_open_ex(const char *url, const char *headers, double timeout, int *err, char **response);
ISIM_GUEST_ABI struct isim_http *isim_http_start_tls(const char *, const char *, const char *, const void *, long, double, double, int, const char *, const void *, long);
ISIM_GUEST_ABI int isim_ws_send(struct isim_ws *w, int kind, const void *data, long len);
ISIM_GUEST_ABI int isim_ws_recv(struct isim_ws *w, int *kind, unsigned char **data, long *len);
ISIM_GUEST_ABI void isim_ws_close(struct isim_ws *w);
ISIM_GUEST_ABI int isim_net_path(int *flags);
ISIM_GUEST_ABI int isim_icu_version(void);
ISIM_GUEST_ABI int isim_icu_collate(const char *, const uint16_t *, int, const uint16_t *, int, int);
ISIM_GUEST_ABI int isim_icu_date_format(const char *, const char *, const char *, double, char *, int);
ISIM_GUEST_ABI int isim_icu_date_parse(const char *, const char *, const char *, const char *, int, double *);
ISIM_GUEST_ABI int isim_icu_date_pattern(const char *, const char *, int, int, char *, int);
ISIM_GUEST_ABI int isim_icu_date_symbols(const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_cal_fields(const char *, const char *, int, int, double, int *);
ISIM_GUEST_ABI int isim_icu_cal_date(const char *, const char *, int, int, const int *, unsigned, double *);
ISIM_GUEST_ABI int isim_icu_cal_add(const char *, const char *, int, int, double, int, int, int, double *);
ISIM_GUEST_ABI int isim_icu_cal_limit(const char *, const char *, int, int, double, int, int, int *);
ISIM_GUEST_ABI int isim_icu_week_data(const char *, int *, int *);
ISIM_GUEST_ABI int isim_icu_tz_name(const char *, const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_weekend(const char *, int *);
ISIM_GUEST_ABI int isim_icu_codes(int, const char *, char *, int);
ISIM_GUEST_ABI int isim_icu_number_skeleton(const char *, const char *, double, char *, int);
ISIM_GUEST_ABI int isim_icu_number_format(const char *, int, const char *, double, char *, int);
ISIM_GUEST_ABI int isim_icu_number_parse(const char *, int, const char *, const char *, double *);
ISIM_GUEST_ABI int isim_icu_number_pattern(const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_number_symbol(const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_currency(const char *, const char *, int, const char *, char *, int);
ISIM_GUEST_ABI int isim_icu_relative(const char *, double, int, int, int, char *, int);
ISIM_GUEST_ABI int isim_icu_interval(const char *, const char *, const char *, double, double, char *, int);
ISIM_GUEST_ABI int isim_icu_list(const char *, const char *, int, int, char *, int);
ISIM_GUEST_ABI int isim_icu_plural(const char *, double, int, char *, int);
ISIM_GUEST_ABI int isim_icu_display_name(const char *, const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_case(const char *, const char *, int, char *, int);
ISIM_GUEST_ABI int isim_icu_transliterate(const char *, int, const char *, char *, int);
ISIM_GUEST_ABI void *isim_regex_compile(const char *pattern, unsigned long len, unsigned int options, int unix_lines, int *err, unsigned long *erroffset);
ISIM_GUEST_ABI void isim_regex_free(void *code);
ISIM_GUEST_ABI int isim_regex_capture_count(void *code);
ISIM_GUEST_ABI int isim_regex_group_number(void *code, const char *name);
ISIM_GUEST_ABI void isim_regex_error_message(int err, char *buf, unsigned long n);
ISIM_GUEST_ABI int isim_regex_match(void *code, const char *subject, unsigned long len, unsigned long start, unsigned int options, long *ovector, int pairs);
/* host_media.c */
struct isim_media_info;
ISIM_GUEST_ABI int isim_media_probe(const char *url, struct isim_media_info *info);
ISIM_GUEST_ABI long isim_html_flatten(const char *html, long len, const char *encoding, char *out, long cap);
ISIM_GUEST_ABI int isim_office_to_pdf(const char *src, const char *outdir, char *out, int cap);
ISIM_GUEST_ABI long isim_xml_sax(const char *xml, long len, int flags, char *out, long cap);
ISIM_GUEST_ABI int isim_media_open(const char *url, double start, double width, double height, double fps, int want_video, int want_audio, double volume);
ISIM_GUEST_ABI int isim_media_video_frame(int h, double t, int *eof, double *pts);
ISIM_GUEST_ABI void isim_media_set_audio(int h, int paused, double volume);
ISIM_GUEST_ABI void isim_media_close(int h);
ISIM_GUEST_ABI int isim_media_thumbnail_png(const char *url, double t, double max_side, void **out, long *len);
ISIM_GUEST_ABI int isim_media_transcode(const char *in, const char *out);
ISIM_GUEST_ABI void isim_media_free(void *p);
ISIM_GUEST_ABI int isim_tts_synthesize(const char *text, const char *voice, double wpm, double pitch, float **out, long *frames, double *rate);
ISIM_GUEST_ABI int isim_braille_available(void);
ISIM_GUEST_ABI char *isim_braille_tables(void);
ISIM_GUEST_ABI char *isim_braille_translate(const char *table, const char *text, int back, int **positions, int *count);
ISIM_GUEST_ABI int isim_icu_locale(int kind, const char *arg, char *out, int cap);
ISIM_GUEST_ABI char *isim_pcsc_readers(void);
ISIM_GUEST_ABI int64_t isim_pcsc_begin(const char *reader, int protocols, int *protocol);
ISIM_GUEST_ABI int isim_pcsc_transmit(int64_t handle, int protocol, const uint8_t *apdu, int len, uint8_t *out, int cap);
ISIM_GUEST_ABI void isim_pcsc_end(int64_t handle, int reset);
struct isim_tts_event; int isim_tts_available(void);
ISIM_GUEST_ABI int isim_tts_render(const char *text, int ssml, const char *voice, double wpm, double pitch, double volume, float **out, long *frames, double *rate,
                    struct isim_tts_event **events, int *nevents);
ISIM_GUEST_ABI int isim_audio_input_start(void);
ISIM_GUEST_ABI long isim_audio_input_read(float *out, long max_frames);
ISIM_GUEST_ABI void isim_audio_input_stop(void);
ISIM_GUEST_ABI void isim_media_remote_post(const char *cmd);
ISIM_GUEST_ABI int isim_remote_command_poll(char *buf, int len);
ISIM_GUEST_ABI void isim_audio_set_pan(long h, double pan);
ISIM_GUEST_ABI int isim_image_read_bgra(int hd, int x, int y, int w, int h, unsigned char *out);
/* host_capture.c */
ISIM_GUEST_ABI int isim_camera_source(char *desc, int len);
ISIM_GUEST_ABI int isim_camera_open(int max_side, double fps, int *w, int *h);
ISIM_GUEST_ABI void isim_camera_set_effects(int h, double zoom, double gain);
ISIM_GUEST_ABI int isim_camera_source_at(int position, char *desc, int len);
ISIM_GUEST_ABI int isim_heif_can_encode(void);
ISIM_GUEST_ABI long isim_heif_encode_bgra(const unsigned char *bgra, int w, int h, int stride, double quality, unsigned char **out);
ISIM_GUEST_ABI int isim_heif_decode(const void *data, long len, int *w, int *h, unsigned char **rgba);
ISIM_GUEST_ABI int isim_camera_open_at(int position, int max_side, double fps, int *w, int *h);
ISIM_GUEST_ABI long isim_camera_frame(int h, unsigned char *out, long seq, double timeout);
ISIM_GUEST_ABI int isim_camera_preview(int h);
ISIM_GUEST_ABI void isim_camera_close(int h);
ISIM_GUEST_ABI int isim_ffmpeg_run(const char *const *args, int nargs, double *progress, volatile int *cancel, char *err, long errlen);
ISIM_GUEST_ABI int isim_metal_compile(const char *source, const char *out, const char *const *flags, int nflags, char *err, long errlen);
ISIM_GUEST_ABI int isim_media_reader_open(const char *url, int kind, double start, double duration, int w, int h, double rate, int channels);
ISIM_GUEST_ABI long isim_media_reader_read(int hd, void *buf, long n);
ISIM_GUEST_ABI void isim_media_reader_close(int hd);
ISIM_GUEST_ABI int isim_vision_available(int kind);
ISIM_GUEST_ABI char *isim_vision_barcodes(const unsigned char *bgra, int w, int h, int stride);
ISIM_GUEST_ABI char *isim_vision_barcodes_ex(const unsigned char *bgra, int w, int h, int stride, int extended);
ISIM_GUEST_ABI char *isim_vision_text(const unsigned char *bgra, int w, int h, int stride, const char *langs);
ISIM_GUEST_ABI char *isim_vision_text_languages(void);
ISIM_GUEST_ABI int isim_llm_server(const char *gguf, char *out, int cap);
ISIM_GUEST_ABI int isim_sound_model_open(const char *path);
ISIM_GUEST_ABI int isim_sound_model_run(int h, const float *wave, int n, float *scores, int cap);
ISIM_GUEST_ABI const char *isim_sound_error(void);
ISIM_GUEST_ABI int isim_onnx_open(const char *path);
ISIM_GUEST_ABI int isim_onnx_input(int h, int64_t *dims, int *type);
ISIM_GUEST_ABI int isim_onnx_run(int h, const float *in, const int64_t *dims, int rank, float *out, long cap, long *counts);
ISIM_GUEST_ABI const char *isim_onnx_error(void);
ISIM_GUEST_ABI int isim_midi_host_ports(char *buf, int len);
ISIM_GUEST_ABI int isim_midi_host_send(int id, const unsigned char *bytes, int n);
ISIM_GUEST_ABI int isim_midi_host_receive(unsigned char *buf, int len, int *id, double timeout);
ISIM_GUEST_ABI int isim_raw_available(void);
ISIM_GUEST_ABI char *isim_raw_identify(const char *path);
ISIM_GUEST_ABI int isim_raw_decode(const char *path, int half, int highlight, int *w, int *h, unsigned short **rgb);
ISIM_GUEST_ABI char *isim_raw_camera_list(void);
ISIM_GUEST_ABI int isim_speech_available(void);
ISIM_GUEST_ABI char *isim_speech_transcribe(const float *pcm, long frames, const char *lang);
ISIM_GUEST_ABI char *isim_speech_transcribe_prompt(const float *pcm, long frames, const char *lang, const char *prompt);
ISIM_GUEST_ABI int isim_audio_session_poll(char *buf, int len);
ISIM_GUEST_ABI int isim_audio_stream_open(double volume);
ISIM_GUEST_ABI long isim_audio_stream_write(int s, const float *pcm, long frames);
ISIM_GUEST_ABI void isim_audio_stream_control(int s, int paused, double volume);
ISIM_GUEST_ABI void isim_audio_stream_close(int s);
ISIM_GUEST_ABI double isim_device_volume(void); void isim_device_volume_set(double v, int save);
ISIM_GUEST_ABI int isim_media_open_rate(const char *url, double start, double width, double height, double fps, int want_video, int want_audio, double volume, double rate);
ISIM_GUEST_ABI int isim_media_open_tracks(const char *url, double start, double width, double height, double fps, int want_video, int want_audio,
                                          double volume, double rate, int audio_index);
ISIM_GUEST_ABI int isim_media_frame_pixels(int h, void *dst, long cap, int *w, int *hh, double *pts);
ISIM_GUEST_ABI int isim_media_streams(const char *url, char **out, long *len);
ISIM_GUEST_ABI int isim_media_subtitles(const char *url, int sub_index, char **out, long *len);
struct isim_acodec; struct isim_acodec *isim_acodec_open(int encode, const char *name, double rate, int channels, long bitrate);
ISIM_GUEST_ABI int isim_acodec_frame_size(struct isim_acodec *h); int isim_acodec_send_pcm(struct isim_acodec *h, const float *pcm, int frames);
ISIM_GUEST_ABI int isim_acodec_receive_packet(struct isim_acodec *h, unsigned char *out, int cap); int isim_acodec_send_packet(struct isim_acodec *h, const unsigned char *d, int n);
ISIM_GUEST_ABI int isim_acodec_receive_pcm(struct isim_acodec *h, float *out, int cap, int *channels, double *rate); void isim_acodec_close(struct isim_acodec *h);
struct isim_vcodec; ISIM_GUEST_ABI struct isim_vcodec *isim_vcodec_open(const char *name); int isim_vcodec_send(struct isim_vcodec *h, const unsigned char *d, int n);
ISIM_GUEST_ABI int isim_vcodec_receive(struct isim_vcodec *h, int *w, int *hh); void isim_vcodec_frame_bgra(struct isim_vcodec *h, unsigned char *out);
ISIM_GUEST_ABI void isim_vcodec_flush(struct isim_vcodec *h); void isim_vcodec_close(struct isim_vcodec *h);
struct isim_venc; ISIM_GUEST_ABI struct isim_venc *isim_venc_open(const char *codec, int w, int h, double fps, long bitrate, int gop, const char *profile, int realtime);
ISIM_GUEST_ABI int isim_venc_send_bgra(struct isim_venc *e, const unsigned char *bgra, long long pts, int key);
ISIM_GUEST_ABI int isim_venc_receive(struct isim_venc *e, unsigned char *out, int cap, long long *pts, long long *dts, int *key);
ISIM_GUEST_ABI void isim_venc_close(struct isim_venc *e);
ISIM_GUEST_ABI int isim_web_available(char *why, int cap); void isim_web_send(const char *line); char *isim_web_next(double timeout);
ISIM_GUEST_ABI void isim_web_free(char *s); int isim_web_frame(int view, int *w, int *h); void isim_web_release(int view);
struct isim_tls; struct isim_tls *isim_tls_connect(int fd, const char *host, int verify, const char *alpn, int min_version, char *err, int errlen, int *code);
ISIM_GUEST_ABI struct isim_tls *isim_tls_start(int, int, int, const char *, int, const char *, int, const char *, char *, int, int *); int isim_tls_peer_chain(struct isim_tls *, unsigned char *, long, long *, int);
ISIM_GUEST_ABI long isim_tls_read(struct isim_tls *t, void *buf, long n); long isim_tls_write(struct isim_tls *t, const void *buf, long n);
ISIM_GUEST_ABI void isim_tls_info(struct isim_tls *t, char *version, int vlen, char *alpn, int alen); void isim_tls_close(struct isim_tls *t);
ISIM_GUEST_ABI long isim_tls_read_nb(struct isim_tls *t, void *buf, long n); long isim_tls_write_nb(struct isim_tls *t, const void *buf, long n);
ISIM_GUEST_ABI int isim_tls_probe(const char *, int, double, unsigned char *, long, long *, int, int *, char *, int, int *, unsigned char *, long, long *, int, int *, char *, int);
/* XCUITest: the app under test as a child process (host_xctest.c) */
ISIM_GUEST_ABI int isim_xcui_launch(const char *exe, const char *const *argv, const char *const *envp); int isim_xcui_running(int h);
ISIM_GUEST_ABI int isim_xcui_send(int h, const char *line); char *isim_xcui_snapshot(int h, double timeout); void isim_xcui_free(char *p); void isim_xcui_terminate(int h);
ISIM_GUEST_ABI char *isim_xcui_screenshot(int h, double timeout, long *size); void isim_xcui_terminate_all(void);
struct isim_gamepad;
ISIM_GUEST_ABI int isim_gamepad_poll(struct isim_gamepad *out, int max);
ISIM_GUEST_ABI int isim_gamepad_rumble(int id, double low, double high, double seconds);
ISIM_GUEST_ABI int isim_gamepad_battery(int id, int *percent);
ISIM_GUEST_ABI int isim_gamepad_set_light(int id, double r, double g, double b);
ISIM_GUEST_ABI int isim_gamepad_motion(int id, int enable, float *accel, float *gyro);
ISIM_GUEST_ABI int isim_gamepad_effect(int id, const void *data, int size);
ISIM_GUEST_ABI int isim_image_create_bgra(int w, int h);
ISIM_GUEST_ABI void isim_image_update_bgra(int hd, const unsigned char *px, int w, int h);
ISIM_GUEST_ABI void isim_image_draw_quad(int handle, const double *quad, double alpha);           /* host_ca.c */
ISIM_GUEST_ABI void isim_gfx_pop_group_shadow(const double *rgba, double radius, double dx, double dy);
ISIM_GUEST_ABI void isim_gfx_push_shadow_group(double radius, double dx, double dy);
ISIM_GUEST_ABI void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
ISIM_GUEST_ABI int isim_gfx_screen_snapshot(double x, double y, double w, double h);
ISIM_GUEST_ABI void isim_gfx_pop_group_tinted(const double *rgba, double alpha);
ISIM_GUEST_ABI void isim_gfx_pop_group_filtered(const double *v, double alpha, double x, double y, double w, double h);
typedef void (ISIM_GUEST_CALLBACK *isim_shade_fn)(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale);
ISIM_GUEST_ABI void isim_gfx_pop_group_shaded(isim_shade_fn fn, void *ctx, double margin, double alpha, double x, double y, double w, double h);

/* ---------------- client side of the shell protocol (guest API) ---------------- */
ISIM_GUEST_ABI int isim_shell_present(void) { return getenv("ISIM_CLIENT_SOCK") != NULL; }
/* type: 3 launch (a = bundle path, b = executable, c = URL to open), 4 settings changed, 5 go home, 6 terminate other apps */
ISIM_GUEST_ABI void isim_shell_request(int type, const char *a, const char *b, const char *c) {
    if (client_sock < 0) return;
    struct shell_msg m = { .type = type };
    snprintf(m.a, sizeof m.a, "%s", a ? a : ""); snprintf(m.b, sizeof m.b, "%s", b ? b : ""); snprintf(m.c, sizeof m.c, "%s", c ? c : "");
    send(client_sock, &m, sizeof m, MSG_NOSIGNAL);
}
static void send_deferred_edges(void) {
    if (client_sock < 0 || deferred_edges < 0) return;
    struct shell_msg m = { .type = SM_DEFER_EDGES };
    snprintf(m.a, sizeof m.a, "%d", deferred_edges);
    send(client_sock, &m, sizeof m, MSG_NOSIGNAL);
}

#include "shell.inc"
#include "window_chrome.inc"
#include "host_cg_exports.h"

/* file attributes the Darwin libSystem subset does not cover (NSFileManager): account names and file-system sizes */
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <sys/statvfs.h>
ISIM_GUEST_ABI int isim_account_name(int group, unsigned id, char *buf, int n) {
    char tmp[4096]; const char *name = NULL;
    struct passwd pw, *pr = NULL; struct group gr, *gp = NULL;
    if (group) { if (!getgrgid_r(id, &gr, tmp, sizeof tmp, &gp) && gp) name = gp->gr_name; }
    else if (!getpwuid_r(id, &pw, tmp, sizeof tmp, &pr) && pr) name = pr->pw_name;
    if (!name || n <= 0) return 0;
    snprintf(buf, (size_t)n, "%s", name);
    return 1;
}
ISIM_GUEST_ABI long isim_account_id(int group, const char *name) {
    char tmp[4096];
    struct passwd pw, *pr = NULL; struct group gr, *gp = NULL;
    if (group) return !getgrnam_r(name, &gr, tmp, sizeof tmp, &gp) && gp ? (long)gp->gr_gid : -1;
    return !getpwnam_r(name, &pw, tmp, sizeof tmp, &pr) && pr ? (long)pr->pw_uid : -1;
}
ISIM_GUEST_ABI int isim_fs_stats(const char *path, unsigned long long out[4]) {
    struct statvfs v;
    if (statvfs(path, &v)) return -errno;
    out[0] = (unsigned long long)v.f_blocks * v.f_frsize; out[1] = (unsigned long long)v.f_bavail * v.f_frsize;
    out[2] = v.f_files; out[3] = v.f_ffree;
    return 0;
}

ISIM_GUEST_ABI long isim_log_range(long *first);
ISIM_GUEST_ABI long long isim_process_bytes_written(void);
ISIM_GUEST_ABI void isim_set_container_home(const char *path);
ISIM_GUEST_ABI int isim_log_get(long seq, double *date, int meta[3], uint64_t ids[2], char *strs[5]);
ISIM_GUEST_ABI void isim_signpost_print(const char *subsystem, const char *category, int sptype, uint64_t spid, const char *name, const char *msg);
ISIM_GUEST_ABI int isim_resource_usage(double out[8]);
ISIM_GUEST_ABI int isim_hang_count(void);
ISIM_GUEST_ABI int isim_hang_get(int i, double *start, double *duration, char *stack, int cap);
ISIM_GUEST_ABI void isim_diag_set_app(const char *bundle_id, const char *version, const char *build, const char *name, const char *path);
ISIM_GUEST_ABI int isim_sample_main_stack(char *out, int cap);
ISIM_GUEST_ABI int isim_launch_stack(char *out, int cap);
#define H(n) { "_" #n, (void *)n, "isim" }
static const struct shim isim_table[] = {
    H(isim_log_record), H(isim_log_range), H(isim_log_get), H(isim_process_bytes_written), H(isim_set_container_home), H(isim_signpost_print), H(isim_metric_add), H(isim_metric_max),
    H(isim_metric_get), H(isim_resource_usage), H(isim_hang_count), H(isim_hang_get), H(isim_diag_set_app), H(isim_diag_app),
    H(isim_diag_process_start), H(isim_sample_thread), H(isim_sample_main_stack), H(isim_launch_stack),
    H(isim_device_metrics), H(isim_set_phone_compatibility_mode), H(isim_os_version), H(isim_display_open), H(isim_frame_begin), H(isim_frame_end), H(isim_time),
    H(isim_gfx_save), H(isim_gfx_restore), H(isim_gfx_translate), H(isim_gfx_scale), H(isim_gfx_clip_rounded),
    H(isim_gfx_fill_rounded), H(isim_gfx_stroke_rounded), H(isim_gfx_fill_ellipse),
    H(isim_gfx_push_group), H(isim_gfx_pop_group), H(isim_gfx_vibrant_text),
    H(isim_path_begin), H(isim_path_move), H(isim_path_line), H(isim_path_curve), H(isim_path_arc), H(isim_path_close),
    H(isim_path_rect), H(isim_path_corners), H(isim_gfx_corner_curve), H(isim_gfx_corner_room), H(isim_path_fill), H(isim_path_stroke), H(isim_path_set_line_style), H(isim_path_set_fill_rule), H(isim_path_gradient),
    H(isim_text_measure), H(isim_text_end_point), H(isim_text_draw), H(isim_text_measure_f), H(isim_text_end_point_f), H(isim_text_draw_f),
    H(isim_font_generation), H(isim_font_register), H(isim_font_register_listed), H(isim_font_app_face), H(isim_font_lookup), H(isim_font_has_char), H(isim_set_status_bar_style), H(isim_set_status_bar_hidden), H(isim_next_event), H(isim_text_input), H(isim_capture_buttons),
    H(isim_bundle_path), H(isim_post_wakeup), H(isim_open_url), H(isim_shell_present), H(isim_shell_request),
    H(isim_image_load), H(isim_image_load_data), H(isim_image_symbol), H(isim_image_symbol_variable), H(isim_image_draw), H(isim_image_is_template), H(isim_image_free), H(isim_image_draw_part), H(isim_image_pixel_size), H(isim_image_draw_symbol), H(isim_image_symbol_layers), H(isim_image_symbol_size), H(isim_image_draw_symbol_layered), H(isim_image_draw_symbol_palette),
    H(isim_gfx_backdrop_material), H(isim_gfx_backdrop_tone), H(isim_gfx_backdrop_tones), H(isim_text_draw_box),
    H(isim_gfx_rotate), H(isim_gfx_concat), H(isim_gfx_clip_path), H(isim_gfx_get_alpha), H(isim_gfx_backdrop_blur), H(isim_gfx_set_blend), H(isim_gfx_pop_group_masked),
    H(isim_audio_available), H(isim_audio_buffer_create), H(isim_audio_buffer_release), H(isim_audio_play), H(isim_audio_stop),
    H(isim_audio_pause), H(isim_audio_set_volume), H(isim_audio_is_playing), H(isim_audio_position), H(isim_audio_seek), H(isim_audio_suspend), H(isim_audio_decode_file), H(isim_audio_free), H(isim_audio_active),
    H(isim_http_start), H(isim_http_response), H(isim_http_read), H(isim_http_error_message), H(isim_http_cancel), H(isim_http_close), H(isim_http_metrics), H(isim_http_start_tls), H(isim_ws_open_ex),
    H(isim_ws_open), H(isim_ws_send), H(isim_ws_recv), H(isim_ws_close), H(isim_net_path), H(isim_account_name), H(isim_account_id), H(isim_fs_stats),
    H(isim_crypto_available), H(isim_crypto_aead), H(isim_crypto_ec_generate), H(isim_crypto_ec_public), H(isim_crypto_ec_import_public),
    H(isim_crypto_ec_compress), H(isim_crypto_ec_sign), H(isim_crypto_ec_verify), H(isim_crypto_ec_ecdh), H(isim_crypto_25519_public),
    H(isim_crypto_25519_check_public), H(isim_crypto_x25519), H(isim_crypto_ed25519_sign), H(isim_crypto_ed25519_verify),
    H(isim_pki_available), H(isim_pki_error), H(isim_pki_generate), H(isim_pki_public), H(isim_pki_key_bits), H(isim_pki_sign), H(isim_pki_verify),
    H(isim_pki_encrypt), H(isim_pki_decrypt), H(isim_pki_ecdh), H(isim_pki_cert_parse), H(isim_pki_key_der), H(isim_pki_trust), H(isim_pki_trust_ex), H(isim_pki_pkcs12),
    H(isim_set_orientation), H(isim_device_orientation), H(isim_device_fold_state), H(isim_device_hinge_angle),
    H(isim_gfx_offscreen_begin), H(isim_gfx_offscreen_snapshot), H(isim_gfx_offscreen_end), H(isim_gfx_offscreen_depth),
    H(isim_image_encode), H(isim_image_bytes_free), H(isim_text_measure_markup), H(isim_text_ink_markup), H(isim_tl_create), H(isim_tl_free), H(isim_tl_size), H(isim_tl_line_count), H(isim_tl_line), H(isim_tl_ranges), H(isim_tl_tight_range), H(isim_tl_index_rect), H(isim_tl_index_at), H(isim_tl_draw), H(isim_tl_set_tabs), H(isim_text_draw_markup),
    H(isim_regex_compile), H(isim_regex_free), H(isim_regex_capture_count), H(isim_regex_group_number), H(isim_regex_error_message), H(isim_regex_match),
    H(isim_html_flatten), H(isim_office_to_pdf), H(isim_xml_sax), H(isim_media_probe), H(isim_media_open), H(isim_media_open_rate), H(isim_media_open_tracks), H(isim_media_frame_pixels), H(isim_media_streams), H(isim_media_subtitles), H(isim_media_video_frame), H(isim_media_set_audio), H(isim_media_close),
    H(isim_media_thumbnail_png), H(isim_media_transcode), H(isim_media_free), H(isim_tts_synthesize), H(isim_tts_available), H(isim_tts_render), H(isim_braille_available), H(isim_braille_tables), H(isim_braille_translate), H(isim_icu_locale), H(isim_pcsc_readers), H(isim_pcsc_begin), H(isim_pcsc_transmit), H(isim_pcsc_end),
    H(isim_audio_input_start), H(isim_audio_input_read), H(isim_audio_input_stop), H(isim_remote_command_poll),
    H(isim_audio_set_pan), H(isim_image_read_bgra),
    H(isim_camera_source), H(isim_camera_open), H(isim_camera_frame), H(isim_camera_preview), H(isim_camera_close), H(isim_camera_source_at), H(isim_camera_open_at), H(isim_camera_set_effects), H(isim_vision_barcodes_ex), H(isim_heif_can_encode), H(isim_heif_encode_bgra), H(isim_heif_decode),
    H(isim_ffmpeg_run), H(isim_metal_compile), H(isim_media_reader_open), H(isim_media_reader_read), H(isim_media_reader_close),
    H(isim_vision_available), H(isim_vision_barcodes), H(isim_vision_text), H(isim_vision_text_languages), H(isim_llm_server), H(isim_sound_model_open), H(isim_sound_model_run), H(isim_sound_error), H(isim_onnx_open), H(isim_onnx_input), H(isim_onnx_run), H(isim_onnx_error), H(isim_midi_host_ports), H(isim_midi_host_send), H(isim_midi_host_receive), H(isim_raw_available), H(isim_raw_identify), H(isim_raw_decode), H(isim_raw_camera_list),
    H(isim_speech_available), H(isim_speech_transcribe), H(isim_speech_transcribe_prompt), H(isim_audio_session_poll),
    H(isim_audio_stream_open), H(isim_audio_stream_write), H(isim_audio_stream_control), H(isim_audio_stream_close),
    H(isim_acodec_open), H(isim_acodec_frame_size), H(isim_acodec_send_pcm), H(isim_acodec_receive_packet), H(isim_acodec_send_packet),
    H(isim_acodec_receive_pcm), H(isim_acodec_close), H(isim_vcodec_open), H(isim_vcodec_send), H(isim_vcodec_receive),
    H(isim_vcodec_frame_bgra), H(isim_vcodec_flush), H(isim_vcodec_close), H(isim_venc_open), H(isim_venc_send_bgra), H(isim_venc_receive), H(isim_venc_close), H(isim_device_volume), H(isim_device_volume_set), H(isim_media_remote_post),
    ISIM_CG_EXPORTS(H),
    H(isim_web_available), H(isim_web_send), H(isim_web_next), H(isim_web_free), H(isim_web_frame), H(isim_web_release),
    H(isim_tls_connect), H(isim_tls_start), H(isim_tls_peer_chain), H(isim_tls_read), H(isim_tls_write), H(isim_tls_info), H(isim_tls_close), H(isim_tls_read_nb), H(isim_tls_write_nb), H(isim_tls_probe),
    H(isim_xcui_launch), H(isim_xcui_running), H(isim_xcui_send), H(isim_xcui_snapshot), H(isim_xcui_screenshot), H(isim_xcui_terminate_all), H(isim_xcui_free), H(isim_xcui_terminate),
    H(isim_gamepad_poll), H(isim_gamepad_rumble), H(isim_gamepad_battery), H(isim_gamepad_set_light), H(isim_gamepad_motion), H(isim_gamepad_effect), H(isim_mouse_poll), H(isim_image_create_bgra), H(isim_image_update_bgra),
    H(isim_image_draw_quad), H(isim_gfx_pop_group_shadow), H(isim_gfx_push_shadow_group), H(isim_gfx_pop_shadow_group), H(isim_gfx_glass), H(isim_gfx_screen_snapshot), H(isim_gfx_pop_group_tinted),
    H(isim_gfx_sheet_material),
    H(isim_gfx_pop_group_filtered), H(isim_gfx_pop_group_shaded), H(isim_set_home_indicator_autohide), H(isim_set_deferred_system_edges), H(isim_gfx_glass_shapes), H(isim_gfx_glass_ground),
    H(isim_icu_version), H(isim_icu_collate), H(isim_icu_date_format), H(isim_icu_date_parse), H(isim_icu_date_pattern),
    H(isim_icu_date_symbols), H(isim_icu_cal_fields), H(isim_icu_cal_date), H(isim_icu_cal_add), H(isim_icu_cal_limit),
    H(isim_icu_week_data), H(isim_icu_tz_name), H(isim_icu_number_skeleton), H(isim_icu_number_format), H(isim_icu_number_parse),
    H(isim_icu_number_pattern), H(isim_icu_number_symbol), H(isim_icu_currency), H(isim_icu_relative), H(isim_icu_interval),
    H(isim_icu_list), H(isim_icu_plural), H(isim_icu_display_name), H(isim_icu_case), H(isim_icu_transliterate), H(isim_icu_weekend), H(isim_icu_codes),
};
const struct host_lib host_isim = { "/usr/lib/libisim_host.dylib", isim_table, sizeof isim_table / sizeof *isim_table, NULL };
