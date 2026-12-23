// SPDX-License-Identifier: MIT
#include "x_fit.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define XF_MAX 512

static int compare_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
static int compare_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

float xf_median(float *values, unsigned n) {
    if (!n) return 0.0f;
    qsort(values, n, sizeof values[0], compare_float);
    return (n & 1) ? values[n / 2] : 0.5f * (values[n / 2 - 1] + values[n / 2]);
}

static double median_of(const double *values, unsigned n) {
    static double sorted[XF_MAX];
    if (!n) return 0.0;
    memcpy(sorted, values, n * sizeof sorted[0]);
    qsort(sorted, n, sizeof sorted[0], compare_double);
    return sorted[n / 2];
}

/* Drops the samples whose residual is well above the typical one. Returns how many remain. */
static unsigned keep_inliers(unsigned char *keep, const double *residual, unsigned n, double tolerance) {
    static double kept_residuals[XF_MAX];
    unsigned i, count = 0, remaining = 0;
    double limit;
    for (i = 0; i < n; ++i) if (keep[i]) kept_residuals[count++] = residual[i];
    limit = 3.0 * median_of(kept_residuals, count);
    if (limit < tolerance) limit = tolerance;
    for (i = 0; i < n; ++i) {
        if (keep[i] && residual[i] > limit) keep[i] = 0;
        if (keep[i]) remaining++;
    }
    return remaining;
}

void xf_fit_line(const double *x, const double *y, unsigned n, double tolerance, xf_line *out) {
    static unsigned char keep[XF_MAX];
    static double residual[XF_MAX];
    unsigned i, round, used = n;
    memset(out, 0, sizeof *out);
    if (n > XF_MAX) n = XF_MAX;
    memset(keep, 1, n);
    used = n;
    for (round = 0; round < 4; ++round) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0, error = 0;
        unsigned remaining;
        if (used < 2) return;
        for (i = 0; i < n; ++i) if (keep[i]) { sx += x[i]; sy += y[i]; }
        sx /= used; sy /= used;
        for (i = 0; i < n; ++i) if (keep[i]) { sxx += (x[i] - sx) * (x[i] - sx); sxy += (x[i] - sx) * (y[i] - sy); }
        if (sxx / used < 25.0) return; /* every sample within a few units of the others: no slope to read */
        out->slope = sxy / sxx;
        out->offset = sy - out->slope * sx;
        for (i = 0; i < n; ++i) {
            residual[i] = fabs(out->slope * x[i] + out->offset - y[i]);
            if (keep[i]) error += residual[i] * residual[i];
        }
        out->rms = sqrt(error / used);
        out->used = used;
        if (out->rms <= tolerance) break;
        remaining = keep_inliers(keep, residual, n, tolerance);
        if (remaining == used) break;
        used = remaining;
    }
    out->valid = out->slope != 0.0 && out->rms <= tolerance && out->used >= 2;
}

/* Gaussian elimination with partial pivoting, n = 8. Returns 0 when singular. */
static int solve8(double a[8][9]) {
    int col, row, k;
    for (col = 0; col < 8; ++col) {
        int pivot = col;
        double best = fabs(a[col][col]);
        for (row = col + 1; row < 8; ++row) if (fabs(a[row][col]) > best) { best = fabs(a[row][col]); pivot = row; }
        if (best < 1e-10) return 0;
        if (pivot != col) for (k = 0; k < 9; ++k) { double t = a[col][k]; a[col][k] = a[pivot][k]; a[pivot][k] = t; }
        for (row = 0; row < 8; ++row) {
            double factor;
            if (row == col) continue;
            factor = a[row][col] / a[col][col];
            if (factor == 0.0) continue;
            for (k = col; k < 9; ++k) a[row][k] -= factor * a[col][k];
        }
    }
    for (row = 0; row < 8; ++row) a[row][8] /= a[row][row];
    return 1;
}

static void mean_and_spread(const double *values, const unsigned char *keep, unsigned n, double *mean, double *spread) {
    double sum = 0, squares = 0;
    unsigned i, count = 0;
    for (i = 0; i < n; ++i) if (keep[i]) { sum += values[i]; count++; }
    *mean = count ? sum / count : 0.0;
    for (i = 0; i < n; ++i) if (keep[i]) squares += (values[i] - *mean) * (values[i] - *mean);
    *spread = count ? sqrt(squares / count) : 1.0;
    if (*spread < 1e-9) *spread = 1.0;
}

int xf_apply_homography(const xf_homography *h, double x, double z, double *u, double *v) {
    double xn, zn, w;
    if (!h->valid) return 0;
    xn = (x - h->mx) / h->sx;
    zn = (z - h->mz) / h->sz;
    w = h->h[6] * xn + h->h[7] * zn + 1.0;
    if (!(w > 1e-4)) return 0; /* at or behind the camera plane */
    *u = h->mu + h->su * (h->h[0] * xn + h->h[1] * zn + h->h[2]) / w;
    *v = h->mv + h->sv * (h->h[3] * xn + h->h[4] * zn + h->h[5]) / w;
    return 1;
}

/* One least-squares solve over the kept samples; residual[] is filled for every sample. */
static int fit_once(const double *x, const double *z, const double *u, const double *v, unsigned n, const unsigned char *keep, unsigned used,
                    xf_homography *fit, double *residual) {
    double a[8][9], error = 0;
    unsigned i, r, c;
    memset(fit, 0, sizeof *fit);
    mean_and_spread(x, keep, n, &fit->mx, &fit->sx);
    mean_and_spread(z, keep, n, &fit->mz, &fit->sz);
    mean_and_spread(u, keep, n, &fit->mu, &fit->su);
    mean_and_spread(v, keep, n, &fit->mv, &fit->sv);
    memset(a, 0, sizeof a);
    for (i = 0; i < n; ++i) {
        double xn, zn, un, vn, row1[9], row2[9];
        if (!keep[i]) continue;
        xn = (x[i] - fit->mx) / fit->sx; zn = (z[i] - fit->mz) / fit->sz;
        un = (u[i] - fit->mu) / fit->su; vn = (v[i] - fit->mv) / fit->sv;
        row1[0] = xn; row1[1] = zn; row1[2] = 1; row1[3] = 0; row1[4] = 0; row1[5] = 0; row1[6] = -un * xn; row1[7] = -un * zn; row1[8] = un;
        row2[0] = 0; row2[1] = 0; row2[2] = 0; row2[3] = xn; row2[4] = zn; row2[5] = 1; row2[6] = -vn * xn; row2[7] = -vn * zn; row2[8] = vn;
        for (r = 0; r < 8; ++r)
            for (c = 0; c < 9; ++c) a[r][c] += row1[r] * row1[c] + row2[r] * row2[c];
    }
    if (!solve8(a)) return 0; /* the samples are in a line, or otherwise do not pin a projection down */
    for (r = 0; r < 8; ++r) fit->h[r] = a[r][8];
    fit->valid = 1;
    for (i = 0; i < n; ++i) {
        double pu, pv;
        if (xf_apply_homography(fit, x[i], z[i], &pu, &pv)) residual[i] = hypot(pu - u[i], pv - v[i]);
        else residual[i] = 1e9;
        if (keep[i]) error += residual[i] * residual[i];
    }
    fit->rms = sqrt(error / used);
    fit->used = used;
    return 1;
}

int xf_fit_homography(const double *x, const double *z, const double *u, const double *v, unsigned n, double tolerance, xf_homography *out) {
    static unsigned char keep[XF_MAX];
    static double residual[XF_MAX];
    xf_homography fit;
    unsigned i, round, used;
    memset(out, 0, sizeof *out);
    if (n > XF_MAX) n = XF_MAX;
    memset(keep, 1, n);
    used = n;
    for (round = 0; round < 6; ++round) {
        unsigned remaining;
        if (used < 5) return 0; /* four points define it exactly; one more is needed to know it is right */
        if (!fit_once(x, z, u, v, n, keep, used, &fit, residual)) return 0;
        *out = fit;
        if (fit.rms <= tolerance) break;
        remaining = keep_inliers(keep, residual, n, tolerance);
        if (remaining == used) break;
        used = remaining;
    }
    out->valid = out->rms <= tolerance && out->used >= 5;
    if (out->valid) {
        /* a fit bent by a bad sample throws good ones out with it: take back every sample the final fit agrees with */
        unsigned agreeing = 0;
        for (i = 0; i < n; ++i) { keep[i] = residual[i] <= tolerance; agreeing += keep[i]; }
        if (agreeing > out->used && fit_once(x, z, u, v, n, keep, agreeing, &fit, residual) && fit.rms <= tolerance) *out = fit;
    }
    return out->valid;
}
