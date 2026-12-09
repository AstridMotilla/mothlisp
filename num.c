/* Big integers and floating point for MOTHLISP.

   A big integer is an array of 16-bit limbs held in u32s, so a product
   of two limbs plus carries always fits in 32 bits and nothing here
   needs 64-bit division (which a freestanding 32-bit build lacks).
   The algorithms are the schoolbook ones from Knuth's volume 2.

   Floating point is the x87's: sqrt, sin, cos and friends are single
   instructions, wrapped in inline assembly. */

#include "plat.h"
#include "num.h"

#define B 65536u

static big *mt, *du, *dv, *g1, *g2, *g3, *pt, *s1, *s2, *s3;
static char *digits;

#define NUM_BIGS 10

void num_init(u8 *mem)
{
    big **all[NUM_BIGS] = { &mt, &du, &dv, &g1, &g2, &g3, &pt, &s1, &s2, &s3 };
    u32 i;
    for (i = 0; i < NUM_BIGS; i++) { *all[i] = (big *)mem; mem += sizeof(big); }
    digits = (char *)mem;
}

static void norm(big *r)
{
    while (r->n && !r->d[r->n - 1]) r->n--;
    if (!r->n) r->neg = 0;
}

void big_set(big *r, i32 v)
{
    u32 u = v < 0 ? -(u32)v : (u32)v;
    r->neg = v < 0;
    r->n = 0;
    while (u) { r->d[r->n++] = u & 0xFFFF; u >>= 16; }
}

int big_small(const big *a, i32 *v)
{
    u32 m;
    if (a->n > 2) return 0;
    m = a->n == 0 ? 0 : a->n == 1 ? a->d[0] : a->d[0] | a->d[1] << 16;
    if (a->neg ? m > 0x40000000u : m > 0x3FFFFFFFu) return 0;
    *v = a->neg ? -(i32)m : (i32)m;
    return 1;
}

void big_copy(big *r, const big *a)
{
    u32 i;
    if (r == a) return;
    r->n = a->n;
    r->neg = a->neg;
    for (i = 0; i < a->n; i++) r->d[i] = a->d[i];
}

int big_bits(const big *a)
{
    u32 t;
    int b;
    if (!a->n) return 0;
    for (t = a->d[a->n - 1], b = 0; t; t >>= 1) b++;
    return (int)(a->n - 1) * 16 + b;
}

static int cmp_mag(const big *a, const big *b)
{
    u32 i;
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (i = a->n; i-- > 0;)
        if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}

int big_cmp(const big *a, const big *b)
{
    int c;
    if (a->neg != b->neg) return a->neg ? -1 : 1;
    c = cmp_mag(a, b);
    return a->neg ? -c : c;
}

/* |r| = |a| + |b|; r may be a or b */
static int add_mag(big *r, const big *a, const big *b)
{
    u32 na = a->n, nb = b->n, n = na > nb ? na : nb, i, carry = 0;
    if (n + 1 > BIG_MAX) return -1;
    for (i = 0; i < n; i++) {
        u32 t = (i < na ? a->d[i] : 0) + (i < nb ? b->d[i] : 0) + carry;
        r->d[i] = t & 0xFFFF;
        carry = t >> 16;
    }
    r->n = n;
    if (carry) r->d[r->n++] = carry;
    return 0;
}

/* |r| = |a| - |b|, given |a| >= |b|; r may be a or b */
static void sub_mag(big *r, const big *a, const big *b)
{
    u32 na = a->n, nb = b->n, i;
    i32 borrow = 0;
    for (i = 0; i < na; i++) {
        i32 t = (i32)a->d[i] - (i32)(i < nb ? b->d[i] : 0) - borrow;
        borrow = t < 0;
        r->d[i] = (u32)(t + (borrow ? (i32)B : 0));
    }
    r->n = na;
}

static int add_signed(big *r, const big *a, const big *b, int bneg)
{
    int aneg = a->neg;
    if (aneg == bneg) {
        if (add_mag(r, a, b)) return -1;
        r->neg = aneg;
    } else if (cmp_mag(a, b) >= 0) {
        sub_mag(r, a, b);
        r->neg = aneg;
    } else {
        sub_mag(r, b, a);
        r->neg = bneg;
    }
    norm(r);
    return 0;
}

int big_add(big *r, const big *a, const big *b) { return add_signed(r, a, b, b->neg); }
int big_sub(big *r, const big *a, const big *b) { return add_signed(r, a, b, !b->neg); }

int big_mul(big *r, const big *a, const big *b)
{
    u32 i, j, na = a->n, nb = b->n;
    int neg = a->neg != b->neg;
    if (!na || !nb) { r->n = 0; r->neg = 0; return 0; }
    if (na + nb > BIG_MAX) return -1;
    for (i = 0; i < na + nb; i++) mt->d[i] = 0;
    for (i = 0; i < na; i++) {
        u32 carry = 0, ai = a->d[i];
        if (!ai) continue;
        for (j = 0; j < nb; j++) {
            u32 t = ai * b->d[j] + mt->d[i + j] + carry;
            mt->d[i + j] = t & 0xFFFF;
            carry = t >> 16;
        }
        mt->d[i + nb] = carry;
    }
    mt->n = na + nb;
    mt->neg = neg;
    norm(mt);
    big_copy(r, mt);
    return 0;
}

int big_muladd(big *r, u32 m, u32 add)
{
    u32 i, carry = add;
    for (i = 0; i < r->n; i++) {
        u32 t = r->d[i] * m + carry;
        r->d[i] = t & 0xFFFF;
        carry = t >> 16;
    }
    while (carry) {
        if (r->n >= BIG_MAX) return -1;
        r->d[r->n++] = carry & 0xFFFF;
        carry >>= 16;
    }
    norm(r);
    return 0;
}

/* Truncating division: a = q*b + rem, rem has a's sign. q or rem may be
   0 if not wanted; they may be the same buffers as a or b. */
int big_divmod(big *q, big *rem, const big *a, const big *b)
{
    u32 na = a->n, nb = b->n, i, j, s;
    int qneg = a->neg != b->neg, rneg = a->neg;
    if (!nb) return -2;
    if (cmp_mag(a, b) < 0) {                    /* q = 0, rem = a */
        if (rem) { big_copy(rem, a); }
        if (q) { q->n = 0; q->neg = 0; }
        return 0;
    }
    if (nb == 1) {                              /* short division */
        u32 r = 0, v = b->d[0];
        for (i = 0; i < na; i++) du->d[i] = a->d[i];
        for (i = na; i-- > 0;) {
            u32 t = r << 16 | du->d[i];
            du->d[i] = t / v;
            r = t % v;
        }
        du->n = na; du->neg = qneg; norm(du);
        if (q) big_copy(q, du);
        if (rem) { big_set(rem, (i32)r); rem->neg = r && rneg; }
        return 0;
    }
    /* normalize so the divisor's top limb has its high bit set */
    s = 0;
    while (!(b->d[nb - 1] << s & 0x8000)) s++;
    {
        u32 c = 0;
        for (i = 0; i < nb; i++) { u32 t = b->d[i] << s | c; dv->d[i] = t & 0xFFFF; c = t >> 16; }
        c = 0;
        for (i = 0; i < na; i++) { u32 t = a->d[i] << s | c; du->d[i] = t & 0xFFFF; c = t >> 16; }
        du->d[na] = c;
    }
    for (j = na - nb + 1; j-- > 0;) {
        u32 num = du->d[j + nb] << 16 | du->d[j + nb - 1];
        u32 qh = num / dv->d[nb - 1], rh = num % dv->d[nb - 1], carry = 0;
        i32 borrow = 0, t;
        while (qh >= B || qh * dv->d[nb - 2] > (rh << 16 | du->d[j + nb - 2])) {
            qh--;
            rh += dv->d[nb - 1];
            if (rh >= B) break;
        }
        for (i = 0; i < nb; i++) {
            u32 p = qh * dv->d[i] + carry;
            carry = p >> 16;
            t = (i32)du->d[i + j] - (i32)(p & 0xFFFF) - borrow;
            borrow = t < 0;
            du->d[i + j] = (u32)(t + (borrow ? (i32)B : 0));
        }
        t = (i32)du->d[j + nb] - (i32)carry - borrow;
        if (t < 0) {                            /* qh was one too big: add back */
            u32 c = 0;
            du->d[j + nb] = (u32)(t + (i32)B);
            qh--;
            for (i = 0; i < nb; i++) {
                u32 u = du->d[i + j] + dv->d[i] + c;
                du->d[i + j] = u & 0xFFFF;
                c = u >> 16;
            }
            du->d[j + nb] = (du->d[j + nb] + c) & 0xFFFF;
        } else du->d[j + nb] = (u32)t;
        mt->d[j] = qh;                          /* mt holds the quotient */
    }
    if (q) {
        for (i = 0; i <= na - nb; i++) q->d[i] = mt->d[i];
        q->n = na - nb + 1; q->neg = qneg; norm(q);
    }
    if (rem) {
        u32 c = 0;
        for (i = nb; i-- > 0;) {
            u32 t = du->d[i];
            rem->d[i] = (t >> s | c) & 0xFFFF;
            c = t << (16 - s) & 0xFFFF;
        }
        rem->n = nb; rem->neg = rneg; norm(rem);
    }
    return 0;
}

void big_gcd(big *r, const big *a, const big *b)
{
    big *x = g1, *y = g2, *t = g3, *tmp;
    big_copy(x, a); x->neg = 0;
    big_copy(y, b); y->neg = 0;
    while (y->n) {
        big_divmod(0, t, x, y);
        tmp = x; x = y; y = t; t = tmp;
    }
    big_copy(r, x);
}

/* integer square root, rounded down; a >= 0 */
void big_isqrt(big *r, const big *a)
{
    big *x = s1, *y = s2, *q = s3, *tmp;
    int k = (big_bits(a) + 1) / 2 + 1;
    u32 i;
    if (!a->n) { r->n = 0; r->neg = 0; return; }
    x->n = (u32)k / 16 + 1; x->neg = 0;          /* x = 2^k >= sqrt(a) */
    for (i = 0; i < x->n; i++) x->d[i] = 0;
    x->d[k / 16] = 1u << (k % 16);
    for (;;) {
        u32 c = 0;
        big_divmod(q, 0, a, x);                 /* y = (x + a/x) / 2 */
        add_mag(y, x, q);
        y->neg = 0;
        for (i = y->n; i-- > 0;) { u32 t = y->d[i]; y->d[i] = (t >> 1) | c; c = (t & 1) << 15; }
        norm(y);
        if (cmp_mag(y, x) >= 0) break;
        tmp = x; x = y; y = tmp;
    }
    big_copy(r, x);
}

u32 big_print(const big *a, char *out, u32 max)
{
    u32 n = 0, i, len = 0, groups = 0;
    big *t = pt;
    big_copy(t, a);
    /* peel off groups of four decimal digits, least significant first */
    while (t->n) {
        u32 r = 0;
        for (i = t->n; i-- > 0;) {
            u32 x = r << 16 | t->d[i];
            t->d[i] = x / 10000;
            r = x % 10000;
        }
        while (t->n && !t->d[t->n - 1]) t->n--;
        for (i = 0; i < 4; i++) { digits[n++] = '0' + r % 10; r /= 10; }
        groups++;
    }
    while (n > 1 && digits[n - 1] == '0') n--;
    if (!n) digits[n++] = '0';
    if (a->neg && len < max) out[len++] = '-';
    while (n && len < max) out[len++] = digits[--n];
    (void)groups;
    return len;
}

/* ---------- floating point ---------- */

double f_ldexp(double x, int e)
{
    double r, ee = e;
    __asm__("fscale" : "=t"(r) : "0"(x), "u"(ee));
    return r;
}

double big_double(const big *a)
{
    double m = 0;
    u32 i, top = a->n > 4 ? a->n - 4 : 0;
    for (i = a->n; i-- > top;) m = m * 65536.0 + a->d[i];
    m = f_ldexp(m, (int)top * 16);
    return a->neg ? -m : m;
}

/* the top bits of a as a mantissa, and the power of two it's scaled by */
double big_mant(const big *a, int *e)
{
    double m = 0;
    u32 i, top = a->n > 4 ? a->n - 4 : 0;
    for (i = a->n; i-- > top;) m = m * 65536.0 + a->d[i];
    *e = (int)top * 16;
    return a->neg ? -m : m;
}

int big_from_double(big *r, double x)
{
    int neg = x < 0;
    if (f_isnan(x) || f_isinf(x)) return -1;
    x = f_floor(neg ? -x : x);
    r->n = 0;
    while (x >= 1) {
        double q = f_floor(x / 65536.0);
        if (r->n >= BIG_MAX) return -1;
        r->d[r->n++] = (u32)(i32)(x - q * 65536.0);
        x = q;
    }
    r->neg = neg && r->n;
    return 0;
}

double f_sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
double f_sin(double x)  { double r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
double f_cos(double x)  { double r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
double f_tan(double x)  { double r; __asm__("fptan\n\tfstp %%st(0)" : "=t"(r) : "0"(x)); return r; }

double f_atan2(double y, double x)
{
    double r;
    __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

double f_log(double x)
{
    double r;
    __asm__("fldln2\n\tfxch %%st(1)\n\tfyl2x" : "=t"(r) : "0"(x));
    return r;
}


double f_exp(double x)
{
    double r;
    if (x > 710) return x * 1e308 * 1e308;      /* infinity */
    if (x < -746) return 0;
    /* 2^(x log2 e), all in the FPU's 80-bit registers: split the power
       into a whole part n and a fraction f, then 2^f * 2^n */
    __asm__("fldl2e\n\t"
            "fmulp\n\t"                 /* t */
            "fld %%st(0)\n\t"
            "frndint\n\t"               /* n, t */
            "fxch %%st(1)\n\t"          /* t, n */
            "fsub %%st(1), %%st\n\t"    /* f, n */
            "f2xm1\n\t"
            "fld1\n\t"
            "faddp\n\t"                 /* 2^f, n */
            "fscale\n\t"
            "fstp %%st(1)"
            : "=t"(r) : "0"(x));
    return r;
}

double f_floor(double x)
{
    double r;
    u16 cw, down;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    down = (cw & ~0x0C00) | 0x0400;
    __asm__ volatile("fldcw %2\n\tfrndint\n\tfldcw %3"
                     : "=t"(r) : "0"(x), "m"(down), "m"(cw));
    return r;
}

static const double tens[9] = { 1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256 };

double f_pow10(int e)
{
    double r = 1;
    int i, neg = e < 0;
    if (neg) e = -e;
    for (i = 0; i < 9 && e; i++, e >>= 1)
        if (e & 1) r = neg ? r / tens[i] : r * tens[i];
    if (e) r = neg ? 0 : r * 1e308 * 10;
    return r;
}

/* Printing and reading work in the FPU's 80-bit long double, so the
   scaling by powers of ten doesn't round twice. */
typedef long double ld;
static const ld ltens[9] = { 1e1L, 1e2L, 1e4L, 1e8L, 1e16L, 1e32L, 1e64L, 1e128L, 1e256L };

static ld lpow10(int e)                         /* e >= 0 */
{
    ld r = 1;
    int i;
    for (i = 0; i < 9 && e; i++, e >>= 1)
        if (e & 1) r *= ltens[i];
    return r;
}

static ld lrint_(ld x) { ld r; __asm__("frndint" : "=t"(r) : "0"(x)); return r; }

static void halves(double x, u32 *lo, u32 *hi)
{
    u32 w[2];
    __builtin_memcpy(w, &x, 8);
    *lo = w[0]; *hi = w[1];
}

int f_isnan(double x) { return x != x; }
int f_isinf(double x)
{
    u32 lo, hi;
    halves(x, &lo, &hi);
    return (hi & 0x7FFFFFFF) == 0x7FF00000 && !lo;
}

/* sign, 53-bit mantissa and exponent: x = m * 2^e */
void f_split(double x, u32 *mhi, u32 *mlo, int *e)
{
    u32 lo, hi, ex;
    halves(x, &lo, &hi);
    ex = hi >> 20 & 0x7FF;
    *mlo = lo;
    *mhi = hi & 0xFFFFF;
    if (ex) *mhi |= 0x100000;
    else ex = 1;                                /* subnormal */
    *e = (int)ex - 1075;
}

static u32 put_digits(char *o, u32 v, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--) { o[i] = '0' + v % 10; v /= 10; }
    return (u32)n;
}

u32 f_print(double x, char *out)
{
    char d[16];
    u32 len = 0, nd, i;
    int e;
    double a;
    ld m, v;
    i32 hi, lo;
    if (f_isnan(x)) { for (i = 0; i < 3; i++) out[i] = "NAN"[i]; return 3; }
    if (x < 0) { out[len++] = '-'; a = -x; } else a = x;
    if (f_isinf(a)) { for (i = 0; i < 3; i++) out[len++] = "INF"[i]; return len; }
    if (a == 0) { out[len++] = '0'; out[len++] = '.'; out[len++] = '0'; return len; }
    e = (int)f_floor(f_log(a) / 2.302585092994046);
    m = e >= 0 ? (ld)a / lpow10(e) : (ld)a * lpow10(-e);
    if (m >= 10) { m /= 10; e++; }
    if (m < 1) { m *= 10; e--; }
    v = lrint_(m * 1e14L);
    if (v >= 1e15L) { v = lrint_(v / 10); e++; }
    hi = (i32)(v / 1e8L);
    lo = (i32)(v - (ld)hi * 1e8L);
    if (lo < 0) { hi--; lo += 100000000; }
    if (lo >= 100000000) { hi++; lo -= 100000000; }
    put_digits(d, (u32)hi, 7);
    put_digits(d + 7, (u32)lo, 8);
    for (nd = 15; nd > 1 && d[nd - 1] == '0'; nd--) ;
    if (e >= -5 && e < 15) {
        if (e >= 0) {
            for (i = 0; i <= (u32)e; i++) out[len++] = i < nd ? d[i] : '0';
            out[len++] = '.';
            if ((u32)e + 1 >= nd) out[len++] = '0';
            for (i = (u32)e + 1; i < nd; i++) out[len++] = d[i];
        } else {
            out[len++] = '0'; out[len++] = '.';
            for (i = 0; i < (u32)(-e - 1); i++) out[len++] = '0';
            for (i = 0; i < nd; i++) out[len++] = d[i];
        }
    } else {
        out[len++] = d[0];
        out[len++] = '.';
        if (nd == 1) out[len++] = '0';
        for (i = 1; i < nd; i++) out[len++] = d[i];
        out[len++] = 'e';
        if (e < 0) { out[len++] = '-'; e = -e; }
        len += put_digits(out + len, (u32)e, e >= 100 ? 3 : e >= 10 ? 2 : 1);
    }
    return len;
}

/* [+-] digits [. digits] [e [+-] digits], with a point or an exponent */
int f_parse(const char *s, u32 n, double *v)
{
    u32 i = 0;
    int neg = 0, exp = 0, any = 0, point = 0, sig = 0, eneg = 0, ev = 0;
    ld m = 0;
    if (i < n && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
    for (; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            any = 1;
            if (sig < 19) { m = m * 10 + (s[i] - '0'); if (m) sig++; if (point) exp--; }
            else if (!point) exp++;
        } else if (s[i] == '.' && !point) point = 1;
        else break;
    }
    if (!any) return 0;
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        int edig = 0;
        i++;
        if (i < n && (s[i] == '+' || s[i] == '-')) eneg = s[i++] == '-';
        for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, edig++)
            if (ev < 10000) ev = ev * 10 + (s[i] - '0');
        if (!edig) return 0;
        point = 1;
        exp += eneg ? -ev : ev;
    }
    if (i != n || !point) return 0;
    if (exp > 400) exp = 400;
    if (exp < -400) exp = -400;
    m = exp >= 0 ? m * lpow10(exp) : m / lpow10(-exp);
    *v = (double)(neg ? -m : m);
    return 1;
}
