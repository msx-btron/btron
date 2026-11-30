/*
 * Complex sampler for the Notebook base library.
 * Heads match the Mathematica names in assets/math/lib.
 * Zeta is the alternating (eta) series used by edu/math-engine.js.
 * Gamma is the Lanczos approximation from the same file.
 */
#include "notebook_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static NbCx cx(double re, double im) {
    NbCx z; z.re = re; z.im = im; return z;
}
static NbCx cx_add(NbCx a, NbCx b) { return cx(a.re + b.re, a.im + b.im); }
static NbCx cx_sub(NbCx a, NbCx b) { return cx(a.re - b.re, a.im - b.im); }
static NbCx cx_mul(NbCx a, NbCx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static NbCx cx_div(NbCx a, NbCx b) {
    double d = b.re * b.re + b.im * b.im;
    if (d < 1e-18) return cx(1e6, 0);
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static NbCx cx_exp(NbCx z) {
    double m = exp(z.re > 40 ? 40 : (z.re < -40 ? -40 : z.re));
    return cx(m * cos(z.im), m * sin(z.im));
}
static NbCx cx_log(NbCx z) {
    return cx(log(hypot(z.re, z.im) + 1e-18), atan2(z.im, z.re));
}
static NbCx cx_sqrt(NbCx z) {
    double r = sqrt(hypot(z.re, z.im));
    double a = atan2(z.im, z.re) * 0.5;
    return cx(r * cos(a), r * sin(a));
}
static NbCx cx_sin(NbCx z) {
    return cx(sin(z.re) * cosh(z.im), cos(z.re) * sinh(z.im));
}
static NbCx cx_cos(NbCx z) {
    return cx(cos(z.re) * cosh(z.im), -sin(z.re) * sinh(z.im));
}
static NbCx cx_sinh(NbCx z) { return cx_mul(cx_sub(cx_exp(z), cx_exp(cx(-z.re, -z.im))), cx(0.5, 0)); }
static NbCx cx_cosh(NbCx z) { return cx_mul(cx_add(cx_exp(z), cx_exp(cx(-z.re, -z.im))), cx(0.5, 0)); }

static int cx_real_int(NbCx z, int *n) {
    double r;
    if (fabs(z.im) > 1e-8) return 0;
    r = round(z.re);
    if (fabs(z.re - r) > 1e-6 || r < -20 || r > 40) return 0;
    *n = (int)r;
    return 1;
}

static double wrap_pi(double a) {
    while (a > 3.141592653589793) a -= 6.283185307179586;
    while (a < -3.141592653589793) a += 6.283185307179586;
    return a;
}

static NbCx cx_log_gamma(NbCx z) {
    static const double p[8] = {
        676.5203681218851, -1259.1392167224028, 771.32342877765313,
        -176.61502916214059, 12.507343278686905, -0.13857109526572012,
        9.9843695780195716e-6, 1.5056327351493116e-7
    };
    if (z.re < 0.5) {
        NbCx s = cx_sin(cx(3.141592653589793 * z.re, 3.141592653589793 * z.im));
        NbCx ls = cx_log(s);
        NbCx lg1 = cx_log_gamma(cx(1 - z.re, -z.im));
        return cx(log(3.141592653589793) - ls.re - lg1.re, wrap_pi(-ls.im - lg1.im));
    }
    {
        NbCx zm = cx(z.re - 1, z.im);
        NbCx x = cx(0.99999999999980993, 0);
        int i;
        for (i = 0; i < 8; i++) {
            x = cx_add(x, cx_div(cx(p[i], 0), cx(zm.re + (double)i + 1, zm.im)));
        }
        {
            double tr = zm.re + 7.5, ti = zm.im;
            double rt = hypot(tr, ti), at = atan2(ti, tr), lnr = log(rt + 1e-18);
            double rx = hypot(x.re, x.im), ax = atan2(x.im, x.re);
            return cx(0.5 * log(6.283185307179586) + (zm.re + 0.5) * lnr - zm.im * at - tr
                      + log(rx > 1e-300 ? rx : 1e-300),
                      wrap_pi((zm.re + 0.5) * at + zm.im * lnr - ti + ax));
        }
    }
}

static NbCx cx_gamma(NbCx z) {
    NbCx lg = cx_log_gamma(z);
    double m = exp(lg.re > 40 ? 40 : (lg.re < -40 ? -40 : lg.re));
    return cx(m * cos(lg.im), m * sin(lg.im));
}

static NbCx cx_pow(NbCx a, NbCx b) {
    NbCx lg;
    if (fabs(a.re) < 1e-18 && fabs(a.im) < 1e-18) return cx(0, 0);
    lg = cx_log(a);
    return cx_exp(cx_mul(b, lg));
}

static NbCx cx_zeta_raw(NbCx s) {
    static const int binom[13] = { 1, 12, 66, 220, 495, 792, 924, 792, 495, 220, 66, 12, 1 };
    const int N = 22;
    double re = 0, im = 0, tRe = 0, tIm = 0;
    int n, k;
    NbCx two, den, num;
    for (n = 1; n <= N; n++) {
        double lr = log((double)n);
        double m = exp(-s.re * lr);
        double ang = -s.im * lr;
        double sgn = (n & 1) ? 1.0 : -1.0;
        re += sgn * m * cos(ang);
        im += sgn * m * sin(ang);
    }
    for (k = 0; k <= 12; k++) {
        int ck = 0, j;
        double lr, m, ang, sgn;
        for (j = k; j <= 12; j++) ck += binom[j];
        n = N + 1 + k;
        lr = log((double)n);
        m = exp(-s.re * lr);
        ang = -s.im * lr;
        sgn = (n & 1) ? 1.0 : -1.0;
        tRe += sgn * (double)ck * (1.0 / 4096.0) * m * cos(ang);
        tIm += sgn * (double)ck * (1.0 / 4096.0) * m * sin(ang);
    }
    two = cx_pow(cx(2, 0), cx(1 - s.re, -s.im));
    den = cx(1 - two.re, -two.im);
    num = cx(re + tRe, im + tIm);
    return cx_div(num, den);
}

static NbCx cx_zeta(NbCx s) {
    NbCx two = cx_pow(cx(2, 0), cx(1 - s.re, -s.im));
    NbCx den = cx(1 - two.re, -two.im);
    if (hypot(den.re, den.im) < 0.08 && fabs(s.im) > 1.0) {
        NbCx a = cx_zeta_raw(cx(s.re + 0.05, s.im));
        NbCx b = cx_zeta_raw(cx(s.re - 0.05, s.im));
        return cx(0.5 * (a.re + b.re), 0.5 * (a.im + b.im));
    }
    return cx_zeta_raw(s);
}

static NbCx cx_erf(NbCx z) {
    NbCx sum = cx(0, 0), term = z;
    int n;
    for (n = 0; n < 28; n++) {
        NbCx next;
        sum = cx_add(sum, cx_div(term, cx((double)(2 * n + 1), 0)));
        next = cx_mul(term, cx_mul(z, z));
        term = cx(-next.re / (double)(n + 1), -next.im / (double)(n + 1));
        if (hypot(term.re, term.im) > 1e8) break;
    }
    sum = cx_mul(sum, cx(1.1283791670955126, 0));
    if (hypot(sum.re, sum.im) > 20) {
        double m = 20 / hypot(sum.re, sum.im);
        sum.re *= m; sum.im *= m;
    }
    return sum;
}

static NbCx cx_bessel_j(int n, NbCx z) {
    NbCx sum, term, z2;
    int k;
    if (n < 0) n = -n;
    if (n > 8) n = 8;
    term = cx(1, 0);
    for (k = 0; k < n; k++) term = cx_mul(term, cx_div(z, cx(2.0 * (double)(k + 1), 0)));
    /* term started as (z/2)^n / n! ; the loop divided by 1..n which is n!. */
    sum = cx(0, 0);
    z2 = cx_mul(z, z);
    z2.re *= -0.25; z2.im *= -0.25;
    for (k = 0; k < 24; k++) {
        NbCx next;
        double d;
        sum = cx_add(sum, term);
        next = cx_mul(term, z2);
        d = (double)(k + 1) * (double)(k + 1 + n);
        term.re = next.re / d;
        term.im = next.im / d;
    }
    return sum;
}

static NbCx cx_airy(NbCx z) {
    /* Power series. Accurate near the origin, clamped when it runs away. */
    static const double c1 = 0.3550280538878172;
    static const double c2 = 0.2588194037928068;
    NbCx f = cx(1, 0), g = z, zp = cx(1, 0);
    double kf = 1, kg = 1;
    int n;
    for (n = 1; n <= 18; n++) {
        zp = cx_mul(zp, z);
        if (n % 3 != 2) {
            if ((n % 3) == 0) {
                kf *= (double)n;
                f = cx_add(f, cx_div(zp, cx(kf, 0)));
            } else {
                kg *= (double)n;
                g = cx_add(g, cx_div(zp, cx(kg, 0)));
            }
        }
    }
    {
        NbCx r = cx_sub(cx_mul(cx(c1, 0), f), cx_mul(cx(c2, 0), g));
        double m = hypot(r.re, r.im);
        if (m > 30) { r.re *= 30 / m; r.im *= 30 / m; }
        return r;
    }
}

static NbCx cx_e1(NbCx z) {
    /* E1(z) = -gamma - log z - sum_{n>=1} (-z)^n / (n * n!) */
    NbCx sum = cx(0, 0), term = cx(-1, 0);
    int n;
    for (n = 1; n <= 24; n++) {
        term = cx_mul(term, cx_div(z, cx((double)n, 0)));
        term.re = -term.re; term.im = -term.im;
        sum = cx_add(sum, cx_div(term, cx((double)n, 0)));
    }
    return cx_sub(cx_sub(cx(-0.5772156649015329, 0), cx_log(z)), sum);
}

static double si_real(double x) {
    double sum = 0, term = x;
    int k;
    if (x < 0) return -si_real(-x);
    for (k = 0; k < 20; k++) {
        sum += term / (double)(2 * k + 1);
        term *= -x * x / (double)((2 * k + 2) * (2 * k + 3));
    }
    return sum;
}

static double ellip_k(double k) {
    double a = 1, b, kk = k;
    int i;
    if (kk < 0) kk = 0;
    if (kk > 0.999) kk = 0.999;
    b = sqrt(1 - kk * kk);
    for (i = 0; i < 12; i++) {
        double na = 0.5 * (a + b);
        b = sqrt(a * b);
        a = na;
    }
    return 1.5707963267948966 / a;
}

static double ellip_f(double phi, double k) {
    const int n = 16;
    double kk = k * k, s = 0;
    int i;
    for (i = 0; i <= n; i++) {
        double th = phi * (double)i / (double)n;
        double w = (i == 0 || i == n) ? 0.5 : 1.0;
        double d = 1 - kk * sin(th) * sin(th);
        if (d < 1e-8) d = 1e-8;
        s += w / sqrt(d);
    }
    return s * phi / (double)n;
}

static double jacobi_sn(double u, double k) {
    double phi = u;
    int i;
    if (k < 0) k = 0;
    if (k > 0.98) k = 0.98;
    for (i = 0; i < 6; i++) {
        double f = ellip_f(phi, k);
        double d = 1.0 / sqrt(fmax(1e-8, 1 - k * k * sin(phi) * sin(phi)));
        phi -= (f - u) / d;
    }
    return sin(phi);
}

static NbCx cx_chebyshev(int n, NbCx z) {
    NbCx inside = cx_sqrt(cx_sub(cx_mul(z, z), cx(1, 0)));
    NbCx lg = cx_log(cx_add(z, inside));
    lg.re *= n; lg.im *= n;
    return cx_cos(lg);
}

static double legendre_p(int n, double x) {
    double p0 = 1, p1 = x, p;
    int k;
    if (n <= 0) return 1;
    if (n == 1) return x;
    for (k = 1; k < n; k++) {
        p = ((2.0 * k + 1) * x * p1 - (double)k * p0) / (double)(k + 1);
        p0 = p1; p1 = p;
    }
    return p1;
}

static double hermite_h(int n, double x) {
    double h0 = 1, h1 = 2 * x, h;
    int k;
    if (n <= 0) return 1;
    if (n == 1) return 2 * x;
    for (k = 1; k < n; k++) {
        h = 2 * x * h1 - 2 * (double)k * h0;
        h0 = h1; h1 = h;
    }
    return h1;
}

static double laguerre_l(int n, double x) {
    double l0 = 1, l1 = 1 - x, l;
    int k;
    if (n <= 0) return 1;
    if (n == 1) return 1 - x;
    for (k = 1; k < n; k++) {
        l = ((2.0 * k + 1 - x) * l1 - (double)k * l0) / (double)(k + 1);
        l0 = l1; l1 = l;
    }
    return l1;
}

static NbCx cx_m(NbCx a, NbCx c, NbCx z) {
    NbCx sum = cx(1, 0), term = cx(1, 0);
    int k;
    if (fabs(c.re) < 1e-8 && fabs(c.im) < 1e-8) return cx(0, 0);
    for (k = 0; k < 20; k++) {
        NbCx step = cx_div(cx_mul(cx_add(a, cx((double)k, 0)), z),
                           cx_mul(cx_add(c, cx((double)k, 0)), cx((double)(k + 1), 0)));
        term = cx_mul(term, step);
        sum = cx_add(sum, term);
        if (hypot(term.re, term.im) > 1e6) break;
    }
    return sum;
}

/* ── parser ─────────────────────────────────────────────────────── */

typedef struct NbPs {
    const char *s;
    double x, y;
    char *err;
    int err_n;
    int fail;
} NbPs;

static void nb_fail(NbPs *p, const char *m) {
    if (!p->fail && p->err && p->err_n > 0) {
        snprintf(p->err, (size_t)p->err_n, "%s", m);
    }
    p->fail = 1;
}

static void skip(NbPs *p) { while (*p->s == ' ' || *p->s == '\t') p->s++; }

static NbCx parse_add(NbPs *p, int prec);

static int ident(NbPs *p, char *buf, int n) {
    int i = 0;
    skip(p);
    if (!((*p->s >= 'A' && *p->s <= 'Z') || (*p->s >= 'a' && *p->s <= 'z'))) return 0;
    while ((*p->s >= 'A' && *p->s <= 'Z') || (*p->s >= 'a' && *p->s <= 'z') ||
           (*p->s >= '0' && *p->s <= '9')) {
        if (i < n - 1) buf[i++] = *p->s;
        p->s++;
    }
    buf[i] = 0;
    return 1;
}

static NbCx call_fn(NbPs *p, const char *name, NbCx *a, int argc) {
    int n = 0;
    if (strcmp(name, "Plus") == 0 || strcmp(name, "Times") == 0) {
        NbCx r = (strcmp(name, "Plus") == 0) ? cx(0, 0) : cx(1, 0);
        int i;
        for (i = 0; i < argc; i++) {
            r = (name[0] == 'P') ? cx_add(r, a[i]) : cx_mul(r, a[i]);
        }
        return r;
    }
    if (strcmp(name, "Subtract") == 0 && argc == 2) return cx_sub(a[0], a[1]);
    if (strcmp(name, "Divide") == 0 && argc == 2) return cx_div(a[0], a[1]);
    if (strcmp(name, "Power") == 0 && argc == 2) return cx_pow(a[0], a[1]);
    if (strcmp(name, "Sin") == 0 && argc == 1) return cx_sin(a[0]);
    if (strcmp(name, "Cos") == 0 && argc == 1) return cx_cos(a[0]);
    if (strcmp(name, "Tan") == 0 && argc == 1) return cx_div(cx_sin(a[0]), cx_cos(a[0]));
    if (strcmp(name, "Sec") == 0 && argc == 1) return cx_div(cx(1, 0), cx_cos(a[0]));
    if (strcmp(name, "Sinh") == 0 && argc == 1) return cx_sinh(a[0]);
    if (strcmp(name, "Cosh") == 0 && argc == 1) return cx_cosh(a[0]);
    if (strcmp(name, "Tanh") == 0 && argc == 1) return cx_div(cx_sinh(a[0]), cx_cosh(a[0]));
    if (strcmp(name, "Sech") == 0 && argc == 1) return cx_div(cx(1, 0), cx_cosh(a[0]));
    if (strcmp(name, "Coth") == 0 && argc == 1) return cx_div(cx_cosh(a[0]), cx_sinh(a[0]));
    if (strcmp(name, "Exp") == 0 && argc == 1) return cx_exp(a[0]);
    if (strcmp(name, "Log") == 0 && argc == 1) return cx_log(a[0]);
    if (strcmp(name, "Sqrt") == 0 && argc == 1) return cx_sqrt(a[0]);
    if (strcmp(name, "Abs") == 0 && argc == 1) return cx(hypot(a[0].re, a[0].im), 0);
    if (strcmp(name, "Re") == 0 && argc == 1) return cx(a[0].re, 0);
    if (strcmp(name, "Im") == 0 && argc == 1) return cx(a[0].im, 0);
    if (strcmp(name, "Arg") == 0 && argc == 1) return cx(atan2(a[0].im, a[0].re), 0);
    if (strcmp(name, "ArcTan") == 0 && argc == 1) return cx(atan(a[0].re), 0);
    if (strcmp(name, "ArcSin") == 0 && argc == 1) return cx(asin(a[0].re > 1 ? 1 : (a[0].re < -1 ? -1 : a[0].re)), 0);
    if (strcmp(name, "ArcCos") == 0 && argc == 1) return cx(acos(a[0].re > 1 ? 1 : (a[0].re < -1 ? -1 : a[0].re)), 0);
    if (strcmp(name, "Gamma") == 0 && argc == 1) return cx_gamma(a[0]);
    if (strcmp(name, "Zeta") == 0 && argc == 1) return cx_zeta(a[0]);
    if (strcmp(name, "Erf") == 0 && argc == 1) return cx_erf(a[0]);
    if (strcmp(name, "ExpIntegralE") == 0 && argc == 1) return cx_e1(a[0]);
    if (strcmp(name, "SinIntegral") == 0 && argc == 1) return cx(si_real(a[0].re), 0);
    if (strcmp(name, "BesselJ") == 0 && argc == 2 && cx_real_int(a[0], &n)) return cx_bessel_j(n, a[1]);
    if (strcmp(name, "AiryAi") == 0 && argc == 1) return cx_airy(a[0]);
    if (strcmp(name, "EllipticK") == 0 && argc == 1) return cx(ellip_k(a[0].re), 0);
    if (strcmp(name, "EllipticF") == 0 && argc == 2) return cx(ellip_f(a[0].re, a[1].re), 0);
    if (strcmp(name, "JacobiSN") == 0 && argc == 2) return cx(jacobi_sn(a[0].re, a[1].re), 0);
    if (strcmp(name, "ChebyshevT") == 0 && argc == 2 && cx_real_int(a[0], &n)) return cx_chebyshev(n, a[1]);
    if (strcmp(name, "LegendreP") == 0 && argc == 2 && cx_real_int(a[0], &n)) return cx(legendre_p(n, a[1].re), 0);
    if (strcmp(name, "HermiteH") == 0 && argc == 2 && cx_real_int(a[0], &n)) return cx(hermite_h(n, a[1].re), 0);
    if (strcmp(name, "LaguerreL") == 0 && argc == 2 && cx_real_int(a[0], &n)) return cx(laguerre_l(n, a[1].re), 0);
    if (strcmp(name, "Hypergeometric1F1") == 0 && argc == 3) return cx_m(a[0], a[1], a[2]);
    nb_fail(p, "unknown head");
    return cx(0, 0);
}

static NbCx parse_primary(NbPs *p) {
    char name[40];
    skip(p);
    if (p->fail) return cx(0, 0);
    if (*p->s == '(') {
        NbCx v;
        p->s++;
        v = parse_add(p, 0);
        skip(p);
        if (*p->s == ')') p->s++;
        else nb_fail(p, "missing )");
        return v;
    }
    if ((*p->s >= '0' && *p->s <= '9') || (*p->s == '.' && p->s[1] >= '0' && p->s[1] <= '9')) {
        char *end = 0;
        double v = strtod(p->s, &end);
        if (end == p->s) { nb_fail(p, "bad number"); return cx(0, 0); }
        p->s = end;
        return cx(v, 0);
    }
    if (!ident(p, name, (int)sizeof name)) { nb_fail(p, "expected value"); return cx(0, 0); }
    if (strcmp(name, "x") == 0) return cx(p->x, 0);
    if (strcmp(name, "y") == 0) return cx(p->y, 0);
    if (strcmp(name, "I") == 0) return cx(0, 1);
    if (strcmp(name, "Pi") == 0) return cx(3.141592653589793, 0);
    if (strcmp(name, "E") == 0) return cx(2.718281828459045, 0);
    skip(p);
    if (*p->s == '[') {
        NbCx args[4];
        int argc = 0;
        p->s++;
        skip(p);
        if (*p->s != ']') {
            for (;;) {
                if (argc < 4) args[argc] = parse_add(p, 0);
                else (void)parse_add(p, 0);
                argc++;
                skip(p);
                if (*p->s == ',') { p->s++; continue; }
                break;
            }
        }
        if (*p->s == ']') p->s++;
        else nb_fail(p, "missing ]");
        if (argc > 4) argc = 4;
        return call_fn(p, name, args, argc);
    }
    nb_fail(p, "unknown name");
    return cx(0, 0);
}

static NbCx parse_unary(NbPs *p) {
    skip(p);
    if (*p->s == '+') { p->s++; return parse_unary(p); }
    if (*p->s == '-') {
        NbCx v;
        p->s++;
        v = parse_unary(p);
        return cx(-v.re, -v.im);
    }
    return parse_primary(p);
}

static NbCx parse_add(NbPs *p, int prec) {
    NbCx left = parse_unary(p);
    for (;;) {
        int op, pprec, right_assoc = 0;
        skip(p);
        if (*p->s == '+') { op = 1; pprec = 1; }
        else if (*p->s == '-') { op = 2; pprec = 1; }
        else if (*p->s == '*') { op = 3; pprec = 2; }
        else if (*p->s == '/') { op = 4; pprec = 2; }
        else if (*p->s == '^') { op = 5; pprec = 3; right_assoc = 1; }
        else break;
        if (pprec < prec) break;
        p->s++;
        {
            NbCx right = parse_add(p, pprec + (right_assoc ? 0 : 1));
            if (op == 1) left = cx_add(left, right);
            else if (op == 2) left = cx_sub(left, right);
            else if (op == 3) left = cx_mul(left, right);
            else if (op == 4) left = cx_div(left, right);
            else left = cx_pow(left, right);
        }
    }
    return left;
}

int nb_cx_eval(const char *expr, double x, double y, NbCx *out, char *err, int err_n) {
    NbPs p;
    NbCx v;
    if (!expr || !out) return -1;
    p.s = expr;
    p.x = x;
    p.y = y;
    p.err = err;
    p.err_n = err_n;
    p.fail = 0;
    if (err && err_n > 0) err[0] = 0;
    v = parse_add(&p, 0);
    skip(&p);
    if (p.fail) return -1;
    if (*p.s != 0) { nb_fail(&p, "trailing input"); return -1; }
    *out = v;
    return 0;
}

double nb_cx_height(NbCx v) {
    double h;
    if (fabs(v.im) < 1e-7 * (1.0 + fabs(v.re))) h = v.re;
    else h = hypot(v.re, v.im);
    if (h > 6) h = copysign(log(1 + fabs(h)) + 2.0, h);
    if (h < -6) h = -6;
    return h;
}
