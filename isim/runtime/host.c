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
/* the Pango context the isim_text_* functions lay text out with (the shell, which has no app surface, makes it for
   the status bar it draws over its overlays) */
static void text_context(cairo_t *c) {
    if (!pctx) {
        pctx = pango_cairo_create_context(c);
        pango_cairo_context_set_resolution(pctx, 72);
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
   (host_paint.c) and the plain ones on top of them, which have nothing `beyond`. Only opaque rectangles are kept,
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
/* the user-space rectangle that filling the path (or, `whole`, the clip) covers; 0 if it is any other shape */
static int wide_area(int whole, double *x0, double *y0, double *x1, double *y1) {
    cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
    cairo_rectangle_t c = { 0 };
    int ok = clip->status == CAIRO_STATUS_SUCCESS && clip->num_rectangles == 1;
    if (ok) c = clip->rectangles[0];
    cairo_rectangle_list_destroy(clip);
    *x0 = c.x; *y0 = c.y; *x1 = c.x + c.width; *y1 = c.y + c.height;
    if (whole || !ok) return ok;
    double l, t, r, b;
    cairo_path_extents(cr, &l, &t, &r, &b);
    double e = 1e-3 * fmin(r - l, b - t);
    ok = e > 0 && cairo_in_fill(cr, l + e, t + e) && cairo_in_fill(cr, r - e, t + e) && cairo_in_fill(cr, l + e, b - e) && cairo_in_fill(cr, r - e, b - e);
    cairo_path_t *path = cairo_copy_path(cr);
    ok = ok && path->status == CAIRO_STATUS_SUCCESS;
    for (int i = 0; ok && i < path->num_data; i += path->data[i].header.length) {
        const cairo_path_data_t *d = &path->data[i];
        if (d->header.type == CAIRO_PATH_CLOSE_PATH) continue;
        double x = d[1].point.x, y = d[1].point.y;
        ok = d->header.type != CAIRO_PATH_CURVE_TO && fmin(fabs(x - l), fabs(x - r)) < e && fmin(fabs(y - t), fabs(y - b)) < e;
    }
    cairo_path_destroy(path);
    *x0 = fmax(*x0, l); *y0 = fmax(*y0, t); *x1 = fmin(*x1, r); *y1 = fmin(*y1, b);
    return ok;
}
static int solid_cover(const double *rgba);
static void glass_ground_hide(int whole);
void isim_host_wide_gradient(cairo_pattern_t *shown, cairo_pattern_t *beyond, int whole) {
    if (!solid_cover((const double[]){ 0, 0, 0, 1 })) return;                 /* blended with what is there, it hides nothing */
    /* Only solid fills (shown == NULL) and padded linear gradients certainly cover their whole area. */
    int full = !shown || (cairo_pattern_get_type(shown) == CAIRO_PATTERN_TYPE_LINEAR && cairo_pattern_get_extend(shown) != CAIRO_EXTEND_NONE);
    if (shown && full) glass_ground_hide(whole);
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    if (!beyond && (!l || !l->n)) return;
    struct wide_gradient w = { .shown = shown, .beyond = beyond };
    cairo_matrix_init_identity(&w.cover);
    cairo_get_matrix(cr, &w.m);
    if (w.m.xy || w.m.yx || w.m.xx <= 0 || w.m.yy <= 0 || !wide_area(whole, &w.x0, &w.y0, &w.x1, &w.y1)) return;
    double ox, oy;
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    w.m.x0 += ox; w.m.y0 += oy;
    cairo_matrix_transform_point(&w.m, &w.x0, &w.y0); cairo_matrix_transform_point(&w.m, &w.x1, &w.y1);
    if (!(w.x1 > w.x0 && w.y1 > w.y0)) return;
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
    if (!l) {
        l = calloc(1, sizeof *l);
        if (!l) return;
        if (cairo_surface_set_user_data(tgt, &wide_key, l, wide_free) != CAIRO_STATUS_SUCCESS) { free(l); return; }
    }
    if (l->n == (int)(sizeof l->at / sizeof *l->at)) wide_drop(l, 0);
    cairo_pattern_reference(shown);
    if (beyond) cairo_pattern_reference(beyond);
    l->at[l->n++] = w;
}
static uint32_t *surface_argb(cairo_surface_t *s, int *w, int *h, int *stride);
static const cairo_user_data_key_t under_key;
/* On light Liquid Glass black text and symbols are taken away from the colours behind them (Core Animation's "plus
   darker"), not mixed with them: a half covered pixel over (.7, .6, 1) is (.2, .1, .5). White ink on glass is added to
   them, a little less than fully, and then mixed: where a channel is 0, or below in colours beyond sRGB, as on a blue
   button, it stays short of white. These are the panes drawn so far in this frame, in device pixels, for ink inside of them. */
struct glass_past { float *at; double x, y, step; int w, h; };                /* at (x, y) and every `step` pixels from there */
struct glass_pane { double box[4]; int dark, batch; struct glass_past past; struct { double box[4], light; } held; };             /* batch: panes drawn together, the last of which has the map of all; held: a selected tab's pill on it (glass_selection) */
/* The pixels that opaque fills have hidden of the panes up to `batch`. What was filled in a group is known by the group. */
struct glass_cover { cairo_region_t *px; cairo_surface_t *group; int batch; };
static _Thread_local struct glass_ground { cairo_t *on; int n, batch, covers; struct glass_pane pane[48]; struct glass_cover cover[48]; } glass_ground;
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
/* panes that new glass replaces are no longer there */
static void glass_ground_cover(double x, double y, double w, double h) {
    if (glass_ground.on != cr || !glass_ground.n) return;
    double b[4]; device_box(x, y, w, h, b);
    for (int i = glass_ground.n - 1; i >= 0; i--) {
        const double *g = glass_ground.pane[i].box;
        if (g[0] >= b[0] - .5 && g[1] >= b[1] - .5 && g[2] <= b[2] + .5 && g[3] <= b[3] + .5) glass_ground_drop(i);
    }
}
static void glass_ground_add(double x, double y, double w, double h, int dark) {
    if (!(w > 0 && h > 0)) return;
    if (glass_ground.on != cr) { glass_ground_clear(); glass_ground.on = cr; }
    glass_ground_cover(x, y, w, h);
    if (glass_ground.n == sizeof glass_ground.pane / sizeof *glass_ground.pane) glass_ground_drop(0);
    struct glass_pane *p = &glass_ground.pane[glass_ground.n++];
    *p = (struct glass_pane){ .dark = dark, .batch = glass_ground.batch };
    device_box(x, y, w, h, p->box);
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
/* Forgets the panes that a cover hides all of; with the last pane go the covers. */
static void glass_ground_prune(const struct glass_cover *c) {
    if (c->group != cairo_get_target(cr)) return;                             /* the group may turn out to be faint */
    for (int i = glass_ground.n - 1; i >= 0; i--) {
        const double *q = glass_ground.pane[i].box;
        if (glass_ground.pane[i].batch > c->batch) continue;                  /* newer glass, over it */
        cairo_rectangle_int_t all = { (int)ceil(q[0] - 1e-3), (int)ceil(q[1] - 1e-3), 0, 0 };
        all.width = (int)floor(q[2] + 1e-3) - all.x; all.height = (int)floor(q[3] + 1e-3) - all.y;
        if (all.width > 0 && all.height > 0 && cairo_region_contains_rectangle(c->px, &all) == CAIRO_REGION_OVERLAP_IN) glass_ground_drop(i);
        if (!glass_ground.n) return;
    }
}
/* A group was popped: painted at full strength (`whole`), its fills hide as much as if they were drawn directly. */
static void glass_covers_popped(cairo_surface_t *group, int whole) {
    if (glass_ground.on != cr) return;
    cairo_surface_t *under = cairo_get_group_target(cr);
    for (int i = glass_ground.covers - 1; i >= 0 && glass_ground.n; i--) {
        struct glass_cover *c = &glass_ground.cover[i];
        if (c->group != group) continue;
        if (!whole) { glass_cover_drop(i); continue; }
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
    if (wide_area(whole, &l, &t, &r, &b)) {
        cairo_rectangle_int_t px = { (int)ceil(fmax(l, in->x) - 1e-3), (int)ceil(fmax(t, in->y) - 1e-3), 0, 0 };
        px.width = (int)floor(fmin(r, in->x + in->width) + 1e-3) - px.x; px.height = (int)floor(fmin(b, in->y + in->height) + 1e-3) - px.y;
        return px.width > 0 && px.height > 0 ? cairo_region_create_rectangle(&px) : NULL;
    }
    cairo_path_t *path = cairo_copy_path(cr);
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
        const unsigned char *row = cairo_image_surface_get_data(s);
        for (int y = 0; row && y < h; y++, row += stride) for (int x = 0; x < w; x++) {
            if (row[x] != 255) continue;
            int from = x;
            for (uint64_t eight; x + 8 <= w && (memcpy(&eight, row + x, 8), eight == UINT64_MAX);) x += 8;
            while (x < w && row[x] == 255) x++;
            if (n == room) {
                cairo_rectangle_int_t *more = realloc(run, sizeof *run * (size_t)(room = room ? 2 * room : 256));
                if (!more) { free(run); cairo_pattern_destroy(p); return NULL; }
                run = more;
            }
            run[n++] = (cairo_rectangle_int_t){ from - (int)lround(ox), y - (int)lround(oy), x - from, 1 };
        }
    }
    if (n) px = cairo_region_create_rectangles(run, n);
    free(run);
    cairo_pattern_destroy(p);
    return px;
}
/* An opaque fill of the path (or, `whole`, of the clip) hides the glass under it: what is drawn there next is not on glass. */
static void glass_ground_hide(int whole) {
    if (glass_ground.on != cr || !glass_ground.n) return;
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
                for (int k = 0; k < 32; k += 8) {
                    double c = s >> k & 255;
                    if (tinted && k < 24) c = fmin(a, pane->dark ? c + more * (k == 16 ? .4 : .45) : c * .955);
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
            if (beyond && (pane->dark || s & 0xffffff)) {             /* (black is taken from the colours as shown) */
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
   0 circular arcs (CALayer's default cornerCurve), 2 the continuous corner of iOS 26's glass panels, sheets and popovers,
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
    } else rounded(x, y, w, h, r);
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
   more than a level off over a whole view; here every channel of an opaque backdrop is mixed exactly and rounded once.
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
    const cairo_path_data_t *d = path->data;                   /* cairo_rectangle: a move, three lines, the end and a move back */
    ok = path->status == CAIRO_STATUS_SUCCESS && path->num_data == 11 && d[0].header.type == CAIRO_PATH_MOVE_TO
         && d[2].header.type == CAIRO_PATH_LINE_TO && d[4].header.type == CAIRO_PATH_LINE_TO && d[6].header.type == CAIRO_PATH_LINE_TO
         && d[8].header.type == CAIRO_PATH_CLOSE_PATH && d[1].point.y == d[3].point.y && d[3].point.x == d[5].point.x
         && d[5].point.y == d[7].point.y && d[7].point.x == d[1].point.x
         && fmin(d[1].point.x, d[3].point.x) <= x0 && fmax(d[1].point.x, d[3].point.x) >= x1
         && fmin(d[1].point.y, d[5].point.y) <= y0 && fmax(d[1].point.y, d[5].point.y) >= y1;
    cairo_path_destroy(path);
    return ok;
}
/* Every channel of opaque pixels times `rest`, plus `ink`, rounded once and cut off at 0 and 255. Half precision numbers
   are whole in 16.16 bits unless they are tiny, and a product fits 16 bits for each half of them. For tiny ones, or where a
   channel can be cut off, `level` has all 256 results. */
typedef uint16_t mix_wide __attribute__((vector_size(32)));
typedef uint8_t mix_bytes __attribute__((vector_size(16)));
struct mix { mix_wide high, low, ink, ink_low; int plain; uint8_t level[3][256]; };
static void mix_set(struct mix *m, double rest, const double ink[3]) {
    double part = rest * 65536;
    m->plain = part < 65536 && part == floor(part);
    for (int k = 0; k < 3; k++) m->plain &= ink[k] >= 0 && 255 * (rest + ink[k]) + .5 < 256;
    for (int i = 0; m->plain && i < 16; i++) {
        uint32_t of = i % 4 < 3 ? (uint32_t)part : 0, add = i % 4 < 3 ? (uint32_t)((255 * ink[i % 4] + .5) * 65536) : 255u << 16;
        m->high[i] = (uint16_t)(of >> 8); m->low[i] = of & 255;
        m->ink[i] = (uint16_t)(add >> 8); m->ink_low[i] = add & 255;
    }
    for (int k = 0; !m->plain && k < 3; k++)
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
        to[i] = 0xff000000u | (uint32_t)m->level[2][v >> 16 & 255] << 16 | (uint32_t)m->level[1][v >> 8 & 255] << 8 | m->level[0][v & 255];
    }
}
/* Check opacity before writing any part of the target. Comparing with an opaque first pixel also
   tells us when one mix suffices for the whole row. */
static int opaque_row(const uint32_t *px, int n, uint8_t *uniform) {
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
static void fill_exact(const double *rgba, int preserve) {
    cairo_surface_t *tgt = cairo_get_group_target(cr), *mixed = NULL;
    int tw, th, ts;
    cairo_operator_t op = cairo_get_operator(cr);
    int adds = op == CAIRO_OPERATOR_ADD ? 1 : op == TAKES_AWAY ? -1 : 0;        /* isim_gfx_set_blend */
    int mixes = adds ? rgba[3] >= 1 : rgba[3] > 0 && rgba[3] < 1 && op == CAIRO_OPERATOR_OVER;
    uint32_t *to = mixes ? surface_argb(tgt, &tw, &th, &ts) : NULL;
    if (to) {
        double x0, y0, x1, y1, cx0, cy0, cx1, cy1, ox, oy;
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_path_extents(cr, &x0, &y0, &x1, &y1);
        cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1);
        cairo_surface_get_device_offset(tgt, &ox, &oy);
        int l = (int)fmax(0, floor(fmax(x0, cx0) + ox)), t = (int)fmax(0, floor(fmax(y0, cy0) + oy));
        int r = (int)fmin(tw, ceil(fmin(x1, cx1) + ox)), b = (int)fmin(th, ceil(fmin(y1, cy1) + oy)), opaque = 1;
        int mw, mh, ms, on = 0, direct = 0;
        struct mix mix;
        struct glass_past *past = NULL;
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        if (r > l && b > t) {
            double ink[3], part = half_float(rgba[3]);
            for (int k = 0; k < 3; k++) ink[k] = adds ? adds * half_float(rgba[2 - k]) : half_float(half_float(rgba[2 - k]) * part);
            mix_set(&mix, adds ? 1 : half_float(1 - part), ink);
            past = glass_past_of(on = glass_pane_at(x0, y0, x1 - x0, y1 - y0));
            /* Whole pixels with nothing brighter than white or darker than black under them are mixed in place. */
            const struct wide_list *beyond = cairo_surface_get_user_data(tgt, &wide_key);
            direct = !past && !(beyond && beyond->n) && whole_pixels(l - ox, t - oy, r - ox, b - oy);
            if (direct) {
                uint8_t *uniform = g_try_malloc(b - t);
                for (int y = t; y < b && opaque; y++)
                    opaque = opaque_row(to + (size_t)y * ts + l, r - l, uniform ? &uniform[y - t] : NULL);
                for (int y = t; y < b && opaque; y++) {
                    uint32_t *row = to + (size_t)y * ts + l;
                    mix_row(row, row, r - l, &mix, uniform && uniform[y - t]);
                }
                g_free(uniform);
                if (opaque) cairo_surface_mark_dirty_rectangle(tgt, l, t, r - l, b - t);
            } else mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, r - l, b - t);
        }
        uint32_t *px = mixed ? surface_argb(mixed, &mw, &mh, &ms) : NULL;
        if (px) {
            for (int j = 0; j < mh && opaque; j++) {
                const uint32_t *d = to + (size_t)(t + j) * ts + l;
                uint8_t uniform;
                opaque = opaque_row(d, mw, &uniform);
                if (opaque) mix_row(px + (size_t)j * ms, d, mw, &mix, uniform);
            }
            /* Glass can be brighter than white in a channel, or darker than black. What a thin fill leaves of that shows
               again, and is there for what comes after. */
            if (!opaque) past = NULL;
            if (past) {
                /* Skip empty cells when an in-range
                   OVER fill cannot push them outside [0, 1] (avoids thousands of cairo_in_fill calls). */
                int in_gamut = !adds && rgba[0] >= 0 && rgba[0] <= 1 && rgba[1] >= 0 && rgba[1] <= 1
                               && rgba[2] >= 0 && rgba[2] <= 1 && rgba[3] >= 0 && rgba[3] <= 1;
                /* For a tiny fill, sampling its pixels is cheaper than scanning the entire pane. */
                size_t cells = (size_t)past->w * past->h;
                int any_past = cells > (size_t)mw * mh;
                for (size_t k = 0; !any_past && k < 3 * cells; k++)
                    if (past->at[k] != 0) { any_past = 1; break; }
                if (any_past || !in_gamut) {
                    cairo_region_t *hidden = glass_hidden(on, l - ox, t - oy, r - ox, b - oy);
                    double ink[3], rest = adds ? 1 : 1 - rgba[3], off[3];
                    for (int k = 0; k < 3; k++) ink[k] = (adds ? adds : rgba[3]) * rgba[2 - k];
                    if (any_past) {
                        for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) {
                            if (hidden_at(hidden, l + i - ox, t + j - oy) || !glass_past_at(past, l + i - ox, t + j - oy, off)) continue;
                            uint32_t d = to[(size_t)(t + j) * ts + l + i], v = 0xff000000u;
                            for (int k = 0; k < 3; k++) v |= (uint32_t)lround(255 * fmin(1, fmax(0, ((d >> 8 * k & 255) / 255. + off[k]) * rest + ink[k]))) << 8 * k;
                            px[(size_t)j * ms + i] = v;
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
                            for (int k = 0; k < 3; k++) {
                                if (bare && f[k] == 0) continue;
                                double w = ((bare ? f[k] > 0 : (d >> 8 * k & 255) / 255.) + f[k]) * rest + ink[k];
                                f[k] = (float)(w - fmin(1, fmax(0, w)));
                            }
                        }
                    }
                    cairo_region_destroy(hidden);
                }
            }
            /* So does a gradient beyond sRGB. */
            struct glass_wide *wide = opaque && !past && !adds ? wide_under(tgt, l, t, mw, mh) : NULL;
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
            if (opaque) {
                cairo_set_source_surface(cr, mixed, l - ox, t - oy);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
                cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
                cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                cairo_fill_preserve(cr);
            }
        }
        cairo_restore(cr);
        if (mixed) cairo_surface_destroy(mixed);
        if (r <= l || b <= t || ((px || direct) && opaque)) { if (!preserve) cairo_new_path(cr); return; }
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
ISIM_GUEST_ABI void isim_gfx_fill_rounded(double x, double y, double w, double h, double r, const double *rgba) {
    int quad = clip_quad(x, y, w, h);
    if (!quad || r > 0) {
        cairo_new_path(cr);
        rounded(x, y, w, h, r);
    }
    if (r <= 0 && solid_cover(rgba)) isim_host_wide_gradient(NULL, NULL, 0);
    if (solid_cover(rgba)) glass_ground_hide(0);
    fill_exact(rgba, 0);
    if (quad) cairo_restore(cr);
}
ISIM_GUEST_ABI void isim_gfx_stroke_rounded(double x, double y, double w, double h, double r, double lw, const double *rgba) {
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
static uint32_t *surface_argb(cairo_surface_t *s, int *w, int *h, int *stride) {
    if (cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(s) != CAIRO_FORMAT_ARGB32) return NULL;
    cairo_surface_flush(s);
    *w = cairo_image_surface_get_width(s); *h = cairo_image_surface_get_height(s); *stride = cairo_image_surface_get_stride(s) / 4;
    return (uint32_t *)cairo_image_surface_get_data(s);
}
struct seen { cairo_surface_t *group; uint32_t *own, *shown; int x, y, w, h; cairo_pattern_t *cover; };
static _Thread_local struct seen *glass_seen;                                  /* for glass_shapes */
static struct seen see_through(double x, double y, double w, double h, double reach) {
    struct seen v = { 0 };
    cairo_surface_t *group = cairo_get_group_target(cr), *s = group;
    if (!cairo_surface_get_user_data(group, &under_key)) return v;
    int sw, sh, stride;
    uint32_t *px = surface_argb(group, &sw, &sh, &stride);
    if (!px) return v;
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY, gx, gy, ux = reach, uy = 0;
    cairo_surface_get_device_offset(group, &gx, &gy);
    cairo_user_to_device_distance(cr, &ux, &uy);
    reach = hypot(ux, uy);
    for (int i = 0; i < 4; i++) {
        double cx = i & 1 ? x + w : x, cy = i & 2 ? y + h : y;
        cairo_user_to_device(cr, &cx, &cy);
        left = fmin(left, cx); right = fmax(right, cx); top = fmin(top, cy); bottom = fmax(bottom, cy);
    }
    v.x = (int)floor(fmax(0, fmin(sw, left + gx - reach))); v.w = (int)ceil(fmin(sw, fmax(0, right + gx + reach))) - v.x;
    v.y = (int)floor(fmax(0, fmin(sh, top + gy - reach))); v.h = (int)ceil(fmin(sh, fmax(0, bottom + gy + reach))) - v.y;
    if (!(right >= left) || v.w <= 0 || v.h <= 0) return v;
    size_t count = (size_t)v.w * v.h;
    if (!(v.own = malloc(2 * count * sizeof *v.own))) return v;
    v.shown = v.own + count;
    for (int j = 0; j < v.h; j++) memcpy(v.own + (size_t)j * v.w, px + (size_t)(v.y + j) * stride + v.x, sizeof *px * (size_t)v.w);
    memcpy(v.shown, v.own, count * sizeof *v.own);
    while ((s = cairo_surface_get_user_data(s, &under_key))) {
        int uw, uh, us;
        double ox, oy;
        const uint32_t *at = surface_argb(s, &uw, &uh, &us);
        if (!at) break;
        cairo_surface_get_device_offset(s, &ox, &oy);
        int dx = (int)lround(ox - gx) + v.x, dy = (int)lround(oy - gy) + v.y;
        for (int j = MAX(0, -dy); j < v.h && j + dy < uh; j++)
            for (int i = MAX(0, -dx); i < v.w && i + dx < uw; i++) {
                uint32_t *q = &v.shown[(size_t)j * v.w + i], a = 255 - (*q >> 24), b;
                if (!a) continue;
                b = at[(size_t)(j + dy) * us + i + dx];
                uint32_t rb = (b & 0xff00ff) * a + 0x800080, ag = (b >> 8 & 0xff00ff) * a + 0x800080;
                *q += ((rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff) + ((ag + (ag >> 8 & 0xff00ff)) & 0xff00ff00);
            }
    }
    for (int j = 0; j < v.h; j++) memcpy(px + (size_t)(v.y + j) * stride + v.x, v.shown + (size_t)j * v.w, sizeof *px * (size_t)v.w);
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
    for (int j = 0; j < v->h; j++)
        memcpy(px + (size_t)(v->y + j) * stride + v->x, v->own + (size_t)j * v->w, (size_t)v->w * sizeof *px);
    cairo_surface_mark_dirty(v->group);
    v->group = NULL;                /* see_own still frees the saved pixels */
}
static void see_own(struct seen *v) {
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
                if (row[i] == shown[i] && !(covered && i + dx >= 0 && i + dx < iw && covered[i + dx])) row[i] = own[i];
        }
        cairo_surface_mark_dirty(v->group);
    }
    if (v->cover) cairo_pattern_destroy(v->cover);
    free(v->own);
}
static void backdrop_blur(struct seen *seen, double x, double y, double w, double h, double r, double radius, const double *filter) {
    if (!(w > 0 && h > 0) || !isfinite(radius)) return;
    cairo_surface_t *tgt = cairo_get_group_target(cr);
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
    struct seen seen = see_through(x, y, w, h, isfinite(radius) ? 2 * fmax(0, radius) : 0);
    backdrop_blur(&seen, x, y, w, h, r, radius, filter);
    see_own(&seen);
}
ISIM_GUEST_ABI void isim_gfx_backdrop_blur(double x, double y, double w, double h, double r, double radius) {
    backdrop_seen(x, y, w, h, r, radius, NULL);
}
ISIM_GUEST_ABI void isim_gfx_backdrop_material(double x, double y, double w, double h, double r, double radius, const double *filter) {
    backdrop_seen(x, y, w, h, r, radius, filter);
}

#include "host_glass.inc"

/* Blurs lines of `count` points of four numbers with a Gaussian; `across` is the step from one point of a line to the next and
 * `along` from one line to the next. Near the ends a point is the weighted mean of what there is of the line. */
typedef float glass_f4 __attribute__((vector_size(16)));
static int gaussian_pass(float *px, int count, int lines, size_t across, size_t along, double sigma) {
    int reach = (int)fmin(count - 1, ceil(3.5 * sigma));
    float *weight = malloc(((size_t)reach + 1) * sizeof *weight), *whole = malloc((size_t)count * sizeof *whole);
    glass_f4 *line = malloc((size_t)count * sizeof *line);
    int ok = weight && line && whole;
    for (int k = 0; ok && k <= reach; k++) weight[k] = (float)exp(-.5 * k * k / (sigma * sigma));
    for (int i = 0; ok && i < count; i++) {
        double total = 0;
        for (int k = -MIN(i, reach); k <= MIN(count - 1 - i, reach); k++) total += weight[abs(k)];
        whole[i] = (float)(1 / total);
    }
    for (int j = 0; ok && j < lines; j++) {
        float *at = px + (size_t)j * along;
        for (int i = 0; i < count; i++) memcpy(&line[i], at + (size_t)i * across, sizeof *line);
        for (int i = 0; i < count; i++) {
            const glass_f4 *mid = line + i;
            int before = MIN(i, reach), after = MIN(count - 1 - i, reach), both = MIN(before, after);
            glass_f4 sum = mid[0] * weight[0];
            for (int k = 1; k <= both; k++) sum += (mid[-k] + mid[k]) * weight[k];
            for (int k = both + 1; k <= before; k++) sum += mid[-k] * weight[k];
            for (int k = both + 1; k <= after; k++) sum += mid[k] * weight[k];
            sum *= whole[i];
            memcpy(at + (size_t)i * across, &sum, sizeof sum);
        }
    }
    free(weight); free(line); free(whole);
    return ok;
}
/* A system material: every backdrop pixel is toned, then blurred by a Gaussian of `sigma` points. The blur sees only
 * what is behind the shape (near an edge it averages the part inside), so nothing outside bleeds in.
 * tone = { black, chroma gain, luma, luma^2, luma^3 }: out = black + chroma * c + (polynomial of c's luma).
 * Returns what to fill the shape with, in device space. 0 where the backdrop cannot be read (a PDF page) or there is no memory
 * for it; *none if nothing of the shape is on the surface. */
static cairo_pattern_t *toned_backdrop(double x, double y, double w, double h, double sigma, const double *tone, int *none) {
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
    int f = s > 12 ? 6 : s > 6 ? 4 : s > 2 ? 2 : 1;
    double spread = sqrt(fmax(.04, s * s / (f * f) - .25));                       /* averaging and interpolating blur by the rest */
    int W = (px1 - px0 + f - 1) / f, H = (py1 - py0 + f - 1) / f;
    int from = cairo_image_surface_get_stride(tgt), opaque = 1;
    const unsigned char *behind = cairo_image_surface_get_data(tgt) + (size_t)py0 * from + (size_t)px0 * 4;
    cairo_surface_t *small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    float *toned = malloc((size_t)W * H * 4 * sizeof *toned), *lifts = malloc((size_t)W * H * sizeof *lifts);
    if (cairo_surface_status(small) != CAIRO_STATUS_SUCCESS || !toned || !lifts) { cairo_surface_destroy(small); free(toned); free(lifts); return 0; }
    /* The mean colour of f by f pixels, and the mean of what their luma adds: a curve, so not that of the mean colour. */
    const float by[4] = { (float)tone[0], (float)tone[2], (float)tone[3], (float)tone[4] };
    for (int j = 0; j < H; j++) {
        int y1 = MIN((j + 1) * f, py1 - py0);
        for (int i = 0; i < W; i++) {
            int x0 = i * f, x1 = MIN(x0 + f, px1 - px0);
            unsigned sum[4] = { 0 };
            float lift = 0;
            for (int py = j * f; py < y1; py++) {
                const unsigned char *at = behind + (size_t)py * from + (size_t)x0 * 4;
                for (int px = x0; px < x1; px++, at += 4) {
                    float l = (.2126f * at[2] + .7152f * at[1] + .0722f * at[0]) * (1 / 255.f);
                    lift += l * (by[1] + l * (by[2] + l * by[3]));
                    for (int k = 0; k < 4; k++) sum[k] += at[k];
                }
            }
            int n = (x1 - x0) * (y1 - j * f);
            float *to = toned + 4 * ((size_t)j * W + i);
            for (int k = 0; k < 4; k++) to[k] = (float)sum[k] / (255.f * (float)n);
            lifts[(size_t)j * W + i] = by[0] + lift / (float)n;
            opaque &= sum[3] == 255u * (unsigned)n;
        }
    }
    cairo_surface_flush(small);
    uint32_t *data = (uint32_t *)cairo_image_surface_get_data(small);
    int stride = cairo_image_surface_get_stride(small) / 4;
    /* Over an opaque backdrop the toned colours are clipped after the blur. Otherwise (a transparency group) they are
       limited to their alpha before it. */
    struct glass_wide wide = { 0 };                             /* over a gradient beyond sRGB the colours keep their full range */
    if (opaque) wide = glass_wide_grid(tgt, px0, py0, px1 - px0, py1 - py0, sqrt(m.xx * m.xx + m.yx * m.yx));
    double pass = clamp01(tone[1] + tone[2] + tone[3] + tone[4]);        /* how much of the backdrop comes through */
    for (int j = 0; j < H; j++) {
        for (int i = 0; i < W; i++) {
            float *to = toned + 4 * ((size_t)j * W + i);
            double c[4] = { to[0], to[1], to[2], to[3] }, lift = lifts[(size_t)j * W + i];
            if (wide.at) {
                glass_widen(c, &wide, fmin((i + .5) * f, px1 - px0) - .5, fmin((j + .5) * f, py1 - py0) - .5);
                double l = .2126 * c[2] + .7152 * c[1] + .0722 * c[0];
                lift = tone[0] + l * (tone[2] + l * (tone[3] + l * tone[4]));
            }
            if (!opaque) c[3] = 1 - pass * (1 - c[3]);
            for (int k = 0; k < 3; k++) { double v = lift + tone[1] * c[k]; to[k] = (float)(opaque ? v : dmin(c[3], dmax(0, v))); }
            to[3] = (float)c[3];
        }
    }
    free(lifts);
    int blurred = gaussian_pass(toned, W, H, 4, 4 * (size_t)W, spread) && gaussian_pass(toned, H, W, 4 * (size_t)W, 4, spread);
    for (int j = 0; j < H; j++) {
        uint32_t *row = data + (size_t)j * stride;
        for (int i = 0; i < W && blurred; i++) {
            double c[4];
            for (int k = 0; k < 4; k++) c[k] = toned[4 * ((size_t)j * W + i) + (size_t)k];
            row[i] = glass_pack(c);
        }
    }
    free(toned);
    free(wide.at);
    if (!blurred) { cairo_surface_destroy(small); return 0; }
    cairo_surface_mark_dirty(small);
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
    struct seen seen = see_through(x, y, w, h, 0);              /* it only sees what is behind it */
    int none;
    cairo_pattern_t *p = toned_backdrop(x, y, w, h, sigma, tone, &none), *q = p && share > 0 && more ? toned_backdrop(x, y, w, h, more[0], more + 1, &none) : NULL;
    if (p) {
        cairo_save(cr);
        cairo_new_path(cr);
        rounded(x, y, w, h, r);
        cairo_identity_matrix(cr);
        restore_before_fill(&seen);
        cairo_set_source(cr, p);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        if (q) {
            cairo_fill_preserve(cr);
            cairo_clip(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
            cairo_set_source(cr, q);
            cairo_paint_with_alpha(cr, share);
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
ISIM_GUEST_ABI void isim_gfx_glass(double x, double y, double w, double h, double r, const double *tint, int flags) {
    if (w <= 0 || h <= 0) return;
    double s[5] = { x, y, w, h, r };
    isim_gfx_glass_shapes(1, s, tint && tint[3] > 0 ? tint : NULL, NULL, 0, flags);
}
ISIM_GUEST_ABI double isim_gfx_get_alpha(void) { return 1; }
ISIM_GUEST_ABI void isim_gfx_push_group(void) { push_group(); }
/* two groups pushed (content, then mask): paints the content through the mask's alpha (SKCropNode) */
ISIM_GUEST_ABI void isim_gfx_pop_group_masked(double alpha) {
    cairo_pattern_t *mask = cairo_pop_group(cr);
    cairo_pattern_t *content = cairo_pop_group(cr);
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
/* A group that lets a gradient beyond sRGB through: mixes it with the gradient's own colours. Returns 0 if there is none. */
static int over_wide(cairo_surface_t *group, double alpha) {
    cairo_surface_t *tgt = cairo_get_group_target(cr);
    const struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    int beyond = 0, w, h, gs, tw, th, ts, ms;
    for (int i = 0; l && i < l->n; i++) beyond |= l->at[i].beyond != NULL;
    if (!beyond || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return 0;
    const uint32_t *ink = surface_argb(group, &w, &h, &gs), *to = surface_argb(tgt, &tw, &th, &ts);
    if (!ink || !to) return 0;
    double gx, gy, ox, oy;
    cairo_surface_get_device_offset(group, &gx, &gy); cairo_surface_get_device_offset(tgt, &ox, &oy);
    int dx = (int)lround(ox - gx), dy = (int)lround(oy - gy), l0 = w, t0 = h, r0 = 0, b0 = 0;
    for (int j = MAX(0, -dy); j < h && j + dy < th; j++) for (int i = MAX(0, -dx); i < w && i + dx < tw; i++) {
        double a = (ink[(size_t)j * gs + i] >> 24) / 255. * alpha;
        if (a > 0 && a < 1) { l0 = MIN(l0, i); r0 = MAX(r0, i + 1); t0 = MIN(t0, j); b0 = MAX(b0, j + 1); }
    }
    struct glass_wide *wide = r0 > l0 && b0 > t0 ? wide_under(tgt, l0 + dx, t0 + dy, r0 - l0, b0 - t0) : NULL;
    if (!wide) return 0;
    /* It is drawn as ever, and the pixels that differ are put over it. */
    cairo_surface_t *mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, r0 - l0, b0 - t0);
    int mw, mh;
    uint32_t *px = surface_argb(mixed, &mw, &mh, &ms);
    for (int j = 0; px && j < mh; j++) for (int i = 0; i < mw; i++) {
        double g[4];
        glass_unpack(g, ink[(size_t)(t0 + j) * gs + l0 + i]);
        if (g[3] * alpha > 0 && g[3] * alpha < 1) {
            double c[3] = { g[0] * alpha, g[1] * alpha, g[2] * alpha };
            px[(size_t)j * ms + i] = wide_mix(wide, i, j, to[(size_t)(t0 + j + dy) * ts + l0 + i + dx], c, 1 - g[3] * alpha);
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
ISIM_GUEST_ABI void isim_gfx_pop_group(double alpha) {
    cairo_surface_t *group = cairo_get_group_target(cr);
    cairo_pop_group_to_source(cr);
    glass_covers_popped(group, solid_cover((const double[]){ 0, 0, 0, alpha }));
    int takes = cairo_get_operator(cr) == TAKES_AWAY;
    if (takes && cairo_pattern_get_surface(cairo_get_source(cr), &group) == CAIRO_STATUS_SUCCESS && take_away(group, alpha)) return;
    if (cairo_pattern_get_surface(cairo_get_source(cr), &group) == CAIRO_STATUS_SUCCESS && over_wide(group, alpha)) return;
    if (takes) cairo_set_operator(cr, CAIRO_OPERATOR_DIFFERENCE);                /* a PDF: the nearest it has */
    cairo_paint_with_alpha(cr, alpha);
    if (takes) cairo_set_operator(cr, TAKES_AWAY);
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
ISIM_GUEST_ABI void isim_path_stroke(double lw, const double *rgba) { cairo_set_line_width(cr, lw); cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]); cairo_stroke_preserve(cr); }

/* ---------------- text ---------------- */
static int pango_weight(double w) {
    if (w < -0.7) return 100; if (w < -0.5) return 200; if (w < -0.1) return 300; if (w < 0.1) return 400;
    if (w < 0.26) return 500; if (w < 0.35) return 600; if (w < 0.5) return 700; if (w < 0.6) return 800; return 900;
}
/* fonts: system UI font, or a family registered by the app (UIAppFonts) / installed on the host.
 * A missing glyph falls back to the system fonts, like iOS's font cascade. */
#define SYSTEM_SANS "Adwaita Sans,Inter,Noto Sans,sans-serif"
#define SYSTEM_MONO "Adwaita Mono,Noto Sans Mono,monospace"
/* style: 1 monospaced, 2 italic, 4 tabular digits. These extra private
   style bits are shared with UIKit's text helpers. The bits above them
   hold a text style's extra leading, in 1/64 pt, with its sign. */
enum { Monospaced = 1, Italic = 2, TabularDigits = 4, BalanceLabel = 8, OpticalSizing = 16, RoundedDesign = 32,
       /* how a label ends or breaks its lines: an ellipsis at the end unless one of these is set. The markup functions take
          these and BalanceLabel along with the alignment. */
       TruncateHead = 64, TruncateMiddle = 128, BreakCharacters = 192, Hyphenates = 256,
       ExactSize = 512 };            /* in the alignment of isim_text_measure_markup: do not round up to pixels */
/* isim's monospaced font is drawn at this size, relative to iOS's */
static const double MonoScale = .96;
/* UIKit's alignments are visual (natural is resolved before it gets here); Pango swaps left and right in a paragraph
   whose text runs right to left (Arabic, Hebrew), so they are swapped back */
/* the paragraph's base direction from its first strong character, as pango_find_base_dir (deprecated) found it: letters
   of right-to-left scripts make it RTL, other letters LTR */
static PangoDirection text_base_dir(const char *s) {
    for (const char *p = s; p && *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        switch (g_unichar_get_script(c)) {
        case G_UNICODE_SCRIPT_ARABIC: case G_UNICODE_SCRIPT_HEBREW: case G_UNICODE_SCRIPT_SYRIAC: case G_UNICODE_SCRIPT_THAANA:
        case G_UNICODE_SCRIPT_NKO: case G_UNICODE_SCRIPT_SAMARITAN: case G_UNICODE_SCRIPT_MANDAIC: case G_UNICODE_SCRIPT_ADLAM:
        case G_UNICODE_SCRIPT_HANIFI_ROHINGYA: case G_UNICODE_SCRIPT_YEZIDI:
            return PANGO_DIRECTION_RTL;
        default:
            if (g_unichar_isalpha(c)) return PANGO_DIRECTION_LTR;
        }
    }
    return PANGO_DIRECTION_NEUTRAL;
}
static void set_visual_alignment(PangoLayout *l, int align) {
    align &= 7;
    PangoAlignment a = align == 1 ? PANGO_ALIGN_CENTER : align == 2 ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT;
    /* the paragraph's direction from its first strong character (what Pango's auto-dir uses), without a layout pass */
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
enum { TrackLatin = 1, TrackDigit = 2, TrackRaised = 4 };
static int always_system(gunichar c) { return c < 0x250 || (c >= 0x2010 && c < 0x2060); }     /* spaces and punctuation, also between letters of other faces */
static int tracking_cluster(const char *p, const char *end, int tabular, PangoScript script) {
    if (always_system(g_utf8_get_char(p))) script = PANGO_SCRIPT_COMMON;
    if (script != PANGO_SCRIPT_LATIN && script != PANGO_SCRIPT_GREEK && script != PANGO_SCRIPT_CYRILLIC && script != PANGO_SCRIPT_COMMON)
        return tabular && end == p + 1 && g_ascii_isdigit(*p) ? TrackDigit : 0;
    if (end == p + 1) return tabular && g_ascii_isdigit(*p) ? TrackDigit : TrackLatin;
    gunichar c = g_utf8_get_char(p);
    if (g_unichar_type(c) == G_UNICODE_FORMAT || g_unichar_ismark(c)) return 0;
    /* The basic text arrows sit at the middle of a capital, like the font's case variants.
       Keep an explicit request for emoji presentation on the fallback face. */
    int raised = c >= 0x2190 && c <= 0x2199;
    if (g_utf8_next_char(p) < end) {
        if (g_ascii_isdigit(*p)) return 0;
        for (p = g_utf8_next_char(p); p < end; p = g_utf8_next_char(p)) {
            gunichar mark = g_utf8_get_char(p);
            if (!g_unichar_ismark(mark)) return 0;
            if (mark == 0xfe0f) raised = 0;
        }
    }
    return raised ? TrackLatin | TrackRaised : TrackLatin;
}
/* A digit or capital raises the colon that follows it. A leading colon keeps its ordinary
   kerning with the next character, even when that character is a digit or capital. */
static int raises_colon(char c) { return g_ascii_isdigit(c) || g_ascii_isupper(c); }
#include "host_uifont.inc"             /* the system font's metrics on the bundled outlines */
/* The letter spacing of system text, in points; for iOS's monospaced font, what makes up its advance. */
static double system_spacing(double size, int style) {
    if (style & Monospaced) return (.6182 - .6 * MonoScale * (have_mono_faces ? UIMonoWidth : 1)) * size;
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
enum other_face { SystemFace, OtherScript, Emoji, Ideographs, Kana, Syllables, Arabic, Hebrew, Devanagari, OtherFaces };
static const struct { const char *sample, *box; double advance, bottom, top, across, up, left, right; } other_faces[OtherFaces] = {
    [Emoji] = { "\U0001f600", NULL, 1.174, 0, 0, 0, 0, 0, 0 },
    [Ideographs] = { "\u6771\u4eac\u99c5\u90fd", "\u6771\u4eac\u99c5\u90fd", 4 * .9355, -.075, .783, .0703, .0646, .0372, .8972 },
    [Kana] = { "\u304b\u3089\u307e\u3067", "\u304b\u3089\u307e\u3067", 4 * .9355, -.023, .752, .083, .077, .1119, .8554 },
    [Syllables] = { "\ud55c\uac15\uc11c\uc6b8", "\ud55c\uac15\uc11c\uc6b8", 4 * .865, -.07, .804, .079, .064, .0369, .817 },
    [Arabic] = { "\u0645\u062d\u0637\u0629\u0627\u0644\u0642\u0637\u0627\u0631\u0645\u062d\u0637\u0629\u0627\u0644\u0645\u064a\u0646\u0627\u0621", "\u0627", 9.557, .0425, .746, .0765, .0994, 0, 0 },
    [Hebrew] = { "\u05d1\u05e8\u05d5\u05db\u05d9\u05dd\u05d4\u05d1\u05d0\u05d9\u05dd", "\u05dd", 5.4287, 0, .589, .0919, .0772, 0, 0 },
    [Devanagari] = { "\u0928\u092e\u0938\u094d\u0924\u0947\u0926\u0941\u0928\u093f\u092f\u093e", "\u0928", 4.223, 0, .617, .08, .071, 0, 0 },
};
/* Emoji are relatively wider in small text: points measured on a phone, with two spaces behind them, at every other size from
   13 to 27. */
static double emoji_growth(double size) {
    static const double wide[] = { 19.15, 21.3, 23.5, 24.6, 26.25, 27, 27.9, 30.7 };
    double at = fmin(6.999, fmax(0, (size - 13) / 2));
    int i = (int)at;
    double points = wide[i] + (wide[i + 1] - wide[i]) * (at - i), from = fmin(27, fmax(13, size));
    return points / from / 1.174;
}
/* Arabic gets a little narrower from text to display sizes, as Latin does. */
static double arabic_growth(double size) { return 1.012 - .0021 * fmin(10, fmax(0, size - 17)); }
/* the characters that are shown as emoji without a variation selector */
static int is_emoji(gunichar c) {
    static const unsigned short some[] = { 0x231a, 0x231b, 0x23f0, 0x23f3, 0x25fd, 0x25fe, 0x2614, 0x2615, 0x267f, 0x2693, 0x26a1, 0x26aa, 0x26ab, 0x26bd, 0x26be,
        0x26c4, 0x26c5, 0x26ce, 0x26d4, 0x26ea, 0x26f2, 0x26f3, 0x26f5, 0x26fa, 0x26fd, 0x2705, 0x270a, 0x270b, 0x2728, 0x274c, 0x274e, 0x2757, 0x27b0, 0x27bf,
        0x2b1b, 0x2b1c, 0x2b50, 0x2b55 };
    if (c >= 0x1f000) return c < 0x1fb00;
    if ((c >= 0x23e9 && c <= 0x23ec) || (c >= 0x2648 && c <= 0x2653) || (c >= 0x2753 && c <= 0x2755) || (c >= 0x2795 && c <= 0x2797)) return 1;
    for (unsigned i = 0; c >= some[0] && i < G_N_ELEMENTS(some); i++) if (some[i] == c) return 1;
    return 0;
}
/* the old symbols that iOS shows as emoji as well, unless a selector for text follows (Unicode's own default is text) */
static int is_symbol_emoji(const char *p, const char *end) {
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
    gunichar c = g_utf8_get_char(p);
    for (const char *q = p; q < end; q = g_utf8_next_char(q)) if (g_utf8_get_char(q) == 0xfe0e) return 0;
    for (unsigned i = 0; c >= some[0][0] && i < G_N_ELEMENTS(some); i++) if (c >= some[i][0] && c <= some[i][1]) return 1;
    return 0;
}
static enum other_face other_face(PangoScript script, const char *p, const char *end) {
    gunichar c = g_utf8_get_char(p);
    if (is_emoji(c) || is_symbol_emoji(p, end)) return Emoji;
    for (const char *q = p; q < end; q = g_utf8_next_char(q)) if (g_utf8_get_char(q) == 0xfe0f) return Emoji;
    if (always_system(c)) return SystemFace;
    switch (script) {
    case PANGO_SCRIPT_LATIN: case PANGO_SCRIPT_GREEK: case PANGO_SCRIPT_CYRILLIC: case PANGO_SCRIPT_COMMON: case PANGO_SCRIPT_INHERITED: return SystemFace;
    case PANGO_SCRIPT_HAN: case PANGO_SCRIPT_BOPOMOFO: return Ideographs;
    case PANGO_SCRIPT_HIRAGANA: case PANGO_SCRIPT_KATAKANA: return Kana;
    case PANGO_SCRIPT_HANGUL: return Syllables;
    case PANGO_SCRIPT_ARABIC: return Arabic;
    case PANGO_SCRIPT_HEBREW: return Hebrew;
    case PANGO_SCRIPT_DEVANAGARI: return Devanagari;
    default: return OtherScript;
    }
}
/* How the host's face is drawn to look like iOS's: that much larger, its letters then stretched by wide and tall, moved and
   their strokes made thicker, in ems of the text. The advances only have the scale. */
struct other_fit { double scale, wide, tall, side, rise, across, up; };
static struct other_fit other_fits[OtherFaces][10];                   /* by face and weight */
static int by_value(const void *a, const void *b) { return *(const float *)a > *(const float *)b ? 1 : -1; }
/* A glyph's outline as FreeType has it, whose emboldening can differ across and up; in 1/1024 pt, y up. */
struct outline { int points, contours, room; FT_Vector *at; unsigned char *tag; unsigned short *end; };
static void outline_add(struct outline *o, unsigned char tag, float x, float y) {
    if (o->points >= 32000) return;
    if (o->points == o->room) {
        o->room = o->room ? 2 * o->room : 256;
        o->at = g_renew(FT_Vector, o->at, o->room); o->tag = g_renew(unsigned char, o->tag, o->room); o->end = g_renew(unsigned short, o->end, o->room);
    }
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
    double each = high / (to - from), before = 0;                /* the share of the pixels up to one, less that of those before it */
    for (int k = i; k <= last + 1; k++) {
        double a = fmax(from, k), b = fmin(to, k + 1), covered = b > a ? each * (b - a) * (k + 1 - (a + b) / 2) : 0;
        if (k > i) covered += each * (fmin(to, k) - from);
        row[k] += (float)(covered - before);
        before = covered;
    }
}
static double edge_at(const struct edge *e, double y) { return e->x0 + (e->x1 - e->x0) * (y - e->y0) / (e->y1 - e->y0); }
struct mask { int x, y, w, h; unsigned char px[]; };             /* x, y: its corner from the pen */
static struct mask *edges_mask(const struct edges *e) {
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (guint i = 0; i < e->all->len; i++) {
        const struct edge *g = &g_array_index(e->all, struct edge, i);
        x0 = fmin(x0, fmin(g->x0, g->x1)); x1 = fmax(x1, fmax(g->x0, g->x1)); y0 = fmin(y0, g->y0); y1 = fmax(y1, g->y1);
    }
    if (!e->all->len || !(x1 - x0 < 8192) || !(y1 - y0 < 8192)) return g_malloc0(sizeof(struct mask));
    int left = (int)floor(x0), top = (int)floor(y0), w = (int)ceil(x1) - left, h = (int)ceil(y1) - top;
    struct mask *m = g_malloc0(sizeof *m + (size_t)MAX(1, w) * (size_t)h);
    *m = (struct mask){ .x = left, .y = top, .w = MAX(1, w), .h = h };
    float *row = g_new(float, m->w + 3);
    const struct edge **in = g_new(const struct edge *, e->all->len);
    GArray *stops = g_array_new(FALSE, FALSE, sizeof(float));
    for (int y = 0; y < h; y++) {
        int n = 0;
        double from = top + y, to = from + 1;
        memset(row, 0, (size_t)(m->w + 3) * sizeof *row);
        g_array_set_size(stops, 0);
#define EDGE_STOP(v) do { float stop = (float)((v) - from); if (stop > 0 && stop < 1) g_array_append_val(stops, stop); } while (0)
        for (guint i = 0; i < e->all->len; i++) {
            const struct edge *g = &g_array_index(e->all, struct edge, i);
            if (g->y0 >= to || g->y1 <= from) continue;
            EDGE_STOP(g->y0); EDGE_STOP(g->y1);
            in[n++] = g;
        }
        for (int i = 0; i < n && n < 200; i++) for (int j = 0; j < i; j++) {                   /* where two cross */
            double a = fmax(from, fmax(in[i]->y0, in[j]->y0)), b = fmin(to, fmin(in[i]->y1, in[j]->y1));
            if (b <= a) continue;
            double before = edge_at(in[i], a) - edge_at(in[j], a), after = edge_at(in[i], b) - edge_at(in[j], b);
            if (before * after < 0) EDGE_STOP(a + (b - a) * before / (before - after));
        }
        float end = 1; g_array_append_val(stops, end);
        qsort(stops->data, stops->len, sizeof(float), by_value);
        double a = from;
        for (guint k = 0; k < stops->len; k++) {
            double b = from + g_array_index(stops, float, k), middle = (a + b) / 2;
            if (b - a < 1e-6) continue;
            struct { double x; const struct edge *e; } here[64]; int count = 0;
            for (int i = 0; i < n; i++) if (in[i]->y0 < middle && in[i]->y1 > middle && count < 64) {
                double x = edge_at(in[i], middle); int at = count++;
                for (; at && here[at - 1].x > x; at--) here[at] = here[at - 1];
                here[at].x = x; here[at].e = in[i];
            }
            for (int i = 0, inside = 0; i < count; i++) {
                int was = inside; inside += here[i].e->way;
                if (!was == !inside) continue;
                edge_cover(row, fmin(fmax(edge_at(here[i].e, a) - left, 0), m->w), fmin(fmax(edge_at(here[i].e, b) - left, 0), m->w), was ? a - b : b - a);
            }
            a = b;
        }
#undef EDGE_STOP
        double sum = 0;
        for (int x = 0; x < m->w; x++) { sum += row[x]; m->px[y * m->w + x] = (unsigned char)lround(255 * fmin(1, fmax(0, sum))); }
    }
    g_array_free(stops, TRUE); g_free(in); g_free(row);
    return m;
}
static double font_points(PangoFont *font) { int wide, high; hb_font_get_scale(pango_font_get_hb_font(font), &wide, &high); return high / (double)PANGO_SCALE; }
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
    o->points = o->contours = 0;
    hb_font_draw_glyph(pango_font_get_hb_font(font), glyph, draw, o);
    if (!fit) {                                                  /* what fontconfig adds to a face that has no such style */
        FcPattern *is = PANGO_IS_FC_FONT(font) ? pango_fc_font_get_pattern(PANGO_FC_FONT(font)) : NULL;
        FcMatrix *turn = NULL; FcBool bold = FcFalse;
        if (is && FcPatternGetBool(is, FC_EMBOLDEN, 0, &bold) == FcResultMatch && bold && o->contours) {
            FT_Outline thin = { .n_contours = (__typeof__(thin.n_contours))o->contours, .n_points = (__typeof__(thin.n_points))o->points, .points = o->at, .tags = (void *)o->tag, .contours = (void *)o->end };
            FT_Outline_Embolden(&thin, lround(font_points(font) * PANGO_SCALE / 24));
        }
        if (is && FcPatternGetMatrix(is, FC_MATRIX, 0, &turn) == FcResultMatch && turn->xy != 0 && turn->yy > 0) {
            /* Some Pango versions already pass the synthetic slant to HarfBuzz when drawing outlines. */
            double shear = turn->xy / turn->yy - hb_font_get_synthetic_slant(pango_font_get_hb_font(font));
            for (int i = 0; i < o->points; i++) o->at[i].x += lround((double)o->at[i].y * shear);
        }
        return;
    }
    FT_Outline whole = { .n_contours = (__typeof__(whole.n_contours))o->contours, .n_points = (__typeof__(whole.n_points))o->points, .points = o->at, .tags = (void *)o->tag, .contours = (void *)o->end };
    FT_Pos across = lround(fit->across / fit->wide * em * PANGO_SCALE), up = lround(fit->up / fit->tall * em * PANGO_SCALE);
    if (o->contours && (across || up)) FT_Outline_EmboldenXY(&whole, across, up);
    for (int i = 0; i < o->points; i++) {                         /* it has grown to the right and up */
        o->at[i].x = lround(((double)o->at[i].x - across / 2.) * fit->wide + fit->side * em * PANGO_SCALE);
        o->at[i].y = lround(((double)o->at[i].y - up / 2.) * fit->tall + fit->rise * em * PANGO_SCALE);
    }
}
static void outline_free(struct outline *o) { g_free(o->at); g_free(o->tag); g_free(o->end); }
/* px: how many pixels a point has; part: how far the pen is between two of them. */
static struct mask *letter_mask(PangoFont *font, PangoGlyph glyph, const struct other_fit *fit, double em, double px, double part) {
    static const FT_Outline_Funcs path = { edges_move, edges_line, edges_conic, edges_cubic, 0, 0 };
    struct outline o = { 0 };
    letter_outline(&o, font, glyph, fit, em);
    FT_Outline whole = { .n_contours = (__typeof__(whole.n_contours))o.contours, .n_points = (__typeof__(whole.n_points))o.points, .points = o.at, .tags = (void *)o.tag, .contours = (void *)o.end };
    struct edges e = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)), .xx = px / PANGO_SCALE, .yy = px / PANGO_SCALE, .dx = part };
    if (o.contours) FT_Outline_Decompose(&whole, &path, &e);
    edge_to(&e, e.startx, e.starty);
    struct mask *m = edges_mask(&e);
    g_array_free(e.all, TRUE);
    outline_free(&o);
    return m;
}
/* show_letters borrows masks until its second pass. Evict only between runs. */
static GHashTable *font_masks(PangoFont *font) {
    static GQuark kept;
    if (!kept) kept = g_quark_from_static_string("isim-masks");
    GHashTable *all = g_object_get_qdata(G_OBJECT(font), kept);
    if (!all) g_object_set_qdata_full(G_OBJECT(font), kept, all = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free), (GDestroyNotify)g_hash_table_unref);
    if (g_hash_table_size(all) > 4000) g_hash_table_remove_all(all);
    return all;
}
static const struct mask *kept_mask(GHashTable *all, PangoFont *font, PangoGlyph glyph, const struct other_fit *fit, int part) {
    gint64 key = (gint64)glyph | (gint64)part << 32 | (gint64)(fit ? fit - &other_fits[0][0] + 1 : 0) << 36;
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
        PangoLayout *l = sample_layout(is->sample, face == Emoji ? "emoji" : SYSTEM_SANS, weight, Em);
        PangoRectangle ink, box; pango_layout_get_extents(l, NULL, &box);
        double scale = is->advance * Em * PANGO_SCALE / MAX(1, box.width);
        int whole = pango_layout_get_unknown_glyphs_count(l) == 0 && scale > .5 && scale < 2;
        g_object_unref(l);
        if (whole) fit->scale = scale;
        if (whole && is->box) {
            /* The strokes get heavier with the weight as those of the system face do, up to the heaviest face there is. */
            double system[2][2], own[2];
            for (int k = 0; k < 2; k++) {
                l = sample_layout("l", SYSTEM_SANS, k ? weight : 400, Em); stroke_width(l, Em, system[k]); g_object_unref(l);
            }
            double heavier = system[0][0] > 0 ? fmin(1.5, fmax(.4, system[1][0] / system[0][0])) : 1;
            l = sample_layout(is->box, SYSTEM_SANS, weight, Em);
            pango_layout_get_extents(l, &ink, NULL);
            double left = 0, right = 0;
            for (GSList *r = pango_layout_get_line_readonly(l, 0)->runs; r && is->right > 0; r = r->next) {
                const PangoGlyphItem *run = r->data;
                for (int i = 0; i < run->glyphs->num_glyphs; i++) {
                    PangoRectangle letter; pango_font_get_glyph_extents(run->item->analysis.font, run->glyphs->glyphs[i].glyph, &letter, NULL);
                    double part = scale / (Em * PANGO_SCALE) / (double)g_utf8_strlen(is->box, -1);
                    left += letter.x * part; right += (letter.x + letter.width) * part;
                }
            }
            double top = (pango_layout_get_baseline(l) - ink.y) * scale / (Em * PANGO_SCALE), bottom = top - ink.height * scale / (Em * PANGO_SCALE);
            g_object_unref(l);
            l = sample_layout(is->sample, SYSTEM_SANS, weight, Em); stroke_width(l, Em, own); g_object_unref(l);
            double up = is->up * heavier, thick = own[1] * scale, across = is->across * heavier, stem = own[0] * scale;
            if (own[0] > 0 && own[1] > 0 && top - bottom > 2 * thick) {
                fit->tall = fmin(1.2, fmax(.85, (is->top - is->bottom - up) / (top - bottom - thick)));
                fit->up = fmin(.06, fmax(-.02, up - thick * fit->tall));
                if (right - left > 2 * stem) {
                    fit->wide = fmin(1.1, fmax(.9, (is->right - is->left - across) / (right - left - stem)));
                    fit->side = fmin(.1, fmax(-.1, (is->left + is->right - (left + right) * fit->wide) / 2));
                }
                fit->across = fmin(.06, fmax(-.02, across - stem * fit->wide));
                fit->rise = fmin(.2, fmax(-.2, (is->top + is->bottom - (top + bottom) * fit->tall) / 2));
            }
        }
    }
    if (other_faces[face].box) *index = face * 10 + at;
    return fit;
}
static const struct other_fit *run_fit(const PangoGlyphItem *run) {
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next)
        if (fit_class.type && ((PangoAttribute *)a->data)->klass->type == fit_class.type) { int i = ((PangoAttrInt *)a->data)->value; return &other_fits[i / 10][i % 10]; }
    return NULL;
}
/* Text that the system face has no glyphs for: other faces have other proportions, but a line of system text is as tall as any
   other on iOS. face: how large the system face is drawn. */
static void other_scripts(PangoAttrList *al, const char *text, int start, int end, double size, double face, int weight) {
    int characters = (int)g_utf8_strlen(text + start, end - start), index = 0, from = start;
    if (characters == end - start) return;
    PangoLogAttr *breaks = g_new(PangoLogAttr, characters + 1);
    pango_get_log_attrs(text + start, end - start, -1, NULL, breaks, characters + 1);
    PangoScriptIter *scripts = pango_script_iter_new(text + start, end - start);
    PangoScript script; const char *limit;
    pango_script_iter_get_range(scripts, NULL, &limit, &script);
    enum other_face was = SystemFace;
    for (int at = start, next; ; at = next) {
        enum other_face is = SystemFace;
        if (at < end) {
            while (text + at >= limit && pango_script_iter_next(scripts)) pango_script_iter_get_range(scripts, NULL, &limit, &script);
            next = at;
            do { next = (int)(g_utf8_next_char(text + next) - text); } while (!breaks[++index].is_cursor_position && next < end);
            is = other_face(script, text + at, text + next);
            if (is == Emoji && is_symbol_emoji(text + at, text + next)) add_text_attr(al, pango_attr_family_new("emoji"), at, next);
        }
        if (is != was || at == end) {
            if (was != SystemFace) {
                int fitted;
                double grow = other_fit(was, weight, &fitted)->scale * (was == Emoji ? emoji_growth(size) : was == Arabic ? arabic_growth(size) : 1) / face;
                if (was != OtherScript && fabs(grow - 1) > .001) add_text_attr(al, pango_attr_scale_new(grow), from, at);
                if (fitted) {
                    if (!fit_class.type) fit_class.type = pango_attr_type_register("isim-fit");
                    PangoAttrInt *fit = g_new0(PangoAttrInt, 1);
                    pango_attribute_init(&fit->attr, &fit_class);
                    fit->value = fitted;
                    add_text_attr(al, &fit->attr, from, at);
                }
                add_text_attr(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)), from, at);
            }
            from = at; was = is;
        }
        if (at == end) break;
    }
    pango_script_iter_free(scripts);
    g_free(breaks);
}
/* Whether a line has nothing else than system text at that size. Pango puts the height of a run around the middle of its own face,
   which for another one is a little higher or lower and makes the line that much taller, more so for the emoji of small text. */
static int system_line(int height, double size) { double more = height / (double)PANGO_SCALE - 2444 / 2048. * size; return more > -.05 && more < fmax(.05, (.08 + .02 * fmax(0, 21 - size)) * size); }
/* Whether other_scripts gave a run of the line the height of system text at that size. A raised or lowered run makes a line
   taller on iOS too, so a line with one keeps its own metrics. */
static int fitted_line(PangoLayoutIter *it, double size) {
    int fitted = 0;
    for (GSList *r = pango_layout_iter_get_line_readonly(it)->runs; r; r = r->next)
        for (GSList *a = ((PangoGlyphItem *)r->data)->item->analysis.extra_attrs; a; a = a->next) {
            PangoAttribute *attr = a->data;
            switch ((int)attr->klass->type) {
            case PANGO_ATTR_RISE: if (((PangoAttrInt *)attr)->value) return 0; break;
            case PANGO_ATTR_BASELINE_SHIFT: case PANGO_ATTR_SHAPE: return 0;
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
static double lines_excess(PangoLayout *l, double size, int even) {
    double sum = 0;
    PangoLayoutIter *it = pango_layout_get_iter(l);
    do {
        PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
        sum += line_excess(it, line.height, size, even);
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
    return sum;
}
/* The bundled Adwaita Sans is variable. Match the system font's outlines
   with its optical size and weight axes, independently of the output scale.
   Keep UIFont's public size unchanged. */
static void system_font(PangoFontDescription *fd, PangoAttrList *al, const char *text, int start, int end,
                        double size, int weight, int style, double kern, const char *features) {
    double scale = MonoScale, line = 1.25;
    if (style & Monospaced) {
        pango_font_description_set_family(fd, have_mono_faces ? "isim UI Mono," SYSTEM_MONO : SYSTEM_MONO);
        pango_font_description_set_weight(fd, weight);
    } else {
        char axes[48];
        char family[128];
        int optical, bold;
        double face = ui_face_size(size, style & RoundedDesign);
        ui_axes(face, weight, &optical, &bold);
        snprintf(axes, sizeof axes, "opsz=%d.%d,wght=%d", optical / 10, optical % 10, bold);
        pango_font_description_set_family(fd, ui_family(size, weight, style & Italic ? UIItalic : style & RoundedDesign ? UIRounded : UIText, family, sizeof family));
        /* Select the weight on the variable face. Avoid fontconfig
           emboldening it a second time, but still request a bold fallback. */
        pango_font_description_set_weight(fd, weight > 600 ? 600 : weight);
        pango_font_description_set_variations(fd, axes);
        scale = ui_scale(face); line = 2478 / 2048.;
    }
    pango_font_description_set_absolute_size(fd, size * scale * PANGO_SCALE);

    /* UIFont's line height. Keep it relative to the bundled face's, so
       tall fallback glyphs can still grow the line. */
    struct feature_runs runs = { .from = start, .height = 2444 / 2048. / (scale * line) };
    double spacing = system_spacing(size, style);
    int tabular = (style & (TabularDigits | Monospaced)) == TabularDigits;
    /* Leave kerning to the face (see ui_kern). Coalesce adjacent clusters with the same spacing:
       every separate attribute is another shaped run. */
    int length = end - start;
    if (length && g_utf8_validate(text + start, length, NULL)) {
        PangoLogAttr *breaks = NULL;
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
        int from = start, previous = -1, index = 0, spaced_from = start, was_spaced = -1;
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
                if (text[at] == ':' && next == at + 1 && at > 0 && raises_colon(text[at - 1])) kind |= TrackRaised;
            }
            if (at != start && previous != kind) {
                int digit = previous == TrackDigit;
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
            int spaced = kind < 0 ? -1 : (kind & ~TrackRaised) != 0;
            if (at != start && was_spaced != spaced) {
                double extra = kern + (was_spaced ? spacing : 0);
                if (extra) add_text_attr(al, pango_attr_letter_spacing_new((int)lround(extra * PANGO_SCALE)), spaced_from, at);
                spaced_from = at;
            }
            was_spaced = spaced;
            if (at == end) break;
            if (at > start && text[at - 1] == '\n') { runs.line = at; runs.line_used = runs.used; }
            if (at > start && text[at - 1] == ' ') { runs.space = at; runs.space_used = runs.used; }
            previous = kind;
        }
        if (scripts) pango_script_iter_free(scripts);
        g_free(breaks);
    }
    feature_run_end(&runs, al, end, 0);
    if (length && !(style & Monospaced) && g_utf8_validate(text + start, length, NULL)) other_scripts(al, text, start, end, size, scale, weight);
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
    return .5 * sum / PANGO_SCALE;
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
    return x - ahead * spacing;
}
/* UIKit / CoreText includes the trailing break space in a wrapped line's
   measured width (clamped to the offered width), whereas Pango replaces
   trailing break spaces with PANGO_GLYPH_EMPTY and zero advance. */
static double trailing_space_width(PangoLayout *l, PangoLayoutLine *line) {
    const char *text = pango_layout_get_text(l);
    int start = line->start_index, end = start + line->length;
    if (end <= start || text[end - 1] != ' ') return 0;
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    double total = 0;
    for (int pos = end - 1; pos >= start && text[pos] == ' '; pos--) {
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
                        int spacing = letter_spacing_at(attrs, pos);
                        /* one that hang_spaces or balance_paragraph changed has the spacing of the letter before */
                        if (spacing <= -glog.width || spacing > glog.width * 4) {
                            int letter = pos;
                            while (letter > start && text[letter] == ' ') letter--;
                            spacing = letter_spacing_at(attrs, letter);
                        }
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
static int style_pens(struct ui_pens *pens, double size, int weight, int style);
enum { MostPens = 256 };
/* What a line of system text may be too wide for its layout, in Pango units: the faces hold whole units of the font, so that
   Pango's sum of the advances can be a little more than the exact one that labels measure. */
enum { WholeUnits = 16 };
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
        if (maxw > 0) width = fmin(width, maxw);          /* (spaces at the end, a cut letter) */
        if (fine) return width;
        return !rest || (width < rest && same_lines(l, width)) ? width : rest;
    }
    PangoAttrList *attrs = pango_layout_get_attributes(l);
    PangoAttrIterator *it = attrs ? pango_attr_list_get_iterator(attrs) : NULL;
    double best = 0, safe = 0;
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) {
        PangoLayoutLine *line = r->data, *next = r->next ? r->next->data : NULL;
        if (!line->length) continue;
        int start = line->start_index;
        double first = spacing_at(it, start);
        int end = start + line->length - 1;
        while (end > start && pango_layout_get_text(l)[end] == ' ') end--;
        double es = .5 * (first + spacing_at(it, end)) / PANGO_SCALE;
        PangoRectangle box; pango_layout_line_get_extents(line, NULL, &box);
        count = pens_away(line, pens, away);
        double own = (double)box.width / PANGO_SCALE + es, width = fmax(0, own + (count ? away[count - 1] / PANGO_SCALE : 0));
        /* a word broken between two letters keeps their kerning */
        const char *text = pango_layout_get_text(l), *cut = next && !next->is_paragraph_start && next->start_index > start ? text + next->start_index : NULL;
        if (pens && cut && cut[-1] != ' ') width += ui_pen_kern(pens, g_utf8_get_char(g_utf8_prev_char(cut)), g_utf8_get_char(cut));
        if (fine) width = fmax(width, own - (WholeUnits - 1.) / PANGO_SCALE);
        double sure = !fine && still_fits(width, own) != pixels_up(width) ? own : width;
        if (next && !next->is_paragraph_start) {
            double trail = trailing_space_width(l, line);
            /* A soft break space on the visual left of an RTL label falls outside the label's width.
               Keep it in the safe width in case laying out again without it changes the breaks. */
            if (fine || line->resolved_dir != PANGO_DIRECTION_RTL)
                width += maxw > 0 ? fmin(trail, fmax(0, maxw - width)) : trail;
            sure += maxw > 0 ? fmin(trail, fmax(0, maxw - sure)) : trail;
        }
        best = fmax(best, width); safe = fmax(safe, sure);
    }
    if (it) pango_attr_iterator_destroy(it);
    if (!fine) {
        best = pixels_up(best); safe = pixels_up(safe);
        if (safe > best && !same_lines(l, best)) best = safe;
    }
    if (maxw > 0) best = fmin(best, maxw);
    /* a truncated text is as wide as its lines (see fit_ellipsis for one that ends in an ellipsis), unless they would break
       elsewhere in that width when it is drawn */
    return !rest || (best < rest && same_lines(l, best)) ? best : rest;
}

/* The start of what iOS moves down to a short label's last line, or `end`: the word before a lone short one (one of 4.2 em
   gets it, one of 5.9 em does not), and in Chinese and Japanese the letter before the last one or two. */
static int lonely(PangoLayout *layout, const char *text, int begin, PangoLayoutLine *last) {
    int end = last->start_index, start = end;
    if (end < begin + 2) return end;
    if (text[end - 1] == ' ') {
        const PangoFontDescription *fd = pango_layout_get_font_description(layout);
        PangoRectangle word;
        if (text[end - 2] == ' ' || memchr(text + end, ' ', last->length)) return end;
        pango_layout_line_get_extents(last, NULL, &word);
        if (fd && pango_font_description_get_size(fd) > 0 && word.width > 5 * pango_font_description_get_size(fd)) return end;
        for (start = end - 2; start > begin && text[start - 1] != ' ';) start--;
        return start > begin ? start : end;
    }
    long letters = g_utf8_strlen(text + end, last->length);
    if (letters < 1 || letters > 2) return end;
    for (const char *p = g_utf8_prev_char(text + end); p < text + end + last->length; p = g_utf8_next_char(p)) if (!g_unichar_iswide(g_utf8_get_char(p))) return end;
    int count;
    const PangoLogAttr *breaks = pango_layout_get_log_attrs_readonly(layout, &count);
    long at = g_utf8_strlen(text, end);
    do { start = (int)(g_utf8_prev_char(text + start) - text); at--; } while (start > begin && at < count && !breaks[at].is_line_break);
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
static void balance_paragraph(PangoLayout *layout, const char *text, int index) {
    need_attrs(layout);
    PangoLayoutLine *last = pango_layout_get_line_readonly(layout, index + 1);
    int end = last->start_index, begin = pango_layout_get_line_readonly(layout, index)->start_index;
    int start = lonely(layout, text, begin, last);
    if (start == end) return;
    int lines = pango_layout_get_line_count(layout);
    PangoAttrList *original = pango_attr_list_ref(pango_layout_get_attributes(layout));
    PangoAttrList *attrs = pango_attr_list_copy(original);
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
        if (text[end - 1] == ' ' && text[start - 1] == ' ') {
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
}
/* each paragraph of two lines on its own */
static void balance_label(PangoLayout *layout, const char *text) {
    if (strpbrk(text, "\r\t") || pango_layout_is_ellipsized(layout)) return;
    int lines = pango_layout_get_line_count(layout);
    for (int i = 0, next; i < lines; i = next) {
        for (next = i + 1; next < lines && !pango_layout_get_line_readonly(layout, next)->is_paragraph_start; next++) {}
        if (next == i + 2) balance_paragraph(layout, text, i);
    }
}
/* Set the layout's wrap/ellipsize width. Pango compares shaped glyph advances
   (which already include full letter spacing before post-processing trims half
   at each line end) against this width, so maxw is passed directly. */
static void text_width(PangoLayout *layout, double maxw, int lines, int optical, int style) {
    if (!(maxw > 0)) return;
    int width = (int)fmin(G_MAXINT - WholeUnits, maxw * PANGO_SCALE) + (optical ? WholeUnits : 0);
    pango_layout_set_width(layout, width);
    if (optical) g_object_set_data(G_OBJECT(layout), "isim-wider", GINT_TO_POINTER(WholeUnits - 3));       /* (3 are pixels_up's tolerance) */
    int mode = style & BreakCharacters;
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
    for (int i = 0; i < pango_layout_get_line_count(l); i++) {
        PangoLayoutLine *line = pango_layout_get_line(l, i);          /* not the read-only one, whose extents are kept */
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
    PangoAttrList *attrs = pango_attr_list_new();
    GSList *all = pango_layout_get_attributes(l) ? pango_attr_list_get_attributes(pango_layout_get_attributes(l)) : NULL;
    for (GSList *a = all; a; a = a->next) {
        PangoAttribute *attr = a->data;
        if (attr->start_index >= (guint)cut) { pango_attribute_destroy(attr); continue; }
        add_text_attr(attrs, attr, moved[attr->start_index], attr->end_index >= (guint)cut ? (int)kept->len : moved[attr->end_index]);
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
struct broken_word { int from, end; };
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
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) {
        PangoLayoutLine *line = r->data;
        int cut = line->start_index + line->length, at[64];
        struct broken_word w;
        if ((words->len && cut < g_array_index(words, struct broken_word, words->len - 1).end) || !text[cut]) continue;
        if (word_syllables(text, cut, at, &w.from, &w.end) >= 0) g_array_append_val(words, w);
    }
    if (bare) g_object_unref(bare);
    return words;
}
/* Breaks the words of l, a run of text without spaces, and adds what that takes to all, the attributes of the whole text, in which
   the run starts at the byte `offset`. */
static void hyphenate_run(PangoLayout *l, PangoAttrList *all, int offset) {
    const char *text = pango_layout_get_text(l);
    GArray *words = broken_words(l);
    PangoAttrList *kept = pango_layout_get_attributes(l);
    kept = kept ? pango_attr_list_copy(kept) : pango_attr_list_new();
    #define KEEP(attr, from, to) (add_text_attr(kept, attr, from, to), add_text_attr(all, attr, (from) + offset, (to) + offset))
    /* without Pango's hyphens a line shows how many letters fit: only the syllables among them are worth a try */
    PangoLayoutLine *line = break_with(l, pango_attr_list_copy(kept), words, 0, 0);
    guint n = 0;
    for (int i = 0; n < words->len; line = pango_layout_get_line_readonly(l, i)) {
        struct broken_word *w = &g_array_index(words, struct broken_word, n);                /* from: where its last syllable's break is */
        if (!line || line->start_index + line->length >= w->end) { KEEP(pango_attr_insert_hyphens_new(FALSE), w->from, w->end); n++; continue; }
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
    int done = 0;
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
    if (all) { pango_layout_set_attributes(l, all); pango_attr_list_unref(all); }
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
    for (int i = 0; i + 1 < pango_layout_get_line_count(l); i++) {
        PangoLayoutLine *next = pango_layout_get_line_readonly(l, i + 1);
        int from = next->start_index, word = from;
        if (next->is_paragraph_start) continue;
        while (text[word] && !strchr(" \r\n\t", text[word])) word++;
        int behind = (int)strspn(text + word, " ");
        if (word == from || behind < 2) continue;
        PangoAttrList *old = pango_attr_list_ref(pango_layout_get_attributes(l)), *attrs = pango_attr_list_copy(old);
        const PangoLayoutRun *run = NULL;
        for (GSList *r = next->runs; r && !run; r = r->next) {
            const PangoItem *item = ((PangoLayoutRun *)r->data)->item;
            if (word >= item->offset && word < item->offset + item->length) run = r->data;
        }
        hb_codepoint_t space;
        PangoRectangle own = { 0 };
        if (run && hb_font_get_nominal_glyph(pango_font_get_hb_font(run->item->analysis.font), ' ', &space)) pango_font_get_glyph_extents(run->item->analysis.font, space, NULL, &own);
        if (own.width > 0) {
            add_text_attr(attrs, pango_attr_letter_spacing_new(-own.width), word, word + behind - 1);
            pango_layout_set_attributes(l, attrs);
            if (i + 1 < pango_layout_get_line_count(l) && pango_layout_get_line_readonly(l, i + 1)->start_index <= from) pango_layout_set_attributes(l, old);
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
    return box.width + .5 * (letter_spacing_at(attrs, line->start_index) + letter_spacing_at(attrs, line->start_index + MAX(0, line->length - 1))) + (count ? away[count - 1] : 0);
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
    if (!letters) { close_ellipsis(l); fit_ellipsis(l, pens); }
}
/* iOS's serif design has the line height of its other designs, whatever the host's serif face that stands in for it has. */
static int serif_design(const char *family, int style) { return (style & OpticalSizing) && family && !strncmp(family, "New York,", 9); }
/* Faces with the metrics of Times are smaller and narrower than New York at the same size. Drawn 8.5 % larger they have its
   capitals, its small letters and, to about 1 %, its widths. */
static double serif_scale(const char *family) {
    static double scale;
    if (!family || strncmp(family, "New York,", 9)) return 1;
    if (!scale) {
        PangoFontDescription *fd = pango_font_description_new();
        pango_font_description_set_family(fd, family);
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
struct serif_spans { int n, start[64], end[64]; };
static gboolean serif_span(PangoAttribute *a, void *to) {
    struct serif_spans *s = to;
    if (a->klass->type == PANGO_ATTR_FAMILY && s->n < 64 && serif_scale(((PangoAttrString *)a)->value) != 1) {
        s->start[s->n] = (int)a->start_index; s->end[s->n++] = (int)a->end_index;
    }
    return FALSE;
}
static gboolean serif_size(PangoAttribute *a, void *of) {
    const struct serif_spans *s = of;
    for (int i = 0; a->klass->type == PANGO_ATTR_SIZE && i < s->n; i++) if (s->start[i] == (int)a->start_index && s->end[i] == (int)a->end_index) {
        ((PangoAttrSize *)a)->size = (int)lround(((PangoAttrSize *)a)->size * serif_scale("New York,")); break;
    }
    return FALSE;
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
static PangoLayout *layout_for_family(const char *utf8, const char *family, double size, double weight, int style, double maxw, int lines, int align) {
    int mono = style & 1;
    int optical = (style & OpticalSizing) && (!family || !*family);
    int is_ui = optical && utf8 && *utf8;
    PangoLayout *l = pango_layout_new(optical ? optical_ctx : pctx);
    PangoFontDescription *fd = pango_font_description_new();
    char fam[512];
    if (family && *family) snprintf(fam, sizeof fam, "%s,%s", family, mono ? SYSTEM_MONO : SYSTEM_SANS);
    else snprintf(fam, sizeof fam, "%s", mono ? SYSTEM_MONO : SYSTEM_SANS);
    pango_font_description_set_family(fd, fam);
    pango_font_description_set_absolute_size(fd, size * serif_scale(family) * PANGO_SCALE);
    pango_font_description_set_weight(fd, pango_weight(weight));
    if (style & 2) pango_font_description_set_style(fd, PANGO_STYLE_ITALIC);
    int serif = serif_design(family, style);
    if (is_ui || serif || (style & 4)) {
        PangoAttrList *al = pango_attr_list_new();
        if (serif) pango_attr_list_insert(al, pango_attr_line_height_new_absolute((int)lround(2444 / 2048. * size * PANGO_SCALE)));
        if (is_ui) system_font(fd, al, utf8, 0, (int)strlen(utf8), size, pango_weight(weight), style, 0, NULL);
        else if (style & TabularDigits) pango_attr_list_insert(al, pango_attr_font_features_new("tnum"));
        pango_layout_set_attributes(l, al);
        pango_attr_list_unref(al);
    }
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);
    pango_layout_set_text(l, utf8 ? utf8 : "", -1);
    if (style >> 9) pango_layout_set_spacing(l, (style >> 9) * (PANGO_SCALE / 64));
    set_visual_alignment(l, align);
    text_width(l, maxw, lines, is_ui, style);
    struct ui_pens pens;
    const struct ui_pens *exact = is_ui && style_pens(&pens, size, pango_weight(weight), style) ? &pens : NULL;
    label_lines(l, lines, style, exact);
    if (is_ui && (style & BalanceLabel) && (style & BreakCharacters) != BreakCharacters && lines != 1 && pango_layout_get_width(l) > 0 && !pango_layout_is_ellipsized(l)) {
        if (!(style & Hyphenates)) fit_break(l, exact, maxw);
        balance_label(l, pango_layout_get_text(l));
        close_ellipsis(l); fit_ellipsis(l, exact);
    }
    return l;
}
static double pixels_up(double v) { return ceil(v * px_scale - .0025) / px_scale; }
static double pixel(double v) { return floor(v * px_scale + .501) / px_scale; }       /* halves up */
/* At 10 and 11 pt, system text uses a whole-pixel origin and half-pixel advances. Colour glyphs and decorated runs need Pango's own drawing. */
enum glyph_placement { GLYPH_WHOLE, GLYPH_HALF };
static enum glyph_placement glyph_placement(const PangoGlyphItem *run) {
    PangoFontDescription *desc = pango_font_describe(run->item->analysis.font);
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
        const struct mask *m = kept_mask(masks, font, g->glyph, fit, quarters & 3);
        int y = base + (int)lround(g->geometry.y_offset * px_scale / PANGO_SCALE);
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
static void offset_emoji(PangoLayoutLine *line, int direction);
/* Draws a line of text on whole pixels. Pango only draws what has no outlines and the decorations, and everything where
   the text is turned, scaled or not drawn as pixels. */
static void show_line(PangoLayoutLine *line, double x, double y) {
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    int letters = 0, rest = 0;
    if (cairo_surface_get_type(cairo_get_group_target(cr)) == CAIRO_SURFACE_TYPE_IMAGE && !m.xy && !m.yx && fabs(m.xx - px_scale) < 1e-6 && fabs(m.yy - px_scale) < 1e-6)
        for (GSList *r = line->runs; r; r = r->next) {
            int own = has_outlines(r->data);
            if (own) letters += ((PangoGlyphItem *)r->data)->glyphs->num_glyphs;
            if (!own || decorated(r->data)) rest = 1;
        }
    if (rest || !letters) {
        PangoGlyph *kept = letters ? g_new(PangoGlyph, letters) : NULL;
        int n = 0;
        for (GSList *r = line->runs; kept && r; r = r->next) if (has_outlines(r->data)) {
            PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < s->num_glyphs; i++) { kept[n++] = s->glyphs[i].glyph; s->glyphs[i].glyph = PANGO_GLYPH_EMPTY; }
        }
        cairo_move_to(cr, x, y);
        /* Emoji alignment is in layout coordinates, even when a transform rules out pixel snapping. */
        int optical = pango_layout_get_context(line->layout) == optical_ctx;
        if (optical) offset_emoji(line, -1);
        pango_cairo_show_layout_line(cr, line);
        if (optical) offset_emoji(line, 1);
        n = 0;
        for (GSList *r = line->runs; kept && r; r = r->next) if (has_outlines(r->data)) {
            PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < s->num_glyphs; i++) s->glyphs[i].glyph = kept[n++];
        }
        g_free(kept);
    }
    if (!letters) return;
    double pen = x * m.xx + m.x0;
    int base = (int)lround(y * m.yy + m.y0);
    for (GSList *r = line->runs; r; r = r->next) {
        const PangoGlyphItem *run = r->data;
        if (has_outlines(run)) {
            cairo_save(cr);
            run_colour(run);
            cairo_identity_matrix(cr);
            show_letters(run, pen, base);
            cairo_restore(cr);
        }
        pen += pango_glyph_string_get_width(run->glyphs) * px_scale / PANGO_SCALE;
    }
}
/* A colour emoji's centre sits about a third of the text size above the baseline. Its
   advance determines the fallback face's size, so the bitmap can sit too low in display
   text. Lift only the ink, leaving the line height, advance and larger body emoji alone. */
static int emoji_lift(const PangoGlyphItem *run) {
    if (!run->glyphs->num_glyphs || !run->glyphs->glyphs[0].attr.is_color) return 0;
    for (GSList *a = run->item->analysis.extra_attrs; a; a = a->next) {
        PangoAttribute *attr = a->data;
        if (attr->klass->type != PANGO_ATTR_ABSOLUTE_LINE_HEIGHT) continue;
        hb_font_extents_t ext;
        if (!hb_font_get_h_extents(pango_font_get_hb_font(run->item->analysis.font), &ext)) break;
        double em = ((PangoAttrInt *)attr)->value * (2048. / 2444);
        return (int)lround(fmax(0, em / 3 - (ext.ascender + (double)ext.descender) / 2));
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
static int style_pens(struct ui_pens *pens, double size, int weight, int style) {
    if (style & Monospaced) return 0;
    ui_pens_for(pens, size, weight, style & Italic ? UIItalic : style & RoundedDesign ? UIRounded : UIText, (style & TabularDigits) != 0);
    return 1;
}
/* How far each letter's exact pen is from where the layout has it, in Pango units: the faces hold whole units of the font.
   Returns how many letters that is known for. */
static int pens_away(PangoLayoutLine *line, const struct ui_pens *pens, double *away) {
    if (!pens || line->length >= MostPens) return 0;
    const char *text = pango_layout_get_text(line->layout);
    double at = 0, exact = 0, last = 0;
    gunichar earlier = 0, before = 0;
    int count = 0;
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        for (int i = 0; i < run->glyphs->num_glyphs && count < MostPens; i++) {
            const PangoGlyphInfo *g = &run->glyphs->glyphs[i];
            gunichar c = run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS ? 0x2026 : g_utf8_get_char(text + run->item->offset + run->glyphs->log_clusters[i]);
            double now = at + g->geometry.x_offset, step = before ? ui_step(pens, earlier, before, c) * PANGO_SCALE : -1;
            double kern = !pens->tabular && ui_raised_colon(earlier, before, c) ? ui_raised_kern(pens, c) * PANGO_SCALE : 0, off = fabs(step - (now - last));
            /* a letter of another font, or with spacing of its own, is where the layout puts it */
            int known = step >= 0 && fmin(off, fabs(step - kern - (now - last))) <= .1 * PANGO_SCALE / px_scale;
            exact += known ? step : now - last;
            last = now;
            away[count++] = exact - now;
            at += g->geometry.width;
            earlier = before; before = c;
        }
    }
    return count;
}
static void snap_glyphs(PangoLayoutLine *line, double x, double ahead, const struct ui_pens *pens) {
    double unit = PANGO_SCALE / px_scale, pen = x * PANGO_SCALE, away[MostPens];
    int count = pens_away(line, pens, away);
    double error = count ? away[count - 1] : 0, lean = 0;
    int n = 0, all = 0;
    snapped.n = 0;
    for (GSList *r = line->runs; r; r = r->next) all += ((PangoGlyphItem *)r->data)->glyphs->num_glyphs;
    if (all > snapped.room) {
        int *by = realloc(snapped.by, 2 * (size_t)all * sizeof *by);
        if (!by) return;
        snapped.by = by; snapped.room = 2 * all;
    }
    for (GSList *r = line->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        enum glyph_placement between = glyph_placement(run);
        for (int i = 0; i < run->glyphs->num_glyphs; i++, n++) {
            PangoGlyphGeometry *g = &run->glyphs->glyphs[i].geometry;
            double at = pen + g->x_offset, real = n < count ? at + away[n] - ahead * error : at;
            double target = real;
            if (between == GLYPH_HALF) {
                if (!n) lean = floor(real / unit + .02) * unit - real;
                target = floor((real + lean) / unit * 2 + .02) * unit / 2;
            } else if (between == GLYPH_WHOLE) {
                target = floor(real / unit + (n < count ? .002 : .02)) * unit;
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
    if (!pctx) text_context(mcr);                  /* a process without an app surface (a test binary) */
    pango_cairo_update_context(mcr, pctx);
    sync_optical_context(mcr, 1);
}
ISIM_GUEST_ABI void isim_text_measure_f(const char *utf8, const char *family, double size, double weight, int mono, double maxw, int lines, double *w, double *h) {
    measure_context();
    PangoLayout *l = layout_for_family(utf8, family, size, weight, mono, maxw, lines, 0);
    PangoRectangle log; pango_layout_get_extents(l, NULL, &log);
    *w = (double)log.width / PANGO_SCALE; *h = (double)log.height / PANGO_SCALE;
    if (pango_layout_get_context(l) == optical_ctx) {          /* UIKit rounds up to whole pixels */
        struct ui_pens pens;
        *w = optical_width(l, *w, maxw, utf8 && *utf8 && style_pens(&pens, size, pango_weight(weight), mono) ? &pens : NULL, 0); *h = pixels_up(*h - lines_excess(l, size, 1));
    } else { *w = ceil(*w); *h = serif_design(family, mono) ? pixels_up(*h) : ceil(*h); }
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
        if (pango_layout_get_context(l) == optical_ctx && pango_layout_get_width(l) >= 0) *x = line_x / (double)PANGO_SCALE;
        const PangoLayoutLine *last = pango_layout_get_line_readonly(l, line);
        if (*x > 0 && last && last->length) *x += .5 * (letter_spacing_at(attrs, last->start_index) + letter_spacing_at(attrs, end - 1)) / PANGO_SCALE;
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
ISIM_GUEST_ABI void isim_text_draw_f(const char *utf8, const char *family, double x, double y, double w, double size, double weight, int mono, int align, int lines, const double *rgba) {
    if (!pctx) text_context(cr);
    pango_cairo_update_context(cr, pctx);
    if (mono & OpticalSizing) sync_optical_context(cr, 0);
    PangoLayout *l = layout_for_family(utf8, family, size, weight, mono, w, lines, align);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, l);
    g_object_unref(l);
}
/* Measure and draw a centered UIKit system line box with a single Pango
   layout. Measure at the drawing transform, including scaled sheets, and
   use the actual line height for fallback scripts and emoji. */
ISIM_GUEST_ABI void isim_text_draw_box(const char *text, const double box[4], double size, double weight,
                                       int style, int align, int lines, const double *rgba) {
    if (!pctx) text_context(cr);
    struct text_bitmap bitmap = { 0 };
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
    if (style & OpticalSizing) logical -= (int)(lines_excess(l, size, 1) * PANGO_SCALE);
    double height = pixels_up(logical / (double)PANGO_SCALE);
    if (style & Hyphenates) room = fmin(room, height);        /* SwiftUI text starts at the top of its frame */
    double top = pixel(.5 * fmax(0, room - height));
    PangoLayoutIter *it = pango_layout_get_iter(l);
    PangoRectangle own; pango_layout_iter_get_line_extents(it, NULL, &own);
    int plain = plain_line(it, own.height, size, style & OpticalSizing);
    double first = line_baseline(it, &own, style & OpticalSizing ? size : 0, 1), origin = 0;
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    struct ui_pens pens;
    int exact_pens = style_pens(&pens, size, pango_weight(weight), style);
    int n = 0;
    double excess = 0, spacing = pango_layout_get_spacing(l) / (double)PANGO_SCALE;
    /* Centre a UIKit label once. All its lines share the same pixel-aligned top.
       SwiftUI places text in its own measured frame. */
    double exact = (style & Hyphenates ? .5 * fmax(0, room - logical / (double)PANGO_SCALE) : top) + 1950 / 2048. * size;
    /* A text style's own leading makes its lines a whole number of points apart; spacing asked for comes on top of a line
       height in whole pixels. */
    double pitch = 2444 / 2048. * size + spacing;
    if (fabs(pitch - round(pitch)) > .01) pitch = pixels_up(2444 / 2048. * size) + spacing;
    do {
        PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
        double baseline = line_baseline(it, &line, style & OpticalSizing ? size : 0, 1);
        if (n) baseline -= excess;
        if (style & OpticalSizing) excess += line_excess(it, line.height, size, 1);
        if (!n++) origin = top + (plain ? pixel(.952 * size) : pixel(first));
        else if (plain && spacing != 0) baseline = first + pixel((n - 1) * pitch);
        else if (plain && logical / (double)PANGO_SCALE <= room) baseline = floor((exact + baseline - first) * px_scale + .5065) / px_scale - origin + first;
        else baseline = floor((origin + baseline - first) * px_scale + .2) / px_scale - origin + first;
        double from = line.x / (double)PANGO_SCALE;
        if (style & OpticalSizing) {
            double ahead = align == 1 ? .5 : align == 2;
            from = line_start(l, pango_layout_iter_get_line_readonly(it), &line, ahead);
            snap_glyphs(pango_layout_iter_get_line(it), from, ahead, exact_pens ? &pens : NULL);
        }
        show_line(pango_layout_iter_get_line_readonly(it), x + from, y + origin + baseline - first);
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
__attribute__((constructor)) static void bundled_fonts(void) {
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
    if (dev.corner_radius <= 0) return;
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
static long long ctl_last_poll_ms;                 /* monotonic ms of the main thread's last control_poll */
static void *ctl_watchdog(void *arg) {
    double limit = *(double *)arg; int reported = 0; long long seen = 0;
    pthread_setname_np(pthread_self(), "isim-watchdog");
    for (;;) {
        sleep(1);
        long long last = __atomic_load_n(&ctl_last_poll_ms, __ATOMIC_ACQUIRE);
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
    __atomic_store_n(&ctl_last_poll_ms, (long long)(now() * 1e3), __ATOMIC_RELEASE);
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
            "last FIFO read %.2f s ago, client %d\n", ctl_fd, script_len, pos, script_pos ? "set" : "null", next,
            script_resume - now(), npending, sdrag.on, now() - __atomic_load_n(&ctl_last_poll_ms, __ATOMIC_ACQUIRE) / 1e3, client_sock >= 0);
}
static int script_step(struct isim_event *ev) {
    control_poll();
    if (ld.on && !npending) {                 /* scripted long-press drag (host_input.inc) */
        ld_tick();
        if (npending) { *ev = pending[0]; memmove(pending, pending + 1, --npending * sizeof *pending); ev->timestamp = isim_time(); return 1; }
        return 0;
    }
    if (sc.on && !npending) {                 /* scripted trackpad scroll (host_input.inc) */
        sc_tick();
        if (npending) { *ev = pending[0]; memmove(pending, pending + 1, --npending * sizeof *pending); ev->timestamp = isim_time(); return 1; }
        return 0;
    }
    if (mt.on && !npending) {                 /* scripted two-finger gesture (host_input.inc) */
        mt_tick();
        if (npending) { *ev = pending[0]; memmove(pending, pending + 1, --npending * sizeof *pending); ev->timestamp = isim_time(); return 1; }
        return 0;
    }
    if (sdrag.on && !npending) {
        double t = now();
        if (t >= sdrag.t0 && t - sdrag.last >= 0.016) {      /* (before t0: pressed at the start, not moving yet) */
            double p = fmin(1, (t - sdrag.t0) / sdrag.dur);
            sdrag.last = t;
            int was_holding = sdrag.hold_end > 0;
            /* at most an eighth of the drag per move: when the CPU is starved this runs late, and one big jump would
               only get a pan recognised (its translation starts there), so the content would not follow the drag */
            for (int n = (int)ceil((p - sdrag.p) * 8 - 1e-9), j = 1; j < n && npending < 12; j++) {
                double q = sdrag.p + (p - sdrag.p) * j / n;
                pending[npending++] = (struct isim_event){ .type = EV_TOUCH_MOVE, .x = sdrag.a + (sdrag.c - sdrag.a) * q, .y = sdrag.b + (sdrag.d - sdrag.b) * q };
            }
            sdrag.p = p;
            pending[npending++] = (struct isim_event){ .type = EV_TOUCH_MOVE, .x = sdrag.a + (sdrag.c - sdrag.a) * p, .y = sdrag.b + (sdrag.d - sdrag.b) * p };
            if (p >= 1 && sdrag.hold > 0 && !sdrag.hold_end) sdrag.hold_end = t + sdrag.hold;     /* stay down at the end */
            if (p >= 1 && (!sdrag.hold_end || t >= sdrag.hold_end)) { pending[npending++] = (struct isim_event){ .type = EV_TOUCH_UP, .x = sdrag.c, .y = sdrag.d }; sdrag.on = 0; }
            else if (was_holding) npending--;                              /* holding: no repeated moves */
        }
        if (npending) { *ev = pending[0]; memmove(pending, pending + 1, --npending * sizeof *pending); ev->timestamp = isim_time(); return 1; }
        return 0;
    }
    if (held_until && now() >= held_until) {
        held_until = 0; pending[npending++] = (struct isim_event){ .type = EV_ID_UP };
        snprintf(pending[npending - 1].text, sizeof pending->text, "%s", held_id);
    }
    if (npending) { *ev = pending[0]; memmove(pending, pending + 1, --npending * sizeof *pending); ev->timestamp = isim_time(); return 1; }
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
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .x = a, .y = b };
        sdrag.on = 1; sdrag.a = a; sdrag.b = b; sdrag.c = c; sdrag.d = d; sdrag.p = 0; sdrag.t0 = sdrag.last = now() + pr; sdrag.hold = h > 0 ? h : 0; sdrag.hold_end = 0;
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
        pending[npending++] = (struct isim_event){ .type = EV_TOUCH_DOWN, .x = x0, .y = y };
        sdrag.on = 1; sdrag.a = x0; sdrag.b = y; sdrag.c = x1; sdrag.d = y; sdrag.p = 0; sdrag.dur = 0.18; sdrag.t0 = sdrag.last = now(); sdrag.hold = sdrag.hold_end = 0;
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
    return script_step(ev);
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
static _Thread_local struct glass_ground *ground_stack[16];                      /* the panes there, where there are any */
int isim_image_from_surface(cairo_surface_t *src);
ISIM_GUEST_ABI int isim_gfx_offscreen_begin(double w, double h, double scale, int opaque) {
    if (cr_depth >= 16 || w <= 0 || h <= 0) return 0;
    int pw = (int)ceil(w * scale), ph = (int)ceil(h * scale);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (glass_ground.n && (ground_stack[cr_depth] = malloc(sizeof glass_ground))) { *ground_stack[cr_depth] = glass_ground; glass_ground.n = glass_ground.covers = 0; }
    cr_stack[cr_depth++] = thread_cr;
    thread_cr = cairo_create(s); cairo_surface_destroy(s);
    if (glass_ground.on == thread_cr) glass_ground_clear();      /* an earlier context at the same address */
    if (opaque) { cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr); }
    cairo_scale(cr, scale, scale);
    return 1;
}
ISIM_GUEST_ABI int isim_gfx_offscreen_snapshot(void) { return cr_depth ? isim_image_from_surface(cairo_get_target(cr)) : 0; }
ISIM_GUEST_ABI void isim_gfx_offscreen_end(void) {
    if (!cr_depth) return;
    cairo_destroy(thread_cr);
    thread_cr = cr_stack[--cr_depth];
    glass_ground_clear();
    if (ground_stack[cr_depth]) { glass_ground = *ground_stack[cr_depth]; free(ground_stack[cr_depth]); ground_stack[cr_depth] = NULL; }
}
ISIM_GUEST_ABI int isim_gfx_offscreen_depth(void) { return cr_depth; }

/* ---- attributed text: Pango markup (spans carry font, colour, kerning, underline, strike, rise) ---- */
struct optical { double largest; int even, same, weight, style; }; /* largest size; even: all text is system text of this size; same: and has this font, no kerning */
/* Match UIKit's attributed system text to the plain-text shaper. Flatten
   overlapping span ranges first so named faces and explicit kerning win.
   Pango offsets refer to decoded UTF-8, independent of the markup tags. */
static PangoAttrList *optical_spans(PangoAttrList *input, const char *text, struct optical *found) {
    if (!input || !*text) return NULL;
    int length = (int)strlen(text), adjusted = 0;
    found->even = found->same = 1;
    PangoAttrList *result = pango_attr_list_new();
    PangoAttrIterator *iter = pango_attr_list_get_iterator(input);
    do {
        int start, end; pango_attr_iterator_range(iter, &start, &end);
        if (start >= length) break;
        end = MIN(end, length);
        PangoAttrString *family = (PangoAttrString *)pango_attr_iterator_get(iter, PANGO_ATTR_FAMILY);
        PangoAttrSize *size = (PangoAttrSize *)pango_attr_iterator_get(iter, PANGO_ATTR_SIZE);
        int adjust = family && g_str_has_prefix(family->value, "system-ui") && size;
        if (!adjust) found->even = found->same = 0;
        else {
            PangoAttrInt *w = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_WEIGHT);
            PangoFontDescription *desc = pango_font_description_new();
            PangoAttrInt *kern = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_LETTER_SPACING);
            PangoAttrInt *slant = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_STYLE);
            PangoAttrString *features = (PangoAttrString *)pango_attr_iterator_get(iter, PANGO_ATTR_FONT_FEATURES);
            int style = (strstr(family->value, " mono") ? Monospaced : 0) | (strstr(family->value, " rounded") ? RoundedDesign : 0) |
                        (slant && slant->value != PANGO_STYLE_NORMAL ? Italic : 0) | (features && strstr(features->value, "tnum") ? TabularDigits : 0);
            double points = size->size / (double)PANGO_SCALE;
            int weight = w ? w->value : 400;
            if (adjusted && points != found->largest) found->even = 0;
            if (kern || (adjusted && (points != found->largest || weight != found->weight || style != found->style))) found->same = 0;
            adjusted = 1; found->largest = fmax(found->largest, points); found->weight = weight; found->style = style;
            system_font(desc, result, text, start, end, points, weight, style,
                        kern ? kern->value / (double)PANGO_SCALE : 0, features ? features->value : NULL);
            add_text_attr(result, pango_attr_font_desc_new(desc), start, end);
            pango_font_description_free(desc);
        }
        GSList *attrs = pango_attr_iterator_get_attrs(iter);
        for (GSList *p = attrs; p; p = p->next) {
            PangoAttribute *attr = p->data;
            PangoAttrType type = attr->klass->type;
            if (adjust && (type == PANGO_ATTR_FAMILY || type == PANGO_ATTR_SIZE || type == PANGO_ATTR_WEIGHT ||
                           type == PANGO_ATTR_LETTER_SPACING || type == PANGO_ATTR_FONT_FEATURES))
                pango_attribute_destroy(attr);
            else add_text_attr(result, attr, start, end);
        }
        g_slist_free(attrs);
    } while (pango_attr_iterator_next(iter));
    pango_attr_iterator_destroy(iter);
    if (adjusted) return result;
    pango_attr_list_unref(result);
    return NULL;
}
static PangoLayout *layout_markup_size(const char *markup, double maxw, int lines, int align, double spacing, struct optical *found) {
    *found = (struct optical){ 0 };
    /* The outer default font may be overridden for every character.
       Only use fractional advances when a system-font run survives. */
    PangoAttrList *attrs = NULL, *optical = NULL;
    char *text = NULL;
    GError *error = NULL;
    if (!pango_parse_markup(markup ? markup : "", -1, 0, &attrs, &text, NULL, &error)) {
        g_warning("Invalid text markup: %s", error->message);
        g_error_free(error);
    } else if (markup && strstr(markup, "font_family=\"system-ui")) {
        optical = optical_spans(attrs, text, found);
    }
    struct serif_spans serif = { 0 };                              /* a span names its family and its size */
    if (markup && strstr(markup, "font_family=\"New York,") && (optical || attrs)) {
        PangoAttrList *spans = optical ? optical : attrs;
        pango_attr_list_filter(spans, serif_span, &serif); pango_attr_list_filter(spans, serif_size, &serif);
    }
    int use_optical = optical != NULL;
    PangoLayout *l = layout_for_family("", NULL, 17, 400, use_optical ? OpticalSizing : 0, 0, 0, align & 7);
    pango_layout_set_text(l, text ? text : "", -1);
    pango_layout_set_attributes(l, optical ? optical : attrs);
    if (optical) pango_attr_list_unref(optical);
    if (attrs) pango_attr_list_unref(attrs);
    g_free(text);
    set_visual_alignment(l, align);
    if (spacing > 0) pango_layout_set_spacing(l, (int)(spacing * PANGO_SCALE));
    text_width(l, maxw, lines, use_optical, align);
    struct ui_pens pens;
    label_lines(l, lines, align, found->same && style_pens(&pens, found->largest, found->weight, found->style) ? &pens : NULL);
    return l;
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
    if (pango_layout_get_context(l) == optical_ctx) {
        struct ui_pens pens;
        *w = optical_width(l, *w, maxw, found.same && style_pens(&pens, found.largest, found.weight, found.style) ? &pens : NULL, align & ExactSize);
        *h -= lines_excess(l, found.largest, found.even);
        if (!(align & ExactSize)) *h = pixels_up(*h);
    } else { *w = ceil(*w - .02); *h = ceil(*h - .02); }
    g_object_unref(l);
}
/* how far the glyphs' ink reaches above the layout's top and below its bottom (tall scripts, stacked marks) */
ISIM_GUEST_ABI void isim_text_ink_markup(const char *markup, double maxw, int lines, int align, double spacing, double *above, double *below) {
    measure_context();
    PangoLayout *l = layout_markup(markup, maxw, lines, align, spacing);
    PangoRectangle ink, log; pango_layout_get_extents(l, &ink, &log);
    *above = fmax(0, ceil((double)(log.y - ink.y) / PANGO_SCALE));
    *below = fmax(0, ceil((double)((ink.y + ink.height) - (log.y + log.height)) / PANGO_SCALE));
    g_object_unref(l);
}
ISIM_GUEST_ABI void isim_text_draw_markup(const char *markup, double x, double y, double w, int lines, int align, double spacing, const double *rgba) {
    if (!pctx) text_context(cr);
    pango_cairo_update_context(cr, pctx);
    sync_optical_context(cr, 0);
    struct optical found;
    PangoLayout *l = layout_markup_size(markup, w, lines, align, spacing, &found);
    double markup_size = found.largest;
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
        int exact = found.same && style_pens(&pens, markup_size, found.weight, found.style), to = align & 7;
        PangoRectangle all; pango_layout_get_extents(l, NULL, &all);
        double wide = fmax(w, all.width / (double)PANGO_SCALE);
        int ink = text_ink_begin(x, y, wide, all.height / (double)PANGO_SCALE, markup_size, rgba);
        text_bitmap_begin(&bitmap, &x, &y, wide, all.height / (double)PANGO_SCALE, 1, markup_size);
        if (bitmap.surface) {
            sync_optical_context(cr, 0);
            pango_layout_context_changed(l);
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
            excess += line_excess(it, line.height, markup_size, found.even);
            if (!n++) {
                int plain = plain_line(it, line.height, markup_size, found.even);
                baseline = origin = plain ? pixel(.952 * markup_size) : pixel(first);
                evenly = plain && pango_layout_get_spacing(l) > 0;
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
    PangoLayout *l = layout_markup(markup, 0, 0, align, spacing);
    text_width(l, maxw, 0, pango_layout_get_context(l) == optical_ctx && !n && !indent, 0);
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
ISIM_GUEST_ABI void isim_tl_size(void *t, double *w, double *h) {
    PangoRectangle log; pango_layout_get_extents((PangoLayout *)t, NULL, &log);
    *w = (double)log.width / PANGO_SCALE; *h = (double)log.height / PANGO_SCALE;
}
ISIM_GUEST_ABI int isim_tl_line_count(void *t) { return pango_layout_get_line_count((PangoLayout *)t); }
/* line i: its byte range, its logical rect (x y w h, layout coordinates) and baseline */
ISIM_GUEST_ABI void isim_tl_line(void *t, int i, int *start, int *len, double *r, double *baseline) {
    PangoLayoutIter *it = pango_layout_get_iter((PangoLayout *)t);
    for (int k = 0; k < i && pango_layout_iter_next_line(it); k++) {}
    PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
    PangoRectangle log; pango_layout_iter_get_line_extents(it, NULL, &log);
    int y0, y1; pango_layout_iter_get_line_yrange(it, &y0, &y1);
    *start = line->start_index; *len = line->length;
    r[0] = (double)log.x / PANGO_SCALE; r[1] = (double)y0 / PANGO_SCALE; r[2] = (double)log.width / PANGO_SCALE; r[3] = (double)(y1 - y0) / PANGO_SCALE;
    *baseline = (double)pango_layout_iter_get_baseline(it) / PANGO_SCALE;
    pango_layout_iter_free(it);
}
/* the rect of the character at a byte offset (its leading edge for an insertion point) */
ISIM_GUEST_ABI void isim_tl_index_rect(void *t, int byte, double *r) {
    PangoRectangle pos; pango_layout_index_to_pos((PangoLayout *)t, byte, &pos);
    r[0] = (double)pos.x / PANGO_SCALE; r[1] = (double)pos.y / PANGO_SCALE; r[2] = (double)pos.width / PANGO_SCALE; r[3] = (double)pos.height / PANGO_SCALE;
}
/* the byte offset of the character under a point; trailing: how far past it (in characters) the point is */
ISIM_GUEST_ABI int isim_tl_index_at(void *t, double x, double y, int *trailing) {
    int idx = 0, tr = 0;
    pango_layout_xy_to_index((PangoLayout *)t, (int)(x * PANGO_SCALE), (int)(y * PANGO_SCALE), &idx, &tr);
    if (trailing) *trailing = tr;
    return idx;
}
ISIM_GUEST_ABI void isim_tl_draw(void *t, double x, double y, const double *rgba) {
    PangoLayout *l = (PangoLayout *)t;
    if (!pctx) text_context(cr);
    PangoContext *context = pango_layout_get_context(l);
    if (context != optical_ctx) {
        pango_cairo_update_context(cr, context);
        pango_layout_context_changed(l);
    } else if (sync_optical_context(cr, 0)) {
        pango_layout_context_changed(l);
    }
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
    H(isim_gfx_fill_rounded), H(isim_gfx_stroke_rounded), H(isim_gfx_fill_ellipse), H(isim_gfx_push_group), H(isim_gfx_pop_group),
    H(isim_path_begin), H(isim_path_move), H(isim_path_line), H(isim_path_curve), H(isim_path_arc), H(isim_path_close),
    H(isim_path_rect), H(isim_path_corners), H(isim_gfx_corner_curve), H(isim_gfx_corner_room), H(isim_path_fill), H(isim_path_stroke), H(isim_path_set_line_style), H(isim_path_set_fill_rule), H(isim_path_gradient),
    H(isim_text_measure), H(isim_text_end_point), H(isim_text_draw), H(isim_text_measure_f), H(isim_text_end_point_f), H(isim_text_draw_f),
    H(isim_font_register), H(isim_font_register_listed), H(isim_font_app_face), H(isim_font_lookup), H(isim_font_has_char), H(isim_set_status_bar_style), H(isim_set_status_bar_hidden), H(isim_next_event), H(isim_text_input), H(isim_capture_buttons),
    H(isim_bundle_path), H(isim_post_wakeup), H(isim_open_url), H(isim_shell_present), H(isim_shell_request),
    H(isim_image_load), H(isim_image_load_data), H(isim_image_symbol), H(isim_image_symbol_variable), H(isim_image_draw), H(isim_image_is_template), H(isim_image_free), H(isim_image_draw_part), H(isim_image_pixel_size), H(isim_image_draw_symbol), H(isim_image_symbol_layers), H(isim_image_symbol_size), H(isim_image_draw_symbol_layered),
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
    H(isim_image_encode), H(isim_image_bytes_free), H(isim_text_measure_markup), H(isim_text_ink_markup), H(isim_tl_create), H(isim_tl_free), H(isim_tl_size), H(isim_tl_line_count), H(isim_tl_line), H(isim_tl_index_rect), H(isim_tl_index_at), H(isim_tl_draw), H(isim_tl_set_tabs), H(isim_text_draw_markup),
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
    H(isim_gfx_pop_group_filtered), H(isim_gfx_pop_group_shaded), H(isim_set_home_indicator_autohide), H(isim_set_deferred_system_edges), H(isim_gfx_glass_shapes), H(isim_gfx_glass_ground),
    H(isim_icu_version), H(isim_icu_collate), H(isim_icu_date_format), H(isim_icu_date_parse), H(isim_icu_date_pattern),
    H(isim_icu_date_symbols), H(isim_icu_cal_fields), H(isim_icu_cal_date), H(isim_icu_cal_add), H(isim_icu_cal_limit),
    H(isim_icu_week_data), H(isim_icu_tz_name), H(isim_icu_number_skeleton), H(isim_icu_number_format), H(isim_icu_number_parse),
    H(isim_icu_number_pattern), H(isim_icu_number_symbol), H(isim_icu_currency), H(isim_icu_relative), H(isim_icu_interval),
    H(isim_icu_list), H(isim_icu_plural), H(isim_icu_display_name), H(isim_icu_case), H(isim_icu_transliterate), H(isim_icu_weekend), H(isim_icu_codes),
};
const struct host_lib host_isim = { "/usr/lib/libisim_host.dylib", isim_table, sizeof isim_table / sizeof *isim_table, NULL };
