/*
 * Procedural stand-ins for common SF Symbols (included by host_image.c).
 *
 * These are isim's own simple drawings, not Apple's SF Symbols artwork (which is licensed for Apple platforms only and
 * is never shipped or copied here). Each glyph is a small path program on a 100x100 grid; variants compose generically:
 *   name.fill                      solid shape (outline otherwise)
 *   name.circle / .square / .triangle / .rectangle   the glyph inside an enclosure; with .fill the enclosure is
 *                                  solid and the glyph is cut out of it
 *   name.slash                     a diagonal strike-through (cut gap + line)
 * Strokes follow UIImage.SymbolConfiguration's weight (ultraLight ... black).
 *
 * Path program: parts separated by '|'; each part is "<role>[scale][/max]:<commands>". The optional
 * maximum stroke width (grid units) keeps narrow gaps open at high weights and in enclosures. Commands (angles in
 * degrees, y down): M x y | L x y | C x1 y1 x2 y2 x y | Z | A cx cy r a1 a2 (clockwise arc) | N cx cy r a1 a2
 * (counter-clockwise) | O cx cy r (circle) | R x y w h r (rounded rect) | E cx cy rx ry (ellipse) |
 * T cx cy inner outer count (equally spaced radial ticks) |
 * Y cx cy root length count (radial forks with tines parallel to adjacent ticks) |
 * X x y sx sy (translate, then scale the rest of this part; strokes retain their width) |
 * G rootRadius halfWidth cornerRadius (eight-tooth rim) |
 * K x y angle len (open arrowhead with its tip at x,y pointing along angle).
 * Roles (outline variant / fill variant):
 *   B  stroke / fill+stroke       S  stroke / stroke         F  fill / fill
 *   D  stroke / stroke cut out    h  stroke / fill cut out   d  fill / fill cut out
 *   X  always cut out stroke     x  always cut out fill
 *   o  stroke / -                 f  - / fill
 *   P  fill+stroke / fill+stroke
 * '~' before a role keeps the part to the outline variant, '+' to the fill variant.
 */

#include <fenv.h>

struct glyph {
    const char *name, *path;
    int rot, flip;              /* rot: degrees about the center; flip: 1 x, 2 y */
    const char *circled, *triangular;  /* optional inner marks in the enclosure's own 100x100 grid */
    const char *secondary, *tertiary;  /* additional path programs, painted back to front */
    const char *inlay;          /* optional detail behind a badge, in multicolour only */
    const char *levels;         /* activation step per part or independent bar, 0 stays on */
    const char *strike;         /* optional diagonal program for a fitted .slash variant */
    const char *standalone;     /* fitted mark without a surrounding shape */
    int layered_only;           /* leave the background clear in a flat template */
    int aspect_fit;             /* preserve the fitted image's aspect in a narrower or shorter destination */
};

/* The same round frame surrounds a clock face and an enclosed mark. */
#define G_CIRCLE "B1.02:O 49.8 50.2 41.5"
/* Three equally rounded corners. The stem tapers towards the dot.
   In the outline version, inset both to clear the bottom edge at heavy weights. */
#define G_WARNING_FRAME "B:A 50 19.5 7.25 210 330 A 85 80.75 7.25 -30 90 A 15 80.75 7.25 90 210 Z"
#define G_WARNING_MARK "A 50 36 2.25 180 360 A 50 58.5 1.6 0 180 Z O 50 72.5 2.875"
#define G_STAR "B:M 50 10 L 61.2 38.6 L 91.8 40.4 L 68.1 59.9 L 75.9 89.6 L 50 73 L 24.1 89.6 L 31.9 59.9 L 8.2 40.4 L 38.8 38.6 Z"
#define G_GEAR "B:M 42.3 18.1 L 44.5 7.8 L 55.5 7.8 L 57.7 18.1 L 67.1 22 L 76 16.2 L 83.8 24 L 78 32.9 L 81.9 42.3 L 92.2 44.5 L 92.2 55.5 L 81.9 57.7 L 78 67.1 L 83.8 76 L 76 83.8 L 67.1 78 L 57.7 81.9 L 55.5 92.2 L 44.5 92.2 L 42.3 81.9 L 32.9 78 L 24 83.8 L 16.2 76 L 22 67.1 L 18.1 57.7 L 7.8 55.5 L 7.8 44.5 L 18.1 42.3 L 22 32.9 L 16.2 24 L 24 16.2 L 32.9 22 Z|~S:O 50 50 13|+d:O 50 50 14.5"
#define G_SUN "B.91:O 50 50 18.5|S.9:T 50 50 33.5 42 8"
#define G_SPARKLES "F:M 40 24 C 46.1 51.9 46.1 51.9 74 58 C 46.1 64.1 46.1 64.1 40 92 C 33.9 64.1 33.9 64.1 6 58 C 33.9 51.9 33.9 51.9 40 24 Z M 76 6 C 78.9 19.1 78.9 19.1 92 22 C 78.9 24.9 78.9 24.9 76 38 C 73.1 24.9 73.1 24.9 60 22 C 73.1 19.1 73.1 19.1 76 6 Z M 80 66 C 82.2 75.8 82.2 75.8 92 78 C 82.2 80.2 82.2 80.2 80 90 C 77.8 80.2 77.8 80.2 68 78 C 77.8 75.8 77.8 75.8 80 66 Z"
#define G_ARROW "S:M 10 50 L 88 50|S:K 88 50 0 43"
/* Rotating the centred shaft and right-angle head by 45 degrees gives
   horizontal and vertical arms. Enclosures keep their compact arrow. */
#define G_PLAIN_ARROW(angle) G_ARROW, angle, .standalone = "S1.065:M 12 50 L 88 50 M 58.5 20.5 L 88 50 L 58.5 79.5"
#define G_CHEVRON "S1.1:M 33 16 L 67 50 L 33 84"
#define G_ARROW_CW "S:A 50 56 35 353 638|S:K 57 21 0 22"
#define G_UTURN "S:M 84 90 L 84 54 C 84 38 74 30 58 30 L 14 30|S:K 14 30 180 22"
#define G_THUMB "B:M 32 44 L 46 14 C 49 6 62 8 61 18 L 58 38 L 82 38 C 90 38 95 46 92 54 L 85 84 C 83 90 79 92 73 92 L 32 92 Z|B:R 8 44 16 48 3"
#define G_HEART "B:M 50 88 C 32 76 9 56 9 35 C 9 12 36 4 50 23 C 64 4 91 12 91 35 C 91 56 68 76 50 88 Z"
#define G_PERSON_PATH(stroke) stroke ":E 50 27 15.5 17.5|" \
    stroke ":M 18 92 C 14 92 13 89.5 14 86 C 18 71 32 61 50 61 C 68 61 82 71 86 86 C 87 89.5 86 92 82 92 Z"
#define G_PERSON_CIRCLE "o:O 50 50 42|f:O 50 50 45|d:E 50 37 12 13|d:M 27 74 C 27 49 73 49 73 74 Z"
#define G_SPEAKER "B:M 6 36 L 22 36 L 44 14 L 44 86 L 22 64 L 6 64 Z"
/* The same horn and concentric wavefronts at all three volumes. A wider
   fit makes room for each new wave without moving it relative to the horn. */
#define G_VOLUME_1 "B.94/13:M 8 38.5 L 19 38.5 L 36 22 C 38 20 40 21 40 24 L 40 76 C 40 79 38 80 36 78 " \
                   "L 19 61.5 L 8 61.5 C 5 61.5 4 60 4 58 L 4 42 C 4 40 5 38.5 8 38.5 Z|S.94/13:A 40 50 23 -34 34"
#define G_VOLUME_2 G_VOLUME_1 "|S.94/13:A 40 50 40 -34 34"
#define G_VOLUME_3 G_VOLUME_2 "|S.94/13:A 40 50 57 -34 34"
#define G_BUBBLE "B:M 50 12 C 74 12 92 26 92 46 C 92 66 74 80 50 80 C 44 80 38 79 33 77 L 12 88 L 18 70 C 11 63 8 55 8 46 C 8 26 26 12 50 12 Z"
#define G_BUBBLE_OVAL "B:M 50 14 C 75 14 92 29 92 49 C 92 69 75 84 50 84 C 42 84 35 83 29 81 C 24 84 18 85 13 84 C 17 80 18 76 17 71 C 11 65 8 57 8 49 C 8 29 25 14 50 14 Z"
#define G_DOC "B:M 20 6 L 60 6 L 82 28 L 82 94 L 20 94 Z|D:M 60 6 L 60 28 L 82 28"
#define G_SQUARE_ARROW "B:M 34 37 L 27 37 C 19 37 15 41 15 49 L 15 81 C 15 89 19 93 27 93 L 73 93 C 81 93 85 89 85 81 L 85 49 C 85 41 81 37 73 37 L 66 37"
#define G_BOLT "M 65.5 6.5 L 18 56 L 50 56 L 34.5 93.5 L 82 44 L 50 44 Z"
/* Two equal circles form the crescent. Their centres differ by 42 * (cos(24°) - sin(24°))
   on each axis so both arcs meet at the cusps. */
#define G_MOON "B.94:A 50 50 42 24 246 N 71.286 28.714 42 204 66 Z"
/* A three-lobed bank, reused at two scales. The sky sits behind its
   right shoulder. End the visible arcs on a larger circle about that
   shoulder so the gap survives even in a single colour at black weight. */
#define G_CLOUD_BANK "B.86/9.5:A 13 59 11 90 260 A 31 48 20 180 338 A 53 55 15 257 450 Z"
#define G_BEHIND_SUN "o.88/9.5:A 66 37 14.5 211 401|+B.88/9.5:A 66 37 14.5 211 401 N 53 55 25.5 340 271 Z" \
                     "|S.88/9.5:M 66 12 L 66 3 M 42 13 L 48 19 M 84 19 L 90 13 M 89 37 L 96 37 M 84 55 L 90 61"
#define G_BEHIND_MOON "B.6/7:A 70 33 18 191 262 C 62 28 75 39 88 31 A 70 33 18 354 424 N 53 55 25.5 347 269 Z"
#define G_SHOWERS "S.65/7.5:M 16 81 L 11.5 89 M 27 91 L 22.5 99 M 44 81 L 39.5 89 M 55 91 L 50.5 99"
#define G_STORM_FLASH "M 31 77 L 39 77 L 36 84 L 43 84 L 28 99 L 32 88 L 26 88 Z"
#define G_STORM_CLOUD G_CLOUD_BANK "|F:" G_STORM_FLASH "|S.14/2:" G_STORM_FLASH
#define G_STORM_RAIN "S.65/7.5:M 14 78 L 10 85 M 20 86.5 L 16 93.5 M 57 78 L 53 85 M 63 86.5 L 59 93.5"
#define G_HAZE "S.67/8.5:M 9 65 L 95 65 M 5 81 L 91 81 M 9 97 L 95 97"
#define G_HAZY_SUN "o.9/9.5:A 50 46 19.5 159 381|+B.9/9.5:A 50 46 19.5 159 381 Z" \
                   "|S.87/11:M 5 46 L 16 46 M 18 14 L 26 22 M 50 1 L 50 12 M 74 22 L 82 14 M 84 46 L 95 46"
#define G_FORWARD "B1.3/11:M 7.5 18 L 46.5 50 L 7.5 82 Z|B1.3/11:M 53.5 18 L 92.5 50 L 53.5 82 Z"
#define G_FORWARD_END "B:M 10 16 L 66 50 L 10 84 Z|F:R 76 16 12 68 3"
#define G_VIEWFINDER "S:M 10 30 L 10 10 L 30 10|S:M 70 10 L 90 10 L 90 30" \
                     "|S:M 90 70 L 90 90 L 70 90|S:M 30 90 L 10 90 L 10 70"
#define G_SIDEBAR "B:R 4.5 15 91 70 12|D.94:M 37 16 L 37 84|D.65:M 16 32 L 25 32 M 16 43 L 25 43 M 16 54 L 25 54"
#define G_TIMER "B:O 50 56 36|S:M 40 8 L 60 8|S:M 50 8 L 50 20|D:M 50 56 L 50 36"

/* Two concentric waves and a rounded sector. The struck variant lowers
   the fan to leave space for the diagonal and its transparent gutter. */
#define G_WIFI "S1.58/18:A 50 83 62.5 227 313|S1.58/18:A 50 83 36.5 227 313|P.82/9:A 50 85.5 16.5 230 310 A 50 79.5 3.25 45 135 Z"

/* The case and terminal have the same outline at every charge level. */
#define BATTERY_CELL "R -12 24 109 52 19"
static const char battery_case[] = "B:" BATTERY_CELL "|F:M 107 38 C 118 39 118 61 107 62 Z";

/* Front and rear programs compose in one ink for monochrome drawings. */
#define G_DEPTH(front, rear) front, .secondary = rear

/* Keep the group inside the 100-unit grid for enclosures. The standalone fits
   undo this reduction so both groups use the same figures and shoulder gaps. */
#define G_LEAD(transform) "B/10:X " transform " E 0 29.5 13.5 15 M -28 85.5 C -33 85.5 -34 84 -32 79" \
                          " C -27 67 -14 61 0 61 C 14 61 27 67 32 79 C 34 84 33 85.5 28 85.5 Z"
#define G_SIDE(transform) "B/10:X " transform " E 0 33 11 12.5 M -24 85.5 C -28 85.5 -29 84 -27 79" \
                          " C -23 67 -11 61 0 61 C 5 61 9 62 12 63 C 6 70 3 77 4 85.5 Z"

/* The two sheets share a folded corner. Only the exposed portion of the rear sheet is drawn. */
#define G_SHEET " M 0 7 C 1 2 4 0 10 0 L 28 0 C 31 0 33 1 35 3 L 58 26 C 60 28 61 30 61 34" \
                " L 61 71 C 61 77 59 80 54 81"
#define G_FOLD(origin) "|D.74/7:X " origin " 1 1 M 29 0 L 29 28 C 29 31 30 32 33 32 L 61 32" \
                       "|+D.74/7:X " origin " 1 1 M 29 -6 L 29 0 M 61 32 L 67 32"
#define G_FRONT_PAGE "B/11:X 8.5 20.5 1 1" G_SHEET " L 10 81 C 3 81 0 78 0 71 Z" G_FOLD("8.5 20.5")
#define G_BACK_PAGE "~S/11:X 30.5 -1.5 1 1" G_SHEET "|+B/11:X 30.5 -1.5 1 1" G_SHEET \
                    " L 54 54 C 54 47 52 43 47 37 L 24 14 C 19 9 14 7 7 7 Z" G_FOLD("30.5 -1.5")

/* A projected square has a rise of 24 for a run of 42. The lower sheets of the
   wireframe show their far edges up to the sheet above. */
#define G_NEAR_EDGE " L -3 22.5 C -1 23.7 1 23.7 3 22.5 L 40 1.5"
#define G_TOP_SHEET "B/11:X 50 29 1 1 M -40 1.5" G_NEAR_EDGE " C 42 0.5 42 -0.5 40 -1.5" \
                    " L 3 -22.5 C 1 -23.7 -1 -23.7 -3 -22.5 L -40 -1.5 C -42 -0.5 -42 0.5 -40 1.5 Z"
#define G_WIRE(y) "S/11:X 50 " y " 1 1 M -24 -10.5 L -40 -1.5 C -42 -0.5 -42 0.5 -40 1.5" \
                  G_NEAR_EDGE " C 42 0.5 42 -0.5 40 -1.5 L 24 -10.5"
#define G_TIER(y) "S/11:X 50 " y " 1 1 M -41 1" G_NEAR_EDGE " L 41 1"
#define G_STACK "S.7/8:M 32 1 L 68 1|S.78/9:M 24 13 L 76 13|B/11:R 15 28 70 70 9"

#define G_BELL_PATH(width) "B" width ":M 15 77 C 8 77 10 72 15 67 C 22 61 23 58 23.5 46 C 24 28 29 20 40.5 17 " \
    "A 50 17 9.5 180 360 C 71 20 76 28 76.5 46 C 77 58 78 61 85 67 C 90 72 92 77 85 77 Z|" \
    "o" width ":N 50 80 13.5 190 -10|f:M 36.5 86 L 63.5 86 C 61 102 39 102 36.5 86 Z"
#define G_FOLDER_PATH "M 6 24 C 6 17 9 14 16 14 L 26 14 C 34 14 35 22 42 22 L 84 22 " \
    "C 91 22 94 25 94 32 L 94 78 C 94 85 91 88 84 88 L 16 88 C 9 88 6 85 6 78 Z"
#define G_FOLDER_SEAM "|+d:M 10 34 C 10 28 11 27 16 27 L 84 27 C 89 27 90 28 90 34 Z"
/* Round the underside of the header into the frame. Centre the dates on a 15-unit grid.
   Only the plain calendar needs the last date of the middle week. */
#define G_CALENDAR_PATH(last) "B.94/13:R 9 11.5 82 76.5 8.5" \
    "|d:M 9 34 A 17.5 20 8.5 180 270 A 82.5 20 8.5 270 360 L 91 34 N 82.5 34 8.5 0 -90 N 17.5 34 8.5 -90 -180 Z" \
    "|o.94/13:N 82.5 34 8.5 0 -90 N 17.5 34 8.5 -90 -180" \
    "|d:R 39 38.5 7 7 2 R 54 38.5 7 7 2 R 69 38.5 7 7 2" \
    " R 24 53.5 7 7 2 R 39 53.5 7 7 2 R 54 53.5 7 7 2" last \
    " R 24 68.5 7 7 2 R 39 68.5 7 7 2 R 54 68.5 7 7 2"

/* A badge sits in a circular opening in the body, even when painted separately.
   Compensate for each body's aspect ratio so the disks stay round after fitting.
   Cut the plus and the hands out of the disk in both variants. The same strokes
   can be painted on the solid disk for multicolour rendering. */
#define G_PERSON_BADGE_BODY G_PERSON_PATH("B.89/12") "|x:E 89 87 30 32"
#define G_PERSON_BADGE_DISK "F:E 89 87 23.5 25"
#define G_PERSON_BADGE_DETAIL(role) role ".69/8:M 77 87 L 101 87 M 89 74.5 L 89 99.5"
#define G_PERSON_BADGE_MARK G_PERSON_BADGE_DISK "|" G_PERSON_BADGE_DETAIL("X")

#define G_FOLDER_BADGE_BODY "B/13:" G_FOLDER_PATH "|~S.85/10:M 19.5 37 L 80.5 37" G_FOLDER_SEAM "|x:E 93.5 31.5 27.5 29"
#define G_FOLDER_BADGE_DISK "F:E 93.5 31.5 21.5 22.75"
#define G_FOLDER_BADGE_DETAIL(role) role ".69/8:M 82.5 31.5 L 104.5 31.5 M 93.5 20 L 93.5 43"
#define G_FOLDER_BADGE_MARK G_FOLDER_BADGE_DISK "|" G_FOLDER_BADGE_DETAIL("X")

#define G_CALENDAR_BADGE_BODY G_CALENDAR_PATH("") "|x:E 91 77 29 29.5"
#define G_CALENDAR_BADGE_DISK "F:E 91 77 23 23.5"
#define G_CALENDAR_BADGE_DETAIL(role) role ".69/8:M 91 64 L 91 78 L 80 78"
#define G_CALENDAR_BADGE_MARK G_CALENDAR_BADGE_DISK "|" G_CALENDAR_BADGE_DETAIL("X")

#define G_BELL_BADGE_BODY G_BELL_PATH(".94/12") "|x:O 72.75 19.5 21.5"
#define G_BELL_BADGE_MARK "F:O 72.75 19.5 15.5"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
static const struct glyph glyphs[] = {
    /* marks */
    { "checkmark", "S1.12:M 16 52 L 42 81 L 84 17", .circled = "S1.04/8.5:M 32.5 53 L 45 68.5 L 66.5 34" },
    { "xmark", "S1.07:M 20 20 L 80 80 M 80 20 L 20 80" },
    { "multiply", "S:M 24 24 L 76 76|S:M 76 24 L 24 76" },
    { "plus", "S1.08:M 50 17 L 50 83 M 17 50 L 83 50" }, { "minus", "S1.08:M 17 50 L 83 50" },
    { "divide", "S:M 14 50 L 86 50|F:O 50 22 8 O 50 78 8" }, { "equal", "S:M 14 36 L 86 36|S:M 14 64 L 86 64" },
    { "exclamationmark", "S1.3:M 50 10 L 50 62|F:O 50 86 8",
      .triangular = "~P.55/4.5:X 10 8.5 .8 .8 " G_WARNING_MARK "|+P.6/5.5:" G_WARNING_MARK },
    { "questionmark", "S1.2:M 28 30 C 28 16 38 8 50 8 C 64 8 72 18 72 29 C 72 46 50 46 50 64|F:O 50 87 8" },
    { "info", "F:O 50 16 8|S1.2:M 50 38 L 50 88|S:M 38 38 L 50 38|S:M 36 88 L 64 88",
      .circled = "S1.85/13:M 50 29 L 50 29|S.95/7.5:M 40 45 L 51.5 45 L 51.5 71.5 M 39 71.5 L 62 71.5" },
    { "ellipsis.rectangle", "B:R 4 22 92 56 14|d:O 30 50 6 O 50 50 6 O 70 50 6" },
    /* arrows and chevrons */
    { "arrow.right", G_PLAIN_ARROW(0) }, { "arrow.forward", G_PLAIN_ARROW(0) },
    { "arrow.left", G_PLAIN_ARROW(180) }, { "arrow.backward", G_PLAIN_ARROW(180) },
    { "arrow.up", G_PLAIN_ARROW(270) }, { "arrow.down", G_PLAIN_ARROW(90) },
    { "arrow.up.right", G_PLAIN_ARROW(315) }, { "arrow.down.right", G_PLAIN_ARROW(45) },
    { "arrow.down.left", G_PLAIN_ARROW(135) }, { "arrow.up.left", G_PLAIN_ARROW(225) },
    { "arrow.clockwise", G_ARROW_CW }, { "arrow.counterclockwise", G_ARROW_CW, 0, 1 },
    { "arrow.uturn.left", G_UTURN }, { "arrow.uturn.backward", G_UTURN }, { "arrow.uturn.right", G_UTURN, 0, 1 }, { "arrow.uturn.forward", G_UTURN, 0, 1 },
    { "arrow.uturn.up", G_UTURN, 90, 2 }, { "arrow.uturn.down", G_UTURN, 270, 2 },
    { "arrow.up.arrow.down", "S:M 32 88 L 32 12|S:K 32 12 270 20|S:M 68 12 L 68 88|S:K 68 88 90 20" },
    { "arrow.left.arrow.right", "S:M 88 32 L 12 32|S:K 12 32 180 20|S:M 12 68 L 88 68|S:K 88 68 0 20" },
    { "arrow.triangle.2.circlepath", "S:A 50 50 36 200 335|S:K 83 35 65 18|S:A 50 50 36 20 155|S:K 17 65 245 18" },
    { "arrow.down.to.line", "S:M 50 8 L 50 70|S:K 50 70 90 30|S:M 14 90 L 86 90" },
    { "arrow.up.to.line", "S:M 50 92 L 50 30|S:K 50 30 270 30|S:M 14 10 L 86 10" },
    { "chevron.right", G_CHEVRON }, { "chevron.forward", G_CHEVRON }, { "chevron.left", G_CHEVRON, 180 }, { "chevron.backward", G_CHEVRON, 180 },
    { "chevron.up.chevron.down", "S1.16:M 24.5 35.8 L 50 11.3 L 75.5 35.8|S1.16:M 24.5 64.2 L 50 88.7 L 75.5 64.2" },
    { "ellipsis", "F:O 16.8 50 4.6 O 50 50 4.6 O 83.2 50 4.6|S:O 16.8 50 4.6|S:O 50 50 4.6|S:O 83.2 50 4.6" },
    { "chevron.down", G_CHEVRON, 90 }, { "chevron.up", G_CHEVRON, 270 },
    /* lists and layout */
    { "line.3.horizontal", "S:M 12 24 L 88 24|S:M 12 50 L 88 50|S:M 12 76 L 88 76" },
    { "line.horizontal.3", "S:M 12 24 L 88 24|S:M 12 50 L 88 50|S:M 12 76 L 88 76" },
    { "line.3.horizontal.decrease", "S:M 8 24 L 92 24|S:M 24 50 L 76 50|S:M 40 76 L 60 76" },
    { "list.bullet", "F:O 14 24 7 O 14 50 7 O 14 76 7|S:M 36 24 L 90 24|S:M 36 50 L 90 50|S:M 36 76 L 90 76" },
    { "list.dash", "S:M 8 24 L 20 24 M 8 50 L 20 50 M 8 76 L 20 76|S:M 36 24 L 90 24|S:M 36 50 L 90 50|S:M 36 76 L 90 76" },
    { "sidebar.left", G_SIDEBAR }, { "sidebar.right", G_SIDEBAR, 0, 1 },
    { "square.grid.2x2", "B:R 10 10 32 32 7|B:R 58 10 32 32 7|B:R 10 58 32 32 7|B:R 58 58 32 32 7" },
    { "rectangle.grid.2x2", "B:R 6 14 40 32 6|B:R 54 14 40 32 6|B:R 6 54 40 32 6|B:R 54 54 40 32 6" },
    { "slider.horizontal.3", "S:M 8 24 L 92 24|S:M 8 50 L 92 50|S:M 8 76 L 92 76|F:O 30 24 10 O 68 50 10 O 42 76 10" },
    { "viewfinder", G_VIEWFINDER },
    /* Keep the bars and the three open locator squares clear of the frame
       at heavy weights. Inset the wider bars to align their rounded ends. */
    { "barcode.viewfinder", G_VIEWFINDER
                            "|S.62/5:M 24 33 L 24 67 M 45 33 L 45 67 M 53 33 L 53 67 M 76 33 L 76 67"
                            "|S1.15/9:M 35 35 L 35 65 M 64 35 L 64 65" },
    { "qrcode.viewfinder", G_VIEWFINDER
                           "|S.83/7:R 25 25 17 17 2 R 58 25 17 17 2 R 25 58 17 17 2"
                           " M 58 65 L 58 58 L 65 58 M 75 58 L 75 65 M 65 75 L 75 75" },
    { "target", "S:O 50 50 40|S:O 50 50 22|F:O 50 50 7" },
    /* A staggered grid has two short rows and a full middle row. Leave
       daylight between neighbouring dots even at the heaviest weight. */
    { "circle.hexagongrid", "B.8/8.4:O 33.5 20.5 11.6 O 66.5 20.5 11.6"
                            " O 17 50 11.6 O 50 50 11.6 O 83 50 11.6"
                            " O 33.5 79.5 11.6 O 66.5 79.5 11.6", .aspect_fit = 1 },
    { "circle.grid.3x3", "B.8/9:O 16.75 18.5 9.8 O 50 18.5 9.8 O 83.25 18.5 9.8"
                         " O 16.75 50 9.8 O 50 50 9.8 O 83.25 50 9.8"
                         " O 16.75 81.5 9.8 O 50 81.5 9.8 O 83.25 81.5 9.8", .aspect_fit = 1 },
    { "chart.bar", "B.9/11:R 7.5 38 20 49.5 5 R 40 25 20 62.5 5 R 72.5 12.5 20 75 5", .levels = "123", .aspect_fit = 1 },
    { "chart.pie", "B:M 50 50 L 50 8 A 50 50 42 270 630 Z|D:M 50 50 L 50 8|D:M 50 50 L 86 70" },
    { "chart.line.uptrend.xyaxis", "S:M 8 8 L 8 92 L 92 92|S:M 20 74 L 42 48 L 60 62 L 88 26" },
    { "waveform", "S.96/12:M 10 43.5 L 10 56.5 M 26 27 L 26 73 M 42 10 L 42 90 M 58 31.5 L 58 68.5 M 74 19 L 74 81 M 90 40 L 90 60",
      .circled = "S.8/7:M 27 46 L 27 54 M 36.2 38 L 36.2 62 M 45.4 28 L 45.4 72 M 54.6 42 L 54.6 58 M 63.8 34 L 63.8 66 M 73 44.5 L 73 55.5",
      .levels = "123456" },
    { "cellularbars", "P.8/10:R -4.7 62.5 14.5 23 7.25 R 26.9 49 14.5 36.5 7.25"
                      " R 58.5 33 14.5 52.5 7.25 R 90.1 15 14.5 70.5 7.25", .levels = "1234", .aspect_fit = 1 },
    /* basic shapes */
    { "circle", G_CIRCLE }, { "square", "B:R 10 10 80 80 16" }, { "triangle", "B:M 50 10 L 92 86 L 8 86 Z" },
    { "diamond", "B:M 50 6 L 94 50 L 50 94 L 6 50 Z" }, { "rectangle", "B:R 4 22 92 56 12" },
    { "square.stack", G_STACK }, { "rectangle.stack", G_STACK },
    { "square.stack.3d.up", G_DEPTH(G_TOP_SHEET, G_TIER("50") "|" G_TIER("71")) },
    { "square.3.layers.3d", G_DEPTH(G_TOP_SHEET, G_WIRE("50") "|" G_WIRE("71")) },
    { "cylinder.split.1x2", "B/11:M 16 22 C 16 2.5 84 2.5 84 22 L 84 76 C 84 98 16 98 16 76 Z"
                            "|+d:E 50 22 30 12|~S/10:M 16 22 C 16 43 84 43 84 22"
                            "|~S.9/9:M 16 54 C 32 67 68 67 84 54|+D.9/9:M 6 48 C 25 70 75 70 94 48" },
    { "capsule", "B:R 4 16.5 92 67 33.5" }, { "seal", "B:M 50 6 L 61 16 L 76 13 L 80 28 L 94 36 L 88 50 L 94 64 L 80 72 L 76 87 L 61 84 L 50 94 L 39 84 L 24 87 L 20 72 L 6 64 L 12 50 L 6 36 L 20 28 L 24 13 L 39 16 Z" },
    { "hexagon", "B:M 50 6 L 88 28 L 88 72 L 50 94 L 12 72 L 12 28 Z" }, { "oval", "B:E 50 50 44 30" },
    /* common objects */
    { "heart", G_HEART }, { "star", G_STAR },
    { "bookmark", "B:M 24 8 L 76 8 L 76 92 L 50 72 L 24 92 Z" },
    { "tag", "B:M 12 12 L 50 12 L 90 52 L 52 90 L 12 50 Z|h:O 31 31 7" },
    { "flag", "S:M 18 94 L 18 13|B:M 18 13 C 36 2 58 23 84 15 L 84 67 C 58 76 40 54 18 64 Z" },
    { "bell", G_BELL_PATH(".94") },
    { "bell.badge", G_BELL_BADGE_MARK, .secondary = G_BELL_BADGE_BODY },
    /* Reflect the wings about x + y = 100. The filled fold tapers from the tail to the nose. */
    { "paperplane", "B.94:M 11 39 L 88 8.5 C 92 7 93 8 91.5 12 L 61 89 C 59.5 93 57 93 56 89 L 46 54 L 11 44 C 7 43 7 40.5 11 39 Z"
                    "|~S.88:M 46 54 L 90 10"
                    "|+d:M 36 58 L 88 11 C 89 10 90 11 89 12 L 42 64 Z" },
    /* Cut a single seam through all four corners. A stroked cut grows with the weight and eats into the panels. */
    { "envelope", "B.94:R 8 20 84 60 7"
                  "|~S.86:M 10 23 L 45 55 C 48 58 52 58 55 55 L 90 23 M 10 78 L 37 48 M 90 78 L 63 48"
                  "|+d:M 1 19 L 4 14 L 47 53 C 49 54.5 51 54.5 53 53 L 96 14 L 99 19 L 67 48 L 99 83 L 94 86 L 62.5 52 L 57 57 C 53 61 47 61 43 57 L 37.5 52 L 6 86 L 1 83 L 33 48 Z" },
    { "envelope.open", "B:M 8 44 L 50 12 L 92 44 L 92 88 L 8 88 Z|D:M 10 46 L 50 72 L 90 46" },
    { "iphone", "B.96/11:R 25.5 7 49 86 7.5|D.8/6:M 44.5 17 L 55.5 17|D.53/4.5:M 41 84 L 59 84",
      .secondary = "F:R 25.5 7 49 86 7.5", .layered_only = 1 },
    { "phone", "B:M 22 8 C 14 8 8 16 10 26 C 16 58 42 84 74 90 C 84 92 92 86 92 78 L 92 68 L 72 60 L 62 70 C 48 64 36 52 30 38 L 40 28 L 32 8 Z" },
    { "camera", "B:M 8 32 C 8 28 12 26 16 26 L 30 26 L 36 16 L 64 16 L 70 26 L 84 26 C 88 26 92 28 92 32 L 92 78 C 92 82 88 84 84 84 L 16 84 C 12 84 8 82 8 78 Z|h:O 50 54 15" },
    { "photo", "B:R 8 16 84 68 8|D:M 10 76 L 34 52 L 56 72 L 68 60 L 90 80|d:O 68 36 8" },
    /* One contour from the top of the tube around the bulb. At the fitted
       width the right edge is 33.9 units from centre. The ticks end at
       26 + 4.8, leaving three units for their round caps. */
    { "thermometer.medium", "S.87/9:A 44.5 15 10.5 180 360 L 55 59 A 44.5 76 20 -58 238 Z"
                            "|F:O 44.5 76 10.5|S.8/7:M 44.5 39 L 44.5 76"
                            "|S.7/6:M 67 15 L 76 15 M 67 27 L 76 27 M 67 39 L 76 39 M 67 51 L 76 51", .aspect_fit = 1 },
    /* Taper the far limbs towards the torso, leaving a narrow gap at the shoulder and hip. */
    { "figure.walk", "F:O 53 10 8.25|S.4/6:O 53 10 8.25"
                     "|F:M 42 33 C 42 24 56 24 56 33 L 54 53 C 54 61 40 61 40 53 Z|S2.4/20:M 49 33 L 47 53"
                     "|F:M 44 26 L 47 31 L 31 43 A 28 56 2.5 0 180 L 27 41 Z|S1.1/12:M 28 56 L 29 43 C 29 41 30 40 32 38 L 45 27.5"
                     "|F:M 62 35 L 69 42.5 A 79 45 2.5 -90 90 L 67 47.5 L 61.5 43 Z|S1.1/11:M 68 45 L 79 45"
                     "|F:M 43 55 L 49 54 L 61 72 A 69 96 2.5 -24 156 L 57 74 Z|S1.22/13:M 46 55 L 59 73 L 69 96"
                     "|F:M 40 63 L 46 72 L 43 77 A 25 96 2.5 38 218 L 38 74 Z|S1.22/12:M 41 75 L 25 96" },
    /* A forward lean, opposing arm swings and a raised knee distinguish the runner from the walker. */
    { "figure.run", "P.4/7:O 63 10 8.25"
                    "|P.76/12.5:M 47 32 C 50 25 60 30 57 37 L 47 56 C 44 63 34 58 37 51 Z"
                    "|S1.08/12:M 21 47 L 27 31 L 52 33 L 69 48 L 86 38"
                    "|S1.2/13:M 14 95 L 32 77 L 42 54 L 69 67 L 54 84" },
    { "mic", "B:R 36 6 28 52 14|S:M 20 44 C 20 62 32 74 50 74 C 68 74 80 62 80 44|S:M 50 74 L 50 92|S:M 36 92 L 64 92" },
    /* Fixed capsule, cradle, stem and foot. The four round caps light from the bottom up. */
    { "mic.and.signal.meter", "B.94/11:R 53 6 23 54 11.5"
                              "|S.94/11:M 35 40 L 35 47 C 35 87 94 87 94 47 L 94 40 M 64.5 77 L 64.5 94 M 44 94 L 85 94"
                              "|S1.75/17.5:M 8 17 L 8 17 M 8 40.5 L 8 40.5 M 8 64 L 8 64 M 8 87.5 L 8 87.5",
      .levels = "00004321" },
    /* The shackle swings out from the right shoulder. The open lock uses a square image box. */
    { "lock", "B.94/15:R 18 44.5 64 47 6.5|S.94/15:M 27 44 L 27 28 C 27 17 37 8 50 8 C 63 8 73 17 73 28 L 73 44" },
    { "lock.open", "B.94/15:R 6.5 45 54 45.5 6|S.94/15:M 52.5 44.5 A 72 30 19.5 180 360 L 91.5 33" },
    { "eye", "B:M 6 50 C 20 24 36 18 50 18 C 64 18 80 24 94 50 C 80 76 64 82 50 82 C 36 82 20 76 6 50 Z|d:O 50 50 13" },
    /* A single stroke closes the bin and forms the lid. Limit the strokes to keep the handle and ribs separate. */
    { "trash", "B.94/12:M 18.5 24 N 28.5 87 7 180 90 N 71.5 87 7 90 0 L 81.5 24"
               "|S.94/12:M 10 24 L 90 24 M 34 24 A 41 15 7 180 270 A 59 15 7 270 360 L 66 24"
               "|D.78/8:M 35 37 L 36.5 81 M 50 37 L 50 81 M 65 37 L 63.5 81" },
    { "pencil", "B:M 70 8 L 92 30 L 36 86 L 10 92 L 14 64 Z|D:M 60 18 L 82 40" },
    { "gear", "S:O 50 50 34|S:O 50 50 7|S.9:M 50 43 L 50 16 M 56 53.5 L 79.4 67 M 44 53.5 L 20.6 67|S.9:M 50 16 L 50 8 M 67 20.6 L 71 13.6 M 79.4 33 L 86.4 29 M 84 50 L 92 50 M 79.4 67 L 86.4 71 M 67 79.4 L 71 86.4 M 50 84 L 50 92 M 33 79.4 L 29 86.4 M 20.6 67 L 13.6 71 M 16 50 L 8 50 M 20.6 33 L 13.6 29 M 33 20.6 L 29 13.6" },
    { "gearshape", "o.94:G 32.5 9.5 3.5|+B.84:G 31.5 7 1.25|o.94:O 50 50 13|+d:O 50 50 15" },
    { "gearshape.2", G_GEAR },
    { "bus", "B/11:M 23 4 C 40 2 60 2 77 4 C 85 5 88.5 8 88.5 16 L 88.5 85 C 63 86 37 86 11.5 85 L 11.5 16 C 11.5 8 15 5 23 4 Z"
             "|+d:R 16 8 68 53 6 O 23 73 5.5 O 77 73 5.5 R 37 69 26 8 4"
             "|~S/7:M 12 61 L 88 61|~F:O 26 72 4.5 O 74 72 4.5 R 39 69 22 6 3"
             "|F:R 8 81 17 20 5 R 75 81 17 20 5|F:R 1.5 16 14 25 4 R 84.5 16 14 25 4" },
    { "car", "B:M 8 48 L 16 22 C 18 15 22 12.5 29 12.5 L 71 12.5 C 78 12.5 82 15 84 22 L 92 48 C 97 52 98.5 56 98.5 62 L 98.5 75 L 1.5 75 L 1.5 62 C 1.5 56 3 52 8 48 Z|h:M 16.5 40 L 23 22.5 C 24 20 25.5 19 28.5 19 L 71.5 19 C 74.5 19 76 20 77 22.5 L 83.5 40 C 62 37.5 38 37.5 16.5 40 Z|d:O 20 57 6.3 O 80 57 6.3|d:R 36 53.5 28 8 4|F:R -2 70 15 21 4.5 R 87 70 15 21 4.5" },
    /* The sill runs over the wheel arches, leaving both hubs open even on the solid body. */
    { "car.side", "B.94/11:M 13.5 64 L 9 64 C 5 64 3 62 3 58 L 3 54 C 3 48 6 45 13 44 L 26 42 L 39 34"
                  " C 44 31 48 30 56 30 L 62 30 C 72 30 78 34 86 40 L 92 42 C 96 43 97 46 97 50"
                  " L 97 58 C 97 62 95 64 91 64 L 86.5 64 N 79 62.5 7.5 12 -192 L 28.5 64 N 21 62.5 7.5 12 -192 Z"
                  "|S.94/11:A 21 62.5 7.5 12 168|S.94/11:A 79 62.5 7.5 12 168"
                  "|+d:M 33 43 L 42 37 C 46 34 49 34 55 34 L 55 43 Z M 59 34 L 62 34 C 70 34 75 37 82 43 L 59 43 Z" },
    { "largecircle.fill.circle", "S:O 50 50 41.75|F:O 50 50 28" },
    { "tram", "B1.35/15:M 51 7 C 25 7 18 9 18 42 L 18 67 C 18 76 21 78 30 78 L 72 78 C 81 78 84 76 84 67 L 84 42 C 84 9 77 7 51 7 Z"
              "|+D.7/7.5:M 39.5 13.5 L 62.5 13.5|+d:R 22.5 22.5 57 34 5 E 30 69 6 5 E 72 69 6 5"
              "|~S.7/6:M 40 20 L 62 20 M 18 56 L 84 56|~F:E 32 66 4.5 4 E 70 66 4.5 4"
              "|S/11:M 35 78 L 21 96 M 67 78 L 81 96|S.84/7:M 25 91 L 77 91" },
    { "tray", "S.96:M 31 22 L 69 22 C 73 22 76 24 78 27 L 92 45 C 93.5 47 94 48 94 51 L 94 68 C 94 75 91 78 84 78 L 16 78 C 9 78 6 75 6 68 L 6 51 C 6 48 6.5 47 8 45 L 22 27 C 24 24 27 22 31 22 Z"
              "|~S.9:M 7 48.5 L 37.5 48.5 C 37.5 64 62.5 64 62.5 48.5 L 93 48.5"
              "|+F:M 6 51 L 7 47 L 36 47 C 39 47 40 48 40 51 C 40 63 60 63 60 51 C 60 48 61 47 64 47 L 93 47 L 94 51 L 94 68 C 94 75 91 78 84 78 L 16 78 C 9 78 6 75 6 68 Z" },
    { "cart", "S:M 6 14 L 20 14 L 30 66 L 84 66|B:M 24 24 L 92 24 L 84 54 L 28 54 Z|F:O 36 84 7 O 76 84 7" },
    { "bag", "B:M 16 32 L 84 32 L 88 92 L 12 92 Z|S:M 34 40 L 34 26 C 34 14 42 8 50 8 C 58 8 66 14 66 26 L 66 40" },
    { "creditcard", "B/11:R 2 16 96 68 8|o1.1/11:M 3 36 L 97 36|+D1.3/11:M -5 36 L 105 36|d:R 14 58 20 17 4" },
    /* The two semicircular notches are part of the contour. The stub's
       perforations reverse out of the solid ticket and stay separate at black weight. */
    { "ticket", "B.94/10:A 12 28 8 180 270 A 88 28 8 270 360 N 96 50 12 -90 -270"
                " A 88 72 8 0 90 A 12 72 8 90 180 N 4 50 12 90 -90 Z"
                "|D.85/7:M 68 32 L 68 36 M 68 48 L 68 52 M 68 64 L 68 68", .aspect_fit = 1 },
    /* The pediment and step stand clear of the capitals and feet. */
    { "building.columns", "B/8:M 8 30 L 50 7 L 92 30 Z|S/9:M 4 94 L 96 94"
                          "|S.88/8:M 11 40 L 23 40 M 33 40 L 45 40 M 55 40 L 67 40 M 77 40 L 89 40"
                          " M 11 83 L 23 83 M 33 83 L 45 83 M 55 83 L 67 83 M 77 83 L 89 83"
                          "|S.88/11:M 17 40 L 17 83 M 39 40 L 39 83 M 61 40 L 61 83 M 83 40 L 83 83" },
    { "cup.and.saucer", "S.94/9:M 86 25 C 106 25 106 47 81 47"
                        "|B.94/10:M 14 25 C 14 6 86 6 86 25 C 86 52 70 67 50 67 C 30 67 14 52 14 25 Z"
                        "|o.94/10:M 14 25 C 14 44 86 44 86 25|+d:E 50 25 32 10"
                        "|B.84/8:M 10 56 C -18 67 -3 90 50 90 C 103 90 118 67 90 56 C 74 86 26 86 10 56 Z" },
    { "banknote", "B:R 6 22 88 56 6|h:O 50 50 12" },
    { "house", "o.98:M 14.5 38 L 14.5 84 C 14.5 90 17 92.5 23 92.5 L 77 92.5 C 83 92.5 85.5 90 85.5 84 L 85.5 38|"
               "+B:M 15 53 L 50 24.5 L 85 53 L 85 84 C 85 90 82.5 92.5 77 92.5 L 23 92.5 C 17.5 92.5 15 90 15 84 Z|"
               "+D2:M 2 47 L 46 11 C 49 8 51 8 54 11 L 98 47|"
               "S.99:M 2 47 L 46 11 C 49 8 51 8 54 11 L 98 47|"
               "F:M 81 32 L 81 17 L 86 17 L 86 36 Z|S.8:M 81 32 L 81 17 L 86 17 L 86 36|"
               "~F:R 37.5 60 25 32.5 3|+d:R 38 60 24 29 2" },
    { "person", G_PERSON_PATH("B") },
    { "person.badge.plus", G_PERSON_BADGE_MARK, .secondary = G_PERSON_BADGE_BODY, .inlay = G_PERSON_BADGE_DETAIL("S") },
    { "person.2", G_DEPTH(G_LEAD("68.4 10 .8 .8"), G_SIDE("27.6 10 .8 .8")) },
    { "person.3", G_DEPTH(G_LEAD("50 20 .6 .6"), G_SIDE("19.4 20 .6 .6") "|" G_SIDE("80.6 20 -.6 .6")) },
    { "person.crop.circle", G_PERSON_CIRCLE }, { "person.circle", G_PERSON_CIRCLE },
    { "sun.max", G_SUN }, { "sun.min", "B.76:O 50 50 15.5|S.76:T 50 50 29 35 8" },
    /* Each tine branches two thirds along a spoke and extends the last third
       parallel to its neighbour. Limit the strokes to keep the forks apart. */
    { "snowflake", "S.75/11:T 50 50 0 42 6|S.62/8.5:Y 50 50 28 14 6", 30, .aspect_fit = 1 },
    { "moon", G_MOON }, { "moon.stars", G_MOON "|F:M 76 10 C 77.6 17.4 77.6 17.4 85 19 C 77.6 20.6 77.6 20.6 76 28 C 74.4 20.6 74.4 20.6 67 19 C 74.4 17.4 74.4 17.4 76 10 Z" },
    { "cloud", "B:A 22 62 16 90 270.3 A 46 44 24 175.2 347.5 A 75 58 20 -106.2 90 Z" },
    /* Palette order: foreground cloud (including lightning) or haze,
       then the sky if present, then rain. */
    { "cloud.sun", G_CLOUD_BANK, .secondary = G_BEHIND_SUN, .aspect_fit = 1 },
    { "cloud.sun.rain", G_CLOUD_BANK, .secondary = G_BEHIND_SUN, .tertiary = G_SHOWERS },
    { "cloud.moon", G_CLOUD_BANK, .secondary = G_BEHIND_MOON },
    { "cloud.moon.rain", G_CLOUD_BANK, .secondary = G_BEHIND_MOON, .tertiary = G_SHOWERS },
    { "cloud.rain", G_CLOUD_BANK, .secondary = G_SHOWERS },
    { "cloud.bolt", G_STORM_CLOUD },
    { "cloud.bolt.rain", G_STORM_CLOUD, .secondary = G_STORM_RAIN },
    { "sun.haze", G_HAZE, .secondary = G_HAZY_SUN },
    { "wind", "S.82/10:M 7 34 C 24 29 39 33 50 33 N 50 23 10 90 -160"
              " M 7 51 C 34 41 60 55 79 55 N 79 42 13 90 -174"
              " M 7 68 C 22 63 36 62 51 67 A 48 77 10 -73 185" },
    /* Keep a passage between the bolt's two bars. The solid variant can grow at full weight. */
    { "bolt", "~S.96/9.5:" G_BOLT "|+B.96:" G_BOLT },
    { "flame", "B.87:M 31 6 C 60 6 81 29 81 60 C 81 80 67 92 50 92 C 31 92 20 81 20 65 C 20 52 29 44 26 30"
               " C 32 30 36 36 38 43 C 43 29 37 17 29 9 C 27 7 28 6 31 6 Z"
               "|d:M 50 45 C 59 50 64 60 64 70 C 64 87 37 87 37 71 C 37 65 41 61 43 56 L 47 62 C 50 57 51 52 50 45 Z" },
    { "drop", "B:M 50 9 C 57 21 77 45 77 63 C 77 79 65 91 50 91 C 35 91 23 79 23 63 C 23 45 43 21 50 9 Z" },
    { "leaf", "B.94:M 13 12 C 23 29 38 20 53 20 C 71 20 82 32 82 50 C 82 69 69 81 51 81 C 19 81 8 50 13 12 Z"
              "|~S.7:M 33 38 C 43 55 60 44 77 65"
              "|S1.3/16:M 77 65 C 82 71 86 79 88 89"
              "|+d:M 32 36 C 31 34 33 34 35 36 C 48 53 70 36 98 65 L 98 90 C 89 74 83 71 77 64 C 62 46 36 61 32 36 Z" },
    { "pawprint", "B:E 50 68 18 15|B:E 20 46 8 10|B:E 38 24 8 10|B:E 62 24 8 10|B:E 80 46 8 10" },
    { "timer", "B:O 50 50 43|D.8:M 50 7 L 50 18 M 50 50 L 71 27|d:O 50 50 6" },
    { "stopwatch", G_TIMER },
    { "clock", G_CIRCLE "|D.85/8:M 50 24 L 50 52 L 27 52" },
    { "hourglass", "B:M 22 8 L 78 8 L 78 20 L 56 50 L 78 80 L 78 92 L 22 92 L 22 80 L 44 50 L 22 20 Z" },
    { "calendar", G_CALENDAR_PATH(" R 69 53.5 7 7 2") },
    { "calendar.badge.clock", G_CALENDAR_BADGE_MARK, .secondary = G_CALENDAR_BADGE_BODY, .inlay = G_CALENDAR_BADGE_DETAIL("S") },
    { "checklist", "S:M 8 20 L 15 27 L 27 13|S:M 40 20 L 92 20|S:M 8 50 L 15 57 L 27 43|S:M 40 50 L 92 50|S:M 8 80 L 15 87 L 27 73|S:M 40 80 L 92 80" },
    /* The folds run right through the edges of the solid sheet. */
    { "map", "B/11:M 9 27 L 35 12 L 65 28 L 91 13 L 91 73 L 65 88 L 35 72 L 9 87 Z"
             "|o/10:M 35 12 L 35 72 M 65 28 L 65 88|+D.85/7:M 35 4 L 35 80 M 65 20 L 65 96" },
    { "mappin", "B:O 50 26 18|S:M 50 44 L 50 92" },
    { "mappin.and.ellipse", "B:O 50 24 16|S:M 50 40 L 50 74|S0.8:E 50 84 34 8" },
    { "location", "B:M 88 12 L 10 46 L 46 54 L 54 90 Z" },
    { "location.north", "B:M 50 8 L 84 90 L 50 72 L 16 90 Z" },
    { "magnifyingglass", "S:O 42 42 32|S1.3:M 66 66 L 89 89" },
    /* Opposite windings keep the pivot clear of the needle, even when the needle cuts into a solid dial. */
    { "safari", "B:O 50 50 44|d:M 73 25 L 41 41 L 25 73 C 24 75 25 76 27 75 L 59 59 L 75 27 C 76 25 75 24 73 25 Z O 50 50 5" },
    { "trophy", "B:M 26 10 L 74 10 L 74 34 C 74 52 62 62 50 62 C 38 62 26 52 26 34 Z|S:M 26 18 L 12 18 C 12 34 18 40 28 42|S:M 74 18 L 88 18 C 88 34 82 40 72 42|S:M 50 62 L 50 80|B:M 30 90 L 70 90 L 66 80 L 34 80 Z" },
    { "medal", "B:O 50 64 26|S:M 36 42 L 22 8|S:M 64 42 L 78 8" },
    { "rosette", "B:O 50 40 30|S:M 34 64 L 26 94 L 40 86 L 46 94 L 50 70|S:M 66 64 L 74 94 L 60 86 L 54 94 L 50 70" },
    { "crown", "B:M 10 30 L 30 56 L 50 18 L 70 56 L 90 30 L 82 82 L 18 82 Z" },
    { "gift", "o.94:R 10.75 31.5 78.5 22.25 5.5|+B.94:R 10.75 31.5 78.5 17 3|"
              "o.97:M 17 54 L 17 85 C 17 91 20 93.5 26 93.5 L 74 93.5 C 80 93.5 83 91 83 85 L 83 54|"
              "+B.94:M 17 59 L 83 59 L 83 85 C 83 91 80 93.5 74 93.5 L 26 93.5 C 20 93.5 17 91 17 85 Z|"
              "S.94:M 50 31.5 L 37.5 31.5 C 20 31.5 20 8 36 8 C 44 8 50 14 50 23 Z "
              "M 50 31.5 L 62.5 31.5 C 80 31.5 80 8 64 8 C 56 8 50 14 50 23 Z|"
              "o1.07:M 50 29 L 50 92|+d:R 46.5 28 7 80 0 R 5 52 90 5 0" },
    { "gamecontroller", "B:M 28 26 L 72 26 C 86 26 94 40 94 60 C 94 76 86 82 78 78 C 70 74 66 66 60 66 L 40 66 C 34 66 30 74 22 78 C 14 82 6 76 6 60 C 6 40 14 26 28 26 Z|D:M 20 46 L 36 46|D:M 28 38 L 28 54|d:O 66 42 4.5 O 76 52 4.5" },
    { "tv", "B/10:R 5 15 90 57 6|S/9:M 35 85 L 65 85", .aspect_fit = 1 },
    { "music.note", "P.75/9:E 34 80 15 13|S:M 49 78 L 49 13|P.7/8:M 49 13 L 75 6 L 75 28 L 49 35 Z" },
    { "headphones", "S:M 14 66 L 14 50 C 14 28 30 12 50 12 C 70 12 86 28 86 50 L 86 66|B:R 8 56 20 34 8|B:R 72 56 20 34 8" },
    /* media (AVKit, MediaPlayer) */
    { "airplayaudio", "S:A 50 56 40 200 340|S:A 50 56 25 205 335|F:M 50 60 L 74 92 L 26 92 Z" },
    { "airplayvideo", "S:M 28 70 L 14 70 C 9 70 6 67 6 62 L 6 20 C 6 15 9 12 14 12 L 86 12 C 91 12 94 15 94 20 L 94 62 C 94 67 91 70 86 70 L 72 70|F:M 50 58 L 76 92 L 24 92 Z" },
    { "pip", "S:R 6 16 88 68 9|F:R 50 48 36 28 4" }, { "pip.enter", "S:R 6 16 88 68 9|F:R 50 48 36 28 4|S:M 22 30 L 40 46|S:K 40 46 45 14" },
    { "pip.exit", "S:R 6 16 88 68 9|F:R 50 48 36 28 4|S:M 40 46 L 22 30|S:K 22 30 225 14" },
    { "arrow.up.left.and.arrow.down.right", "S:M 14 40 L 14 14 L 40 14|S:M 14 14 L 42 42|S:M 86 60 L 86 86 L 60 86|S:M 86 86 L 58 58" },
    { "arrow.down.right.and.arrow.up.left", "S:M 42 16 L 42 42 L 16 42|S:M 42 42 L 12 12|S:M 58 84 L 58 58 L 84 58|S:M 58 58 L 88 88" },
    { "hifispeaker", "B:R 22 6 56 88 10|S:O 50 64 16|F:O 50 26 7" },
    { "wifi", G_WIFI, .levels = "321", .strike = "S.78:M 14.5 13 L 89 87.5", .aspect_fit = 1 },
#define BATTERY(level) { "battery." #level, battery_case }, { "battery." #level "percent", battery_case }
    BATTERY(0), BATTERY(25), BATTERY(50), BATTERY(75), BATTERY(100),
#undef BATTERY
    { "battery.100.bolt", battery_case }, { "battery.100percent.bolt", battery_case },
    { "shield", "B:M 50 6 L 86 20 L 86 46 C 86 70 70 86 50 94 C 30 86 14 70 14 46 L 14 20 Z" },
    { "checkmark.shield", "B:M 50 6 L 86 20 L 86 46 C 86 70 70 86 50 94 C 30 86 14 70 14 46 L 14 20 Z|D:M 32 50 L 45 64 L 68 36" },
    { "hand.thumbsup", G_THUMB }, { "hand.thumbsdown", G_THUMB, 0, 2 },
    { "hand.raised", "B:M 32 94 L 24 76 L 12 58 C 9 53 11 47 16 46 C 20 45 23 47 26 51 L 27 53 L 27 26 C 27 19 37 19 37 26 L 37 46 "
                     "L 39 16 C 39 9 49 9 49 16 L 49 46 L 51 18 C 51 11 61 11 61 18 L 61 48 L 63 28 C 63 21 73 21 73 28 L 73 62 "
                     "C 73 80 66 94 56 94 Z" },
    { "sparkles", G_SPARKLES }, { "sparkle", "F:M 50 6 C 57.9 42.1 57.9 42.1 94 50 C 57.9 57.9 57.9 57.9 50 94 C 42.1 57.9 42.1 57.9 6 50 C 42.1 42.1 42.1 42.1 50 6 Z" },
    { "wand.and.stars", "S1.3:M 12 90 L 58 44|F:M 66 6 C 68.9 19.1 68.9 19.1 82 22 C 68.9 24.9 68.9 24.9 66 38 C 63.1 24.9 63.1 24.9 50 22 C 63.1 19.1 63.1 19.1 66 6 Z M 86 42 C 87.8 50.2 87.8 50.2 96 52 C 87.8 53.8 87.8 53.8 86 62 C 84.2 53.8 84.2 53.8 76 52 C 84.2 50.2 84.2 50.2 86 42 Z M 36 3 C 37.6 10.4 37.6 10.4 45 12 C 37.6 13.6 37.6 13.6 36 21 C 34.4 13.6 34.4 13.6 27 12 C 34.4 10.4 34.4 10.4 36 3 Z" },
    { "key", "B:O 30 50 20|S:M 50 50 L 92 50|S:M 78 50 L 78 66|S:M 90 50 L 90 62|h:O 26 50 6" },
    { "power", "S:A 50 54 36 300 600|S:M 50 8 L 50 48" },
    { "link", "S:R 4 36 54 28 14|S:R 42 36 54 28 14", 315 },
    { "cross", "B:M 38 8 L 62 8 L 62 38 L 92 38 L 92 62 L 62 62 L 62 92 L 38 92 L 38 62 L 8 62 L 8 38 L 38 38 Z" },
    { "bubble.left", G_BUBBLE }, { "message", G_BUBBLE_OVAL }, { "bubble.right", G_BUBBLE, 0, 1 },
    { "text.bubble", G_BUBBLE "|D:M 28 38 L 72 38|D:M 28 54 L 60 54" },
    { "questionmark.bubble", G_BUBBLE "|D0.8:M 39 37 C 39 30 44 26 50 26 C 57 26 61 31 61 36.5 C 61 45 50 45 50 54|d:O 50 65.5 4.5" },
    { "doc.on.doc", G_DEPTH(G_FRONT_PAGE, G_BACK_PAGE) },
    { "doc", G_DOC }, { "eyedropper", "B:M 60 14 C 66 8 76 8 82 14 L 86 18 C 92 24 92 34 86 40 L 78 48 L 52 22 Z|S:M 70 40 L 26 84 L 14 88 L 18 76 L 62 32" }, { "clipboard", "B:R 18 14 64 80 7|F:R 36 6 28 15 4" }, { "doc.on.clipboard", "B:R 10 14 58 76 7|F:R 26 6 26 14 4|B:M 44 40 L 70 40 L 88 58 L 88 94 L 44 94 Z|D:M 70 40 L 70 58 L 88 58" }, { "doc.text", G_DOC "|D:M 34 50 L 68 50|D:M 34 64 L 68 64|D:M 34 78 L 56 78" },
    { "folder", "B:" G_FOLDER_PATH "|~S.85:M 19.5 36 L 80.5 36" G_FOLDER_SEAM },
    { "folder.badge.plus", G_FOLDER_BADGE_MARK, .secondary = G_FOLDER_BADGE_BODY, .inlay = G_FOLDER_BADGE_DETAIL("S") },
    { "book", "B:M 50 22 C 38 12 22 12 8 16 L 8 84 C 22 80 38 80 50 90 C 62 80 78 80 92 84 L 92 16 C 78 12 62 12 50 22 Z|D:M 50 22 L 50 90" },
    { "video", "B:R 6 24 62 52 10|B:M 74 44 L 94 30 L 94 70 L 74 56 Z" },
    { "square.and.arrow.up", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|S:K 50 6 270 24" },
    { "square.and.arrow.up.on.square", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|S:K 50 6 270 24" },
    { "square.and.arrow.down", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|D:K 50 62 90 22" },
    /* media */
    { "play", "B1.3/13:M 22 11 L 84 50 L 22 89 Z" }, { "pause", "B:R 18 12 22 76 4|B:R 60 12 22 76 4" },
    { "stop", "B:R 14 14 72 72 8" }, { "record.circle", "S:O 50 50 42|F:O 50 50 24" },
    { "forward", G_FORWARD }, { "backward", G_FORWARD, 0, 1 }, { "forward.end", G_FORWARD_END }, { "backward.end", G_FORWARD_END, 0, 1 },
    { "playpause", "B:M 6 18 L 46 50 L 6 82 Z|F:R 60 18 10 64 2 R 80 18 10 64 2" },
    { "speaker", G_SPEAKER },
    { "speaker.wave.1", G_VOLUME_1, .levels = "01" },
    { "speaker.wave.2", G_VOLUME_2, .levels = "012" },
    { "speaker.wave.3", G_VOLUME_3, .levels = "0123" },
    /* text formatting */
    { "textformat.size.smaller", "S:M 30 78 L 50 30 L 70 78|S:M 37 62 L 63 62" },
    { "textformat.size.larger", "S1.1:M 12 92 L 50 8 L 88 92|S1.1:M 25 64 L 75 64" },
    { "textformat.size", "S1.1:M 6 88 L 36 14 L 66 88|S1.1:M 16 64 L 56 64|S:M 62 88 L 78 50 L 94 88|S:M 67 76 L 89 76" },
    { "highlighter", "B:M 26 66 L 60 14 L 82 28 L 48 80 Z|B:M 26 66 L 16 84 L 36 86 L 48 80|S:M 8 94 L 92 94" },
    { "arrow.down.and.line.horizontal.and.arrow.up", "S:M 8 50 L 92 50|S:M 50 6 L 50 36|S:K 50 36 90 16|S:M 50 94 L 50 64|S:K 50 64 270 16" },
    { "arrow.up.and.line.horizontal.and.arrow.down", "S:M 8 50 L 92 50|S:M 50 38 L 50 8|S:K 50 8 270 16|S:M 50 62 L 50 92|S:K 50 92 90 16" },
    /* Focus modes and controls (Control Center) */
    { "bed.double", "B:R 8 44 84 30 6|S:M 8 30 L 8 88 M 92 74 L 92 88|B:R 20 32 24 12 5|B:R 56 32 24 12 5" },
    { "person.lanyardcard", "B:R 14 26 72 64 9|S:M 50 8 L 50 26|h:O 38 52 8|S:M 26 76 C 26 66 32 62 38 62 C 44 62 50 66 50 76 M 60 50 L 76 50 M 60 62 L 72 62" },
    { "briefcase", "B:R 8 30 84 58 8|S:M 36 30 L 36 20 C 36 16 38 14 42 14 L 58 14 C 62 14 64 16 64 20 L 64 30|D:M 8 54 L 92 54" },
    { "lightbulb", "B:M 50 6 C 30 6 18 20 18 38 C 18 52 28 60 32 68 L 68 68 C 72 60 82 52 82 38 C 82 20 70 6 50 6 Z|S:M 34 80 L 66 80 M 38 92 L 62 92" },
};

#pragma GCC diagnostic pop

/* single characters drawn as text (in enclosures: "dollarsign.circle", "a.circle") */
static const struct { const char *name, *text; } text_glyphs[] = {
    { "dollarsign", "$" }, { "eurosign", "€" }, { "sterlingsign", "£" }, { "yensign", "¥" }, { "number", "#" },
    { "at", "@" }, { "percent", "%" }, { "textformat.abc", "abc" }, { "textformat.123", "123" },
};

/* How large iOS draws a symbol, relative to the point size: its image (w, h, without the fixed margin UIImage.m adds),
   and the scale and offset (in grid units) that give isim's drawing the same extents. Symbols that are not listed keep
   a 1.2 em square and their own extents. */
struct symbol_fit {
    const char *name;
    float w, h, sx, sy, dx, dy;
    /* Optional regular ink dimensions in em, before rounding and bearings.
       These are available where a single rate fits across optical sizes. */
    float ink_w, ink_h;
    int equal_margins;
    int pointed;    /* The tips extend further as a sharp mark grows heavier. */
};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
static const struct symbol_fit symbol_fits[] = {
    /* Optical bearings for standalone objects. Retain the common grid
       inside enclosures, where all the marks must fit the same shape. */
    /* Keep the ink and the pixel-rounded margins separate. The height
       of a standalone mark can determine a whole row's line height. */
    { "tag", 1.27f, 1.25f, 1, 1, 0, 0, 1.04f, 1.10f },
    { "seal", 1.25f, 1.29f, 1, 1, 0, 0, 1.10f, 1.15f, 1 },
    { "tv", 1.44f, 1.14f, 1.13f, 1.14f, 0, 0, 1.22f, .98f },
    { "music.note", .814f, 1.118f, .89f, 1, 0, 0, .60f, .99f },
    { "pencil", .990f, .902f, .86f, .84f, -.85f, 0 },
    { "lightbulb", .873f, 1.255f, .83f, 1.12f, 0, 0, .66f, 1.13f },
    { "timer", 1.125f, 1.12f, 1, 1, 0, 0 },
    { "cart", 1.324f, 1.078f, 1.075f, 1, -1, -1 },
    { "bag", 1.088f, 1.118f, 1.025f, 1.04f, 0, 0 },
    { "doc.text", 1.03f, 1.176f, 1.155f, 1.075f, -1, 0 },
    { "creditcard", 1.363f, .961f, 1, 1, 0, 0 },
    /* The ticket's regular ink spans 92 by 60 grid units plus one stroke. */
    { "ticket", 1.34f, .91f, 1, 1, 0, 0, 1.09f, .74f },
    { "cup.and.saucer", 1.480f, 1.078f, 1, 1, 0, 0 },
    { "wind", 1.175f, 1.000f, 1, 1, 0, 0, .98f, .87f },
    { "map", 1.232f, 1.084f, 1, 1, 0, 0 },
    { "person.badge.plus", 1.080f, 1.288f, 0.963f, 0.905f, 0.3f, -10.5f },
    { "folder.badge.plus", 1.342f, 1.143f, 1.045f, 1.000f, 0.0f, 3.0f },
    { "calendar.badge.clock", 1.216f, 1.221f, 0.991f, 0.976f, 0.0f, -6.5f },
    { "bell.badge", 1.119f, 1.250f, 0.970f, 0.990f, -0.4f, 2.4f },
    { "house", 1.393f, 1.180f, 1.026f, 1.026f, 0.0f, 0.0f },
    { "calendar", 1.210f, 1.055f, 0.991f, 0.976f, -0.1f, 0.5f },
    { "clock", 1.154f, 1.147f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "bell", 1.117f, 1.160f, 0.974f, 0.989f, -0.2f, -0.1f },
    { "gearshape", 1.203f, 1.197f, 1.039f, 1.039f, -0.2f, 0.2f },
    { "gift", 1.164f, 1.176f, 0.998f, 1.005f, -0.2f, -0.2f },
    { "safari", 1.154f, 1.147f, 0.945f, 0.946f, 0.2f, -0.0f },
    { "heart", 1.209f, 1.055f, 0.984f, 0.982f, -0.0f, 0.2f },
    { "bolt", 0.950f, 1.283f, 0.867f, 1.049f, -0.4f, -0.1f },
    { "star", 1.272f, 1.197f, 1.094f, 1.092f, -0.3f, 0.3f },
    { "bookmark", 1.005f, 1.197f, 1.004f, 1.048f, -0.1f, 0.3f },
    { "person.2", 1.555f, 1.104f, 1.25f, 1.25f, 0, -3 },
    { "person.3", 2.068f, 1.104f, 1.667f, 1.667f, 0, -3 },
    { "doc.on.doc", 1.235f, 1.453f, 1, 1, 0, -3 },
    { "cylinder.split.1x2", 1.090f, 1.192f, 1, 1, 0, 0 },
    { "circle.hexagongrid", 1.225f, 1.143f, 1, 1, -.25f, .25f },
    { "circle.grid.3x3", 1.265f, 1.133f, 1, 1, -.25f, -.25f },
    { "chart.bar", 1.487f, 1.066f, 1.25f, 1, 0, 0 },
    { "cellularbars", 1.516f, 1.017f, 1, 1, 0, 0 },
    { "wifi", 1.293f, .949f, 1, 1, -.4f, 0 },
    { "wifi.slash", 1.293f, 1.192f, 1, 1, -.4f, 6.5f },
    { "exclamationmark.triangle", 1.206f, 1.085f, 1, 1, 0, 0 },
    { "square.stack", 1.100f, 1.385f, 1, 1, 0, -4 },
    { "rectangle.stack", 1.264f, 1.327f, 1.21f, .95f, 0, -3 },
    { "square.stack.3d.up", 1.225f, 1.337f, 1, 1, 0, 4 },
    { "square.3.layers.3d", 1.245f, 1.250f, 1, 1, 0, 0 },
    { "person", 1.087f, 1.055f, 0.963f, 0.909f, -0.2f, -0.7f },
    { "folder", 1.346f, 1.042f, 1.057f, 0.999f, -0.4f, -0.7f },
    { "tray", 1.377f, 0.993f, 1.103f, 1.230f, -0.2f, 0.4f },
    { "paperplane", 1.210f, 1.176f, 1.025f, 1.025f, -2.6f, 0.3f },
    { "flag", 1.117f, 1.116f, 1.078f, 0.949f, 0.8f, -1.3f },
    { "message", 1.297f, 1.103f, 1.146f, 1.121f, -0.4f, 1.2f },
    { "envelope", 1.407f, 0.993f, 1.190f, 1.155f, -0.3f, 0.2f },
    { "cloud", 1.311f, 0.927f, 1.110f, 1.086f, -0.4f, 1.2f },
    { "cloud.sun", 1.419f, 1.211f, 1.240f, 1.240f, 2.0f, 14.0f, 1.17f, 1.044f },
    { "cloud.sun.rain", 1.419f, 1.540f, 1.240f, 1.240f, 2.0f, -1.0f },
    { "cloud.moon", 1.303f, 1.055f, 1.240f, 1.240f, 9.0f, 9.0f },
    { "cloud.moon.rain", 1.303f, 1.385f, 1.240f, 1.240f, 9.0f, -9.0f },
    { "cloud.rain", 1.216f, 1.25f, 1.42f, 1.36f, 23.5f, -16.5f },
    { "cloud.bolt", 1.235f, 1.337f, 1.420f, 1.420f, 23.5f, -17.0f },
    { "cloud.bolt.rain", 1.235f, 1.337f, 1.420f, 1.420f, 23.5f, -17.0f },
    { "sun.haze", 1.342f, 1.298f, 1.040f, 1.020f, 0.0f, 1.5f },
    { "moon", 1.133f, 1.147f, 1.012f, 1.012f, 1.5f, -1.5f },
    { "snowflake", 1.055f, 1.154f, 1, 1, 0, 0 },
    { "sun.max", 1.216f, 1.209f, 1.058f, 1.062f, -0.5f, 0.3f },
    { "drop", 0.838f, 1.139f, 1.001f, 1.009f, -0.1f, 0.4f },
    { "flame", 0.978f, 1.209f, 1.113f, 1.037f, -0.6f, 1.3f },
    { "leaf", 1.197f, 1.073f, 1.139f, 0.964f, -0.4f, -0.3f },
    { "lock", 0.920f, 1.116f, 0.826f, 0.950f, -0.1f, 0.5f },
    { "trash", 1.079f, 1.240f, 0.981f, 1.068f, -0.4f, -0.4f },
    { "gear", 1.282f, 1.277f, 1.107f, 1.107f, 0.0f, 0.0f },
    { "tram", 0.985f, 1.3865f, 0.998f, 1.165f, -1.2f, -1.4f },
    { "checkmark", 1.059f, 0.993f, 0.961f, 1.021f, -1.6f, 3.0f },
    { "square.and.arrow.up", 1.089f, 1.328f, 1.000f, 1.031f, -0.5f, 3.1f },
    /* Upright arrows have wider side bearings than the horizontal arrows' top and bottom margins. */
    { "arrow.right", 1.105f, .920f, .948f, 1, 0, 0 },
    { "arrow.forward", 1.105f, .920f, .948f, 1, 0, 0 },
    { "arrow.left", 1.105f, .920f, .948f, 1, 0, 0 },
    { "arrow.backward", 1.105f, .920f, .948f, 1, 0, 0 },
    { "arrow.up", .980f, 1.073f, 1, 1, 0, 0, .740f, .922f },
    { "arrow.down", .980f, 1.073f, 1, 1, 0, 0, .740f, .922f },
    /* The diagonal keeps its corner-to-corner stroke and has wider side bearings. */
    { "arrow.up.right", .95f, .845f, 1.1f, 1.1f, 0, 0 },
    { "arrow.down.right", .95f, .845f, 1.1f, 1.1f, 0, 0 },
    { "arrow.up.left", .95f, .845f, 1.1f, 1.1f, 0, 0 },
    { "arrow.down.left", .95f, .845f, 1.1f, 1.1f, 0, 0 },
    { "plus", 0.995f, 0.990f, 0.959f, 0.959f, 0.0f, 0.0f },
    { "arrow.clockwise", 1.055f, 1.240f, 1.000f, 1.016f, 0.0f, -4.5f },
    { "magnifyingglass", 1.185f, 1.125f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "circle", 1.154f, 1.147f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "person.crop.circle", 1.162f, 1.186f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "forward", 1.553f, 1.000f, 1.290f, 0.918f, 0.0f, 0.0f },
    { "backward", 1.553f, 1.000f, 1.290f, 0.918f, 0.0f, 0.0f },
    /* The play triangle has a narrower advance while keeping its optical offset. */
    { "play", .860f, 1.000f, .900f, .825f, 1.2f, 0 },
    { "location", 1.150f, 1.150f, 0.985f, 0.980f, -3.5f, 0.0f, 1.01f, .974f, 1, 1 },
    { "waveform", 1.160f, 1.190f, 0.925f, 1.061f, 0.0f, 0.0f },
    { "speaker.wave.1", 1.184f, 1.135f, 1.25f, 1.25f, 20.625f, 0 },
    { "speaker.wave.2", 1.418f, 1.135f, 1.25f, 1.25f, 10, 0 },
    { "speaker.wave.3", 1.652f, 1.135f, 1.25f, 1.25f, -.625f, 0 },
    { "mic.and.signal.meter", 1.303f, 1.220f, 1, 1, 1, 0 },
    { "minus", 1.040f, 0.242f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "xmark", 1.020f, 0.940f, 1.045f, 1.045f, 0.0f, 0.0f },
    { "chevron.right", 0.707f, 1.003f, 1.020f, 1.000f, 5.7f, 0.0f },
    { "chevron.forward", 0.707f, 1.003f, 1.020f, 1.000f, 5.7f, 0.0f },
    { "chevron.left", 0.707f, 1.003f, 1.020f, 1.000f, 5.7f, 0.0f },
    { "chevron.backward", 0.707f, 1.003f, 1.020f, 1.000f, 5.7f, 0.0f },
    { "chevron.down", 1.082f, 0.628f, 1.020f, 1.000f, 0.0f, 0.0f },
    { "chevron.up", 1.082f, 0.628f, 1.020f, 1.000f, 0.0f, 0.0f },
    { "chevron.up.chevron.down", 0.884f, 1.097f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "ellipsis", 1.061f, 0.336f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "mic", 0.978f, 1.190f, 0.945f, 1.010f, 0.0f, 0.9f },
    { "bus", 1.301f, 1.284f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "capsule", 1.413f, 1.086f, 1.150f, 1.150f, 0.0f, 0.0f, 1.254f, .935f, 1 },
    { "iphone", 0.989f, 1.187f, 1.000f, 1.000f, 0.0f, 0.0f, 0, 1.035f },
    { "thermometer.medium", 0.746f, 1.240f, 1.000f, 1.000f, 4.8f, 0.0f, .509f, 1.087f },
    { "figure.walk", 0.933f, 1.301f, 1.000f, 1.000f, -2.5f, -1.0f, 0, 1.147f },
    { "figure.run", 1.050f, 1.196f, 1, 1, 0, 0 },
    { "car.side", 1.974f, 0.939f, 1.600f, 1.600f, 0.0f, 0.0f, 1.738f, .787f },
    { "car", 1.384f, 1.055f, 1.000f, 1.000f, 0.0f, 0.0f },
#define BATTERY_FIT(name, h, ink) { "battery." name, 1.69f, h, 1, 1, 0, 0, 1.446f, ink }
#define BATTERY(level) BATTERY_FIT(#level, .82f, .662f), BATTERY_FIT(#level "percent", .82f, .662f)
    BATTERY(0), BATTERY(25), BATTERY(50), BATTERY(75), BATTERY(100),
    BATTERY_FIT("100.bolt", 1.055f, .891f), BATTERY_FIT("100percent.bolt", 1.055f, .891f),
#undef BATTERY
#undef BATTERY_FIT
};
#pragma GCC diagnostic pop
static const struct symbol_fit *find_fit(const char *name) {
    for (size_t i = 0; i < sizeof symbol_fits / sizeof *symbol_fits; i++) if (!strcmp(symbol_fits[i].name, name)) return &symbol_fits[i];
    return NULL;
}

#include "host_symbolsizes.inc"
/* the measured box of a symbol, or of one like it: filled for outlined, any symbol in a circle for another */
static const struct symbol_box *find_box(const char *name) {
    char like[2][128];
    size_t n = strlen(name);
    int fill = n > 5 && !strcmp(name + n - 5, ".fill");
    snprintf(like[0], sizeof like[0], fill ? "%.*s" : "%.*s.fill", (int)(fill ? n - 5 : n), name);
    const char *base = fill ? like[0] : name; size_t b = strlen(base);
    snprintf(like[1], sizeof like[1], "%s", !strcmp(base, "circle") || (b > 7 && !strcmp(base + b - 7, ".circle")) ? "plus.circle" : "");
    /* the same symbol pointing the other way */
    static const char *const turned[][2] = { { "chevron.up", "chevron.down" }, { "chevron.forward", "chevron.right" }, { "chevron.backward", "chevron.left" } };
    const char *other = name;
    for (size_t i = 0; i < sizeof turned / sizeof *turned; i++) if (!strcmp(name, turned[i][0])) other = turned[i][1];
    const char *names[] = { other, like[0], like[1] };
    for (int k = 0; k < 3; k++) for (size_t i = 0; i < sizeof symbol_boxes / sizeof *symbol_boxes; i++)
        if (!strcmp(symbol_boxes[i].name, names[k])) return &symbol_boxes[i];
    return NULL;
}

/* The measured images have separately rounded margins. In em, the vertical
   margins are about .0684, .087 and .11. For example, at medium scale each
   margin takes four pixels at 13.5 pt, five at 21 pt and seven at 25 pt (3x). */
static const double symbol_sizes[] = { 14, 17, 22, 32 };
static const double symbol_margins[] = { .0684, .087, .11 };

/* Recover the unrounded pixels per point for one weight and scale. If the ink
   needs n pixels at p points it lies in ((n-1)/p, n/p]. The baseline rounds to
   nearest instead, and can be above or below the image. Intersect all four
   ranges before interpolating weights, so the rounding happens only once. */
static int symbol_ink_bounds(const short *row, int axis, double margin, double *low, double *high) {
    double lo = -INFINITY, hi = INFINITY;
    for (int j = 0; j < 4; j++) {
        double p = symbol_sizes[j], pad = nearbyint(3 * p * margin);
        double n = row[j * 3 + axis] - (axis == 2 ? pad - .5 : 2 * pad);
        lo = fmax(lo, (n - 1) / p);
        hi = fmin(hi, n / p);
    }
    *low = lo; *high = hi;
    return lo < hi;
}
static double symbol_ink_rate(const short *row, int axis, double margin) {
    double lo, hi;
    return symbol_ink_bounds(row, axis, margin, &lo, &hi) ? (lo + hi) / 2 : NAN;
}

/* Some glyphs use the vertical margin on all sides. Others have wider side
   bearings (about 3/32, 1/8 and .16 em). Only use a rule that agrees with
   every measured weight, scale and size. Other widths keep their interpolation. */
static double symbol_side_bearing(const struct symbol_box *box, int scale) {
    static const double wide[] = { 3. / 32, 1. / 8, .16 };
    const double *choices[] = { symbol_margins, wide };
    for (int k = 0; k < 2; k++) {
        int row = 0;
        while (row < 15 && isfinite(symbol_ink_rate(box->at + row * 12, 0, choices[k][row % 3]))) row++;
        if (row == 15) return choices[k][scale - 1];
    }
    return NAN;
}

static void symbol_box_size(const struct symbol_box *box, double pt, int weight, int scale, double size[3]) {
#ifdef __clang__
#pragma STDC FENV_ACCESS ON
#endif
    /* nearbyint rounds each bearing in the caller's mode, and even the ink bounds can
       cross a pixel at fractional sizes. Use the usual ties-to-even mode for layout. */
    int mode = fegetround();
    int restore = mode >= 0 && mode != FE_TONEAREST && fesetround(FE_TONEAREST) == 0;
    static const double weights[] = { 1, 4, 6, 7, 9 };
    double w = weight > 0 && weight <= 9 ? weight : 4, p = fmin(32, fmax(14, pt));
    int i = 0, j = 0;
    while (i < 3 && w > weights[i + 1]) i++;
    while (j < 2 && p > symbol_sizes[j + 1]) j++;
    double u = (w - weights[i]) / (weights[i + 1] - weights[i]);
    /* Each weight has three rows of four (width, height, baseline) triples. */
    const short *light = box->at + (i * 3 + scale - 1) * 12, *heavy = light + 36;
    int sample = pt == symbol_sizes[j] ? j : pt == symbol_sizes[j + 1] ? j + 1 : -1;
    if (sample >= 0 && (u == 0 || u == 1)) {
        const short *at = (u == 0 ? light : heavy) + 3 * sample;
        for (int k = 0; k < 3; k++) size[k] = at[k] / 3.;
    } else {
        for (int k = 0; k < 3; k++) {
            double margin = k == 0 ? symbol_side_bearing(box, scale) : symbol_margins[scale - 1];
            if (isfinite(margin)) {
                double a = symbol_ink_rate(light, k, margin), b = symbol_ink_rate(heavy, k, margin);
                if (isfinite(a) && isfinite(b)) {
                    double ink = (a * (1 - u) + b * u) * pt, pad = nearbyint(3 * pt * margin);
                    size[k] = (k == 2 ? round(ink) + pad : ceil(ink - 1e-6) + 2 * pad) / 3;
                    continue;
                }
            }
            /* No consistent margin. Interpolate the two nearest image measurements. */
            int n = j * 3 + k;
            double left = symbol_sizes[j], right = symbol_sizes[j + 1], t = (p - left) / (right - left);
            double a = light[n] * (1 - u) + heavy[n] * u, b = light[n + 3] * (1 - u) + heavy[n + 3] * u;
            size[k] = (a / left * (1 - t) + b / right * t) * pt / 3;
        }
    }
    if (restore) fesetround(mode);
}
/* The size a symbol with a measured box draws at in a box. Its image has whole pixels, up to 2 % off at small sizes, so with
   the point size and scale it was made with (0: not known) only an image that is stretched by more changes that size. */
static double box_em(const struct symbol_box *box, double w, double h, int weight, int scale, double points) {
    double one[3], own[3], natural = points;
    symbol_box_size(box, 32, weight, 2, one);
    if (!(points > 0)) return 32 * (w / one[0] + h / one[1]) / 2;
    if (scale == 1 || scale == 3) {
        symbol_box_size(box, 32, weight, scale, own);
        points *= (own[0] / one[0] + own[1] / one[1]) / 2;
    } else scale = 2;
    symbol_box_size(box, natural, weight, scale, own);
    /* A measured box can round to a square at just one size. Fit both
       dimensions so extra room on one axis never enlarges the artwork. */
    double stretched = fmin(w / own[0], h / own[1]);
    double em = fabs(stretched - 1) < .025 ? points : points * stretched;
    /* Without a rounded margin the ink can outgrow the box. Use the
       reference fit as a ceiling so rounding never enlarges a tiny mark. */
    if (3 * natural * symbol_margins[scale - 1] <= .5)
        em = fmin(em, 32 * fmin(w / one[0], h / one[1]));
    return em;
}

/* The point size a fitted symbol draws at, from its image's size. The margin around it does not scale with the symbol, and
   a heavier weight's larger image is its thicker strokes, which already reach further out. */
static double fit_em(const struct symbol_fit *f, double w, double h, int weight) {
    static const double grow[] = { 1, .98, .985, .99, 1, 1.012, 1.025, 1.04, 1.055, 1.07 };      /* as in UIImage.m */
    double em = (fmax(0, w - .5) / f->w + fmax(0, h - 2 / 3.) / f->h) / 2;
    /* Below the fixed margins use the available size. Scaling by zero would
       invalidate the Cairo context for every subsequent draw. */
    if (em == 0) return fmin(w / f->w, h / f->h);
    return 1.007 * em / (weight > 0 && weight <= 9 ? grow[weight] : 1);
}

static const struct glyph *find_glyph(const char *name) {
    for (size_t i = 0; i < sizeof glyphs / sizeof *glyphs; i++) if (!strcmp(glyphs[i].name, name)) return &glyphs[i];
    return NULL;
}
static const char *find_text_glyph(const char *name) {
    for (size_t i = 0; i < sizeof text_glyphs / sizeof *text_glyphs; i++) if (!strcmp(text_glyphs[i].name, name)) return text_glyphs[i].text;
    if (strlen(name) == 1 && name[0] >= 'a' && name[0] <= 'z') return name;      /* a.circle ... z.square */
    return NULL;
}

/* stroke width multiplier per UIImage.SymbolWeight (0 unspecified, 1 ultraLight ... 9 black) */
static double symbol_weight_factor(int weight) {
    static const double f[] = { 1, .32, .475, .78, 1, 1.19, 1.31, 1.48, 1.72, 1.92 };
    return weight >= 0 && weight <= 9 ? f[weight] : 1;
}

/* Optical metrics of a fitted mark without a complete table of image
   sizes. As on the measured symbols, round the margins independently
   and round the ink outwards. Weight adds a stroke to the bounds, and
   a wider drawing stretches that stroke along its long dimension. */
static double fitted_scale(int scale) {
    return scale == 1 ? .79 : scale == 3 ? 1.28 : 1;
}
static int fitted_size(const struct symbol_fit *f, double pt, int weight, int scale, double px, double size[3], int *has_margin) {
#ifdef __clang__
#pragma STDC FENV_ACCESS ON
#endif
    if (!f || !f->ink_h || !(px > 0) || !isfinite(pt * px)) return 0;
    static const double sides[] = { .09375, .125, .16 };
    int i = scale == 1 ? 0 : scale == 3 ? 2 : 1;
    int mode = fegetround();
    int restore = mode >= 0 && mode != FE_TONEAREST && fesetround(FE_TONEAREST) == 0;
    double units = pt * px, em = units * fitted_scale(scale);
    double stroke = 1.1 * .074 * (symbol_weight_factor(weight) - 1);
    double vertical = nearbyint(units * symbol_margins[i]);
    double horizontal = f->equal_margins ? vertical : nearbyint(units * sides[i]);
    if (has_margin) *has_margin = vertical > 0 && horizontal > 0;
    double width = f->ink_w ? ceil(em * (f->ink_w + fmax(1, f->ink_w) * stroke)) + 2 * horizontal
                            : round(em * f->w * (1 + stroke) + .5 * px);
    double height = ceil(em * (f->ink_h + (f->pointed && stroke > 0 ? 2 : fmax(1, f->ink_h)) * stroke)) + 2 * vertical;
    /* Centre the image on the cap height, as for a standalone text glyph. */
    size[0] = fmax(1, width) / px;
    size[1] = height / px;
    size[2] = round((height - units * 1443 / 2048) / 2) / px;
    if (restore) fesetround(mode);
    return 1;
}

/* Repeat a tapered tooth around the root circle. The half-width at the root fixes the slope's
   starting point. Inset the end of the flat tip so its rounded corner meets the slope tangentially. */
static void glyph_gear_rim(cairo_t *c, double root, double half, double r) {
    const double pitch = M_PI / 4, tip = 42, taper = M_PI / 18;
    double a = asin(half / root), y = -root * cos(a);
    double flat = half - (y + tip - r) * tan(taper) - r / cos(taper);
    cairo_save(c);
    cairo_translate(c, 50, 50);
    cairo_move_to(c, -half, y);
    for (int i = 0; i < 8; i++) {
        cairo_arc(c, -flat, r - tip, r, M_PI + taper, 1.5 * M_PI);
        cairo_arc(c, flat, r - tip, r, -M_PI / 2, -taper);
        cairo_line_to(c, half, y);
        cairo_arc(c, 0, 0, root, a - M_PI / 2, pitch - a - M_PI / 2);
        cairo_rotate(c, pitch);
    }
    cairo_close_path(c);
    cairo_restore(c);
}

/* In a variable symbol some parts can share a step and some stay lit (speaker).
   A positive value lights the next step, including at the very start of the range. */
static unsigned glyph_dimmed(const struct glyph *g, double value) {
    if (!g || !g->levels || !(value < 1)) return 0;
    int count = 0;
    for (const char *p = g->levels; *p; ++p) if (*p - '0' > count) count = *p - '0';
    int lit = value > 0 ? (int)ceil(value * count) : 0;
    unsigned dim = 0, bit = 1;
    for (const char *p = g->levels; *p; ++p, bit <<= 1) if (*p - '0' > lit) dim |= bit;
    return dim;
}

/* the path program of one part (see the top of this file) */
static void glyph_path(cairo_t *c, const char *p, const char *end, unsigned *bars) {
    int first = 1;
    char *e;
    double v[6];
    while (p < end) {
        while (p < end && *p == ' ') p++;
        if (p >= end) break;
        char cmd = *p++;
        int n = cmd == 'M' || cmd == 'L' ? 2 : cmd == 'C' ? 6 : cmd == 'A' || cmd == 'N' || cmd == 'R' || cmd == 'T' || cmd == 'Y' ? 5 :
                cmd == 'O' || cmd == 'G' ? 3 : cmd == 'E' || cmd == 'K' || cmd == 'X' ? 4 : 0;
        for (int i = 0; i < n; i++) { v[i] = strtod(p, &e); if (e == p) return; p = e; }
        /* A single stroke or fill can contain a run of independent variable bars. */
        if (bars) {
            if (!first && (cmd == 'M' || cmd == 'R')) *bars >>= 1;
            first = 0;
            if (*bars & 1) continue;
        }
        switch (cmd) {
        case 'M': cairo_move_to(c, v[0], v[1]); break;
        case 'L': cairo_line_to(c, v[0], v[1]); break;
        case 'C': cairo_curve_to(c, v[0], v[1], v[2], v[3], v[4], v[5]); break;
        case 'Z': cairo_close_path(c); break;
        case 'A': cairo_arc(c, v[0], v[1], v[2], v[3] * M_PI / 180, v[4] * M_PI / 180); break;
        case 'N': cairo_arc_negative(c, v[0], v[1], v[2], v[3] * M_PI / 180, v[4] * M_PI / 180); break;
        case 'O': cairo_new_sub_path(c); cairo_arc(c, v[0], v[1], v[2], 0, 2 * M_PI); cairo_close_path(c); break;
        case 'E': cairo_new_sub_path(c); cairo_save(c); cairo_translate(c, v[0], v[1]); cairo_scale(c, v[2], v[3]);
                  cairo_arc(c, 0, 0, 1, 0, 2 * M_PI); cairo_restore(c); cairo_close_path(c); break;
        case 'R': {
            double x = v[0], y = v[1], w = v[2], h = v[3], r = fmin(v[4], fmin(w, h) / 2);
            cairo_new_sub_path(c);
            cairo_arc(c, x + w - r, y + r, r, -M_PI / 2, 0); cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI / 2);
            cairo_arc(c, x + r, y + h - r, r, M_PI / 2, M_PI); cairo_arc(c, x + r, y + r, r, M_PI, 3 * M_PI / 2);
            cairo_close_path(c); break; }
        case 'T':
            for (int i = 0; i < v[4]; i++) {
                double a = 2 * M_PI * i / v[4], x = cos(a), y = sin(a);
                cairo_move_to(c, v[0] + x * v[2], v[1] + y * v[2]);
                cairo_line_to(c, v[0] + x * v[3], v[1] + y * v[3]);
            }
            break;
        case 'Y':
            for (int i = 0; i < v[4]; i++) {
                double pitch = 2 * M_PI / v[4], a = pitch * i;
                double x = v[0] + v[2] * cos(a), y = v[1] + v[2] * sin(a);
                cairo_move_to(c, x + v[3] * cos(a - pitch), y + v[3] * sin(a - pitch));
                cairo_line_to(c, x, y);
                cairo_line_to(c, x + v[3] * cos(a + pitch), y + v[3] * sin(a + pitch));
            }
            break;
        case 'X': cairo_translate(c, v[0], v[1]); cairo_scale(c, v[2], v[3]); break;
        case 'G': glyph_gear_rim(c, v[0], v[1], v[2]); break;
        case 'K': {            /* open arrowhead: tip (x, y), pointing along angle, arms of length len at +-42 degrees */
            double a = v[2] * M_PI / 180, l = v[3], s = 42 * M_PI / 180;
            cairo_move_to(c, v[0] - l * cos(a - s), v[1] - l * sin(a - s));
            cairo_line_to(c, v[0], v[1]);
            cairo_line_to(c, v[0] - l * cos(a + s), v[1] - l * sin(a + s));
            break; }
        default: return;
        }
    }
}

/* draws a path program in the 100x100 grid. fill: the .fill variant. invert: inside a solid enclosure (ink cuts). */
static void glyph_paint(cairo_t *c, const char *prog, const struct symbol_fit *fit, int fill, int invert, double lw, unsigned skip, int variable) {
    cairo_operator_t ink = invert ? CAIRO_OPERATOR_CLEAR : CAIRO_OPERATOR_OVER, cut = invert ? CAIRO_OPERATOR_OVER : CAIRO_OPERATOR_CLEAR;
    const char *p = prog;
    for (; *p; skip >>= 1) {
        const char *end = strchr(p, '|'); if (!end) end = p + strlen(p);
        if ((!variable && (skip & 1)) || (*p == '+' && !fill) || (*p == '~' && fill)) { p = *end ? end + 1 : end; continue; }
        if (*p == '+' || *p == '~') p++;
        char role = *p++;
        char *e; double k = strtod(p, &e); if (e == p) k = 1; p = e;
        double width = lw * k;
        if (*p == '/') { width = fmin(width, strtod(p + 1, &e)); p = e; }
        if (*p == ':') p++;
        cairo_new_path(c);
        cairo_matrix_t grid; cairo_get_matrix(c, &grid);
        if (fit) {                                  /* the shape stretches, its strokes do not */
            cairo_translate(c, 50 + fit->dx, 50 + fit->dy); cairo_scale(c, fit->sx, fit->sy); cairo_translate(c, -50, -50);
        }
        glyph_path(c, p, end, variable ? &skip : NULL);
        cairo_set_matrix(c, &grid);
        cairo_set_line_width(c, width);
        switch (role) {
        case 'P':
        case 'B': cairo_set_operator(c, ink); if (fill || role == 'P') cairo_fill_preserve(c); cairo_stroke(c); break;
        case 'S': cairo_set_operator(c, ink); cairo_stroke(c); break;
        case 'F': cairo_set_operator(c, ink); cairo_fill(c); break;
        case 'X': cairo_set_operator(c, cut); cairo_stroke(c); break;
        case 'x': cairo_set_operator(c, cut); cairo_fill(c); break;
        case 'D': cairo_set_operator(c, fill ? cut : ink); cairo_stroke(c); break;
        case 'h': if (fill) { cairo_set_operator(c, cut); cairo_fill(c); } else { cairo_set_operator(c, ink); cairo_stroke(c); } break;
        case 'd': cairo_set_operator(c, fill ? cut : ink); cairo_fill(c); break;
        case 'o': if (!fill) { cairo_set_operator(c, ink); cairo_stroke(c); } break;
        case 'f': if (fill) { cairo_set_operator(c, ink); cairo_fill(c); } break;
        }
        cairo_new_path(c);
        p = *end ? end + 1 : end;
    }
    cairo_set_operator(c, CAIRO_OPERATOR_OVER);
}

/* Only registered battery names reach the conversion, in either spelling. */
static int battery_percent(const struct glyph *g) {
    return g && g->path == battery_case ? atoi(g->name + strlen("battery.")) : -1;
}

/* An ordinary battery has a primary rim and secondary charge. While charging,
   the whole battery recedes behind the primary bolt, with air around it. */
static void glyph_battery(cairo_t *c, int percent, int charging, int fill, int part, int invert, double lw) {
    if (charging) {
        const struct symbol_fit bolt = { .sx = .53f, .sy = .64f, .dx = -7.5f };
        if (part != 1) {
            glyph_paint(c, battery_case, NULL, 1, invert, lw, 0, 0);
            glyph_paint(c, "B:" G_BOLT, &bolt, 1, !invert, .54 * lw + 12, 0, 0);
        }
        if (part != 2) glyph_paint(c, "B:" G_BOLT, &bolt, 1, invert, .54 * lw, 0, 0);
        return;
    }
    if (part != 1 && percent && !fill) {
        /* Clip the level to a fraction of the usable width inside the rim.
           Extend the fill under the stroke to avoid a seam in monochrome. */
        cairo_save(c);
        if (percent < 100) {
            cairo_rectangle(c, -12, 24, lw / 2 + (109 - lw) * percent / 100, 52);
            cairo_clip(c);
        }
        glyph_paint(c, "F:" BATTERY_CELL, NULL, 0, invert, lw, 0, 0);
        if (part == 2) glyph_paint(c, "S:" BATTERY_CELL, NULL, 0, !invert, lw, 0, 0);
        cairo_restore(c);
    }
    if (part != 2) glyph_paint(c, battery_case, NULL, fill, invert, lw, 0, 0);
}

static void glyph_text(cairo_t *c, const char *text, int invert) {
    PangoLayout *l = pango_cairo_create_layout(c);
    PangoFontDescription *fd = pango_font_description_from_string("Adwaita Sans Bold");
    pango_font_description_set_absolute_size(fd, (strlen(text) > 1 ? 44 : 78) * PANGO_SCALE);
    pango_layout_set_font_description(l, fd); pango_layout_set_text(l, text, -1);
    PangoRectangle ink, logical; pango_layout_get_pixel_extents(l, &ink, &logical);
    cairo_set_operator(c, invert ? CAIRO_OPERATOR_CLEAR : CAIRO_OPERATOR_OVER);
    cairo_move_to(c, 50 - (ink.x + ink.width / 2.0), 50 - (ink.y + ink.height / 2.0));
    pango_cairo_show_layout(c, l);
    cairo_set_operator(c, CAIRO_OPERATOR_OVER);
    pango_font_description_free(fd); g_object_unref(l);
}

enum { ENCL_NONE, ENCL_CIRCLE, ENCL_SQUARE, ENCL_TRIANGLE, ENCL_RECT };
static const char *const enclosure_names[] = { NULL, "circle", "square", "triangle", "rectangle" };

static void glyph_slash(cairo_t *c, double lw, int gap, const char *strike) {
    if (strike) {
        /* Limit both strokes so the gutter leaves room for the smallest wave. */
        glyph_paint(c, strike, NULL, 0, gap, fmin(lw, 12) * (gap ? 2.7 : 1), 0, 0);
        return;
    }
    cairo_set_operator(c, gap ? CAIRO_OPERATOR_CLEAR : CAIRO_OPERATOR_OVER);
    cairo_set_line_width(c, gap ? lw * 2.8 : lw);
    cairo_move_to(c, 12, 8); cairo_line_to(c, 88, 92); cairo_stroke(c);
}

/* A glyph (path program, text or Adwaita SVG) into w x h. Part 0 draws the whole symbol in one colour.
   Layered modes paint the backgrounds (3, 2) before the foreground (1). The enclosure takes precedence over
   the slash, then the glyph's own colour groups. Weight multiplies stroke widths; scale changes image size. */
static void draw_symbol(cairo_t *c, const struct glyph *g, const struct symbol_fit *fit, double em, const char *text, RsvgHandle *svg, int fill, int encl, int slash,
                        double w, double h, double weight, double scale, int part, unsigned dim, int modern) {
    /* Leave the layout box alone. Procedural glyphs need side bearings. */
    double s = em * (g || encl == ENCL_CIRCLE ? 1.1 : 1.2), lw = 7.4 * weight / scale;
    if (scale != 1) s *= 1 + (7.4 * weight - lw) / 84;     /* the strokes' outer edges stay where they were */
    /* fit_em averages the two dimensions to absorb pixel rounding. Limit
       the result when the caller gives a wide mark a square destination. */
    if (!encl && g && g->aspect_fit && fit) s = fmin(s, 1.1 * fmin(w / fit->w, h / fit->h));
    int battery = battery_percent(g);
    /* Legacy callers may still put a wide battery in a square image. */
    if (battery >= 0 && !encl) s = fmin(s, fmin(w / 1.5, h / .72));
    cairo_save(c);
    /* Cairo can discard an ultra-light stroke when the entire symbol
       occupies only a few device pixels. */
    if (s < 8 && cairo_get_tolerance(c) > .01) cairo_set_tolerance(c, .01);
    cairo_translate(c, (w - s) / 2, (h - s) / 2);
    cairo_scale(c, s / 100, s / 100);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND); cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    const char *mark = g && encl == ENCL_CIRCLE ? g->circled : g && encl == ENCL_TRIANGLE ? g->triangular : NULL;
    double k = 1, cy = 50;
    if (encl) {
        static const char *const shape[] = { NULL, G_CIRCLE, "B:R 7 7 86 86 18", "B:M 50 8 L 93 88 L 7 88 Z", "B:R 3 20 94 60 14" };
        const char *frame = encl == ENCL_TRIANGLE && mark ? G_WARNING_FRAME : shape[encl];
        if (part != 1) glyph_paint(c, frame, NULL, fill, 0, lw, 0, 0);
        if (!mark) {
            k = encl == ENCL_CIRCLE ? 0.52 : encl == ENCL_SQUARE ? 0.56 : encl == ENCL_TRIANGLE ? 0.42 : 0.44;
            if (encl == ENCL_TRIANGLE) cy = 60;
        }
        if (battery >= 0) k *= .62;  /* centre the wide cell inside the enclosure */
    }
    if (encl && part == 2) { cairo_restore(c); return; }
    const char *strike = g && !encl ? g->strike : NULL;
    if (slash && !encl && part == 1) { glyph_slash(c, lw, 0, strike); cairo_restore(c); return; }
    int invert = encl && fill && part == 0;         /* one colour: the glyph is cut out of a solid enclosure */
    cairo_save(c);
    /* Keep generic marks inside a heavy ring. Half of each stroke (1.02 and .9)
       grows into the gap, so scale the whole mark with the space left over. */
    double shrink = g && encl == ENCL_CIRCLE && !mark ? fmin(1, (41.5 - .96 * lw) / (41.5 - .96 * 7.4)) : 1;
    cairo_translate(c, 50, cy); cairo_scale(c, k * shrink, k * shrink);
    if (g) { cairo_rotate(c, g->rot * M_PI / 180); cairo_scale(c, g->flip & 1 ? -1 : 1, g->flip & 2 ? -1 : 1); }
    cairo_translate(c, -50, -50);
    double ilw = encl ? lw * 0.9 / k : lw;
    if (battery >= 0) glyph_battery(c, battery, strstr(g->name, ".bolt") != NULL, fill && !encl, encl || slash ? 0 : part, invert, lw);
    else if (g) {
        const char *path = mark ? mark : g->path;
        if (!encl && fit && g->standalone) path = g->standalone;
        /* An enclosure or a slash already uses both inks. In this case, and for
           ordinary monochrome, assemble the entire inner mark in one mask. */
        int group = encl || slash ? 0 : part;
        int solid = fill && (modern || !encl || part != 1);
        if (g->inlay && group == 3)
            glyph_paint(c, g->inlay, fit, solid, invert, ilw, 0, 0);
        if (g->tertiary && (!group || group == 3))
            glyph_paint(c, g->tertiary, encl ? NULL : fit, solid, invert, ilw, 0, 0);
        if (g->secondary && (group == 2 || (!group && !g->layered_only)))
            glyph_paint(c, g->secondary, encl ? NULL : fit, solid, invert, ilw, 0, 0);
        if (group > 1) path = NULL;
        if (path && dim) {
            /* Dim the finished paths together, so a filled bar's stroke doesn't darken its edge.
               In a solid enclosure the same opacity removes ink instead of adding it. */
            cairo_save(c);
            cairo_push_group(c);
            glyph_paint(c, path, encl ? NULL : fit, solid, 0, ilw, ~dim, 1);
            cairo_pop_group_to_source(c);
            cairo_set_operator(c, invert ? CAIRO_OPERATOR_DEST_OUT : CAIRO_OPERATOR_OVER);
            cairo_paint_with_alpha(c, .3);
            cairo_restore(c);
        }
        if (path) glyph_paint(c, path, encl ? NULL : fit, solid, invert, ilw, dim, dim != 0);
    } else if (text) glyph_text(c, text, invert);
    else if (svg) {
        cairo_push_group(c);
        RsvgRectangle vp = { 8, 8, 84, 84 };
        rsvg_handle_render_document(svg, c, &vp, NULL);
        cairo_pattern_t *pat = cairo_pop_group(c);
        cairo_set_operator(c, invert ? CAIRO_OPERATOR_CLEAR : CAIRO_OPERATOR_OVER);
        cairo_set_source_rgba(c, 0, 0, 0, 1);
        cairo_mask(c, pat);
        cairo_pattern_destroy(pat);
        cairo_set_operator(c, CAIRO_OPERATOR_OVER);
    }
    cairo_restore(c);
    if (slash) {
        glyph_slash(c, lw, 1, strike);             /* gap in the underlying glyph */
        if (part != 2) glyph_slash(c, lw, 0, strike);
    }
    cairo_restore(c);
}

/* splits "<glyph>[.slash][.circle|.square|.triangle|.rectangle][.fill]" */
static int parse_symbol_name(const char *name, char *base, size_t cap, int *fill, int *encl, int *slash) {
    snprintf(base, cap, "%s", name);
    *fill = *encl = *slash = 0;
    size_t n = strlen(base);
    if (n > 5 && !strcmp(base + n - 5, ".fill")) { *fill = 1; base[n -= 5] = 0; }
    for (int e = ENCL_CIRCLE; e <= ENCL_RECT; e++) {
        size_t l = strlen(enclosure_names[e]);
        if (n > l + 1 && base[n - l - 1] == '.' && !strcmp(base + n - l, enclosure_names[e])) { *encl = e; base[n -= l + 1] = 0; break; }
    }
    if (n > 6 && !strcmp(base + n - 6, ".slash")) { *slash = 1; base[n -= 6] = 0; }
    return 1;
}
