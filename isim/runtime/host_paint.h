/* Private interface between the Cairo paint and compositing paths. */
#ifndef ISIM_HOST_PAINT_H
#define ISIM_HOST_PAINT_H
#include <cairo.h>
#include <stdint.h>

/* A single rectangle in Cairo's canonical path representation: a
   move, three lines, a close and a move back to the start. Inspect
   the fill path itself, independent of partial redraw clips. */
static inline int host_rectangular_path(const cairo_path_t *path) {
    const cairo_path_data_t *d = path->data;
    return path->status == CAIRO_STATUS_SUCCESS && path->num_data == 11 && d[0].header.type == CAIRO_PATH_MOVE_TO
         && d[2].header.type == CAIRO_PATH_LINE_TO && d[4].header.type == CAIRO_PATH_LINE_TO && d[6].header.type == CAIRO_PATH_LINE_TO
         && d[8].header.type == CAIRO_PATH_CLOSE_PATH && d[1].point.y == d[3].point.y && d[3].point.x == d[5].point.x
         && d[5].point.y == d[7].point.y && d[7].point.x == d[1].point.x;
}

enum { GradientSampleLimit = 32768 };

/* Cairo clamps the straight colour at each stop. A negative red can still
   darken a light backdrop, and a component above one can brighten a dark
   one. Limit only the premultiplied result, including in an ARGB group. */
struct gradient_sample { double src[4], rest; uint32_t under, over; };
static inline uint32_t gradient_over(uint32_t dst, const struct gradient_sample *p) {
    int alpha = (int)(p->src[3] + (dst >> 24) * p->rest + .5);
    uint32_t out = alpha;
    for (int k = 0; k < 3; k++) {
        int v = (int)(p->src[k] + (dst >> (16 - 8 * k) & 255) * p->rest + .5);
        out = out << 8 | (uint32_t)(v <= 0 ? 0 : v >= alpha ? alpha : v);
    }
    return out;
}

/* Resample a banded paint into a material grid. Returns zero for
   ordinary Cairo patterns, which the caller paints directly. */
__attribute__((visibility("hidden"))) int isim_host_gradient_band(cairo_t *c, cairo_pattern_t *p, int extra);

/* Unclipped, encoded sRGB of the retained texture at user-space x,y.
   Returns zero when this paint has no perceptual source. */
int isim_host_gradient_sample(cairo_pattern_t *p, double x, double y, double rgb[3], int smooth);
int isim_host_has_gradient_history(int whole);
int isim_host_gradient_history(const cairo_rectangle_list_t *list, int whole, int vertical, int low, int count,
                               const struct gradient_sample *ramp);
__attribute__((visibility("hidden")))
void isim_host_gradient_cover(const cairo_rectangle_list_t *list, int masked, int vertical, int low,
                              const struct gradient_sample *ramp, int steps, double ax, double ay,
                              double origin, double ox, double oy);
#endif
