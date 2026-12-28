/* Layer primitives have linear edge coverage over a pixel projected onto the
   edge normal. Cairo instead estimates area coverage from a polygon. Use A8
   masks, keeping Cairo's clip, group offsets, opacity and compositing. */
static inline double shape_alpha(double x) {
    return x <= 0 ? 0 : x < 1 ? x : 1;
}

/* Intersect the pixel projection with each pair of parallel edges. A
   narrow aperture can contain both edges within that same projection. */
static inline double box_alpha(double x, double y, double inv, double limit_x, double limit_y) {
    double a = .5 + x * inv, b = .5 + y * inv;
    if (a <= 0 || b <= 0) return 0;
    return (a < limit_x ? a : limit_x) * (b < limit_y ? b : limit_y);
}

/* A partially eased corner meets the straight edge a little later
   than a linear interpolation of its two profiles predicts. On both
   contours the discrepancy peaks near the circular tangent. Use a
   smooth, compact shoulder, measured in units of the corner radius.
   Circular and fully eased profiles are unchanged. */
static inline double rim_inset(double delta, double r, double ex, double ey) {
    double inset = layer_inset(delta, r, ex, ey);
    double ease = delta > 0 ? ex : ey;
    if (ease > 0 && ease < 1) {
        double u = (fabs(delta) / r - 1) / (CORNER_REACH - 1);
        if (fabs(u) < 1) {
            /* (1 - u²)^16 is flat where it meets the unmodified profile.
               The peak correction is at most 0.03% of the radius. */
            double v = 1 - u * u, v2 = v * v, v4 = v2 * v2, v8 = v4 * v4;
            inset += .0012 * r * ease * (1 - ease) * v8 * v8;
        }
    }
    return inset;
}

/* A subpixel rim cuts two intervals out of the same pixel diagonal.
   Resolved curved outlines use independent layer clips at each edge.
   Treat one pixel as resolved at the precision of the A8 mask. */
static inline double rim_alpha(double x, double y, double radius, double width,
                               double ex, double ey, double ix, double iy) {
    double in = fmin(x, y), delta = x - y;
    if (in <= -.5 || in >= radius + .5) return 0;
    double outer = shape_alpha(in + .5 - rim_inset(delta, radius, ex, ey));
    if (outer == 0 || in <= width - .5) return outer;
    double inner = shape_alpha(in + .5 - width - rim_inset(delta, radius - width, ix, iy));
    return width * 255 + .5 < 255 ? fmax(0, outer - inner) : outer * (1 - inner);
}

/* Both circular contours share corner centres. Their intersections with
   the top and bottom of a scanline bound two solid spans, a transparent
   middle and at most four fringes. Only the fringes need a coverage test. */
static double arc_reach(double flat, double radius, double distance) {
    return distance >= radius ? 0 : flat + sqrt(radius * radius - distance * distance);
}
static void circular_rim(unsigned char *row, int n, double mid, double y, double hw, double r, double width) {
    double near = fmax(0, r - y - .5), far = fmax(0, r - y + .5);
    if (near >= r) return;
    double outside = arc_reach(hw - r, r, near), inside = arc_reach(hw - r, r - width, far);
    double solid = arc_reach(hw - r, r, far), hole = arc_reach(hw - r, r - width, near);
    for (int right = 0; right < 2; right++) {
        int start = (int)fmax(0, floor(right ? mid + inside : mid - outside));
        int stop = (int)fmin(n, ceil(right ? mid + outside : mid - inside));
        if (start >= stop) continue;
        int a = (int)fmax(start, ceil(right ? mid + hole : mid - solid));
        int b = (int)fmin(stop, floor(right ? mid + solid : mid - hole));
        for (int i = start; i < stop; ) {
            if (i == a && b > a) { memset(row + a, 255, b - a); i = b; continue; }
            double x = hw - fabs(i + .5 - mid);
            row[i++] = (unsigned char)(255 * rim_alpha(x, y, r, width, 0, 0, 0, 0) + .5);
        }
    }
}

/* The mask uses device pixels. Groups may translate their backing surface
   by an integer number of pixels without changing that grid. */
static int layer_mask_grid(void) {
    cairo_surface_t *target = cairo_get_group_target(cr);
    if (cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE || !surface_pixel_grid(target)) return 0;
    double x, y;
    cairo_surface_get_device_offset(target, &x, &y);
    return x == floor(x) && y == floor(y);
}

/* x, y, w, h and radius describe the outer contour. width = 0 fills a
   turned box. Other cases, including a nonuniform transform or an oversized
   mask, keep their vector path. */
static int layer_shape_mask(double x, double y, double w, double h, double radius, double width,
                            const double *rgba) {
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    int turn = m.xy != 0 || m.yx != 0;
    if (m.xx != m.yy || m.xy != -m.yx || (turn && radius) || (!turn && !radius) ||
        cairo_get_antialias(cr) == CAIRO_ANTIALIAS_NONE || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER)
        return 0;
    if (!layer_mask_grid()) return 0;
    double scale = hypot(m.xx, m.yx);
    double cx = x + .5 * w, cy = y + .5 * h;
    cairo_matrix_transform_point(&m, &cx, &cy);
    double hw = .5 * w * scale, hh = .5 * h * scale;
    radius *= scale;
    if (width > 0 && width * scale == 0) return 0;
    width *= scale;
    if (!(fabs(cx) < 1e6 && fabs(cy) < 1e6 && hw > width && hh > width && hw < 1e6 && hh < 1e6 &&
          width >= 0 && (radius == 0 || (radius - width >= 1 && radius <= fmin(hw, hh) + 1e-6)))) return 0;
    double c = m.xx / scale, s = m.yx / scale, inv = 1 / (fabs(c) + fabs(s));
    /* A filled layer uses its nearest edge. A stroke is the difference
       of two projections, capped by the two physical widths and heights. */
    double ox = width ? fmin(1, 2 * hw * inv) : 1, oy = width ? fmin(1, 2 * hh * inv) : 1;
    double hx = fmin(1, 2 * (hw - width) * inv), hy = fmin(1, 2 * (hh - width) * inv);
    int cutout = width * inv >= 1 && hx == 1 && hy == 1;
    double rx = fabs(c) * hw + fabs(s) * hh + 1, ry = fabs(s) * hw + fabs(c) * hh + 1;
    /* Use the whole shape for the size limit, so a clipped redraw cannot
       choose a different rasterizer. An A8 mask uses at most four MiB. */
    if (2 * rx + 2 > 32767 || 2 * ry + 2 > 32767 ||
        (2 * rx + 5) * (2 * ry + 2) > 4 * 1024 * 1024 ||
        (!width && fmin(hw, hh) < .5 - 1e-6)) return 0;
    cairo_identity_matrix(cr);
    double l, t, r, b;
    cairo_clip_extents(cr, &l, &t, &r, &b);
    l = floor(fmax(l, cx - rx)); t = floor(fmax(t, cy - ry));
    r = ceil(fmin(r, cx + rx)); b = ceil(fmin(b, cy + ry));
    if (l >= r || t >= b) { cairo_set_matrix(cr, &m); return 1; }
    cairo_surface_t *mask = cairo_image_surface_create(CAIRO_FORMAT_A8, (int)(r - l), (int)(b - t));
    if (cairo_surface_status(mask) != CAIRO_STATUS_SUCCESS) {
        cairo_set_matrix(cr, &m);
        cairo_surface_destroy(mask);
        return 0;
    }
    double ex = 0, ey = 0, ix = 0, iy = 0;
    if (corner_continuous && radius) {
        ex = corner_ease(radius, hw); ey = corner_ease(radius, hh);
        ix = corner_ease(radius - width, hw - width); iy = corner_ease(radius - width, hh - width);
    }
    cairo_surface_flush(mask);
    unsigned char *data = cairo_image_surface_get_data(mask);
    int stride = cairo_image_surface_get_stride(mask);
    for (int j = 0; j < b - t; j++) {
        double v = t + j + .5 - cy;
        unsigned char *row = data + (size_t)j * stride;
        if (radius && !(ex || ey || ix || iy)) {
            circular_rim(row, (int)(r - l), cx - l, hh - fabs(v), hw, radius, width);
            continue;
        }
        /* Intersect each row with the two pairs of edges of a turned
           layer. The mask starts clear, even for very thin diagonals. */
        double from = l, to = r;
        if (turn && fabs(c) > 1e-6) {
            double mid = cx - s * v / c, span = (hw + .5 / inv) / fabs(c);
            from = fmax(from, mid - span); to = fmin(to, mid + span);
        }
        if (turn && fabs(s) > 1e-6) {
            double mid = cx + c * v / s, span = (hh + .5 / inv) / fabs(s);
            from = fmax(from, mid - span); to = fmin(to, mid + span);
        }
        if (from >= to) continue;
        int start = (int)(from - l), stop = (int)ceil(to - l);
        for (int i = start; i < stop; i++) {
            double u = l + i + .5 - cx;
            double dx = hw - fabs(c * u + s * v), dy = hh - fabs(c * v - s * u);
            double a;
            if (radius) a = rim_alpha(dx, dy, radius, width, ex, ey, ix, iy);
            else {
                /* A resolved square border has a hard interior cutout.
                   Its inner ramp ends 3/8 device pixel into the hole, in
                   local axes. Keep both fringes of an unresolved rule. */
                if (cutout && dx > width + .375 && dy > width + .375) continue;
                a = box_alpha(dx, dy, inv, ox, oy);
                if (width && a) a = fmax(0, a - box_alpha(dx - width, dy - width, inv, hx, hy));
            }
            row[i] = (unsigned char)(a * 255 + .5);
        }
    }
    cairo_surface_mark_dirty(mask);
    cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
    cairo_mask_surface(cr, mask, l, t);
    cairo_set_matrix(cr, &m);
    cairo_surface_destroy(mask);
    return 1;
}

/* Unlike a layer, a custom path uses area coverage. Cairo's scan converter
   samples much more coarsely vertically than horizontally. For small open
   polylines with oblique edges or round ends or joins, subdivide rows
   and average their alpha. Cairo still strokes the complete path. */
static int stroke_polyline(void) {
    enum { Rows = 8, MaxDash = 64 };
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    int ndash = cairo_get_dash_count(cr);
    if (m.xy || m.yx || !(m.xx > 0 && m.yy > 0) || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER ||
        cairo_get_antialias(cr) != CAIRO_ANTIALIAS_DEFAULT || ndash > MaxDash || !layer_mask_grid()) return 0;
    cairo_path_t *path = cairo_copy_path(cr);
    int sample = 0, segment = 0;
    int round_cap = cairo_get_line_cap(cr) == CAIRO_LINE_CAP_ROUND;
    int round_join = cairo_get_line_join(cr) == CAIRO_LINE_JOIN_ROUND;
    for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
        const cairo_path_data_t *p = path->data + i;
        if (p->header.type == CAIRO_PATH_MOVE_TO) { segment = 0; continue; }
        if (p->header.type != CAIRO_PATH_LINE_TO || !i) { sample = 0; break; }
        if (round_cap || (round_join && segment) ||
            (p[-1].point.x != p[1].point.x && p[-1].point.y != p[1].point.y)) sample = 1;
        segment = 1;
    }
    if (!sample) { cairo_path_destroy(path); return 0; }
    double l, t, r, b;
    cairo_stroke_extents(cr, &l, &t, &r, &b);
    cairo_matrix_transform_point(&m, &l, &t);
    cairo_matrix_transform_point(&m, &r, &b);
    l = floor(l) - 1; t = floor(t) - 1;
    r = ceil(r) + 1; b = ceil(b) + 1;
    double w = r - l, h = b - t;
    if (!(fabs(l) < 1e6 && fabs(t) < 1e6 && w > 0 && h > 0 && w <= 32767 && h <= 32767 / Rows &&
          (w + 3) * h * Rows <= 4 * 1024 * 1024)) { cairo_path_destroy(path); return 0; }
    /* Stroke the same complete outline for full and clipped draws. */
    cairo_surface_t *high = cairo_image_surface_create(CAIRO_FORMAT_A8, (int)w, (int)h * Rows);
    cairo_t *g = cairo_create(high);
    cairo_scale(g, 1, Rows);
    cairo_translate(g, -l, -t);
    cairo_transform(g, &m);
    cairo_append_path(g, path);
    cairo_path_destroy(path);
    cairo_set_line_width(g, cairo_get_line_width(cr));
    cairo_set_line_cap(g, cairo_get_line_cap(cr));
    cairo_set_line_join(g, cairo_get_line_join(cr));
    cairo_set_miter_limit(g, cairo_get_miter_limit(cr));
    /* Cairo subdivides a round pen by its major radius. In subrow units,
       bound the error by the typical tangent projection and by the actual
       magnification of that radius (one for a wide, flat pen). Also limit
       the chord angle on small pens, down to the original tolerance. */
    double major = fmax(m.xx, m.yy * Rows), flat = cairo_get_tolerance(cr);
    double limit = flat * fmin(2 * Rows / M_PI, major / fmax(m.xx, m.yy));
    double chord = .5 * cairo_get_line_width(cr) * major * (1 - cos(M_PI / 20));
    cairo_set_tolerance(g, fmin(limit, fmax(flat, chord)));
    if (ndash) {
        double dash[MaxDash], phase;
        cairo_get_dash(cr, dash, &phase);
        cairo_set_dash(g, dash, ndash, phase);
    }
    cairo_stroke(g);
    int ok = cairo_status(g) == CAIRO_STATUS_SUCCESS;
    cairo_destroy(g);
    if (ok) {
        cairo_surface_flush(high);
        unsigned char *data = cairo_image_surface_get_data(high);
        int stride = cairo_image_surface_get_stride(high);
        for (int y = 0; y < (int)h; y++) {
            unsigned char *src = data + (size_t)y * Rows * stride, *dst = data + (size_t)y * stride;
            for (int x = 0; x < (int)w; x++) {
                unsigned sum = Rows / 2;
                for (int i = 0; i < Rows; i++) sum += src[i * stride + x];
                dst[x] = sum / Rows;
            }
        }
        cairo_surface_mark_dirty(high);
        cairo_surface_t *mask = cairo_image_surface_create_for_data(data, CAIRO_FORMAT_A8, (int)w, (int)h, stride);
        ok = cairo_surface_status(mask) == CAIRO_STATUS_SUCCESS;
        if (ok) {
            cairo_identity_matrix(cr);
            cairo_mask_surface(cr, mask, l, t);
            cairo_set_matrix(cr, &m);
        }
        cairo_surface_destroy(mask);
    }
    cairo_surface_destroy(high);
    return ok;
}
