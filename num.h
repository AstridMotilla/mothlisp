/* num.c: big integers as arrays of 16-bit limbs, and the floating-point
   helpers (the x87 does the work). No Lisp objects here: lisp.c converts. */

#define BIG_MAX 4100            /* limbs: about 19,700 decimal digits */

typedef struct {
    u32 n;                      /* limbs in use; 0 means zero */
    int neg;
    u32 d[BIG_MAX];             /* little-endian, each < 65536 */
} big;

void big_set(big *r, i32 v);
int  big_small(const big *a, i32 *v);          /* fits in a fixnum? */
void big_copy(big *r, const big *a);
int  big_cmp(const big *a, const big *b);      /* -1, 0, 1 */
int  big_add(big *r, const big *a, const big *b);   /* 0, or -1 if too big */
int  big_sub(big *r, const big *a, const big *b);
int  big_mul(big *r, const big *a, const big *b);
int  big_divmod(big *q, big *rem, const big *a, const big *b);  /* truncates */
void big_gcd(big *r, const big *a, const big *b);
int  big_muladd(big *r, u32 m, u32 add);       /* r = r*m + add, m and add < 65536 */
u32  big_print(const big *a, char *out, u32 max);   /* decimal; returns length */
double big_double(const big *a);
int  big_from_double(big *r, double x);        /* integer part */
int  big_bits(const big *a);

/* floating point */
double f_sqrt(double x);
double f_sin(double x);
double f_cos(double x);
double f_tan(double x);
double f_atan2(double y, double x);
double f_exp(double x);
double f_log(double x);
double f_floor(double x);
double f_pow10(int e);
int    f_isnan(double x);
int    f_isinf(double x);
u32    f_print(double x, char *out);           /* 15 significant digits */
int    f_parse(const char *s, u32 n, double *v);   /* 1 if s is a decimal */

#define NUM_MEMORY (10 * sizeof(big) + 24 * 1024)
void   num_init(u8 *mem);                      /* NUM_MEMORY bytes */
void   big_isqrt(big *r, const big *a);        /* a >= 0 */
double big_mant(const big *a, int *e);         /* a = about mant * 2^e */
double f_ldexp(double x, int e);
void   f_split(double x, u32 *mhi, u32 *mlo, int *e);   /* |x| = m * 2^e */
