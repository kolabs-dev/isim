#ifndef ISIM_GLASS_COLOR_H
#define ISIM_GLASS_COLOR_H

/* UIKit draws alert cards in the guest. The host draws the other glass.
   Share the linear-light transforms and edge lighting, but let each caller
   choose its own transfer functions (the host uses lookup tables). */
static inline void glass_linear_p3(double dst[3], double r, double g, double b) {
    dst[0] = .822462 * r + .177538 * g;
    dst[1] = .033194 * r + .966806 * g;
    dst[2] = .017083 * r + .072397 * g + .910520 * b;
}

static inline void glass_linear_srgb(double dst[3], double r, double g, double b) {
    dst[0] = 1.224940 * r - .224940 * g;
    dst[1] = 1.042057 * g - .042057 * r;
    dst[2] = 1.098273 * b - .019638 * r - .078636 * g;
}

/* Sample the surroundings about 22% of the short side beyond the edge. */
static inline double glass_light_reach(double half_side) { return .44 * half_side; }

/* The highlight is additive in encoded Display P3. Bright surroundings
   reduce contrast more in dark mode. Clamp only when leaving P3. */
static inline void glass_edge_light(double under[3], const double from[3], double amount, int dark) {
    double luma = .229 * from[0] + .691 * from[1] + .08 * from[2];
    for (int i = 0; i < 3; i++) {
        double shine = dark ? .31 + .56 * from[i] - .53 * luma - (.54 - .64 * luma) * under[i]
                            : .51 + 1.18 * from[i] - .90 * luma - .54 * under[i];
        if (shine > 0) under[i] += amount * shine;
    }
}

#endif
