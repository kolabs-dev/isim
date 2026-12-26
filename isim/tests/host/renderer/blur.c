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
    puts("4,500 blur passes matched rounded averages");
}
