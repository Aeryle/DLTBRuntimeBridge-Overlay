// SPDX-License-Identifier: MIT
#ifndef X_FIT_H
#define X_FIT_H
/*
 * Fitting a mapping to samples of it. The map overlay does not carry the
 * game's map camera or layer maths; it watches where the game puts its own
 * icons and fits the mapping those positions imply. Pure C, tested natively.
 */

typedef struct xf_line {
    double slope, offset, rms;
    unsigned used;
    int valid;
} xf_line;
/* y = slope * x + offset. Samples that sit far off the line (a stale icon) are
   left out and the line fitted again. Invalid when x has no spread or the
   remaining error exceeds the tolerance. */
void xf_fit_line(const double *x, const double *y, unsigned n, double tolerance, xf_line *out);

/* A plane-to-plane projective mapping: where a point (x, z) on the ground
   lands on screen under a perspective camera. */
typedef struct xf_homography {
    double h[8];
    double mx, mz, sx, sz, mu, mv, su, sv; /* the sample normalisation the coefficients are in */
    double rms;
    unsigned used;
    int valid;
} xf_homography;
int xf_fit_homography(const double *x, const double *z, const double *u, const double *v, unsigned n, double tolerance, xf_homography *out);
/* 0 when the point is behind the camera (or the fit is not valid). */
int xf_apply_homography(const xf_homography *h, double x, double z, double *u, double *v);

/* Reorders values. 0 for an empty set. */
float xf_median(float *values, unsigned n);

#endif
