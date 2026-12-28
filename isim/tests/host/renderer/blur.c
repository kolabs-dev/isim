/* Compare the optimized blur with direct edge-clamped averaging. Padding
   after each row stays untouched, even at the maximum supported radius. */
#include "host.c"
#include <assert.h>

static uint32_t average(const uint32_t *p, int n, int step, int i, int radius) {
    uint32_t sum[4] = {0}, pixel = 0;
    for (int k = -radius; k <= radius; k++) {
        uint32_t sample = p[step * MIN(MAX(i + k, 0), n - 1)];
        for (int c = 0; c < 4; c++)
            sum[c] += (sample >> (8 * c)) & 255;
    }
    for (int c = 0; c < 4; c++)
        pixel |= ((sum[c] + radius) / (2 * radius + 1)) << (8 * c);
    return pixel;
}

/* Read exactly a whole block, including alpha, even when rows are padded and unaligned. */
static void block_sums(void) {
    enum { STRIDE = 36 };
    unsigned char src[4 * STRIDE];
    for (int trial = 0; trial < 50; trial++) {
        for (size_t i = 0; i < sizeof src; i++) src[i] = trial ? (unsigned char)rand() : 255;
        for (int f = 1; f <= 4; f *= 2) {
            const unsigned char *p = src + 4 * (trial % 6);
            glass_ints sum = material_block(p, STRIDE, f);
            for (int k = 0; k < 4; k++) {
                int expected = 0;
                for (int y = 0; y < f; y++) for (int x = 0; x < f; x++) expected += p[y * STRIDE + 4 * x + k];
                assert(sum[k] == expected);
            }
        }
    }
}

/* A flat run at 100.6 rounds to 101. A later increasing ramp must
   never dip to 100, even if only one of the other channels varies. */
static void material_ramp(void) {
    enum { Cells = 4, Length = Cells * 8 - 3 };
    glass_ints fixed[Cells];
    uint32_t packed[Cells];                              /* the nearest colour, which flat ends keep */
    for (int i = 0; i < Cells; i++) {
        double x = i < 3 ? 100.6 : 101.6;
        double c[] = { x / 255, (202.2 - x) / 255, 17.6 / 255, 1 };
        packed[i] = glass_pack(c);
        for (int k = 0; k < 4; k++) fixed[i][k] = (int)(c[k] * (255 * 4096));
    }
    for (int vertical = 0; vertical < 2; vertical++) {
        int w = vertical ? 1 : Cells, h = vertical ? Cells : 1;
        cairo_surface_t *s = material_expand(fixed, w, h, 8, vertical ? 1 : Length, vertical ? Length : 1, 0);
        assert(s);
        cairo_surface_flush(s);
        const uint32_t *data = (const uint32_t *)cairo_image_surface_get_data(s);
        int step = vertical ? cairo_image_surface_get_stride(s) / 4 : 1;
        assert(data[0] == packed[0] && data[(Length - 1) * step] == packed[Cells - 1]);
        for (int i = 1; i < Length; i++) {
            uint32_t a = data[(i - 1) * step], b = data[i * step];
            assert((a & 255) <= (b & 255));
            assert((a & 0xff00) >= (b & 0xff00));
            assert((b >> 16) == 0xff12);
        }
        cairo_surface_destroy(s);
    }
}

/* Random monotone runs of grid points, plateaux included, on both grids and both axes. The drawn bytes stay monotone,
   stay between the bytes around the exact interpolation, and a plateau keeps its nearest byte. Points beyond the
   neighbours of a cell have no say in it. */
static void material_local(void) {
    enum { Cells = 12 };
    srand(2828);
    for (int trial = 0; trial < 4000; trial++) {
        int cell = trial & 1 ? 8 : 4, down = trial >> 1 & 1, falling = trial >> 2 & 1, length = Cells * cell - rand() % cell;
        glass_ints v[Cells], far[Cells];
        for (int k = 0; k < 4; k++) {
            int c = rand() % (60 * 4096), most = 1 << (6 + rand() % 9);
            for (int i = 0; i < Cells; i++) v[falling ? Cells - 1 - i : i][k] = c += rand() % 3 ? rand() % most : 0;
        }
        memcpy(far, v, sizeof v);
        for (int k = 0; k < 4; k++) far[Cells - 1][k] = far[Cells - 2][k] = rand() % (255 * 4096);
        cairo_surface_t *s[2];
        for (int i = 0; i < 2; i++) {
            s[i] = material_expand(i ? far : v, down ? 1 : Cells, down ? Cells : 1, cell, down ? 1 : length, down ? length : 1, 0);
            assert(s[i]);
        }
        const unsigned char *a = cairo_image_surface_get_data(s[0]), *b = cairo_image_surface_get_data(s[1]);
        int step = down ? cairo_image_surface_get_stride(s[0]) : 4;
        for (int x = 0; x < length; x++) for (int k = 0; k < 4; k++) {
            int p = a[x * step + k], was = x ? a[(x - 1) * step + k] : p;
            assert(falling ? p <= was : p >= was);
            double at = fmin(Cells - 1, fmax(0, (x + .5) / cell - .5)), t = at - (int)at;
            int i = (int)at, next = MIN(i + 1, Cells - 1);
            double exact = (v[i][k] + (v[next][k] - v[i][k]) * t) / 4096;
            assert(p >= floor(exact) && p <= floor(exact + .5));
            if (v[i][k] == v[next][k] && (!i || v[i - 1][k] == v[i][k])) assert(p >= floor(exact) && (t || p == floor(exact + .5)));
            if (i < Cells - 5) assert(b[x * step + k] == p);
        }
        cairo_surface_destroy(s[0]); cairo_surface_destroy(s[1]);
    }
}

/* What is behind one end of a tall material, over five sigma away, does not change how the other end is rounded.
   Growing the blur over the change of grid at 32 px keeps the mean tone too. */
static void material_rounding(void) {
    pthread_once(&p3_once, p3_tables);
    for (int k = 0; k <= 255; k++) {
        glass_ints flat = { k*4096, (255-k)*4096, k*4000, 255*4096 };
        glass_ints zero = { 0 };
        glass_ints exact = material_display(flat, zero);
        assert(!memcmp(&flat, &exact, sizeof flat));
        for (int j = 0; j <= 1536; j += 64) {
            glass_ints drop = { j, j, j, 0 };
            glass_ints gray = { k*4096, k*4096, k*4096, 255*4096 };
            glass_ints color = material_display(flat, drop);
            glass_ints base = material_display(gray, drop);
            for (int c = 0; c < 3; c++) {
                assert(base[c] == gray[c] - j);
                assert(color[c] >= 0 && color[c] <= 255 * 4096);
                assert(abs(color[c] - flat[c]) <= 2 * 4096);
            }
            assert(color[3] == flat[3]);
        }
    }

    enum { W = 200, H = 400 };
    static uint32_t px[2][H][W];
    const double tone[5] = { .3441, .5502, .1203, -.0546, .0018 };
    double sum = 0;
    for (int kind = 0; kind < 2; kind++) for (int g = 0; g < 256; g += kind ? 64 : 3) {
        for (int v = 0; v < 2; v++) {
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
                px[v][y][x] = 0xff000000u | (!kind && v && y >= 330 ? 0x010101u * (uint32_t)g
                            : (uint32_t)(x * 255 / W) << 16 | (uint32_t)(kind ? (y + g) * 200 / (H + 256) : g) << 8 | (uint32_t)(kind ? 255 - (x + y) * 2 / 5 : 30));
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[v], CAIRO_FORMAT_ARGB32, W, H, 4 * W);
            screen_cr = cairo_create(s);
            assert(isim_gfx_backdrop_tone(0, 0, W, H, 0, !kind ? 33 : v ? 32.01 : 31.99, tone));
            cairo_surface_flush(s); cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
        }
        if (!kind) { assert(!memcmp(px[0], px[1], sizeof px[0][0] * 150)); continue; }
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 24; k += 8)
            sum += (int)(px[1][y][x] >> k & 255) - (int)(px[0][y][x] >> k & 255);
    }
    assert(fabs(sum / (4. * 3 * W * H)) < .05);
}

/* A flat half-level must round the same way everywhere, including partial edge blocks.
   Otherwise tiny normalization errors become visible one-level bands after upsampling. */
static void flat_material(void) {
    const float flat[4] = { .5f, .55f, .838f, 1 };
    for (int w = 1; w <= 8; w++) for (int h = 1; h <= 8; h++) {
        float blocks[4][4];
        for (int j = 0; j < 4; j++) memcpy(blocks[j], flat, sizeof flat);
        material_reduce(*blocks, w, h, 4);
        assert(!memcmp(*blocks, flat, sizeof flat));
    }

    enum { W = 253, H = 103 };
    const double half[5] = { .5, 0, 0, 0, 0 };
    const double sigmas[] = { 1, 5, 19, 60 };
    uint32_t px[H][W];
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, 4 * W);
    screen_cr = cairo_create(s);
    for (size_t i = 0; i < sizeof sigmas / sizeof *sigmas; i++) {
        cairo_surface_flush(s);
        memset(px, 255, sizeof px);
        cairo_surface_mark_dirty(s);
        assert(isim_gfx_backdrop_tone(0, 0, W, H, 0, sigmas[i], half));
        cairo_surface_flush(s);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) assert(px[y][x] == 0xff808080);
    }
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}

/* With a half-grey lift the green backdrop tones to (.5, 1.1, .5), or (.397, 1.209, .289)
   in linear Display P3. Clipping green there gives (140, 255, 132) in sRGB. Over a half-black
   backdrop the blur brings green back in range before clipping, leaving red and blue alone. */
static void material_gamut(void) {
    enum { W = 16, H = 64 };
    uint32_t px[H][W];
    const double light[] = { .5, .6, 0, 0, 0 }, dark[] = { -.2, .7, 0, 0, 0 };
    const struct { uint32_t left, right, expected; const double *tone; } cases[] = {
        { 0xff00ff00, 0xff00ff00, 0xff8cff84, light },
        { 0xff00ff00, 0xff000000, 0xff80cc80, light },
        { 0xffff00ff, 0xffff00ff, 0xff7e007f, dark },   /* magenta clips at the lower limit of P3 green */
    };
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, 4 * W);
    screen_cr = cairo_create(s);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        cairo_surface_flush(s);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            px[y][x] = x < W / 2 ? cases[i].left : cases[i].right;
        cairo_surface_mark_dirty(s);
        assert(isim_gfx_backdrop_tone(0, 0, W, H, 0, H, cases[i].tone));
        cairo_surface_flush(s);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) assert(px[y][x] == cases[i].expected);
    }
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}

/* A constant, very weak chroma variation and an impulse under the same wide blur.
   Compare with a direct weighted mean rounded once to the buffer's precision. */
static void gaussian_precision(void) {
    enum { N = 123 };
    float px[N][4], was[N][4];
    const double sigma = 13.5, last = .375;
    for (int i = 0; i < N; i++) {
        px[i][0] = .5f;
        px[i][1] = .6f + (i % 7) * 1e-6f;
        px[i][2] = i == N / 2;
        px[i][3] = 1;
    }
    memcpy(was, px, sizeof px);
    assert(gaussian_pass(*px, N, 1, 4, N * 4, sigma, (float)last));
    for (int i = 0; i < N; i++) {
        double total = 0, sum[4] = { 0 };
        for (int k = 0; k < N; k++) {
            if (abs(k - i) > ceil(3.5 * sigma)) continue;
            double t = (k - i) / sigma;
            double w = exp(-.5 * t * t) * (k == N - 1 ? last : 1);
            total += w;
            for (int c = 0; c < 4; c++) sum[c] += was[k][c] * w;
        }
        for (int c = 0; c < 4; c++) assert(px[i][c] == (float)(sum[c] / total));
    }
}

/* Mixing white with an unchanged backdrop is equivalent to painting translucent white
   once, including through a curved clip and over partially transparent pixels. */
static void mixed_coverage(void) {
    enum { W = 79, H = 57 };
    const double white[5] = { 1, 0, 0, 0, 0 }, same[6] = { 9, 0, 1, 0, 0, 0 };
    uint32_t px[2][H][W];
    for (int alpha = 63; alpha <= 255; alpha += 192) for (int clipped = 0; clipped < 2; clipped++) {
        double x = clipped ? 7.5 : 7, r = clipped ? 9 : 0;
        for (int i = 0; i < 2; i++) {
            for (int y = 0; y < H; y++) for (int j = 0; j < W; j++) px[i][y][j] = (uint32_t)alpha << 24;
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[i], CAIRO_FORMAT_ARGB32, W, H, 4 * W);
            screen_cr = cairo_create(s);
            if (clipped) { cairo_arc(cr, 31, 27, 30, 0, 2 * M_PI); cairo_clip(cr); }
            if (!i) assert(isim_gfx_backdrop_tones(x, 5, 64, 43, r, 4, white, .5, same));
            else {
                layer_rounded(x, 5, 64, 43, r, NULL);
                cairo_set_source_rgba(cr, 1, 1, 1, .5);
                cairo_fill(cr);
            }
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(s);
            cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
        }
        for (int y = 0; y < H; y++) for (int j = 0; j < W; j++) for (int k = 0; k < 32; k += 8) {
            int a = px[0][y][j] >> k & 255, b = px[1][y][j] >> k & 255;
            assert(abs(a - b) <= 1);
        }
    }
}

/* Reused scratch, narrow tails, and a run of identical rows interrupted by
   a new sample. Compare the streaming backdrop with six individual passes. */
static void streaming_boxes(void) {
    enum { W = 29, H = 249, PITCH = W + 4 };
    const int widths[] = { 1, 7, 28, W }, radii[] = { 5, 11, 20, 100 };
    uint32_t image[H * PITCH], reference[H * PITCH];
    for (int trial = 0; trial < 16; trial++) {
        int w = widths[trial & 3], r = radii[trial >> 2];
        for (int y = 0; y < H; y++) for (int x = 0; x < PITCH; x++)
            image[y * PITCH + x] = 0xff000000u | ((x * 7919u + trial * 31421u) & 0xffffff);
        image[(H - 12) * PITCH + 1] ^= 0x017fbd31u;
        memcpy(reference, image, sizeof image);
        assert(isim_host_blur_backdrop(image + 1, w, H, PITCH, r));
        for (int k = 0; k < 3; k++) {
            box_blur_pass(reference + 1, w, H, PITCH, r, 1);
            box_blur_pass(reference + 1, w, H, PITCH, r, 0);
        }
        assert(!memcmp(image, reference, sizeof image));
    }
}

/* Test identical rows and columns, including a change only at the final
   partial block. Processing one line at a time cannot reuse another line. */
static void repeated_gaussian(void) {
    enum { W = 35, H = 43, PITCH = 4 * W + 3 };
    float image[H * PITCH] = { 0 }, reference[H * PITCH];
    for (int horizontal = 0; horizontal < 2; horizontal++) {
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 4; k++)
            image[y * PITCH + 4 * x + k] = (x / 7 - y / 8 + k) * .125f;
        image[(H - 1) * PITCH + 4 * (W - 1)] += .001f;
        memcpy(reference, image, sizeof image);
        int count = horizontal ? W : H, lines = horizontal ? H : W;
        size_t across = horizontal ? 4 : PITCH, along = horizontal ? PITCH : 4;
        assert(gaussian_pass(image, count, lines, across, along, 5.5, .375f));
        for (int k = 0; k < lines; k++)
            assert(gaussian_pass(reference + k * along, count, 1, across, along, 5.5, .375f));
        assert(!memcmp(image, reference, sizeof image));
    }
}

/* A wide blur reads an opaque backdrop through whole 4 by 4 texels. The one to three pixels left over on the
   right and bottom draw no colour into it: the same shape cut to whole texels gives the same pixels, and the last
   cell is repeated under the rest. Rows and columns are checked apart, moved and repainted in tiles. */
static void material_whole_texels(void) {
    enum { N = 128 };
    static uint32_t px[4][N][N];
    const double tone[5] = { .1, .5, .2, .1, -.05 };
    for (int i = 0; i < 320; i++) {
        double sigma = 33 + i % 5 * 4;
        int w = 52 + rand() % 50, h = 52 + rand() % 50, x = rand() % 20, y = rand() % 20, cut_w = w / 4 * 4, cut_h = h / 4 * 4;
        int kind = i % 4;                 /* noise, a ramp across, a ramp down, bright leftovers on a flat colour */
        for (int j = 0; j < N; j++) for (int k = 0; k < N; k++) {
            uint32_t c = (uint32_t)rand() ^ (uint32_t)rand() << 13;
            int left = k - x >= cut_w || j - y >= cut_h;
            if (kind) c = kind == 3 ? (left ? 0xffffff : 0x305070) : 0x010101u * (uint32_t)(2 * (kind == 1 ? k : j));
            px[0][j][k] = 0xff000000 | c;
        }
        for (int v = 1; v < 4; v++) memcpy(px[v], px[0], sizeof px[0]);
        memset(px[3], 0, sizeof px[3]);
        for (int j = 0; j < h; j++) memcpy(&px[3][j + 3][5], &px[0][j + y][x], (size_t)w * 4);
        for (int v = 0; v < 4; v++) {
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[v], CAIRO_FORMAT_ARGB32, N, N, 4 * N);
            screen_cr = cairo_create(s);
            if (v == 2) {                 /* clipped to a tile: only its pixels change, and to the same colours */
                cairo_rectangle(cr, x + w / 2, y + h / 3, w, h); cairo_clip(cr);
            }
            assert(isim_gfx_backdrop_tone(v == 3 ? 5 : x, v == 3 ? 3 : y, v == 1 ? cut_w : w, v == 1 ? cut_h : h, 0, sigma, tone));
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(s); cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
        }
        for (int j = 0; j < h; j++) for (int k = 0; k < w; k++) {
            uint32_t p = px[0][y + j][x + k];
            assert(p >> 24 == 255);
            if (j < cut_h && k < cut_w) assert(p == px[1][y + j][x + k]);
            if (k > cut_w) assert(p == px[0][y + j][x + k - 1]);
            if (j > cut_h) assert(p == px[0][y + j - 1][x + k]);
            if (k >= w / 2 && j >= h / 3) assert(p == px[2][y + j][x + k]);
            assert(p == px[3][j + 3][k + 5]);
            if (kind == 3) assert(p == px[0][y][x]);
            if (kind == 1 && k) assert((p & 255) >= (px[0][y + j][x + k - 1] & 255));
            if (kind == 2 && j) assert((p & 255) >= (px[0][y + j - 1][x + k] & 255));
        }
    }
    /* A backdrop that is not opaque keeps every pixel, so its alpha does not change at the ends. */
    for (int edge = 0; edge < 2; edge++) {
        for (int j = 0; j < N; j++) for (int k = 0; k < N; k++) px[edge][j][k] = edge && k == 66 ? 0xff000000 : 0;
        cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[edge], CAIRO_FORMAT_ARGB32, N, N, 4 * N);
        screen_cr = cairo_create(s);
        assert(isim_gfx_backdrop_tone(0, 0, 67, 64, 0, 40, (double[]){ 0, 1, 0, 0, 0 }));
        cairo_surface_flush(s); cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
    }
    assert(px[0][30][66] == 0 && px[1][30][66] >> 24 > 0);
}

/* Partial-cell support tapers smoothly across both the tiny-pane range and the wide-blur grid cutoff:
   sweeping sigma across 32 px or across the pane length produces no sharp jump on 1D edges or 2D corners,
   axes remain transpose-symmetric and clip-consistent, tiny panes keep full support, and non-opaque edges stay intact. */
static void material_partial_transition(void) {
    enum { N = 96 };
    static uint32_t src[N][N], a[N][N], b[N][N];
    const double id[5] = { 0, 1, 0, 0, 0 }, tone[5] = { .3441, .5502, .1203, -.0546, .0018 };
    const int sizes[][2] = { { 15, 16 }, { 35, 35 }, { 39, 43 }, { 47, 67 }, { 67, 67 } };
    for (size_t si = 0; si < sizeof sizes / sizeof *sizes; si++) {
        int w = sizes[si][0], h = sizes[si][1], cw = w / 4 * 4, ch = h / 4 * 4;
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++)
            src[y][x] = ((x >= cw && x < w) || (y >= ch && y < h)) ? 0xffffffffu : 0xff000000u;
        int prev_corner = 256;
        for (double s = 16; s <= 72 + 1e-9; s += .5) {
            memcpy(b, src, sizeof src);
            cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)b, CAIRO_FORMAT_ARGB32, N, N, 4 * N);
            screen_cr = cairo_create(sf);
            assert(isim_gfx_backdrop_tone(0, 0, w, h, 0, s, id));
            cairo_surface_flush(sf); cairo_destroy(cr); cairo_surface_destroy(sf); screen_cr = NULL;
            if (s > 16) {
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
                    assert(abs((int)(b[y][x] & 255) - (int)(a[y][x] & 255)) <= 3);
            }
            int corner = (int)(b[h - 1][w - 1] & 255);
            assert(corner <= prev_corner + 1);    /* widening blur never bounces bright edge back up */
            prev_corner = corner;
            memcpy(a, b, sizeof b);
        }
        /* Tight checks across the wide-blur cutoff (32 px) and across fixed length w. */
        const double cuts[2] = { 32.0, (double)w };
        for (int ci = 0; ci < 2; ci++) {
            if (cuts[ci] < 20) continue;
            for (int side = 0; side < 2; side++) {
                uint32_t (*dst)[N] = side ? b : a;
                memcpy(dst, src, sizeof src);
                cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)dst, CAIRO_FORMAT_ARGB32, N, N, 4 * N);
                screen_cr = cairo_create(sf);
                assert(isim_gfx_backdrop_tone(0, 0, w, h, 0, cuts[ci] + (side ? .01 : -.01), id));
                cairo_surface_flush(sf); cairo_destroy(cr); cairo_surface_destroy(sf); screen_cr = NULL;
            }
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
                assert(abs((int)(b[y][x] & 255) - (int)(a[y][x] & 255)) <= (ci == 0 ? 2 : 1));
        }
    }
    /* Transpose symmetry and tile-clip consistency inside the transition zone (20..47 px and 16..32 sigma). */
    const double tsigs[] = { 20, 28, 32, 33, 45 };
    for (size_t si = 0; si < sizeof tsigs / sizeof *tsigs; si++) {
        int w = 35, h = 43;
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
            uint32_t v = (uint32_t)((x * 29 + y * 53 + (x >= w - 3 ? 200 : 0)) & 255);
            a[y][x] = 0xff000000u | (v * 0x010101u);
            b[x][y] = a[y][x];
        }
        memcpy(src, a, sizeof a);
        for (int v = 0; v < 3; v++) {
            uint32_t (*dst)[N] = v == 0 ? a : v == 1 ? b : src;
            cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)dst, CAIRO_FORMAT_ARGB32, N, N, 4 * N);
            screen_cr = cairo_create(sf);
            if (v == 2) { cairo_rectangle(cr, w / 2, h / 3, w, h); cairo_clip(cr); }
            assert(isim_gfx_backdrop_tone(0, 0, v == 1 ? h : w, v == 1 ? w : h, 0, tsigs[si], tone));
            cairo_surface_flush(sf); cairo_destroy(cr); cairo_surface_destroy(sf); screen_cr = NULL;
        }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            assert(a[y][x] == b[x][y]);
            if (x >= w / 2 && y >= h / 3) assert(a[y][x] == src[y][x]);
        }
    }
    /* Non-opaque backdrop retains leftover alpha across the sigma transition as well as above 32. */
    for (int si = 0; si < 3; si++) {
        double s = 20 + si * 8;
        memset(a, 0, sizeof a); memset(b, 0, sizeof b);
        for (int y = 0; y < 64; y++) b[y][66] = 0xff000000u;
        for (int v = 0; v < 2; v++) {
            uint32_t (*dst)[N] = v ? b : a;
            cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)dst, CAIRO_FORMAT_ARGB32, N, N, 4 * N);
            screen_cr = cairo_create(sf);
            assert(isim_gfx_backdrop_tone(0, 0, 67, 64, 0, s, id));
            cairo_surface_flush(sf); cairo_destroy(cr); cairo_surface_destroy(sf); screen_cr = NULL;
        }
        assert(a[30][66] == 0 && b[30][66] >> 24 > 0);
    }
}

/* A material has the edge of the layer it fills: the same pixels as a square material seen through that layer's
   rounded clip. Continuous, pill and circular corners, fractional places, 2x and 3x, a tile, a second tone and a
   backdrop that is not opaque. The corners are also mirror images, and a square material keeps its own path. */
static void material_edge(void) {
    enum { N = 200 };
    static uint32_t px[2][N][N];
    const double tone[5] = { .7, .3, -.2, .1, -.05 }, more[6] = { 9, .2, .6, 0, 0, 0 };
    int curved = corner_continuous;
    for (int i = 0; i < 192; i++) {
        double scale = 1 + i % 3, w = 110 / scale, h = (i & 4 ? 110 : 57) / scale, r = (i & 8 ? h * .5 : (6 + i % 17) / scale);
        double x = (20 + (i & 16 ? .5 : 0)) / scale, y = (20 + (i & 32 ? .25 : 0)) / scale;
        int flat = i & 1, alpha = i % 5 ? 255 : 120, second = i % 7 == 0, tile = i % 11 == 0;
        for (int j = 0; j < N; j++) for (int k = 0; k < N; k++) {
            uint32_t c = flat ? 0x102038 : (uint32_t)(k * 255 / N) << 16 | (uint32_t)(j * 255 / N) << 8 | 40;
            uint32_t v = (uint32_t)alpha << 24;
            for (int b = 0; b < 24; b += 8) v |= ((c >> b & 255) * alpha / 255) << b;
            px[0][j][k] = px[1][j][k] = v;
        }
        corner_continuous = i % 13 != 0;
        for (int v = 0; v < 2; v++) {
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[v], CAIRO_FORMAT_ARGB32, N, N, 4 * N);
            screen_cr = cairo_create(s);
            if (tile) { cairo_rectangle(cr, 24, 22, 60, 31); cairo_clip(cr); }
            cairo_scale(cr, scale, scale);
            if (v) isim_gfx_clip_rounded(x, y, w, h, r);
            assert(isim_gfx_backdrop_tones(x, y, w, h, v ? 0 : r, 5 / scale, tone, second ? .4 : 0, second ? more : NULL));
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(s); cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
        }
        for (int j = 0; j < N; j++) for (int k = 0; k < N; k++) for (int b = 0; b < 32; b += 8) {
            int p = px[0][j][k] >> b & 255, q = px[1][j][k] >> b & 255;
            /* A fractional square edge has coverage of its own under the clip. */
            if (!(i & 48) || (j > 22 && k > 22 && j < 20 + h * scale - 2 && k < 20 + w * scale - 2)) assert(abs(p - q) <= 1);
            assert(p <= (int)(px[0][j][k] >> 24));
            if (flat && !tile && !(i & 48) && corner_continuous) {    /* Cairo's own arcs are not quite symmetric */
                int across = 39 + (int)lround(w * scale) - k, down = 39 + (int)lround(h * scale) - j;
                if (across >= 0 && across < N) assert(abs(p - (int)(px[0][j][across] >> b & 255)) <= 1);
                if (down >= 0 && down < N) assert(abs(p - (int)(px[0][down][k] >> b & 255)) <= 1);
            }
        }
    }
    corner_continuous = curved;
}

/* The shipped tones, light then dark, over every grey and over saturated colours: a grey stays grey, a lighter grey does
   not give a darker material, nothing jumps, wraps or loses its alpha, and a wide blur of a flat colour is that colour. */
static void material_tones(void) {
    enum { W = 96, H = 48 };
    static uint32_t px[H][W];
    static const double tones[10][5] = {
        { .3441, .5502, .1203, -.0546, .0018 }, { .5541, .5418, .0543, -.3373, .1477 }, { .7742, .3752, -.2752, .3516, -.2647 },
        { .9140, .1806, -.1584, .1760, -.1519 }, { .7005, .2750, .1930, .2395, -.4390 }, { .1215, .5526, -.0845, .1770, -.0723 },
        { .1196, .5441, -.1302, -.1992, .1571 }, { .1196, .3783, .0931, -.5695, .3035 }, { .1224, .1812, -.0062, -.2141, .0632 },
        { .0736, .4997, .3813, -1.1560, .5414 } };
    for (int t = 0; t < 10; t++) for (int wide = 0; wide < 2; wide++) {
        int was = -1;
        for (int g = 0; g < 256 + 64; g++) {
            uint32_t c = g < 256 ? 0x010101u * (uint32_t)g
                       : (uint32_t)(((g & 3) * 85) << 16 | ((g >> 2 & 3) * 85) << 8 | (g >> 4 & 3) * 85);
            for (int j = 0; j < H; j++) for (int k = 0; k < W; k++) px[j][k] = 0xff000000 | c;
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, 4 * W);
            screen_cr = cairo_create(s);
            assert(isim_gfx_backdrop_tone(0, 0, W, H, 0, wide ? 40 : 12, tones[t]));
            cairo_surface_flush(s); cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
            uint32_t p = px[0][0];
            assert(p >> 24 == 255);
            for (int j = 0; j < H; j++) for (int k = 0; k < W; k++) assert(px[j][k] == p);
            int r = p >> 16 & 255, green = p >> 8 & 255, b = p & 255;
            if (g < 256) {
                assert(abs(r - green) <= 1 && abs(b - green) <= 1);
/* Three tones turn down by design near white, as on a phone: light thick and chrome, dark thick. */
                if (t == 3 || t == 4 || t == 8) assert(green >= was - 1 && (green >= was || g > 165));
                else assert(green >= was);
                was = green;
            } else {                              /* the order of the channels survives the tone and the gamut */
                int from[3] = { c >> 16 & 255, c >> 8 & 255, c & 255 }, to[3] = { r, green, b };
                for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) if (from[i] > from[k]) assert(to[i] >= to[k]);
            }
        }
    }
}

/* A clipped sheet is sampled in an offscreen buffer whose origin need not
   fall on a cell boundary. Compare stripes and isolated fine detail over
   the full surface and over that smaller target, including the partial cells. */
static void sheet_grid(void) {
    enum { W = 267, H = 194 };
    static uint32_t full[W * H], part[W * H];
    double tone[] = { .2, .8, -.1, 0, 0 };
    for (int sc = 1; sc <= 3; sc++) for (int offset = 0; offset < 9; ++offset) {
        int x = 21 + offset, y = 15 - offset, width = 196 - offset, height = 135 + offset;
        for (int j = 0; j < H; ++j) for (int i = 0; i < W; ++i) {
            int stripe = (i - x) / 16, pulse = (j - y) / 21;
            uint32_t c = ((stripe ^ pulse) & 1) ? 0xffc24e32 : 0xff2169ac;
            if (i == x + 73 || j == y + 38) c = 0xffefefef;
            full[j * W + i] = c;
        }
        for (int j = 0; j < height; j++) memcpy(part + j * width, full + (j + y) * W + x, (size_t)width * sizeof *part);
        for (int small = 0; small <= 1; ++small) {
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)(small ? part : full), CAIRO_FORMAT_ARGB32,
                small ? width : W, small ? height : H, (small ? width : W) * 4);
            screen_cr = cairo_create(s);
            if (!small) cairo_translate(cr, x, y);
            cairo_scale(cr, sc, sc);
            assert(isim_gfx_sheet_material(.125 / sc, .25 / sc, (width - .5) / sc, (height - .375) / sc, 3.15, tone,
                                           small ? x : 0, small ? y : 0));
            assert(!cairo_status(cr));
            cairo_surface_flush(s);
            cairo_destroy(cr);
            screen_cr = NULL;
            cairo_surface_destroy(s);
        }
        int low = 255, high = 0;
        for (int j = 0; j < height; j++) for (int i = 0; i < width; ++i) {
            uint32_t a = full[(y + j) * W + x + i], b = part[j * width + i];
            for (int k = 0; k < 32; k += 8) assert(abs((int)(a >> k & 255) - (int)(b >> k & 255)) <= 1);
            int red = a >> 16 & 255;
            if (red < low) low = red;
            if (red > high) high = red;
        }
        /* Diffusion attenuates both extrema without erasing the pattern. */
        assert(low > 33 && high < 239 && high - low > 10);
        assert(full[(y - 1) * W + x] == 0xff2169ac);
    }
}

/* Non-opaque backdrops and skew must retain the premultiplied material
   path. A partially covered pixel may not gain spurious colour or alpha. */
static void sheet_fallback(void) {
    enum { W = 111, H = 96 };
    uint32_t ref[H * W], result[H * W];
    double tone[] = { .24, .78, -.06, .02, 0 };
    for (int skew = 0; skew < 2; ++skew) {
        for (int pass = 0; pass < 2; ++pass) {
            uint32_t *buf = pass ? result : ref;
            for (int i = 0; i < H * W; ++i) {
                buf[i] = i % 7 ? 0xff2a3f56 : skew ? 0xffaf85c0 : 0x60591b04;
            }
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)buf, CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(s);
            cairo_scale(cr, 2, 2);
            if (skew) cairo_transform(cr, &(cairo_matrix_t){ 1, .08, .04, 1, 0, 0 });
            if (pass) assert(isim_gfx_sheet_material(2, 3, 39, 31, 3.15, tone, 13, 7));
            else assert(isim_gfx_backdrop_tone(2, 3, 39, 31, 0, 3.15, tone));
            assert(!cairo_status(cr));
            cairo_surface_flush(s);
            cairo_destroy(cr);
            screen_cr = NULL;
            cairo_surface_destroy(s);
        }
        assert(!memcmp(ref, result, sizeof ref));
    }
}

int main(void) {
    srand(14834);
    uint32_t buf[17 * 30], result[17 * 30];
    for (int i = 0; i < 750; i++) {
        int w = 1 + rand() % 23, h = 1 + rand() % 17, stride = w + rand() % 8;
        int radius = rand() % 51;
        if (i >= 720) {
            w = 1 + i % 3;
            h = 2;
            stride = w + 1;
            radius = 32767 - (i % 5);
        }
        for (int j = 0; j < stride * h; j++)
            buf[j] = (uint32_t)rand() ^ ((uint32_t)rand() << 13);
        memcpy(result, buf, stride * h * sizeof *buf);
        for (int pass = 0; pass < 6; pass++) {
            int across = pass % 2;
            box_blur_pass(result, w, h, stride, radius, across);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < stride; x++) {
                    uint32_t expected = buf[y * stride + x];
                    if (x < w)
                        expected = across ? average(buf + y * stride, w, 1, x, radius)
                                          : average(buf + x, h, stride, y, radius);
                    assert(result[y * stride + x] == expected);
                }
            memcpy(buf, result, stride * h * sizeof *buf);
        }
    }
    streaming_boxes();
    repeated_gaussian();
    block_sums();
    sheet_grid();
    sheet_fallback();
    flat_material();
    material_whole_texels();
    material_partial_transition();
    material_ramp();
    material_local();
    material_rounding();
    material_gamut();
    gaussian_precision();
    mixed_coverage();
    material_edge();
    material_tones();
    puts("4,500 blur passes matched rounded averages; material checks passed");
    return 0;
}
