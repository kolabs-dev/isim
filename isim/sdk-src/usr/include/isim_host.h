#pragma once
/* isim private host bridge (libisim_host). Used by the isim UIKit implementation only. */
#include <_isim_cdefs.h>
#include <stddef.h>
#include <stdint.h>
__BEGIN_DECLS
struct isim_device { double width, height, scale, safe_top, safe_bottom, corner_radius; int has_island; char name[48];
                     double safe_left, safe_right; int orientation; };   /* orientation: UIInterfaceOrientation of the screen */
struct isim_event { int type, pad; double x, y, timestamp; int key, mods; char text[1024]; };
enum { ISIM_EV_NONE, ISIM_EV_TOUCH_DOWN, ISIM_EV_TOUCH_MOVE, ISIM_EV_TOUCH_UP, ISIM_EV_QUIT, ISIM_EV_KEY, ISIM_EV_TEXT, ISIM_EV_REDRAW, ISIM_EV_ID_DOWN, ISIM_EV_ID_UP, ISIM_EV_DUMP, ISIM_EV_TEXT_DOWN, ISIM_EV_TEXT_UP,
       ISIM_EV_BACKGROUND, ISIM_EV_FOREGROUND, ISIM_EV_SETTINGS, ISIM_EV_LAUNCH_ID, ISIM_EV_OPEN_URL,
       ISIM_EV_KEY_UP = 19 /* key released; for ISIM_EV_KEY / ISIM_EV_KEY_UP `pad` is the USB HID usage (0 if unknown) */
       , ISIM_EV_NOTIFICATION_RESPONSE = 20 /* text: request identifier (18 is shell-internal) */
       , ISIM_EV_DEVICE_ORIENTATION = 21 /* key: UIDeviceOrientation (the device was turned) */
       /* touch events: `pad` is the finger (0 first, 1 second: Option-drag / script pinch, rotate2, twofinger) */
       , ISIM_EV_HOVER = 40 /* pointer moved without touching (x, y); pad 1: the pointer left */
       , ISIM_EV_TEXT_EDITING = 41 /* IME composition: text = marked text, key = cursor (characters), mods = selected length */
       , ISIM_EV_VOICEOVER = 42 /* text: on|off|next|prev|activate|read (script `voiceover`) */
       , ISIM_EV_TEXT_SERVICE = 43 /* text: dictate:TEXT | dictate-fail | scribble:X Y TEXT | sms:TEXT (script `dictate`, `scribble`, `sms`) */
       , ISIM_EV_SCROLL = 44 /* UIEventTypeScroll at the pointer (x, y): text "DX DY" (points); pad 0 wheel, 1 trackpad; mods 3 ends it (script `scroll`) */
       , ISIM_EV_SYSTEM = 50 /* text: a system message from the shell ("bgtask ID", "discard-scenes", ...; shell_system.inc) */ };
void isim_device_metrics(struct isim_device *out);
void isim_set_phone_compatibility_mode(void);         /* iPhone-only app on an iPad: use the compatibility canvas */
int isim_os_version(void);                            /* the iOS version isim emulates (--os): major*10000 + minor*100 + patch */
void isim_gfx_glass(double x, double y, double w, double h, double r, const double *tint, int flags);   /* Liquid Glass; flags 1 dark, 2 clear, 4 no shadow, 8 pressed */
/* several glass shapes (5 doubles each: x y w h corner) that merge when closer than `spacing`; tints 4 each or NULL,
   pressed per shape or NULL (UIGlassContainerEffect); flags 32: each is instead the pill of a selected tab on the glass that is there,
   `spacing` 0 to 1 how much of it */
void isim_gfx_glass_shapes(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags);
/* a view's own glass over a box, for ink and thin fills on it: beyond is how far nx by ny parts of it lie outside of 0...1 (b, g, r) */
void isim_gfx_glass_ground(double x, double y, double w, double h, int dark, const float *beyond, int nx, int ny);
int isim_set_orientation(int interfaceOrientation);   /* the screen takes this UIInterfaceOrientation; 1 if it changed */
int isim_device_orientation(void);                    /* current UIDeviceOrientation */
int isim_device_fold_state(void);                     /* 0 not foldable, 1 folded (or letterboxed on the inner display), 2 unfolded */
double isim_device_hinge_angle(void);                /* the hinge in degrees (0 closed, 180 flat), -1 on a device that does not fold */
int isim_display_open(const char *title);
void isim_frame_begin(void);
void isim_frame_end(void);
double isim_time(void);
void isim_gfx_save(void);
void isim_gfx_restore(void);
void isim_gfx_translate(double x, double y);
void isim_gfx_scale(double sx, double sy);
void isim_gfx_clip_rounded(double x, double y, double w, double h, double r);
void isim_gfx_fill_rounded(double x, double y, double w, double h, double r, const double *rgba);
void isim_gfx_stroke_rounded(double x, double y, double w, double h, double r, double lw, const double *rgba);
void isim_gfx_fill_ellipse(double x, double y, double w, double h, const double *rgba);
void isim_gfx_rotate(double radians);
void isim_gfx_concat(double a, double b, double c, double d, double tx, double ty);
void isim_gfx_clip_path(void);
double isim_gfx_get_alpha(void);
/* blurs what is drawn under the rounded rect by `radius` points (materials / UIVisualEffectView) */
void isim_gfx_backdrop_blur(double x, double y, double w, double h, double corner, double radius);
/* The filter holds the luminance multiplier, offset and chroma multiplier. */
void isim_gfx_backdrop_material(double x, double y, double w, double h, double r, double radius, const double *filter);
/* the selected tab's pill on a bar's glass; part 0..1: how much of it is there */
/* An iOS 26 system material (host.c). 0: the backdrop cannot be read (a PDF page) and nothing was drawn. */
int isim_gfx_backdrop_tone(double x, double y, double w, double h, double r, double sigma, const double *tone);
int isim_gfx_backdrop_tones(double x, double y, double w, double h, double r, double sigma, const double *tone, double share, const double *more);   /* more: sigma, tone */
/* Floating sheet, including the origin in device pixels of an offscreen redraw. */
int isim_gfx_sheet_material(double x, double y, double w, double h, double sigma, const double *tone, int origin_x, int origin_y);
void isim_gfx_push_group(void);
void isim_gfx_pop_group(double alpha);
void isim_gfx_pop_group_masked(double alpha);   /* after push_group (content) + push_group (mask): content through the mask's alpha */
void isim_gfx_set_blend(int mode);   /* until restore: 0 over, 1 add, 2 difference, 3 multiply, 4 screen, 5 replace,
                                        6 take away but never past black (fills and groups only) */
void isim_path_begin(void);
void isim_path_move(double x, double y);
void isim_path_line(double x, double y);
void isim_path_curve(double x1, double y1, double x2, double y2, double x, double y);
void isim_path_arc(double cx, double cy, double r, double a0, double a1, int clockwise);
void isim_path_close(void);
void isim_path_rect(double x, double y, double w, double h, double r);
/* rounded rect with a radius per corner (top-left, top-right, bottom-left, bottom-right) */
void isim_path_corners(double x, double y, double w, double h, const double *radii);
/* rounded-rect corners from now on: 1 continuous (the default), 0 circular, 2 a glass panel's, -1 unchanged; returns the previous */
int isim_gfx_corner_curve(int continuous);
/* the most room the sides of a shape give its upper and lower continuous corners from now on (0: half the shape) */
void isim_gfx_corner_room(double upper, double lower);
void isim_path_fill(const double *rgba);
void isim_path_stroke(double lw, const double *rgba);
/* stroke style of the graphics state: cap 0 butt 1 round 2 square; join 0 miter 1 round 2 bevel; dash lengths (ndash 0 = solid) */
void isim_path_set_line_style(int cap, int join, double miter, const double *_Nullable dash, int ndash, double phase);
/* fill rule of the graphics state for fills and clips: 0 nonzero winding, 1 even-odd */
void isim_path_set_fill_rule(int even_odd);
/* gradient paint of the current path (kept): mode 0 fill, 1 stroke (width lw), 2 paint the clip area.
   kind 0 linear (geom x0 y0 x1 y1), 1 radial (cx0 cy0 r0 cx1 cy1 r1), 2 conic (cx cy startAngle endAngle, radians, y-down).
   n stops: locs[n], rgba[4n]; extend 0 none 1 pad 2 repeat 3 reflect; matrix: optional gradient -> user space [a b c d tx ty] */
void isim_path_gradient(int mode, int kind, const double *geom, int n, const double *locs, const double *rgba, int extend, double lw, const double *_Nullable matrix);
void isim_text_measure(const char *utf8, double size, double weight, int mono, double maxw, int lines, double *w, double *h);
void isim_text_end_point(const char *utf8, double size, double weight, int mono, double maxw, double *x, double *y);
void isim_text_draw_box(const char *text, const double box[4], double size, double weight,
                        int style, int align, int lines, const double *rgba);
void isim_text_draw(const char *utf8, double x, double y, double w, double size, double weight, int mono, int align, int lines, const double *rgba);
/* text with a font family (NULL = system font); fonts registered by the app or installed on the host.
   mono is a style mask: ISIM_TEXT_MONO, ISIM_TEXT_ITALIC, ISIM_TEXT_TABULAR (monospaced digits); 0 / 1 as before */
enum { ISIM_TEXT_MONO = 1, ISIM_TEXT_ITALIC = 2, ISIM_TEXT_TABULAR = 4 };
void isim_text_measure_f(const char *utf8, const char *family, double size, double weight, int mono, double maxw, int lines, double *w, double *h);
void isim_text_end_point_f(const char *utf8, const char *family, double size, double weight, int mono, double maxw, double *x, double *y);
void isim_text_draw_f(const char *utf8, const char *family, double x, double y, double w, double size, double weight, int mono, int align, int lines, const double *rgba);
unsigned isim_font_generation(void);   /* changes after each successful registration, including unlisted fonts */
int isim_font_register(const char *path);
int isim_font_register_listed(const char *path, int listed);   /* listed 0: usable by name, not listed as the app's */
int isim_font_app_face(int i, char *family, int famlen, char *ps, int pslen);   /* registered app fonts, in order */
int isim_font_lookup(const char *name, char *family, int famlen, double *weight, int *italic);
int isim_font_has_char(const char *family, unsigned codepoint);
void isim_set_status_bar_style(int dark_content);
void isim_set_status_bar_hidden(int hidden);
void isim_set_home_indicator_autohide(int hide);      /* the home indicator fades 2 s after the last touch */
void isim_set_deferred_system_edges(int edges);       /* UIRectEdge bits: the system gesture from those edges needs a second swipe */
int isim_next_event(struct isim_event *ev, double timeout);
void isim_text_input(int on);
const char *isim_bundle_path(void);
void isim_post_wakeup(void);          /* any thread: wake the UI loop */
int isim_open_url(const char *url);
/* shell (isim boot): is this app running under the shell; requests to it */
int isim_shell_present(void);
enum { ISIM_SHELL_LAUNCH = 3, ISIM_SHELL_SETTINGS = 4, ISIM_SHELL_HOME = 5, ISIM_SHELL_TERMINATE_OTHERS = 6, ISIM_SHELL_TERMINATE_APP = 7, ISIM_SHELL_ICON = 8,
       ISIM_SHELL_RESTART_SYSTEM = 9 /* e.g. after a language change: quit apps, relaunch the home screen and the sender */,
       ISIM_SHELL_NOTIFY = 10 /* banner from a background app: a = identifier "\x1f" icon path, b = title, c = body */,
       ISIM_SHELL_SYSTEM = 40 /* system integration: a = verb, b/c = arguments (see runtime/shell_system.inc) */ };
void isim_shell_request(int type, const char *a, const char *b, const char *c);
/* images (handles > 0). Sizes: pixels for files/data; per 1pt of font size for symbols. */
int isim_image_load(const char *path, double *w, double *h);
int isim_image_load_data(const void *data, unsigned long len, double *w, double *h);
int isim_image_symbol(const char *name, double *w, double *h);
int isim_image_symbol_variable(const char *name, double value, double *w, double *h);
void isim_image_draw(int handle, double x, double y, double w, double h, const double *tint_rgba, double alpha);
/* symbols: draw with a UIImageSymbolWeight (0 unspecified, 1 ultraLight ... 9 black) */
void isim_image_draw_symbol(int handle, double x, double y, double w, double h, const double *tint_rgba, double alpha, int weight);
/* Symbol rendering modes: one to three groups. Foreground first. Layered takes 8 doubles, palette takes 12. */
int isim_image_symbol_layers(int handle);
/* a symbol's image on iOS: width, height and baseline above the bottom, in points; scale 1 small, 2 medium, 3 large.
   For the legacy design use scale 0 and pass the already scaled point size. Returns 0 if unknown. */
int isim_image_symbol_size(int handle, double pt, int weight, int scale, double size[3]);
void isim_image_draw_symbol_layered(int handle, double x, double y, double w, double h, const double *rgba2, double alpha, int weight);
void isim_image_draw_symbol_palette(int hd, double x, double y, double w, double h, const double *rgba3, double alpha, int weight);
int isim_image_is_template(int handle);
void isim_image_free(int handle);
void isim_image_draw_part(int handle, double sx, double sy, double sw, double sh, double x, double y, double w, double h,
                          int nearest, const double *blend_rgba, double blend_factor, double alpha);
void isim_image_pixel_size(int handle, double *w, double *h);
/* offscreen drawing: begin pushes an image surface (w x h points at scale) as the drawing target; snapshot copies
   it into a new image handle; end pops it. encode: fmt 0 PNG, 1 JPEG, 3 HEIC (0 bytes without ffmpeg's libx265); returns the length, *out freed with bytes_free */
int isim_gfx_offscreen_begin(double w, double h, double scale, int opaque);
int isim_gfx_offscreen_snapshot(void);
void isim_gfx_offscreen_end(void);
int isim_gfx_offscreen_depth(void);
long isim_image_encode(int handle, int fmt, double quality, unsigned char *_Nullable *_Nonnull out);
void isim_image_bytes_free(unsigned char *_Nullable bytes);
/* HEIF (host_heif.c): whether HEIC can be written (ffmpeg with libx265); decode gives straight RGBA (free with free) */
int isim_heif_can_encode(void);
long isim_heif_encode_bgra(const unsigned char *bgra, int w, int h, int stride, double quality, unsigned char *_Nullable *_Nonnull out);
int isim_heif_decode(const void *data, long len, int *w, int *h, unsigned char *_Nullable *_Nonnull rgba);
/* attributed text as Pango markup (<span font_family= size= weight= foreground= ...>); align 0 left 1 center 2 right */
void isim_text_measure_markup(const char *markup, double maxw, int lines, int align, double spacing, double *w, double *h);
/* how far the glyphs' ink reaches above the layout's top and below its bottom (0 when it stays inside) */
void isim_text_ink_markup(const char *markup, double maxw, int lines, int align, double spacing, double *above, double *below);
void isim_text_draw_markup(const char *markup, double x, double y, double w, int lines, int align, double spacing, const double *rgba);
/* text layouts kept for queries (TextKit): byte offsets into the layout's UTF-8 text */
void *isim_tl_create(const char *markup, double maxw, int align, double spacing, double indent, int n, const int *bytes, const double *boxes);
void isim_tl_free(void *t);
void isim_tl_size(void *t, double *w, double *h);
int isim_tl_line_count(void *t);
void isim_tl_line(void *t, int i, int *start, int *len, double *rect, double *baseline);
/* Resolved direction and visual spans of first..last (inclusive byte offsets).
   Return the total pair count and write up to cap pairs. cap 0 asks only for direction. */
int isim_tl_ranges(void *t, int i, int first, int last, int *rtl, double *x, int cap);
/* Negative tracking: return one connected span or -1 for the per-cell fallback. */
int isim_tl_tight_range(void *t, int i, int first, int last, int *rtl, double *x);
void isim_tl_index_rect(void *t, int byte, double *rect);
int isim_tl_index_at(void *t, double x, double y, int *trailing);
void isim_tl_draw(void *t, double x, double y, const double *rgba);
void isim_tl_set_tabs(void *t, int n, const double *pos, const int *align);
/* audio: PCM buffers (float, interleaved) played as mixed voices. Voice handles are longs (> 0). */
int isim_audio_available(void);
int isim_audio_buffer_create(const float *pcm, long frames, int channels, double rate);
void isim_audio_buffer_release(int buffer);
long isim_audio_play(int buffer, double volume, int loops);      /* loops: 0 once, n extra times, -1 forever */
void isim_audio_stop(long voice);
void isim_audio_pause(long voice, int paused);
void isim_audio_set_volume(long voice, double volume);
int isim_audio_is_playing(long voice);
double isim_audio_position(long voice);
void isim_audio_seek(long voice, double seconds);
void isim_audio_suspend(int suspended);
int isim_audio_active(void);        /* voices and streams playing (not paused) in this process: 0 without an audio device */
/* decodes a compressed audio file (AAC/ALAC m4a, MP3, FLAC, ...) to interleaved float PCM with the host's
   ffmpeg or gst-launch-1.0 (48 kHz stereo); returns 0 if it cannot. Free the samples with isim_audio_free. */
int isim_audio_decode_file(const char *path, float *_Nullable *_Nonnull out, long *frames, int *channels, double *rate);
void isim_audio_free(float *_Nullable pcm);
/* networking (host libcurl, dlopen'd): HTTP(S) transfers read with blocking calls from a background thread.
   Errors are NSURLError codes (< 0). isim_http_start returns NULL when the host has no libcurl. */
struct isim_http;
struct isim_http *_Nullable isim_http_start(const char *method, const char *url, const char *_Nullable headers, const void *_Nullable body, long body_len,
                                            double timeout, double resource_timeout, int flags);   /* flags: 1 = do not follow redirects, 2 = accept any certificate */
/* with TLS options: pinned_key ("sha256//<base64>") is the only server key accepted; client_pem: the client certificate
   chain and private key (PEM), offered when the server asks */
struct isim_http *_Nullable isim_http_start_tls(const char *method, const char *url, const char *_Nullable headers, const void *_Nullable body,
                                                long body_len, double timeout, double resource_timeout, int flags, const char *_Nullable pinned_key,
                                                const void *_Nullable client_pem, long client_pem_len);
int isim_http_response(struct isim_http *h, long *status, char *_Nullable *_Nonnull url, char *_Nullable *_Nonnull headers);
long isim_http_read(struct isim_http *h, void *buf, long cap);
const char *isim_http_error_message(struct isim_http *h);
void isim_http_cancel(struct isim_http *h);
void isim_http_close(struct isim_http *_Nullable h);
/* after the body: timings in seconds (t[7]: total, lookup, connect, TLS, request sent, first byte, redirects; -1 unknown),
   ints[4]: HTTP version, new connections (0 = reused), remote port, local port; remote and local IP */
void isim_http_metrics(struct isim_http *h, double *t, long *ints, char *remote, int rlen, char *local, int llen);
struct isim_ws;
struct isim_ws *_Nullable isim_ws_open(const char *url, const char *_Nullable headers, double timeout, int *err);
/* isim_ws_open, and *response gets the server's response head (malloc'd; free it) when one arrived, also on failure */
struct isim_ws *_Nullable isim_ws_open_ex(const char *url, const char *_Nullable headers, double timeout, int *err,
                                         char *_Nullable *_Nullable response);
int isim_ws_send(struct isim_ws *w, int kind, const void *_Nullable data, long len);    /* kind: 1 text, 2 binary, 8 close, 9 ping */
int isim_ws_recv(struct isim_ws *w, int *kind, unsigned char *_Nullable *_Nonnull data, long *len);
void isim_ws_close(struct isim_ws *_Nullable w);
int isim_net_path(int *_Nullable flags);   /* 1 = connected; flags: 1 Wi-Fi, 2 wired, 4 IPv4, 8 IPv6, 16 other (VPN) */
/* file attributes (NSFileManager): account names (group 0 user, 1 group; 1 if found), ids by name (-1 if none),
   and a file system's size, free size (available to the user), nodes and free nodes in out[0..3] (0 or -errno) */
int isim_account_name(int group, unsigned id, char *buf, int n);
long isim_account_id(int group, const char *name);
int isim_fs_stats(const char *path, unsigned long long *out);
/* crypto for isim's CryptoKit (host OpenSSL libcrypto). Return 1 on success, 0 on failure.
   aead alg: 0 AES-GCM, 1 ChaCha20-Poly1305 (16-byte tag; -1 if libcrypto is missing). EC curve: 256, 384 or 521
   (n = 32, 48, 66 bytes: private scalar n, public X9.63 1+2n uncompressed or 1+n compressed, ECDSA signature r||s 2n).
   25519 kind: 0 X25519, 1 Ed25519 (32-byte keys, 64-byte signatures). */
int isim_crypto_available(void);
int isim_crypto_aead(int alg, int encrypt, const void *key, size_t keylen, const void *nonce, size_t noncelen,
                     const void *_Nullable aad, size_t aadlen, const void *_Nullable in, size_t inlen, void *_Nullable out, void *tag);
int isim_crypto_ec_generate(int curve, uint8_t *priv);
int isim_crypto_ec_public(int curve, const uint8_t *priv, uint8_t *pub);
int isim_crypto_ec_import_public(int curve, const uint8_t *pub, size_t len, uint8_t *uncompressed);
int isim_crypto_ec_compress(int curve, const uint8_t *pub, size_t len, uint8_t *compressed);
int isim_crypto_ec_sign(int curve, const uint8_t *priv, const uint8_t *digest, size_t dlen, uint8_t *sig);
int isim_crypto_ec_verify(int curve, const uint8_t *pub, size_t publen, const uint8_t *digest, size_t dlen, const uint8_t *sig);
int isim_crypto_ec_ecdh(int curve, const uint8_t *priv, const uint8_t *pub, size_t publen, uint8_t *shared);
int isim_crypto_25519_public(int kind, const uint8_t *priv, uint8_t *pub);
int isim_crypto_25519_check_public(int kind, const uint8_t *pub);
int isim_crypto_x25519(const uint8_t *priv, const uint8_t *pub, uint8_t *shared);
int isim_crypto_ed25519_sign(const uint8_t *priv, const void *_Nullable msg, size_t len, uint8_t *sig);
int isim_crypto_ed25519_verify(const uint8_t *pub, const void *_Nullable msg, size_t len, const uint8_t *sig);
/* public-key infrastructure for isim's Security module (host_pki.c, host OpenSSL). Return 1 on success, 0 on failure
   (isim_pki_error: why). Key type 0 RSA, 1 EC. Keys in Apple's external representation: RSA PKCS#1 DER; EC X9.63
   04|X|Y (public) / 04|X|Y|D (private). Sizes are in/out: capacity in, length out.
   sign/verify alg: digest (0 none, 1 SHA-1, 2 SHA-224, 3 SHA-256, 4 SHA-384, 5 SHA-512) | 16 if the data is a message
   | scheme << 8 (0 RSA PKCS#1 v1.5, 1 RSA PSS, 2 ECDSA DER signature, 3 ECDSA r||s, 4 RSA raw).
   encrypt/decrypt alg (RSA): 0 PKCS#1 v1.5, 1 raw, 2..6 OAEP SHA-1/224/256/384/512. */
int isim_pki_available(void);
const char *isim_pki_error(void);
int isim_pki_generate(int type, int bits, uint8_t *_Nullable out, size_t *outlen);
int isim_pki_public(int type, const uint8_t *priv, size_t len, uint8_t *_Nullable out, size_t *outlen);
int isim_pki_key_der(int type, const uint8_t *priv, size_t len, uint8_t *_Nullable out, size_t *outlen);   /* PKCS#1 / SEC1 DER */
int isim_pki_key_bits(int type, const uint8_t *key, size_t len, int isPrivate);
int isim_pki_sign(int type, const uint8_t *priv, size_t len, int alg, const uint8_t *_Nullable data, size_t dlen, uint8_t *sig, size_t *siglen);
int isim_pki_verify(int type, const uint8_t *pub, size_t len, int alg, const uint8_t *_Nullable data, size_t dlen, const uint8_t *sig, size_t siglen);
int isim_pki_encrypt(const uint8_t *pub, size_t len, int alg, const uint8_t *_Nullable in, size_t inlen, uint8_t *out, size_t *outlen);
int isim_pki_decrypt(const uint8_t *priv, size_t len, int alg, const uint8_t *in, size_t inlen, uint8_t *out, size_t *outlen);
int isim_pki_ecdh(const uint8_t *priv, size_t len, const uint8_t *pub, size_t publen, uint8_t *out, size_t *outlen);
/* certificate description as JSON (see host_pki.c) */
int isim_pki_cert_parse(const uint8_t *der, size_t len, char *json, size_t cap);
/* chain verification: DER certificates (leaf first) and anchors, each concatenated with their sizes in lens */
int isim_pki_trust(const uint8_t *certs, const size_t *lens, int ncerts, const uint8_t *_Nullable anchors, const size_t *_Nullable alens, int nanchors,
                   int useSystemAnchors, int sslServer, const char *_Nullable hostname, double when, char *err, size_t errcap, int *chainlen);
/* the same with Apple's trust rules: flags bit 0 SSL server rules (key sizes, SHA-1, SAN, EKU, lifetime, Certificate
   Transparency), bit 1 OCSP revocation, bit 2 require a positive revocation answer, bit 3 network fetch allowed; ocsp: a
   stapled OCSP response for the leaf; scts: SCTs given besides the embedded ones; *status: Apple's OSStatus of a rule */
int isim_pki_trust_ex(const uint8_t *certs, const size_t *lens, int ncerts, const uint8_t *_Nullable anchors, const size_t *_Nullable alens, int nanchors,
                      int useSystemAnchors, int sslServer, const char *_Nullable hostname, double when, int flags, const uint8_t *_Nullable ocsp,
                      size_t ocsplen, int scts, char *err, size_t errcap, int *chainlen, int *status);
/* PKCS#12: private key (+ type) and certificates (identity certificate first); ncerts -1 if not PKCS#12 */
int isim_pki_pkcs12(const uint8_t *data, size_t len, const char *_Nullable password, uint8_t *key, size_t *keylen, int *keytype,
                    uint8_t *certs, size_t certscap, size_t *certlens, int *ncerts);
/* media (host_media.c): video/audio files and http(s) URLs through the host's ffprobe/ffmpeg */
struct isim_media_info { double duration, width, height, fps; int has_video, has_audio; };
int isim_media_probe(const char *url, struct isim_media_info *info);            /* 0: unreadable / no ffprobe */
/* HTML parsed by the host's libxml2, flattened into records ('S' element start with attributes, 'E' end, 'T' text;
   \x1e between records, \x1f between fields): the stream's length (written up to cap), -1 without libxml2 */
long isim_html_flatten(const char *html, long len, const char *_Nullable encoding, char *out, long cap);
/* Office documents (host_office.c): Word, Excel, PowerPoint or OpenDocument src converted to outdir/<name>.pdf by the
   host's LibreOffice; 1 and the PDF's path in out, 0 without LibreOffice or when it fails (slow: not on the main thread) */
int isim_office_to_pdf(const char *src, const char *outdir, char *out, int cap);
/* XML parsed by the host's libxml2 SAX parser (host_xml.c), its callbacks recorded for NSXMLParser to replay ('D' / 'd'
   document, 'S' / 'E' elements, 'T' text, 'A' CDATA, 'C' comment, 'P' instruction, DTD declarations, 'X' the first
   error; line and column first; \x1e between records, \x1f between fields). flags 1: resolve external entities.
   The stream's length (written up to cap), -1 without libxml2 */
long isim_xml_sax(const char *xml, long len, int flags, char *out, long cap);
/* playback session from `start` seconds: video frames (if want_video) and the soundtrack to the mixer (if want_audio) */
int isim_media_open(const char *url, double start, double width, double height, double fps, int want_video, int want_audio, double volume);
/* the same at a playback rate: the soundtrack is time-stretched (pitch kept) */
int isim_media_open_rate(const char *url, double start, double width, double height, double fps, int want_video, int want_audio, double volume, double rate);
/* with the audio stream `audio_index` (0-based among audio streams; < 0: the default one) as the soundtrack */
int isim_media_open_tracks(const char *url, double start, double width, double height, double fps, int want_video, int want_audio,
                           double volume, double rate, int audio_index);
/* the shown frame's BGRA pixels (size in *w, *h; copied when dst holds w*h*4 bytes); 0 before the first frame */
int isim_media_frame_pixels(int h, void *_Nullable dst, long cap, int *_Nullable w, int *_Nullable hh, double *_Nullable pts);
/* the streams (ffprobe compact lines) / a subtitle stream as WebVTT; free *out with isim_media_free */
int isim_media_streams(const char *url, char *_Nullable *_Nonnull out, long *len);
int isim_media_subtitles(const char *url, int sub_index, char *_Nullable *_Nonnull out, long *len);
/* UI thread: image handle of the frame for time t (0 before the first frame); eof once all frames were shown */
int isim_media_video_frame(int media, double t, int *eof, double *pts);
void isim_media_set_audio(int media, int paused, double volume);
void isim_media_close(int media);
int isim_media_thumbnail_png(const char *url, double t, double max_side, void *_Nullable *_Nonnull out, long *len);
int isim_media_transcode(const char *in, const char *out);
void isim_media_free(void *_Nullable p);
/* text to speech with espeak-ng/espeak: mono float PCM (free with isim_media_free); 0 if no TTS on the host */
int isim_tts_synthesize(const char *text, const char *voice, double wpm, double pitch, float *_Nullable *_Nonnull out, long *frames, double *rate);
/* braille over the host's liblouis (Accessibility's AXBrailleTranslator, issue #426): the tables (one line each: file,
   language, display name, dots, contraction, grade, direction, region, system; tab-separated) and translation to / from Unicode braille
   with the input index of each output character; free the results with isim_media_free */
int isim_braille_available(void);
char *_Nullable isim_braille_tables(void);
char *_Nullable isim_braille_translate(const char *table, const char *text, int back, int *_Nullable *_Nullable positions, int *_Nullable count);
/* PC/SC card readers over the host's pcsclite, with ISIM_PCSC=1 (CryptoTokenKit, issue #745): the readers (one line each:
   name, state empty|present|mute, ATR hex, event count; tab-separated; NULL without PC/SC), a session (connect and
   begin a transaction: the card handle, 0 when it failed), one APDU (the response's length, -1 on an error) and the end */
char *_Nullable isim_pcsc_readers(void);
int64_t isim_pcsc_begin(const char *reader, int protocols, int *_Nullable protocol);
int isim_pcsc_transmit(int64_t handle, int protocol, const uint8_t *apdu, int len, uint8_t *out, int cap);
void isim_pcsc_end(int64_t handle, int reset);
/* speech with events through the host's libespeak-ng (host_tts.c): kind 1 word, 2 sentence, 3 SSML mark, 5 end,
   7 phoneme; text positions in characters of the input text; 0 when libespeak-ng is unavailable */
struct isim_tts_event { int kind, text_pos, text_len; long frame; char name[64]; };
int isim_tts_available(void);
int isim_tts_render(const char *text, int ssml, const char *voice, double wpm, double pitch, double volume, float *_Nullable *_Nonnull out,
                    long *frames, double *rate, struct isim_tts_event *_Nullable *_Nonnull events, int *nevents);
/* audio input (ISIM_AUDIO_INPUT=file|mic): 48 kHz stereo float, paced in real time. start returns 2 mic, 1 file, 0 silence */
int isim_audio_input_start(void);
long isim_audio_input_read(float *out, long max_frames);
void isim_audio_input_stop(void);
/* Core Animation (host_ca.c): perspective warp of a raster image onto a quad (tl, tr, br, bl in user space);
   pop a group as a blurred, tinted, offset drop shadow of its alpha */
void isim_image_draw_quad(int handle, const double *quad, double alpha);
void isim_gfx_pop_group_shadow(const double *rgba, double radius, double dx, double dy);
/* the same with a group that reaches as far past the clip as the shadow does; both calls take the same radius and offset */
void isim_gfx_push_shadow_group(double radius, double dx, double dy);
void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
int isim_gfx_screen_snapshot(double x, double y, double w, double h);   /* what is on the target under the rect (the last frame) */
void isim_gfx_pop_group_tinted(const double *rgba, double alpha);       /* group painted with its pixels multiplied by rgba */
/* group painted through SwiftUI-style effects (colour matrix, blur, drop shadow of its alpha, blend mode; layout of
   the 32 values in host_ca.c), limited to the rect (user space) and what blur/shadow need around it */
void isim_gfx_pop_group_filtered(const double *v, double alpha, double x, double y, double w, double h);
/* a pixel shader over the group (SwiftUI's shader effects): fn gets the premultiplied ARGB pixels of the rect (user
 * space) widened by margin points, clipped to the surface; x0, y0: the user-space offset of the first pixel's corner
 * from the rect's origin; scale: pixels per point. Then the group is painted with alpha. */
void isim_gfx_pop_group_shaded(void (*_Nonnull fn)(void *_Nullable ctx, uint32_t *_Nonnull px, int w, int h, int stride, double x0, double y0, double scale),
                               void *_Nullable ctx, double margin, double alpha, double x, double y, double w, double h);
/* remote-control commands queued by the `remote NAME` script command */
int isim_remote_command_poll(char *buf, int len);
/* AVAudioSession events queued by the `audio` script command ("interrupt begin", "interrupt end resume", "route headphones") */
int isim_audio_session_poll(char *buf, int len);
/* audio streams (AudioQueue output): 48 kHz interleaved stereo float drained by the mixer in real time. open returns 0
   when there is no audio device (headless); write returns how many frames fit (0 = full, try later) */
int isim_audio_stream_open(double volume);
long isim_audio_stream_write(int stream, const float *pcm, long frames);
void isim_audio_stream_control(int stream, int paused, double volume);
void isim_audio_stream_close(int stream);
/* audio codecs through the host's libavcodec (host_codec.c): encode "aac" (AAC-LC) from interleaved float PCM; decode
   "aac", "mp3float", ... to interleaved float. open returns NULL when unavailable. send_pcm with 0 frames and
   send_packet with size 0 end the stream; receive returns the size/frames, 0 when more input is needed, -1 at the end */
/* the device volume (0...1, isim's own; the host's volume never changes): what every app of the device plays at */
double isim_device_volume(void);
void isim_device_volume_set(double volume, int save);
/* AVKit (issue #382): while on, the volume buttons send "capturebutton volumeup|volumedown press" events instead */
void isim_capture_buttons(int on);
/* queues a remote command for this app's MPRemoteCommandCenter (as the `remote` script command does) */
void isim_media_remote_post(const char *cmd);
struct isim_acodec;
struct isim_acodec *_Nullable isim_acodec_open(int encode, const char *name, double rate, int channels, long bitrate);
int isim_acodec_frame_size(struct isim_acodec *_Nullable codec);
int isim_acodec_send_pcm(struct isim_acodec *_Nullable codec, const float *_Nullable pcm, int frames);
int isim_acodec_receive_packet(struct isim_acodec *_Nullable codec, unsigned char *out, int cap);
int isim_acodec_send_packet(struct isim_acodec *_Nullable codec, const unsigned char *_Nullable data, int size);
int isim_acodec_receive_pcm(struct isim_acodec *_Nullable codec, float *out, int cap, int *_Nullable channels, double *_Nullable rate);
void isim_acodec_close(struct isim_acodec *_Nullable codec);
/* video decoding (H.264 "h264", HEVC "hevc"): Annex-B access units in, BGRA frames out in presentation order */
struct isim_vcodec;
struct isim_vcodec *_Nullable isim_vcodec_open(const char *name);
int isim_vcodec_send(struct isim_vcodec *_Nullable codec, const unsigned char *_Nullable data, int size);
int isim_vcodec_receive(struct isim_vcodec *_Nullable codec, int *_Nullable width, int *_Nullable height);
void isim_vcodec_frame_bgra(struct isim_vcodec *_Nullable codec, unsigned char *out);
void isim_vcodec_flush(struct isim_vcodec *_Nullable codec);
void isim_vcodec_close(struct isim_vcodec *_Nullable codec);
/* video encoding (libx264 "h264", libx265 "hevc"): BGRA frames in (pts: frame numbers), Annex-B access units out with
   the parameter sets on key frames */
struct isim_venc;
struct isim_venc *_Nullable isim_venc_open(const char *codec, int width, int height, double fps, long bitrate, int gop,
                                           const char *_Nullable profile, int realtime);
int isim_venc_send_bgra(struct isim_venc *_Nullable encoder, const unsigned char *_Nullable bgra, long long pts, int key);
int isim_venc_receive(struct isim_venc *_Nullable encoder, unsigned char *out, int cap, long long *_Nullable pts,
                      long long *_Nullable dts, int *_Nullable key);
void isim_venc_close(struct isim_venc *_Nullable encoder);
/* stereo balance of a playing voice: -1 left .. 1 right */
void isim_audio_set_pan(long voice, double pan);
/* copies pixels of an image as premultiplied BGRA (rows packed, w*4 bytes) */
int isim_image_read_bgra(int handle, int x, int y, int w, int h, unsigned char *out);
/* simulated camera (host_capture.c): ISIM_CAMERA=<image|video file> or webcam[:/dev/videoN]. source kind: 0 none,
   1 image, 2 video, 3 webcam. frame copies the newest BGRA frame newer than seq (waiting up to timeout s) and returns
   its sequence number, 0 if none; preview (UI thread) returns an image handle of the newest frame */
int isim_camera_source(char *_Nullable desc, int len);
int isim_camera_open(int max_side, double fps, int *w, int *h);
long isim_camera_frame(int camera, unsigned char *_Nullable out, long seq, double timeout);
int isim_camera_preview(int camera);
void isim_camera_close(int camera);
/* digital zoom (centre crop, >= 1) and brightness gain applied to the frames that follow */
void isim_camera_set_effects(int camera, double zoom, double gain);
/* position 0: the back camera (ISIM_CAMERA); 1: the front camera (ISIM_CAMERA_FRONT when set, else ISIM_CAMERA) */
int isim_camera_source_at(int position, char *_Nullable desc, int len);
int isim_camera_open_at(int position, int max_side, double fps, int *w, int *h);
/* runs ffmpeg with args (no shell); progress in seconds of output; *cancel != 0 stops it. 0 ok, -1 no ffmpeg, -2 cancelled */
int isim_ffmpeg_run(const char *_Nullable const *_Nonnull args, int nargs, double *_Nullable progress, volatile int *_Nullable cancel, char *_Nullable err, long errlen);
/* Metal on the CPU (frameworks/Metal): compiles a .metal file to a guest dylib with isim's MSL compiler (bin/mslc.py);
 * flags are its options (-I dir, -DNAME=VALUE); 0 on success, else -1 with the messages in err */
int isim_metal_compile(const char *_Nonnull source, const char *_Nonnull out, const char *_Nullable const *_Nullable flags, int nflags, char *_Nullable err, long errlen);
/* decoded media streams: kind 0 video (BGRA w x h at rate fps; rate < 0: the source's own frames), 1 audio (float32
   interleaved at rate Hz, channels) */
int isim_media_reader_open(const char *url, int kind, double start, double duration, int w, int h, double rate, int channels);
long isim_media_reader_read(int reader, void *buf, long n);
void isim_media_reader_close(int reader);
/* Vision backends: available kind 1 barcodes (libzbar), 2 text (tesseract), 3 faces (none). Results are malloc'd
   text (free with isim_media_free), NULL when the backend is missing */
int isim_vision_available(int kind);
char *_Nullable isim_vision_barcodes(const unsigned char *bgra, int w, int h, int stride);
/* extended: also Aztec, Data Matrix and Micro QR through zxing-cpp's ZXingReader (isim_vision_available(3)) */
char *_Nullable isim_vision_barcodes_ex(const unsigned char *bgra, int w, int h, int stride, int extended);
char *_Nullable isim_vision_text(const unsigned char *bgra, int w, int h, int stride, const char *_Nullable langs);
char *_Nullable isim_vision_text_languages(void);
/* llama.cpp's llama-server for a GGUF model, started once: its OpenAI-compatible base URL in out; 0 if it cannot run */
int isim_llm_server(const char *gguf, char *out, int cap);
/* Sound Analysis: an ONNX audio classifier (a 16 kHz mono waveform in, class scores out) run with the host's ONNX
   Runtime (ISIM_ONNXRUNTIME or libonnxruntime). open: a handle, 0 on failure; run: the scores averaged over the model's
   frames into scores, the number of classes, -1 on failure; error: the last failure's reason */
int isim_sound_model_open(const char *path);
int isim_sound_model_run(int h, const float *wave, int n, float *scores, int cap);
const char *isim_sound_error(void);
/* Vision's host models (issue #375): an ONNX model run with the host's ONNX Runtime. open: a handle (the same one for
   the same path), 0 on failure; input: the input's rank, shape (-1 dynamic) and element type (1 float, 2 uint8,
   6 int32); run: a float tensor in (converted to the input's type), the outputs as floats one after another in out,
   each output's element count in counts (up to 8), the number of outputs or -1; error: the last failure's reason */
int isim_onnx_open(const char *path);
int isim_onnx_input(int h, int64_t *dims, int *type);
int isim_onnx_run(int h, const float *in, const int64_t *dims, int rank, float *out, long cap, long *counts);
const char *isim_onnx_error(void);
/* the host's MIDI ports (runtime/host_midi.c, issue #390): "ID\tNAME\tFLAGS" lines; bytes to a port; the next message */
int isim_midi_host_ports(char *buf, int len);
int isim_midi_host_send(int id, const unsigned char *bytes, int n);
int isim_midi_host_receive(unsigned char *buf, int len, int *id, double timeout);
/* RAW photos with LibRaw's tools (libraw-bin): identify returns raw-identify -v text; decode gives linear 16-bit RGB
   (sRGB primaries, as-shot white balance, unrotated; half: half size; highlight: dcraw -H mode); free with
   isim_media_free. camera_list: supported cameras, one per line (libraw.so.23) */
int isim_raw_available(void);
char *_Nullable isim_raw_identify(const char *path);
int isim_raw_decode(const char *path, int half, int highlight, int *w, int *h, unsigned short *_Nullable *_Nonnull rgb);
char *_Nullable isim_raw_camera_list(void);
/* speech recognition: 1 whisper.cpp (ISIM_WHISPER_MODEL), 2 vosk (ISIM_VOSK_MODEL), 0 none; transcribe takes 16 kHz mono */
int isim_speech_available(void);
char *_Nullable isim_speech_transcribe(const float *pcm, long frames, const char *_Nullable lang);
/* the same, biased toward `prompt` (whisper.cpp --prompt: contextual strings, custom language models) */
char *_Nullable isim_speech_transcribe_prompt(const float *pcm, long frames, const char *_Nullable lang, const char *_Nullable prompt);
/* XCUITest (isim XCTest): run the app under test as a child process driven through a control FIFO.
 * argv/envp are NULL-terminated (envp: KEY=VALUE added to the environment); snapshot returns the app's
 * accessibility snapshot text (free with isim_xcui_free) or NULL. */
int isim_xcui_launch(const char *exe, const char *const *argv, const char *const *envp);
int isim_xcui_running(int handle);
int isim_xcui_send(int handle, const char *script_command);
char *isim_xcui_snapshot(int handle, double timeout);
/* the app's screen as PNG bytes (free with isim_xcui_free), size in *size; NULL on timeout */
char *isim_xcui_screenshot(int handle, double timeout, long *size);
void isim_xcui_free(char *text);
void isim_xcui_terminate(int handle);
/* terminates every app under test still running (a test bundle's end) */
void isim_xcui_terminate_all(void);
/* host game controllers (SDL3 gamepads; ISIM_GAMEPADS=0 disables). buttons: bit i = SDL_GamepadButton i (0 south/A,
   1 east/B, 2 west/X, 3 north/Y, 4 back, 5 guide, 6 start, 7/8 stick clicks, 9/10 shoulders, 11-14 dpad up/down/left/right);
   axes: left x, left y, right x, right y (-1...1, y down), left / right trigger (0...1) */
/* buttons: SDL's gamepad button bits (… misc1 / share 15, paddles 16-19, touchpad 20); touch: the first touchpad's
   two fingers (down, x, y in 0...1, y down) */
struct isim_gamepad { int id, vendor, product; unsigned int buttons; float axes[6]; char name[64]; char type[24];
                      int touchpads; float touch[2][3]; unsigned int has_buttons; };
int isim_gamepad_poll(struct isim_gamepad *out, int max);   /* connected pads (count), -1 when disabled */
/* battery: 0 unknown, 1 discharging, 2 charging, 3 full, -1 none (*percent 0...100, -1 unknown) */
int isim_gamepad_battery(int id, int *_Nullable percent);
int isim_gamepad_set_light(int id, double r, double g, double b);      /* the light bar; 1 if the pad has one */
int isim_gamepad_effect(int id, const void *data, int size);           /* a raw effect report (DualSense triggers) */
/* motion sensors: enable 1 / 0 / -1 (leave); the latest accelerometer (m/s²) and gyroscope (rad/s) values;
   returns 1 (accelerometer) | 2 (gyroscope) */
int isim_gamepad_motion(int id, int enable, float *_Nullable accel, float *_Nullable gyro);
/* the host mouse: 1 while present; deltas (points, y down) and scroll since the last poll, buttons (1 left, 2 right, 4 middle) */
int isim_mouse_poll(double *_Nullable dx, double *_Nullable dy, double *_Nullable sx, double *_Nullable sy, unsigned *_Nullable buttons);
int isim_gamepad_rumble(int id, double low, double high, double seconds);
/* raster image from 32-bit premultiplied BGRA pixels (rows top-down), updated in place */
int isim_image_create_bgra(int w, int h);
void isim_image_update_bgra(int hd, const unsigned char *px, int w, int h);
/* web engine for WKWebView (host_web.c + the isim-webkit helper, WebKitGTK): line protocol, TAB-separated escaped fields.
   available: 1 if the engine can run (reason for 0 in why); next: next event line or NULL (wait up to timeout s; free it);
   frame: image handle of a view's newest page frame (pixels in *w x *h; acknowledges it); release: forget a closed view */
int isim_web_available(char *_Nullable why, int cap);
void isim_web_send(const char *line);
char *_Nullable isim_web_next(double timeout);
void isim_web_free(char *_Nullable s);
int isim_web_frame(int view, int *_Nullable w, int *_Nullable h);
void isim_web_release(int view);
/* TLS client sessions on a connected socket (host_tls.c, the host's OpenSSL libssl) for NWConnection.
   verify 1: CA store + host name; 0: any certificate. alpn: comma-separated or NULL; min_version: 0 or 0x0303/0x0304.
   connect returns NULL with a message (and an OSStatus-style code) on failure; read returns 0 at close, < 0 on error */
struct isim_tls;
struct isim_tls *_Nullable isim_tls_connect(int fd, const char *_Nullable host, int verify, const char *_Nullable alpn, int min_version,
                                            char *err, int errlen, int *_Nullable code);
struct isim_tls *_Nullable isim_tls_start(int fd, int server, int dtls, const char *_Nullable host, int verify, const char *_Nullable alpn,
                                          int min_version, const char *_Nullable identity, char *err, int errlen, int *code);
int isim_tls_peer_chain(struct isim_tls *t, unsigned char *out, long cap, long *lens, int max);
long isim_tls_read(struct isim_tls *t, void *buf, long n);
long isim_tls_write(struct isim_tls *t, const void *buf, long n);
/* non-blocking socket (one session read and written from two threads, each call under the caller's lock): bytes,
   0 closed by the peer (read), -1 error, -2 would block (poll and retry) */
long isim_tls_read_nb(struct isim_tls *t, void *buf, long n);
long isim_tls_write_nb(struct isim_tls *t, const void *buf, long n);
void isim_tls_info(struct isim_tls *t, char *version, int vlen, char *alpn, int alen);
void isim_tls_close(struct isim_tls *_Nullable t);
/* a TLS handshake with host:port that accepts any certificate: the server's chain (DER, leaf first, sizes in lens), its key
   pin ("sha256//<base64>"), and whether it asks for a client certificate (with its CA names, DER). 0 + err on failure */
int isim_tls_probe(const char *host, int port, double timeout, unsigned char *chain, long cap, long *lens, int maxcerts, int *ncerts,
                   char *pin, int pincap, int *client_requested, unsigned char *dn, long dncap, long *dnlens, int maxdn, int *ndn,
                   char *err, int errlen);
/* Locale data from the host's ICU (runtime/host_icu.c). UTF-8 strings, dates in ms since 1970, ICU locale identifiers
   (calendars as "en_US@calendar=hebrew"). Each returns the output length (NUL-terminated), or -1 without ICU
   (Foundation then uses its built-in tables). isim_icu_version: the host ICU's major version, 0 if none. */
int isim_icu_version(void);
int isim_icu_collate(const char *_Nullable locale, const uint16_t *a, int alen, const uint16_t *b, int blen, int flags);   /* -1/0/1, -2 */
int isim_icu_date_format(const char *_Nullable locale, const char *_Nullable tz, const char *pattern, double ms, char *out, int cap);
int isim_icu_date_parse(const char *_Nullable locale, const char *_Nullable tz, const char *pattern, const char *text, int lenient, double *ms);
int isim_icu_date_pattern(const char *_Nullable locale, const char *_Nullable skeleton, int dateStyle, int timeStyle, char *out, int cap);
int isim_icu_date_symbols(const char *_Nullable locale, int type, char *out, int cap);
int isim_icu_cal_fields(const char *_Nullable calLocale, const char *_Nullable tz, int firstWeekday, int minDays, double ms, int *fields);
int isim_icu_cal_date(const char *_Nullable calLocale, const char *_Nullable tz, int firstWeekday, int minDays, const int *fields, unsigned mask, double *ms);
int isim_icu_cal_add(const char *_Nullable calLocale, const char *_Nullable tz, int firstWeekday, int minDays, double ms, int field, int amount, int roll, double *out);
int isim_icu_cal_limit(const char *_Nullable calLocale, const char *_Nullable tz, int firstWeekday, int minDays, double ms, int field, int which, int *value);
int isim_icu_week_data(const char *_Nullable locale, int *firstWeekday, int *minDays);
int isim_icu_tz_name(const char *tz, const char *_Nullable locale, int type, char *out, int cap);
int isim_icu_weekend(const char *_Nullable locale, int *types);   /* types[7], Sunday first: 0 weekday, 1 weekend, 2 onset, 3 cease */
/* one code per line: kind 0 available locales, 1 ISO regions, 2 ISO currencies in use, 3 all ISO currencies, 4 collations,
   5 numbering systems, 6 regions of a URegionType (its number in `locale`), 7 regions in a region ("CODE" or "CODE\tTYPE"),
   8 ISO 639 languages */
int isim_icu_codes(int kind, const char *_Nullable locale, char *out, int cap);
int isim_icu_number_skeleton(const char *_Nullable locale, const char *skeleton, double v, char *out, int cap);
int isim_icu_number_format(const char *_Nullable locale, int style, const char *_Nullable currency, double v, char *out, int cap);
int isim_icu_number_parse(const char *_Nullable locale, int style, const char *_Nullable currency, const char *text, double *v);
int isim_icu_number_pattern(const char *_Nullable locale, int style, char *out, int cap);
int isim_icu_number_symbol(const char *_Nullable locale, int symbol, char *out, int cap);
int isim_icu_currency(const char *_Nullable locale, const char *_Nullable code, int kind, const char *_Nullable count, char *out, int cap);
int isim_icu_relative(const char *_Nullable locale, double offset, int unit, int width, int numeric, char *out, int cap);
int isim_icu_interval(const char *_Nullable locale, const char *_Nullable tz, const char *skeleton, double from, double to, char *out, int cap);
int isim_icu_list(const char *_Nullable locale, const char *items, int type, int width, char *out, int cap);
int isim_icu_plural(const char *_Nullable locale, double n, int ordinal, char *out, int cap);
int isim_icu_display_name(const char *_Nullable displayLocale, const char *code, int kind, char *out, int cap);
int isim_icu_case(const char *_Nullable locale, const char *s, int kind, char *out, int cap);
/* ICU transliteration by transform ID (reverse: the inverse transform); the output's length, or -1 */
int isim_icu_transliterate(const char *id, int reverse, const char *s, char *out, int cap);
/* one locale fact (Locale identifiers, regions, delimiters, exemplar characters, LCIDs: issue #846; kinds in host_icu.c) */
int isim_icu_locale(int kind, const char *arg, char *out, int cap);
/* diagnostics (unified logging, signposts, MetricKit, crash reports): see runtime/host_os.c and host_diag.c */
void isim_log_record(int kind, int type, const char *subsystem, const char *category, const char *message,
                     const char *format, int sptype, uint64_t spid, const char *name);
long isim_log_range(long *_Nullable first);
/* bytes this process has written (files, pipes, sockets), -1 if unknown */
long long isim_process_bytes_written(void);
/* the app container NSHomeDirectory settled on (libSystem's confstr answers _CS_DARWIN_USER_* from it) */
void isim_set_container_home(const char *path);
int isim_log_get(long seq, double *date, int *meta, uint64_t *ids, char *_Nullable *_Nonnull strs);
void isim_signpost_print(const char *subsystem, const char *category, int sptype, uint64_t spid, const char *name, const char *msg);
void isim_metric_add(const char *key, double v);
void isim_metric_max(const char *key, double v);
double isim_metric_get(const char *key);
int isim_resource_usage(double *out);
int isim_hang_count(void);
int isim_hang_get(int i, double *start, double *duration, char *stack, int cap);
void isim_diag_set_app(const char *bundle_id, const char *version, const char *build, const char *name, const char *path);
const char *isim_diag_app(int which);
double isim_diag_process_start(void);
int isim_sample_main_stack(char *out, int cap);    /* "image\toffset\taddress\tsymbol" lines */
int isim_launch_stack(char *out, int cap);
__END_DECLS
