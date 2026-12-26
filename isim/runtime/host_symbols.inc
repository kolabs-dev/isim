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
 * Path program: parts separated by '|'; each part is "<role>[scale]:<commands>". Commands (grid units, angles in
 * degrees, y down): M x y | L x y | C x1 y1 x2 y2 x y | Z | A cx cy r a1 a2 (clockwise arc) | N cx cy r a1 a2
 * (counter-clockwise) | O cx cy r (circle) | R x y w h r (rounded rect) | E cx cy rx ry (ellipse) |
 * K x y angle len (open arrowhead with its tip at x,y pointing along angle).
 * Roles (outline variant / fill variant):
 *   B  stroke / fill+stroke       S  stroke / stroke         F  fill / fill
 *   D  stroke / stroke cut out    h  stroke / fill cut out   d  fill / fill cut out
 *   o  stroke / -                 f  - / fill
 * '~' before a role keeps the part to the outline variant, '+' to the fill variant.
 */

#include <fenv.h>

struct glyph { const char *name; const char *path; int rot, flip; };   /* rot: degrees about the center; flip: 1 x, 2 y */

#define G_STAR "B:M 50 10 L 61.2 38.6 L 91.8 40.4 L 68.1 59.9 L 75.9 89.6 L 50 73 L 24.1 89.6 L 31.9 59.9 L 8.2 40.4 L 38.8 38.6 Z"
#define G_GEAR "B:M 42.3 18.1 L 44.5 7.8 L 55.5 7.8 L 57.7 18.1 L 67.1 22 L 76 16.2 L 83.8 24 L 78 32.9 L 81.9 42.3 L 92.2 44.5 L 92.2 55.5 L 81.9 57.7 L 78 67.1 L 83.8 76 L 76 83.8 L 67.1 78 L 57.7 81.9 L 55.5 92.2 L 44.5 92.2 L 42.3 81.9 L 32.9 78 L 24 83.8 L 16.2 76 L 22 67.1 L 18.1 57.7 L 7.8 55.5 L 7.8 44.5 L 18.1 42.3 L 22 32.9 L 16.2 24 L 24 16.2 L 32.9 22 Z|~S:O 50 50 13|+d:O 50 50 14.5"
#define G_SUN "B:O 50 50 17|S:M 80 50 L 92 50 M 71.2 71.2 L 79.7 79.7 M 50 80 L 50 92 M 28.8 71.2 L 20.3 79.7 M 20 50 L 8 50 M 28.8 28.8 L 20.3 20.3 M 50 20 L 50 8 M 71.2 28.8 L 79.7 20.3"
#define G_SPARKLES "F:M 40 24 C 46.1 51.9 46.1 51.9 74 58 C 46.1 64.1 46.1 64.1 40 92 C 33.9 64.1 33.9 64.1 6 58 C 33.9 51.9 33.9 51.9 40 24 Z M 76 6 C 78.9 19.1 78.9 19.1 92 22 C 78.9 24.9 78.9 24.9 76 38 C 73.1 24.9 73.1 24.9 60 22 C 73.1 19.1 73.1 19.1 76 6 Z M 80 66 C 82.2 75.8 82.2 75.8 92 78 C 82.2 80.2 82.2 80.2 80 90 C 77.8 80.2 77.8 80.2 68 78 C 77.8 75.8 77.8 75.8 80 66 Z"
#define G_ARROW "S:M 10 50 L 88 50|S:K 88 50 0 43"
#define G_CHEVRON "S1.1:M 33 16 L 67 50 L 33 84"
#define G_ARROW_CW "S:A 50 56 35 353 638|S:K 57 21 0 22"
#define G_UTURN "S:M 84 90 L 84 54 C 84 38 74 30 58 30 L 14 30|S:K 14 30 180 22"
#define G_THUMB "B:M 32 44 L 46 14 C 49 6 62 8 61 18 L 58 38 L 82 38 C 90 38 95 46 92 54 L 85 84 C 83 90 79 92 73 92 L 32 92 Z|B:R 8 44 16 48 3"
#define G_HEART "B:M 50 88 C 32 76 9 56 9 35 C 9 12 36 4 50 23 C 64 4 91 12 91 35 C 91 56 68 76 50 88 Z"
#define G_PERSON "B:E 50 27 15.5 17.5|B:M 18 92 C 14 92 13 89.5 14 86 C 18 71 32 61 50 61 C 68 61 82 71 86 86 C 87 89.5 86 92 82 92 Z"
#define G_PERSON_CIRCLE "o:O 50 50 42|f:O 50 50 45|d:E 50 37 12 13|d:M 27 74 C 27 49 73 49 73 74 Z"
#define G_SPEAKER "B:M 6 36 L 22 36 L 44 14 L 44 86 L 22 64 L 6 64 Z"
#define G_BUBBLE "B:M 50 12 C 74 12 92 26 92 46 C 92 66 74 80 50 80 C 44 80 38 79 33 77 L 12 88 L 18 70 C 11 63 8 55 8 46 C 8 26 26 12 50 12 Z"
#define G_BUBBLE_OVAL "B:M 50 14 C 75 14 92 29 92 49 C 92 69 75 84 50 84 C 42 84 35 83 29 81 C 24 84 18 85 13 84 C 17 80 18 76 17 71 C 11 65 8 57 8 49 C 8 29 25 14 50 14 Z"
#define G_DOC "B:M 20 6 L 60 6 L 82 28 L 82 94 L 20 94 Z|D:M 60 6 L 60 28 L 82 28"
#define G_SQUARE_ARROW "B:M 34 37 L 27 37 C 19 37 15 41 15 49 L 15 81 C 15 89 19 93 27 93 L 73 93 C 81 93 85 89 85 81 L 85 49 C 85 41 81 37 73 37 L 66 37"
#define G_MOON "B:M 58 8 C 34 12 18 32 18 54 C 18 76 36 92 58 92 C 72 92 84 86 92 74 C 62 78 40 58 46 30 C 48 20 52 13 58 8 Z"
#define G_FORWARD "B:M 6 18 L 48 50 L 6 82 Z|B:M 50 18 L 92 50 L 50 82 Z"
#define G_FORWARD_END "B:M 10 16 L 66 50 L 10 84 Z|F:R 76 16 12 68 3"
#define G_SIDEBAR "B:R 4.5 15 91 70 12|D.94:M 37 16 L 37 84|D.65:M 16 32 L 25 32 M 16 43 L 25 43 M 16 54 L 25 54"
#define G_TIMER "B:O 50 56 36|S:M 40 8 L 60 8|S:M 50 8 L 50 20|D:M 50 56 L 50 36"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
static const struct glyph glyphs[] = {
    /* marks */
    { "checkmark", "S1.12:M 16 52 L 42 81 L 84 17" }, { "xmark", "S1.07:M 20 20 L 80 80 M 80 20 L 20 80" },
    { "multiply", "S:M 24 24 L 76 76|S:M 76 24 L 24 76" },
    { "plus", "S1.08:M 50 17 L 50 83 M 17 50 L 83 50" }, { "minus", "S1.08:M 17 50 L 83 50" },
    { "divide", "S:M 14 50 L 86 50|F:O 50 22 8 O 50 78 8" }, { "equal", "S:M 14 36 L 86 36|S:M 14 64 L 86 64" },
    { "exclamationmark", "S1.3:M 50 10 L 50 62|F:O 50 86 8" },
    { "questionmark", "S1.2:M 28 30 C 28 16 38 8 50 8 C 64 8 72 18 72 29 C 72 46 50 46 50 64|F:O 50 87 8" },
    { "info", "F:O 50 16 8|S1.2:M 50 38 L 50 88|S:M 38 38 L 50 38|S:M 36 88 L 64 88" },
    { "ellipsis.rectangle", "B:R 4 22 92 56 14|d:O 30 50 6 O 50 50 6 O 70 50 6" },
    /* arrows and chevrons */
    { "arrow.right", G_ARROW }, { "arrow.forward", G_ARROW }, { "arrow.left", G_ARROW, 180 }, { "arrow.backward", G_ARROW, 180 },
    { "arrow.up", G_ARROW, 270 }, { "arrow.down", G_ARROW, 90 },
    { "arrow.up.right", G_ARROW, 315 }, { "arrow.down.right", G_ARROW, 45 }, { "arrow.down.left", G_ARROW, 135 }, { "arrow.up.left", G_ARROW, 225 },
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
    { "viewfinder", "S:M 10 30 L 10 10 L 30 10|S:M 70 10 L 90 10 L 90 30|S:M 90 70 L 90 90 L 70 90|S:M 30 90 L 10 90 L 10 70" },
    { "target", "S:O 50 50 40|S:O 50 50 22|F:O 50 50 7" },
    { "chart.bar", "B:R 10 56 18 34 3|B:R 41 32 18 58 3|B:R 72 12 18 78 3" },
    { "chart.pie", "B:M 50 50 L 50 8 A 50 50 42 270 630 Z|D:M 50 50 L 50 8|D:M 50 50 L 86 70" },
    { "chart.line.uptrend.xyaxis", "S:M 8 8 L 8 92 L 92 92|S:M 20 74 L 42 48 L 60 62 L 88 26" },
    { "waveform", "S:M 10 40 L 10 60 M 26 26 L 26 74 M 42 10 L 42 90 M 58 30 L 58 70 M 74 18 L 74 82 M 90 42 L 90 58" },
    { "cellularbars", "F:R 8 66 14 24 3 R 30 50 14 40 3 R 52 32 14 58 3 R 74 12 14 78 3" },
    /* basic shapes */
    { "circle", "B:O 50 50 41.75" }, { "square", "B:R 10 10 80 80 16" }, { "triangle", "B:M 50 10 L 92 86 L 8 86 Z" },
    { "diamond", "B:M 50 6 L 94 50 L 50 94 L 6 50 Z" }, { "rectangle", "B:R 4 22 92 56 12" },
    { "capsule", "B:R 4 26 92 48 24" }, { "seal", "B:M 50 6 L 61 16 L 76 13 L 80 28 L 94 36 L 88 50 L 94 64 L 80 72 L 76 87 L 61 84 L 50 94 L 39 84 L 24 87 L 20 72 L 6 64 L 12 50 L 6 36 L 20 28 L 24 13 L 39 16 Z" },
    { "hexagon", "B:M 50 6 L 88 28 L 88 72 L 50 94 L 12 72 L 12 28 Z" }, { "oval", "B:E 50 50 44 30" },
    /* common objects */
    { "heart", G_HEART }, { "star", G_STAR },
    { "bookmark", "B:M 24 8 L 76 8 L 76 92 L 50 72 L 24 92 Z" },
    { "tag", "B:M 12 12 L 50 12 L 90 52 L 52 90 L 12 50 Z|h:O 31 31 7" },
    { "flag", "S:M 18 94 L 18 13|B:M 18 13 C 36 2 58 23 84 15 L 84 67 C 58 76 40 54 18 64 Z" },
    { "bell", "B:M 11 74 C 11 69 20 68 23 51 C 24 32 27 19 41 15 C 43 5 57 5 59 15 C 73 19 76 32 77 51 C 80 68 89 69 89 74 Z|o:N 50 79 14 175 5|f:M 37 84 L 63 84 C 62 100 38 100 37 84 Z" },
    { "bell.badge", "B:M 46 12 C 28 12 22 28 22 44 L 22 62 L 12 74 L 82 74 L 72 62 L 72 50|F:M 36 82 L 58 82 C 58 96 36 96 36 82 Z|F:O 76 22 14" },
    { "paperplane", "B:M 8 43 L 92 10 L 61 90 L 46 54 Z|~S:M 46 54 L 92 10|+D.8:M 46 54 L 85 17" },
    { "envelope", "B:R 8 20 84 60 8|D:M 10 24 L 50 57 L 90 24 M 11 76 L 37 48 M 89 76 L 63 48" },
    { "envelope.open", "B:M 8 44 L 50 12 L 92 44 L 92 88 L 8 88 Z|D:M 10 46 L 50 72 L 90 46" },
    { "phone", "B:M 22 8 C 14 8 8 16 10 26 C 16 58 42 84 74 90 C 84 92 92 86 92 78 L 92 68 L 72 60 L 62 70 C 48 64 36 52 30 38 L 40 28 L 32 8 Z" },
    { "camera", "B:M 8 32 C 8 28 12 26 16 26 L 30 26 L 36 16 L 64 16 L 70 26 L 84 26 C 88 26 92 28 92 32 L 92 78 C 92 82 88 84 84 84 L 16 84 C 12 84 8 82 8 78 Z|h:O 50 54 15" },
    { "photo", "B:R 8 16 84 68 8|D:M 10 76 L 34 52 L 56 72 L 68 60 L 90 80|d:O 68 36 8" },
    { "mic", "B:R 36 6 28 52 14|S:M 20 44 C 20 62 32 74 50 74 C 68 74 80 62 80 44|S:M 50 74 L 50 92|S:M 36 92 L 64 92" },
    { "lock", "B:R 18 44 64 48 8|S:M 30 44 L 30 30 C 30 16 40 8 50 8 C 60 8 70 16 70 30 L 70 44" },
    { "lock.open", "B:R 10 44 64 48 8|S:M 62 44 L 62 30 C 62 16 72 8 80 8 C 90 8 94 16 94 30|d:O 42 66 6" },
    { "eye", "B:M 6 50 C 20 24 36 18 50 18 C 64 18 80 24 94 50 C 80 76 64 82 50 82 C 36 82 20 76 6 50 Z|d:O 50 50 13" },
    { "trash", "B.9:M 19 24 L 23 88 C 23 92 26 94 30 94 L 70 94 C 74 94 77 92 77 88 L 81 24 Z|S:M 10 24 L 90 24 M 35 24 L 35 14 C 35 10 38 8 42 8 L 58 8 C 62 8 65 10 65 14 L 65 24|D.72:M 35 39 L 37 80 M 50 39 L 50 80 M 65 39 L 63 80" },
    { "pencil", "B:M 70 8 L 92 30 L 36 86 L 10 92 L 14 64 Z|D:M 60 18 L 82 40" },
    { "gear", "S:O 50 50 34|S:O 50 50 7|S.9:M 50 43 L 50 16 M 56 53.5 L 79.4 67 M 44 53.5 L 20.6 67|S.9:M 50 16 L 50 8 M 67 20.6 L 71 13.6 M 79.4 33 L 86.4 29 M 84 50 L 92 50 M 79.4 67 L 86.4 71 M 67 79.4 L 71 86.4 M 50 84 L 50 92 M 33 79.4 L 29 86.4 M 20.6 67 L 13.6 71 M 16 50 L 8 50 M 20.6 33 L 13.6 29 M 33 20.6 L 29 13.6" }, { "gearshape", G_GEAR }, { "gearshape.2", G_GEAR },
    { "bus", "B:M 22 4.5 C 40 1.5 60 1.5 78 4.5 C 82 5.3 84.5 8 84.5 12 L 84.5 90 L 15.5 90 L 15.5 12 C 15.5 8 18 5.3 22 4.5 Z|h:M 23 13 C 40 10.5 60 10.5 77 13 L 77 60 C 60 63 40 63 23 60 Z|d:O 24.5 75 6 O 75.5 75 6|d:R 36 71 28 8 4|F:R 12 84 17 17.4 5 R 71 84 17 17.4 5|F:R 1.5 16 14 25 4 R 84.5 16 14 25 4" },
    { "car", "B:M 8 48 L 16 22 C 18 15 22 12.5 29 12.5 L 71 12.5 C 78 12.5 82 15 84 22 L 92 48 C 97 52 98.5 56 98.5 62 L 98.5 75 L 1.5 75 L 1.5 62 C 1.5 56 3 52 8 48 Z|h:M 16.5 40 L 23 22.5 C 24 20 25.5 19 28.5 19 L 71.5 19 C 74.5 19 76 20 77 22.5 L 83.5 40 C 62 37.5 38 37.5 16.5 40 Z|d:O 20 57 6.3 O 80 57 6.3|d:R 36 53.5 28 8 4|F:R -2 70 15 21 4.5 R 87 70 15 21 4.5" },
    { "largecircle.fill.circle", "S:O 50 50 41.75|F:O 50 50 28" },
    { "tram", "B:M 32 8 L 68 8 C 77 8 80 14 81 22 L 84 66 C 84 74 79 78 72 78 L 28 78 C 21 78 16 74 16 66 L 19 22 C 20 14 23 8 32 8 Z|D.8:M 40 17 L 60 17|h:R 26 26 48 28 5|d:O 30 66 5 O 70 66 5|S:M 32 79 L 22 95 M 68 79 L 78 95|S.8:M 29 88 L 71 88" },
    { "tray", "S:M 33 24 L 67 24 C 71 24 73 25 75 28 L 92 47 C 93.5 49 94 51 94 53 L 94 70 C 94 77 91 80 84 80 L 16 80 C 9 80 6 77 6 70 L 6 53 C 6 51 6.5 49 8 47 L 25 28 C 27 25 29 24 33 24 Z|~S:M 7 50 L 38 50 C 39 58 43 62 50 62 C 57 62 61 58 62 50 L 93 50|+F:M 6 47 L 38 47 C 39 58 43 62 50 62 C 57 62 61 58 62 47 L 94 47 L 94 70 C 94 77 91 80 84 80 L 16 80 C 9 80 6 77 6 70 Z" },
    { "cart", "S:M 6 14 L 20 14 L 30 66 L 84 66|B:M 24 24 L 92 24 L 84 54 L 28 54 Z|F:O 36 84 7 O 76 84 7" },
    { "bag", "B:M 16 32 L 84 32 L 88 92 L 12 92 Z|S:M 34 40 L 34 26 C 34 14 42 8 50 8 C 58 8 66 14 66 26 L 66 40" },
    { "creditcard", "B:R 6 18 88 64 8|D1.4:M 8 38 L 92 38|D:M 18 64 L 38 64" },
    { "banknote", "B:R 6 22 88 56 6|h:O 50 50 12" },
    { "house", "~S:M 16 40 L 16 84 C 16 91 19 92 24 92 L 76 92 C 81 92 84 91 84 84 L 84 40|+B:M 16 50 L 50 23 L 84 50 L 84 84 C 84 91 81 92 76 92 L 24 92 C 19 92 16 91 16 84 Z|+D1.9:M 2 48 L 50 8 L 98 48|S:M 2 48 L 50 8 L 98 48|~S:M 81 32 L 81 18|+S1.4:M 82 32 L 82 20|~F:R 38 58 24 34 2|+d:R 39 61 22 27 1" },
    { "person", G_PERSON },
    { "person.2", "B:O 36 32 15|B:M 6 90 C 6 70 18 58 36 58 C 54 58 66 70 66 90 Z|B:O 70 24 11|S:M 64 50 C 82 46 94 58 94 76 L 76 76" },
    { "person.crop.circle", G_PERSON_CIRCLE }, { "person.circle", G_PERSON_CIRCLE },
    { "sun.max", G_SUN }, { "sun.min", "B:O 50 50 17|S0.9:M 74 50 L 82 50 M 67 67 L 72.6 72.6 M 50 74 L 50 82 M 33 67 L 27.4 72.6 M 26 50 L 18 50 M 33 33 L 27.4 27.4 M 50 26 L 50 18 M 67 33 L 72.6 27.4" },
    { "moon", G_MOON }, { "moon.stars", G_MOON "|F:M 76 10 C 77.6 17.4 77.6 17.4 85 19 C 77.6 20.6 77.6 20.6 76 28 C 74.4 20.6 74.4 20.6 67 19 C 74.4 17.4 74.4 17.4 76 10 Z" },
    { "cloud", "B:A 22 62 16 90 270.3 A 46 44 24 175.2 347.5 A 75 58 20 -106.2 90 Z" },
    { "bolt", "B:M 56 6 L 18 56 L 46 56 L 40 94 L 82 40 L 54 40 Z" },
    { "flame", "B:M 50 6 C 56 24 80 38 80 62 C 80 80 66 92 50 92 C 34 92 20 80 20 62 C 20 48 28 40 34 34 C 34 46 38 52 44 54 C 40 36 44 18 50 6 Z|d:M 53 52 C 55 60 64 64 64 73 C 64 81 58 85 51 85 C 44 85 38 80 38 73 C 38 67 41 65 44 61 C 45 64 46 66 49 67 C 48 61 49 56 53 52 Z" },
    { "drop", "B:M 50 9 C 57 21 77 45 77 63 C 77 79 65 91 50 91 C 35 91 23 79 23 63 C 23 45 43 21 50 9 Z" },
    { "leaf", "B:M 12 12 C 60 12 88 38 82 80 C 38 86 12 58 12 12 Z|D:M 40 42 C 54 48 68 60 82 80|S:M 82 80 L 88 90" },
    { "pawprint", "B:E 50 68 18 15|B:E 20 46 8 10|B:E 38 24 8 10|B:E 62 24 8 10|B:E 80 46 8 10" },
    { "timer", G_TIMER }, { "stopwatch", G_TIMER },
    { "clock", "B:O 50 50 42|D.8:M 50 23 L 50 50 L 30 50" },
    { "hourglass", "B:M 22 8 L 78 8 L 78 20 L 56 50 L 78 80 L 78 92 L 22 92 L 22 80 L 44 50 L 22 20 Z" },
    { "calendar", "B:R 9 12 82 76 9|d:M 9 32 L 9 21 C 9 15 12 12 18 12 L 82 12 C 88 12 91 15 91 21 L 91 32 Z|d:R 40 38 7 7 2 R 55 38 7 7 2 R 70 38 7 7 2 R 25 53 7 7 2 R 40 53 7 7 2 R 55 53 7 7 2 R 70 53 7 7 2 R 25 68 7 7 2 R 40 68 7 7 2 R 55 68 7 7 2" },
    { "calendar.badge.clock", "B:M 15 14 L 71 14 C 75 14 78 17 78 21 L 78 50 C 62.5 50 50 62.5 50 78 L 15 78 C 11 78 8 75 8 71 L 8 21 "
                              "C 8 17 11 14 15 14 Z|D:M 8 32 L 78 32|S:M 28 6 L 28 20|S:M 58 6 L 58 20|B:O 76 76 18|D:M 76 65 L 76 76 L 83 81" },
    { "checklist", "S:M 8 20 L 15 27 L 27 13|S:M 40 20 L 92 20|S:M 8 50 L 15 57 L 27 43|S:M 40 50 L 92 50|S:M 8 80 L 15 87 L 27 73|S:M 40 80 L 92 80" },
    { "map", "B:M 8 20 L 34 10 L 66 22 L 92 12 L 92 80 L 66 90 L 34 78 L 8 88 Z|D:M 34 10 L 34 78|D:M 66 22 L 66 90" },
    { "mappin", "B:O 50 26 18|S:M 50 44 L 50 92" },
    { "mappin.and.ellipse", "B:O 50 24 16|S:M 50 40 L 50 74|S0.8:E 50 84 34 8" },
    { "location", "B:M 88 12 L 10 46 L 46 54 L 54 90 Z" },
    { "location.north", "B:M 50 8 L 84 90 L 50 72 L 16 90 Z" },
    { "magnifyingglass", "S:O 42 42 32|S1.3:M 66 66 L 89 89" },
    { "safari", "B:O 50 50 44|d:M 75 25 L 57 57 L 55 49 L 51 45 L 43 43 Z M 25 75 L 43 43 L 45 51 L 49 55 L 57 57 Z" },
    { "trophy", "B:M 26 10 L 74 10 L 74 34 C 74 52 62 62 50 62 C 38 62 26 52 26 34 Z|S:M 26 18 L 12 18 C 12 34 18 40 28 42|S:M 74 18 L 88 18 C 88 34 82 40 72 42|S:M 50 62 L 50 80|B:M 30 90 L 70 90 L 66 80 L 34 80 Z" },
    { "medal", "B:O 50 64 26|S:M 36 42 L 22 8|S:M 64 42 L 78 8" },
    { "rosette", "B:O 50 40 30|S:M 34 64 L 26 94 L 40 86 L 46 94 L 50 70|S:M 66 64 L 74 94 L 60 86 L 54 94 L 50 70" },
    { "crown", "B:M 10 30 L 30 56 L 50 18 L 70 56 L 90 30 L 82 82 L 18 82 Z" },
    { "gift", "B:R 11 30 78 23 5|~S:M 17 53 L 17 83 C 17 90 20 93 27 93 L 73 93 C 80 93 83 90 83 83 L 83 53|+B:M 17 62 L 83 62 L 83 83 C 83 90 80 93 73 93 L 27 93 C 20 93 17 90 17 83 Z|S:E 37 19 12.5 11 E 63 19 12.5 11|~S.85:M 50 30 L 50 92|+D.85:M 50 32 L 50 98|+D.5:M 6 58.3 L 94 58.3" },
    { "gamecontroller", "B:M 28 26 L 72 26 C 86 26 94 40 94 60 C 94 76 86 82 78 78 C 70 74 66 66 60 66 L 40 66 C 34 66 30 74 22 78 C 14 82 6 76 6 60 C 6 40 14 26 28 26 Z|D:M 20 46 L 36 46|D:M 28 38 L 28 54|d:O 66 42 4.5 O 76 52 4.5" },
    { "music.note", "F:E 34 78 15 11|S:M 48 78 L 48 10 C 56 26 74 24 76 44" },
    { "headphones", "S:M 14 66 L 14 50 C 14 28 30 12 50 12 C 70 12 86 28 86 50 L 86 66|B:R 8 56 20 34 8|B:R 72 56 20 34 8" },
    /* media (AVKit, MediaPlayer) */
    { "airplayaudio", "S:A 50 56 40 200 340|S:A 50 56 25 205 335|F:M 50 60 L 74 92 L 26 92 Z" },
    { "airplayvideo", "S:M 28 70 L 14 70 C 9 70 6 67 6 62 L 6 20 C 6 15 9 12 14 12 L 86 12 C 91 12 94 15 94 20 L 94 62 C 94 67 91 70 86 70 L 72 70|F:M 50 58 L 76 92 L 24 92 Z" },
    { "pip", "S:R 6 16 88 68 9|F:R 50 48 36 28 4" }, { "pip.enter", "S:R 6 16 88 68 9|F:R 50 48 36 28 4|S:M 22 30 L 40 46|S:K 40 46 45 14" },
    { "pip.exit", "S:R 6 16 88 68 9|F:R 50 48 36 28 4|S:M 40 46 L 22 30|S:K 22 30 225 14" },
    { "arrow.up.left.and.arrow.down.right", "S:M 14 40 L 14 14 L 40 14|S:M 14 14 L 42 42|S:M 86 60 L 86 86 L 60 86|S:M 86 86 L 58 58" },
    { "arrow.down.right.and.arrow.up.left", "S:M 42 16 L 42 42 L 16 42|S:M 42 42 L 12 12|S:M 58 84 L 58 58 L 84 58|S:M 58 58 L 88 88" },
    { "hifispeaker", "B:R 22 6 56 88 10|S:O 50 64 16|F:O 50 26 7" },
    { "wifi", "S:A 50 84 66 228 312|S:A 50 84 44 228 312|S:A 50 84 22 228 312|F:O 50 84 7" },
    { "battery.100", "B:R 6 30 80 40 9|S:M 94 42 L 94 58|F:R 15 39 62 22 3" }, { "battery.75", "B:R 6 30 80 40 9|S:M 94 42 L 94 58|F:R 15 39 46 22 3" },
    { "battery.50", "B:R 6 30 80 40 9|S:M 94 42 L 94 58|F:R 15 39 31 22 3" }, { "battery.25", "B:R 6 30 80 40 9|S:M 94 42 L 94 58|F:R 15 39 16 22 3" },
    { "battery.0", "B:R 6 30 80 40 9|S:M 94 42 L 94 58" },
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
    { "doc", G_DOC }, { "eyedropper", "B:M 60 14 C 66 8 76 8 82 14 L 86 18 C 92 24 92 34 86 40 L 78 48 L 52 22 Z|S:M 70 40 L 26 84 L 14 88 L 18 76 L 62 32" }, { "clipboard", "B:R 18 14 64 80 7|F:R 36 6 28 15 4" }, { "doc.on.clipboard", "B:R 10 14 58 76 7|F:R 26 6 26 14 4|B:M 44 40 L 70 40 L 88 58 L 88 94 L 44 94 Z|D:M 70 40 L 70 58 L 88 58" }, { "doc.text", G_DOC "|D:M 34 50 L 68 50|D:M 34 64 L 68 64|D:M 34 78 L 56 78" },
    { "folder", "B:M 6 24 C 6 17 9 14 16 14 L 32 14 C 39 14 40 23 47 23 L 84 23 C 91 23 94 26 94 33 L 94 78 C 94 85 91 88 84 88 L 16 88 C 9 88 6 85 6 78 Z|~S.9:M 16 36 L 84 36|+D.8:M 15 33 L 85 33" },
    { "book", "B:M 50 22 C 38 12 22 12 8 16 L 8 84 C 22 80 38 80 50 90 C 62 80 78 80 92 84 L 92 16 C 78 12 62 12 50 22 Z|D:M 50 22 L 50 90" },
    { "video", "B:R 6 24 62 52 10|B:M 74 44 L 94 30 L 94 70 L 74 56 Z" },
    { "square.and.arrow.up", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|S:K 50 6 270 24" },
    { "square.and.arrow.up.on.square", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|S:K 50 6 270 24" },
    { "square.and.arrow.down", G_SQUARE_ARROW "|S:M 50 6 L 50 36|D:M 50 36 L 50 62|D:K 50 62 90 22" },
    /* media */
    { "play", "B:M 22 10 L 86 50 L 22 90 Z" }, { "pause", "B:R 18 12 22 76 4|B:R 60 12 22 76 4" },
    { "stop", "B:R 14 14 72 72 8" }, { "record.circle", "S:O 50 50 42|F:O 50 50 24" },
    { "forward", G_FORWARD }, { "backward", G_FORWARD, 0, 1 }, { "forward.end", G_FORWARD_END }, { "backward.end", G_FORWARD_END, 0, 1 },
    { "playpause", "B:M 6 18 L 46 50 L 6 82 Z|F:R 60 18 10 64 2 R 80 18 10 64 2" },
    { "speaker", G_SPEAKER }, { "speaker.wave.1", G_SPEAKER "|S:A 52 50 16 -45 45" },
    { "speaker.wave.2", G_SPEAKER "|S:A 52 50 16 -45 45|S:A 52 50 30 -45 45" },
    { "speaker.wave.3", G_SPEAKER "|S:A 52 50 16 -45 45|S:A 52 50 30 -45 45|S:A 52 50 44 -45 45" },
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
struct symbol_fit { const char *name; float w, h, sx, sy, dx, dy; };
static const struct symbol_fit symbol_fits[] = {
    { "house", 1.393f, 1.180f, 1.026f, 1.026f, -0.2f, 0.1f },
    { "calendar", 1.210f, 1.055f, 0.991f, 0.976f, -0.1f, 0.5f },
    { "clock", 1.154f, 1.147f, 0.991f, 0.985f, 0.1f, -0.1f },
    { "bell", 1.117f, 1.160f, 0.974f, 0.989f, -0.2f, -0.1f },
    { "gearshape", 1.203f, 1.197f, 1.039f, 1.039f, -0.2f, 0.2f },
    { "gift", 1.164f, 1.176f, 0.998f, 1.005f, -0.2f, -0.2f },
    { "safari", 1.154f, 1.147f, 0.945f, 0.946f, 0.2f, -0.0f },
    { "heart", 1.209f, 1.055f, 0.984f, 0.982f, -0.0f, 0.2f },
    { "bolt", 0.950f, 1.283f, 0.867f, 1.049f, -0.4f, -0.1f },
    { "star", 1.272f, 1.197f, 1.094f, 1.092f, -0.3f, 0.3f },
    { "bookmark", 1.005f, 1.197f, 1.004f, 1.048f, -0.1f, 0.3f },
    { "person", 1.087f, 1.055f, 0.963f, 0.909f, -0.2f, -0.7f },
    { "folder", 1.346f, 1.042f, 1.057f, 0.999f, -0.4f, -0.7f },
    { "tray", 1.377f, 0.993f, 1.103f, 1.219f, -0.2f, -1.9f },
    { "paperplane", 1.210f, 1.176f, 1.021f, 1.073f, -2.6f, 0.3f },
    { "flag", 1.117f, 1.116f, 1.078f, 0.949f, 0.8f, -1.3f },
    { "message", 1.297f, 1.103f, 1.146f, 1.121f, -0.4f, 1.2f },
    { "envelope", 1.407f, 0.993f, 1.190f, 1.147f, -0.2f, 0.3f },
    { "cloud", 1.311f, 0.927f, 1.110f, 1.086f, -0.4f, 1.2f },
    { "moon", 1.133f, 1.147f, 1.108f, 0.979f, -5.4f, 0.6f },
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
    { "arrow.right", 1.105f, 0.920f, 0.948f, 1.000f, 0.0f, 0.0f },
    { "arrow.left", 1.105f, 0.920f, 0.948f, 1.000f, 0.0f, 0.0f },
    { "plus", 0.995f, 0.990f, 0.959f, 0.959f, 0.0f, 0.0f },
    { "arrow.clockwise", 1.055f, 1.240f, 1.000f, 1.016f, 0.0f, -4.5f },
    { "magnifyingglass", 1.185f, 1.125f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "circle", 1.154f, 1.147f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "person.crop.circle", 1.162f, 1.186f, 1.000f, 1.000f, 0.0f, 0.0f },
    { "forward", 1.553f, 1.000f, 1.290f, 0.918f, 0.0f, 0.0f },
    { "backward", 1.553f, 1.000f, 1.290f, 0.918f, 0.0f, 0.0f },
    { "play", 1.000f, 1.000f, 0.895f, 0.810f, 1.2f, 0.0f },
    { "location", 1.150f, 1.150f, 0.985f, 0.980f, -3.5f, 0.0f },
    { "waveform", 1.040f, 1.160f, 0.925f, 1.061f, 0.0f, 0.0f },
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
    { "car", 1.384f, 1.055f, 1.000f, 1.000f, 0.0f, 0.0f },
};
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
/* Many medium symbols have a side bearing of 1/8 em at each edge. Each bearing rounds separately,
   and the ink rounds up. Use this for the regular width only if every measured weight agrees: after
   removing the bearings, a width of n pixels at p points puts the ink per point in ((n-1)/p, n/p].
   Interpolating the whole image instead can move the label beside a symbol by a pixel or two. */
static double regular_symbol_width(const struct symbol_box *box, const double sizes[4], double pt, double fallback) {
    double ink = 0, bearings[4];
    for (int j = 0; j < 4; j++) bearings[j] = 2 * nearbyint(3 * sizes[j] / 8);
    for (int i = 0; i < 5; i++) {
        double lo = 0, hi = INFINITY;
        for (int j = 0; j < 4; j++) {
            double p = sizes[j], n = box->at[((i * 3 + 1) * 4 + j) * 3] - bearings[j];
            lo = fmax(lo, (n - 1) / p);
            hi = fmin(hi, n / p);
        }
        if (lo >= hi) return fallback;
        if (i == 1) ink = (lo + hi) / 2;
    }
    return (ceil(ink * pt - 1e-6) + 2 * nearbyint(3 * pt / 8)) / 3;
}
/* Its width, height and baseline in points. iOS makes an image of the pixels the ink needs and a margin above and below it, of
   whole pixels too: between the measured sizes it is the ink that follows the size, half a pixel less than it needs on average. */
static void symbol_box_size(const struct symbol_box *box, double pt, int weight, int scale, double size[3]) {
#ifdef __clang__
#pragma STDC FENV_ACCESS ON
#endif
    /* nearbyint rounds each bearing in the caller's mode, and even the ink bounds can
       cross a pixel at fractional sizes. Use the usual ties-to-even mode for layout. */
    int mode = fegetround();
    int restore = mode >= 0 && mode != FE_TONEAREST && fesetround(FE_TONEAREST) == 0;
    static const double weights[] = { 1, 4, 6, 7, 9 }, sizes[] = { 14, 17, 22, 32 };
    double w = weight > 0 && weight <= 9 ? weight : 4, p = fmin(32, fmax(14, pt));
    int i = 0, j = 0;
    while (i < 3 && w > weights[i + 1]) i++;
    while (j < 2 && p > sizes[j + 1]) j++;
    double u = (w - weights[i]) / (weights[i + 1] - weights[i]), t = (p - sizes[j]) / (sizes[j + 1] - sizes[j]);
    double margin = .086 * 3 * (scale == 1 ? .795 : scale == 3 ? 1.28 : 1);
    static const double margins[] = { 0, 2, 1 }, spare[] = { 0, .5, 0 };
    for (int k = 0; k < 3; k++) {
        double at[2];
        for (int e = 0; e < 2; e++)
            at[e] = (box->at[((i * 3 + scale - 1) * 4 + j + e) * 3 + k] * (1 - u) + box->at[((i * 3 + scale + 2) * 4 + j + e) * 3 + k] * u
                     - margins[k] * round(margin * sizes[j + e]) - spare[k]) / sizes[j + e];
        double ink = (at[0] * (1 - t) + at[1] * t) * pt;
        if (k == 1) {
            ink = ceil(ink - 1e-6);
            /* At a measured weight, every ink height h at size s bounds the unrounded
               height per point: (h - 1) / s < height <= h / s. Keep the interpolation
               where possible, but respect the bounds from all four sizes. */
            if (u == 0 || u == 1) {
                int row = ((i + (u == 1)) * 3 + scale - 1) * 4;
                for (int n = 0; n < 4; n++) {
                    double h = box->at[(row + n) * 3 + 1] - 2 * round(margin * sizes[n]);
                    ink = fmax(ink, floor((h - 1) * pt / sizes[n]) + 1);
                    ink = fmin(ink, ceil(h * pt / sizes[n]));
                }
            }
        }
        size[k] = (ink + margins[k] * round(margin * pt)) / 3;
    }
    if (scale == 2 && w == 4 && pt != sizes[j] && pt != sizes[j + 1])
        size[0] = regular_symbol_width(box, sizes, pt, size[0]);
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
    double stretched = (w / own[0] + h / own[1]) / 2;
    return fabs(stretched - 1) < .025 ? points : points * stretched;
}

/* The point size a fitted symbol draws at, from its image's size. The margin around it does not scale with the symbol, and
   a heavier weight's larger image is its thicker strokes, which already reach further out. */
static double fit_em(const struct symbol_fit *f, double w, double h, int weight) {
    static const double grow[] = { 1, .98, .985, .99, 1, 1.012, 1.025, 1.04, 1.055, 1.07 };      /* as in UIImage.m */
    double em = (fmax(0, w - .5) / f->w + fmax(0, h - 2 / 3.) / f->h) / 2;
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

/* the path program of one part (see the top of this file) */
static void glyph_path(cairo_t *c, const char *p, const char *end) {
    char *e;
    double v[6];
    while (p < end) {
        while (p < end && *p == ' ') p++;
        if (p >= end) break;
        char cmd = *p++;
        int n = cmd == 'M' || cmd == 'L' ? 2 : cmd == 'C' ? 6 : cmd == 'A' || cmd == 'N' || cmd == 'R' ? 5 : cmd == 'O' ? 3 : cmd == 'E' || cmd == 'K' ? 4 : 0;
        for (int i = 0; i < n; i++) { v[i] = strtod(p, &e); if (e == p) return; p = e; }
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
static void glyph_paint(cairo_t *c, const char *prog, const struct symbol_fit *fit, int fill, int invert, double lw) {
    cairo_operator_t ink = invert ? CAIRO_OPERATOR_CLEAR : CAIRO_OPERATOR_OVER, cut = invert ? CAIRO_OPERATOR_OVER : CAIRO_OPERATOR_CLEAR;
    const char *p = prog;
    while (*p) {
        const char *end = strchr(p, '|'); if (!end) end = p + strlen(p);
        if ((*p == '+' && !fill) || (*p == '~' && fill)) { p = *end ? end + 1 : end; continue; }
        if (*p == '+' || *p == '~') p++;
        char role = *p++;
        char *e; double k = strtod(p, &e); if (e == p) k = 1; p = e;
        if (*p == ':') p++;
        cairo_new_path(c);
        cairo_matrix_t grid; cairo_get_matrix(c, &grid);
        if (fit) {                                  /* the shape stretches, its strokes do not */
            cairo_translate(c, 50 + fit->dx, 50 + fit->dy); cairo_scale(c, fit->sx, fit->sy); cairo_translate(c, -50, -50);
        }
        glyph_path(c, p, end);
        cairo_set_matrix(c, &grid);
        cairo_set_line_width(c, lw * k);
        switch (role) {
        case 'B': cairo_set_operator(c, ink); if (fill) cairo_fill_preserve(c); cairo_stroke(c); break;
        case 'S': cairo_set_operator(c, ink); cairo_stroke(c); break;
        case 'F': cairo_set_operator(c, ink); cairo_fill(c); break;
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

/* a glyph (path program, text or Adwaita SVG) with its variants into w x h (current user space). part: 0 the whole
   symbol in one colour (monochrome: a .fill enclosure's glyph is cut out), 1 the primary layer (the glyph and its
   slash, drawn, not cut out), 2 the secondary layer (the enclosure); layered rendering modes draw 2 then 1. weight: the
   strokes', times the regular ones; scale: how much larger this symbol is than the one with those strokes */
static void draw_symbol(cairo_t *c, const struct glyph *g, const struct symbol_fit *fit, double em, const char *text, RsvgHandle *svg, int fill, int encl, int slash,
                        double w, double h, double weight, double scale, int part) {
    /* Leave the layout box alone. Procedural glyphs need side bearings. */
    double s = em * (g || encl == ENCL_CIRCLE ? 1.1 : 1.2), lw = 7.4 * weight / scale;
    if (scale != 1) s *= 1 + (7.4 * weight - lw) / 84;     /* the strokes' outer edges stay where they were */
    cairo_save(c);
    cairo_translate(c, (w - s) / 2, (h - s) / 2);
    cairo_scale(c, s / 100, s / 100);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND); cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    double k = 1, cy = 50;
    if (encl) {
        static const char *const shape[] = { NULL, "B:O 50 50 41.75", "B:R 7 7 86 86 18", "B:M 50 8 L 93 88 L 7 88 Z", "B:R 3 20 94 60 14" };
        if (part != 1) glyph_paint(c, shape[encl], NULL, fill, 0, lw);
        k = encl == ENCL_CIRCLE ? 0.52 : encl == ENCL_SQUARE ? 0.56 : encl == ENCL_TRIANGLE ? 0.42 : 0.44;
        if (encl == ENCL_TRIANGLE) cy = 60;
    }
    if (part == 2) { cairo_restore(c); return; }   /* the enclosure only */
    int invert = encl && fill && part == 0;         /* one colour: the glyph is cut out of a solid enclosure */
    cairo_save(c);
    cairo_translate(c, 50, cy); cairo_scale(c, k, k);
    if (g) { cairo_rotate(c, g->rot * M_PI / 180); cairo_scale(c, g->flip & 1 ? -1 : 1, g->flip & 2 ? -1 : 1); }
    cairo_translate(c, -50, -50);
    double ilw = encl ? lw * 0.9 / k : lw;
    if (g) glyph_paint(c, g->path, encl ? NULL : fit, encl && part == 1 ? 0 : fill, invert, ilw);   /* layered: the glyph outline on its enclosure */
    else if (text) glyph_text(c, text, invert);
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
    if (slash) {                                   /* gap, then the strike line */
        cairo_set_operator(c, CAIRO_OPERATOR_CLEAR); cairo_set_line_width(c, lw * 2.8);
        cairo_move_to(c, 12, 8); cairo_line_to(c, 88, 92); cairo_stroke(c);
        cairo_set_operator(c, CAIRO_OPERATOR_OVER); cairo_set_line_width(c, lw);
        cairo_move_to(c, 12, 8); cairo_line_to(c, 88, 92); cairo_stroke(c);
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
