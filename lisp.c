/* lisp.c: the MOTHLISP interpreter. Platform independent; see pc.c
   (bare metal, BIOS) and host.c (Linux, for testing).

   Objects are 32-bit words:
     ...xxxx1   fixnum (31-bit signed integer)
     ...xx000   cons, index into the cell array (index 0 is never used)
     ...xx010   symbol, index into the symbol table
   NIL is symbol 0, T is symbol 1. Scope is lexical: a LAMBDA evaluated
   inside a function becomes (CLOSURE env (LAMBDA ...)); at top level it
   stays a plain list, so definitions can be printed and read back. */
#include "plat.h"
#include "ui.h"
#include "gui.h"
#include "fs.h"
#include "term.h"
#include "num.h"

typedef u32 obj;

#define FIXP(x)   ((x) & 1)
#define MKFIX(n)  ((obj)(((u32)(n) << 1) | 1))
#define FIXVAL(x) ((i32)(x) >> 1)
#define CONSP(x)  (((x) & 7) == 0)
#define SYMP(x)   (((x) & 7) == 2)
#define IDX(x)    ((x) >> 3)
#define MKCONS(i) ((obj)((u32)(i) << 3))
#define MKSYM(i)  ((obj)(((u32)(i) << 3) | 2))
#define UNBOUND   ((obj)0)
/* A cons word is also its cell's byte offset in the cell array. Using
   it directly matters for the GC: whatever the optimizer keeps in place
   of the object (x, x + 4, or cells + x) is still recognizable. */
#define CAR(x)    (*(obj *)((char *)cells + (x)))
#define CDR(x)    (*(obj *)((char *)cells + (x) + 4))

#ifndef NCELLS
#define NCELLS (512u * 1024)
#endif
#define MAXSYMS  8192
#define NAMESZ   (128u * 1024)
#define LINEMAX  4000

/* Special forms come first in the symbol table, then primitives. */
enum { S_NIL, S_T, S_QUOTE, S_COND, S_IF, S_LAMBDA, S_DEFINE, S_PROGN,
       S_LET, S_AND, S_OR, S_CLOSURE, NSPECIAL };
static const char *const special_names[NSPECIAL] = {
    "NIL", "T", "QUOTE", "COND", "IF", "LAMBDA", "DEFINE", "PROGN",
    "LET", "AND", "OR", "CLOSURE" };
#define NIL MKSYM(S_NIL)
#define T   MKSYM(S_T)

enum { P_NONE, P_CAR, P_CDR, P_CONS, P_ATOM, P_EQ, P_NUMBERP, P_LIST, P_NOT,
       P_ADD, P_SUB, P_MUL, P_DIV, P_MOD, P_LT, P_GT, P_NUMEQ,
       P_LOGAND, P_LOGIOR, P_LOGXOR, P_ASH,
       P_PRINT, P_PRINC, P_EMIT, P_KEY, P_KEYP,
       P_PEEK, P_POKE, P_IN, P_OUT, P_MODE, P_TICKS,
       P_EVAL, P_APPLY, P_SAVE, P_LOAD, P_ROOM, P_DEFINED, P_FILES, P_HOME,
       P_DIR, P_EDIT,
       P_LE, P_GE, P_EQUAL, P_QUOTIENT, P_REM, P_FLOOR, P_CEILING, P_ROUND,
       P_TRUNCATE, P_ABS, P_MIN, P_MAX, P_GCD, P_NUMERATOR, P_DENOMINATOR,
       P_INTEGERP, P_RATIONALP, P_FLOATP, P_FLOAT, P_RATIONAL, P_SQRT, P_ISQRT,
       P_SIN, P_COS, P_TAN, P_ATAN, P_EXP, P_LOG, P_EXPT, P_RANDOM, P_RAWKEY, P_RAWSCAN,
       P_SYMBOLP, P_SYMLT, P_BOUNDP, P_MPRINT, P_MATH, P_LINE, P_RECT, P_GPRINT,
       P_ERROR, NPRIMS };
static const char *const prim_names[NPRIMS] = {
    0, "CAR", "CDR", "CONS", "ATOM", "EQ", "NUMBERP", "LIST", "NOT",
    "+", "-", "*", "/", "MOD", "<", ">", "=",
    "LOGAND", "LOGIOR", "LOGXOR", "ASH",
    "PRINT", "PRINC", "EMIT", "KEY", "KEYP",
    "PEEK", "POKE", "IN", "OUT", "MODE", "TICKS",
    "EVAL", "APPLY", "SAVE", "LOAD", "ROOM", "DEFINED", "FILES", "HOME",
    "DIR", "EDIT",
    "<=", ">=", "EQUAL", "QUOTIENT", "REM", "FLOOR", "CEILING", "ROUND",
    "TRUNCATE", "ABS", "MIN", "MAX", "GCD", "NUMERATOR", "DENOMINATOR",
    "INTEGERP", "RATIONALP", "FLOATP", "FLOAT", "RATIONAL", "SQRT", "ISQRT",
    "SIN", "COS", "TAN", "ATAN", "EXP", "LOG", "EXPT", "RANDOM", "RAWKEY", "RAWSCAN",
    "SYMBOLP", "SYMLT", "BOUNDP", "MPRINT", "MATH", "LINE", "RECT", "GPRINT", "ERROR" };

struct sym { u32 name; obj val; u32 prim; obj boot; };   /* boot: value after startup */

static obj *cells, *mstack;
static u8 *marks;
static u32 ncells = NCELLS, free_head, nfree;
static struct sym *syms;
static u32 nsyms;
static char *names, *tbuf, *line, *loadbuf;
static u32 nnames, tlen, loadtop;
static const char *loading;     /* file being loaded, for error messages */
#define TBUF_SIZE (256u << 10)
#define LOADBUF_SIZE (1u << 20)
static uptr stack_bottom, stack_limit;
static void *errjmp[5];
static void (*out)(int);
static void (*console)(int);    /* where output normally goes */
static void (*err_out)(int);    /* where error messages go */

/* colours in the Workbench console (nothing on Linux) */
static void color(int a) { if (plat_has_gui) term_attr(AT(BG, a)); }
static const char *rp;          /* reader position */
static int saving;
static u32 ticks;

static obj eval(obj x, obj env);
static int hexdigit(int c);
static int math_mode;
static void m_print(obj e, int ctx);
static void wipe_stack(void);
static obj read_obj(void);
static void print(obj x);

/* ---------- errors ---------- */

static void puts_(const char *s) { while (*s) out(*s++); }

static __attribute__((noreturn, noinline)) void fail(const char *msg, obj x)
{
    out = err_out;
    saving = 0;
    if (plat_has_gui && out == console) term_attr(AT(RED, BG));
    puts_("ERROR:");
    color(RED);
    out(' ');
    puts_(msg);
    if (x != UNBOUND) { out(' '); if (math_mode) m_print(x, 0); else print(x); }
    if (loading) { color(DIM); puts_("  (in "); puts_(loading); out(')'); }
    color(TEXT);
    out('\n');
    __builtin_longjmp(errjmp, 1);
}
#define fail0(msg) fail(msg, UNBOUND)

static int stack_low(void)
{
    volatile char c;
    return (uptr)&c < stack_limit;
}

/* ---------- memory ---------- */

static void mark(obj x)
{
    u32 sp = 0;
    mstack[sp++] = x;
    while (sp) {
        x = mstack[--sp];
        for (;;) {
            u32 i = IDX(x);
            if (((x) & 7) == 4) {           /* a number box */
                obj p;
                if (i >= ncells || marks[i]) break;
                marks[i] = 1;
                p = CDR(x - 4);
                if ((FIXVAL(CAR(x - 4)) & 7) == 3) {    /* a decimal: raw bits inside */
                    if (IDX(p) < ncells) marks[IDX(p)] = 1;
                    break;
                }
                x = p;
                continue;
            }
            if (!CONSP(x) || x == UNBOUND) break;
            if (i >= ncells || marks[i]) break;
            marks[i] = 1;
            mstack[sp++] = CAR(x);
            x = CDR(x);
        }
    }
}

static void sweep(void)
{
    u32 i;
    free_head = 0;
    nfree = 0;
    for (i = ncells - 1; i >= 1; i--)
        if (!marks[i]) {
            cells[2 * i] = UNBOUND;
            cells[2 * i + 1] = MKFIX(free_head);
            free_head = i;
            nfree++;
        }
}

/* Conservative: any word on the C stack that looks like a cons (or a
   cons + 4, its CDR offset), or like a pointer into the cell array,
   keeps that cons alive. Called from gc() so that gc's saved registers
   are scanned too. */
static __attribute__((noinline)) void scan_stack(void)
{
    volatile u32 probe = 0;
    uptr p = (uptr)&probe & ~(uptr)3;
    uptr lo = (uptr)cells, hi = lo + ncells * 8;
    for (; p < stack_bottom; p += 4) {
        u32 w = *(u32 *)p;
        uptr pw;
        if ((w & 3) == 0 && IDX(w) && IDX(w) < ncells) mark(MKCONS(IDX(w)));
        if (p + sizeof pw > stack_bottom) continue;
        __builtin_memcpy(&pw, (void *)p, sizeof pw);
        if (pw >= lo && pw < hi) mark(MKCONS((pw - lo) / 8));
    }
    (void)probe;
}

static __attribute__((noinline)) void gc(void)
{
    u32 i;
    __builtin_unwind_init();   /* spill callee-saved registers to the stack */
    for (i = 0; i < ncells; i++) marks[i] = 0;
    for (i = 0; i < nsyms; i++) {
        if (syms[i].val != UNBOUND) mark(syms[i].val);
        if (syms[i].boot != UNBOUND) mark(syms[i].boot);
    }
    scan_stack();
    sweep();
}

/* Never inlined: inlined, the optimizer may keep the bare cell index
   instead of the object, which the stack scan can't recognize. */
static __attribute__((noinline)) obj cons(obj a, obj d)
{
    u32 i;
    if (!free_head) {
        gc();
        if (nfree < ncells / 100) fail0("out of memory");
    }
    i = free_head;
    free_head = FIXVAL(cells[2 * i + 1]);
    nfree--;
    cells[2 * i] = a;
    cells[2 * i + 1] = d;
    return MKCONS(i);
}

static obj car(obj x)
{
    if (CONSP(x)) return CAR(x);
    if (x == NIL) return NIL;
    fail("not a list:", x);
}

static obj cdr(obj x)
{
    if (CONSP(x)) return CDR(x);
    if (x == NIL) return NIL;
    fail("not a list:", x);
}

/* ---------- symbols ---------- */

static int str_eq(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return a[n] == 0;
}

static obj intern(const char *s, u32 len)
{
    u32 i;
    for (i = 0; i < nsyms; i++)
        if (str_eq(names + syms[i].name, s, len)) return MKSYM(i);
    if (nsyms >= MAXSYMS || nnames + len + 1 > NAMESZ) fail0("too many symbols");
    syms[nsyms].name = nnames;
    syms[nsyms].val = UNBOUND;
    syms[nsyms].prim = 0;
    syms[nsyms].boot = UNBOUND;
    for (i = 0; i < len; i++) names[nnames++] = s[i];
    names[nnames++] = 0;
    return MKSYM(nsyms++);
}

static u32 str_len(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

/* ---------- numbers ----------

   Small integers are fixnums. Everything else numeric is a box: a cell
   tagged 4 whose CAR says what it is and whose CDR holds the value:
     big integer   CDR = list of 16-bit limbs (fixnums), lowest first
     fraction      CDR = (numerator . denominator), in lowest terms,
                   denominator > 1
     decimal       CDR = a raw cell holding the 64-bit double
   The GC knows not to look inside a decimal's raw cell. */

enum { B_BIG = 1, B_RAT = 2, B_FLO = 3 };
#define BOXP(x)   (((x) & 7) == 4)
#define BCAR(x)   CAR((x) - 4)
#define BCDR(x)   CDR((x) - 4)
#define BTYPE(x)  (FIXVAL(BCAR(x)) & 7)
#define BNEG(x)   (FIXVAL(BCAR(x)) & 8)
#define NUMP(x)   (FIXP(x) || BOXP(x))
#define FIXMAX    0x3FFFFFFF
#define FIXMIN    (-0x40000000)

static big *B1, *B2, *B3, *PB;
static char *numdig;            /* a big number in decimal */
#define NUMDIG 20000

static obj mkbox(int head, obj payload)
{
    return cons(MKFIX(head), payload) + 4;
}

static obj mkflo(double d)
{
    u32 w[2];
    obj raw;
    __builtin_memcpy(w, &d, 8);
    raw = cons(w[0], w[1]);
    return mkbox(B_FLO, raw);
}

static double flo(obj x)
{
    u32 w[2];
    double d;
    w[0] = CAR(BCDR(x));
    w[1] = CDR(BCDR(x));
    __builtin_memcpy(&d, w, 8);
    return d;
}

static int is_int(obj x) { return FIXP(x) || (BOXP(x) && BTYPE(x) == B_BIG); }

static void to_big(obj x, big *b)
{
    obj l;
    if (FIXP(x)) { big_set(b, FIXVAL(x)); return; }
    if (!is_int(x)) fail("not an integer:", x);
    b->n = 0;
    b->neg = BNEG(x) != 0;
    for (l = BCDR(x); l != NIL; l = CDR(l)) b->d[b->n++] = FIXVAL(CAR(l));
}

static obj from_big(const big *b)
{
    i32 v;
    obj l = NIL;
    u32 i;
    if (big_small(b, &v)) return MKFIX(v);
    for (i = b->n; i-- > 0;) l = cons(MKFIX(b->d[i]), l);
    return mkbox(B_BIG | (b->neg ? 8 : 0), l);
}

static void too_big(int r) { if (r) fail0("number too big"); }

static obj mkint(i32 v)          /* any 32-bit value */
{
    if (v >= FIXMIN && v <= FIXMAX) return MKFIX(v);
    big_set(B3, v);
    return from_big(B3);
}

static int i_sign(obj x)
{
    if (FIXP(x)) return FIXVAL(x) > 0 ? 1 : FIXVAL(x) < 0 ? -1 : 0;
    return BNEG(x) ? -1 : 1;
}

static obj i_add(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) return mkint(FIXVAL(a) + FIXVAL(b));
    to_big(a, B1); to_big(b, B2);
    too_big(big_add(B3, B1, B2));
    return from_big(B3);
}

static obj i_sub(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) return mkint(FIXVAL(a) - FIXVAL(b));
    to_big(a, B1); to_big(b, B2);
    too_big(big_sub(B3, B1, B2));
    return from_big(B3);
}

static obj i_mul(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) {
        long long p = (long long)FIXVAL(a) * FIXVAL(b);
        if (p >= FIXMIN && p <= FIXMAX) return MKFIX((i32)p);
    }
    to_big(a, B1); to_big(b, B2);
    too_big(big_mul(B3, B1, B2));
    return from_big(B3);
}

/* truncating quotient (rem = 0) or remainder (rem = 1) */
static obj i_div(obj a, obj b, int rem)
{
    if (i_sign(b) == 0) fail0("division by zero");
    if (FIXP(a) && FIXP(b))
        return mkint(rem ? FIXVAL(a) % FIXVAL(b) : FIXVAL(a) / FIXVAL(b));
    to_big(a, B1); to_big(b, B2);
    big_divmod(rem ? 0 : B3, rem ? B3 : 0, B1, B2);
    return from_big(B3);
}

static obj i_neg(obj a) { return i_sub(MKFIX(0), a); }
static obj i_abs(obj a) { return i_sign(a) < 0 ? i_neg(a) : a; }

static int i_cmp(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) return FIXVAL(a) < FIXVAL(b) ? -1 : FIXVAL(a) > FIXVAL(b);
    to_big(a, B1); to_big(b, B2);
    return big_cmp(B1, B2);
}

static obj i_gcd(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) {
        u32 x = FIXVAL(a) < 0 ? -(u32)FIXVAL(a) : (u32)FIXVAL(a);
        u32 y = FIXVAL(b) < 0 ? -(u32)FIXVAL(b) : (u32)FIXVAL(b);
        while (y) { u32 t = x % y; x = y; y = t; }
        return mkint((i32)x);
    }
    to_big(a, B1); to_big(b, B2);
    big_gcd(B3, B1, B2);
    return from_big(B3);
}

/* floored division, for FLOOR and MOD */
static obj i_floordiv(obj a, obj b, int want_mod)
{
    obj q = i_div(a, b, 0), r = i_div(a, b, 1);
    if (i_sign(r) != 0 && i_sign(r) != i_sign(b)) {
        q = i_sub(q, MKFIX(1));
        r = i_add(r, b);
    }
    return want_mod ? r : q;
}

static obj numer(obj x) { return BOXP(x) && BTYPE(x) == B_RAT ? CAR(BCDR(x)) : x; }
static obj denom(obj x) { return BOXP(x) && BTYPE(x) == B_RAT ? CDR(BCDR(x)) : MKFIX(1); }

static obj make_rat(obj n, obj d)
{
    obj g;
    if (i_sign(d) == 0) fail0("division by zero");
    if (i_sign(d) < 0) { n = i_neg(n); d = i_neg(d); }
    g = i_gcd(n, d);
    if (g != MKFIX(1)) { n = i_div(n, g, 0); d = i_div(d, g, 0); }
    if (d == MKFIX(1)) return n;
    return mkbox(B_RAT, cons(n, d));
}

/* 0 integer, 1 fraction, 2 decimal */
static int level(obj x)
{
    if (FIXP(x)) return 0;
    if (BOXP(x)) return BTYPE(x) == B_BIG ? 0 : BTYPE(x) == B_RAT ? 1 : 2;
    fail("not a number:", x);
}

static double int_double(obj x)
{
    if (FIXP(x)) return FIXVAL(x);
    to_big(x, PB);
    return big_double(PB);
}

static double to_double(obj x)
{
    int l = level(x);
    if (l == 2) return flo(x);
    if (l == 0) return int_double(x);
    {   /* scaled, so huge numerators and denominators don't overflow */
        int e1, e2;
        double m1, m2;
        to_big(numer(x), PB); m1 = big_mant(PB, &e1);
        to_big(denom(x), PB); m2 = big_mant(PB, &e2);
        return f_ldexp(m1 / m2, e1 - e2);
    }
}

static int max_level(obj a, obj b)
{
    int la = level(a), lb = level(b);
    return la > lb ? la : lb;
}

static obj n_add(obj a, obj b)
{
    int l;
    if (FIXP(a) && FIXP(b)) return mkint(FIXVAL(a) + FIXVAL(b));
    l = max_level(a, b);
    if (l == 2) return mkflo(to_double(a) + to_double(b));
    if (l == 0) return i_add(a, b);
    return make_rat(i_add(i_mul(numer(a), denom(b)), i_mul(numer(b), denom(a))),
                    i_mul(denom(a), denom(b)));
}

static obj n_neg(obj a)
{
    int l = level(a);
    if (l == 2) return mkflo(-flo(a));
    if (l == 0) return i_neg(a);
    return mkbox(B_RAT, cons(i_neg(numer(a)), denom(a)));
}

static obj n_sub(obj a, obj b)
{
    if (FIXP(a) && FIXP(b)) return mkint(FIXVAL(a) - FIXVAL(b));
    if (max_level(a, b) == 2) return mkflo(to_double(a) - to_double(b));
    return n_add(a, n_neg(b));
}

static obj n_mul(obj a, obj b)
{
    int l = max_level(a, b);
    if (l == 2) return mkflo(to_double(a) * to_double(b));
    if (l == 0) return i_mul(a, b);
    return make_rat(i_mul(numer(a), numer(b)), i_mul(denom(a), denom(b)));
}

static int n_zerop(obj a) { return level(a) == 2 ? flo(a) == 0 : i_sign(numer(a)) == 0; }

static obj n_div(obj a, obj b)
{
    int l = max_level(a, b);
    if (n_zerop(b)) fail0("division by zero");
    if (l == 2) return mkflo(to_double(a) / to_double(b));
    return make_rat(i_mul(numer(a), denom(b)), i_mul(denom(a), numer(b)));
}

static int n_cmp(obj a, obj b)
{
    int l = max_level(a, b);
    if (l == 2) { double x = to_double(a), y = to_double(b); return x < y ? -1 : x > y; }
    if (l == 0) return i_cmp(a, b);
    return i_cmp(i_mul(numer(a), denom(b)), i_mul(numer(b), denom(a)));
}

static int n_sign(obj a)
{
    if (level(a) == 2) return flo(a) > 0 ? 1 : flo(a) < 0 ? -1 : 0;
    return i_sign(numer(a));
}

/* FLOOR, CEILING, ROUND, TRUNCATE: any number to an integer */
enum { R_FLOOR, R_CEILING, R_ROUND, R_TRUNCATE };
static obj n_round(obj a, int how)
{
    if (level(a) == 2) {
        double x = flo(a), r;
        if (how == R_FLOOR) r = f_floor(x);
        else if (how == R_CEILING) r = -f_floor(-x);
        else if (how == R_ROUND) r = x < 0 ? -f_floor(-x + 0.5) : f_floor(x + 0.5);
        else r = x < 0 ? -f_floor(-x) : f_floor(x);
        if (big_from_double(B3, r)) fail("can't make an integer of", a);
        return from_big(B3);
    }
    if (level(a) == 0) return a;
    {
        obj n = numer(a), d = denom(a);
        if (how == R_FLOOR) return i_floordiv(n, d, 0);
        if (how == R_CEILING) return i_neg(i_floordiv(i_neg(n), d, 0));
        if (how == R_TRUNCATE) return i_div(n, d, 0);
        /* half away from zero */
        n = i_add(i_mul(i_abs(n), MKFIX(2)), d);
        n = i_floordiv(n, i_mul(d, MKFIX(2)), 0);
        return i_sign(numer(a)) < 0 ? i_neg(n) : n;
    }
}

/* a decimal, exactly, as a fraction */
static obj n_rational(obj a)
{
    u32 hi, lo;
    int e;
    obj m;
    double x;
    if (level(a) < 2) return a;
    x = flo(a);
    if (f_isnan(x) || f_isinf(x)) fail("can't make a fraction of", a);
    f_split(x, &hi, &lo, &e);
    B3->neg = 0; B3->n = 4;
    B3->d[0] = lo & 0xFFFF; B3->d[1] = lo >> 16; B3->d[2] = hi & 0xFFFF; B3->d[3] = hi >> 16;
    while (B3->n && !B3->d[B3->n - 1]) B3->n--;
    m = from_big(B3);
    if (x < 0) m = i_neg(m);
    for (; e > 0; e--) m = i_mul(m, MKFIX(2));
    if (e < 0) {
        obj p = MKFIX(1);
        for (; e < 0; e++) p = i_mul(p, MKFIX(2));
        return make_rat(m, p);
    }
    return m;
}

static obj n_expt(obj b, obj p)
{
    if (is_int(p) && level(b) < 2) {             /* exact: square and multiply */
        obj r = MKFIX(1), k = i_abs(p);
        if (i_sign(p) < 0 && n_zerop(b)) fail0("division by zero");
        if (!FIXP(k) && !(b == MKFIX(1) || b == MKFIX(0) || b == MKFIX(-1)))
            fail0("number too big");
        if (FIXP(k)) {
            u32 e = FIXVAL(k);
            if (b == MKFIX(-1)) return (e & 1) ? b : MKFIX(1);
            if (b == MKFIX(0) || b == MKFIX(1)) return e ? b : MKFIX(1);
            for (; e; e >>= 1) {
                if (e & 1) r = n_mul(r, b);
                if (e > 1) b = n_mul(b, b);
            }
        } else r = (b == MKFIX(-1) && i_div(k, MKFIX(2), 1) == MKFIX(0)) ? MKFIX(1) : b;
        return i_sign(p) < 0 ? n_div(MKFIX(1), r) : r;
    }
    if (is_int(p)) {                             /* decimal to a whole power */
        double x = to_double(b), r = 1;
        long long e = (long long)int_double(i_abs(p));
        for (; e; e >>= 1) { if (e & 1) r *= x; x *= x; }
        return mkflo(i_sign(p) < 0 ? 1 / r : r);
    }
    {
        double x = to_double(b), y = to_double(p);
        if (x == 0) return mkflo(y > 0 ? 0 : 1 / x);
        if (x < 0) fail0("negative number to a fractional power");
        return mkflo(f_exp(y * f_log(x)));
    }
}

/* square root: exact when the number is a perfect square fraction */
static obj n_sqrt(obj a)
{
    if (n_sign(a) < 0) fail("square root of a negative number:", a);
    if (level(a) < 2) {
        obj n = numer(a), d = denom(a), rn, rd;
        to_big(n, B1); big_isqrt(B2, B1); rn = from_big(B2);
        if (i_cmp(i_mul(rn, rn), n) == 0) {
            to_big(d, B1); big_isqrt(B2, B1); rd = from_big(B2);
            if (i_cmp(i_mul(rd, rd), d) == 0) return make_rat(rn, rd);
        }
    }
    return mkflo(f_sqrt(to_double(a)));
}

static int n_eqv(obj a, obj b)   /* same type and value */
{
    if (a == b) return 1;
    if (!BOXP(a) || !BOXP(b) || level(a) != level(b)) return 0;
    return n_cmp(a, b) == 0;
}

static void print_number(obj x)
{
    static char b[32];
    u32 i, n;
    if (BTYPE(x) == B_RAT) {
        print(CAR(BCDR(x)));
        out('/');
        print(CDR(BCDR(x)));
    } else if (BTYPE(x) == B_FLO) {
        n = f_print(flo(x), b);
        for (i = 0; i < n; i++) out(b[i]);
    } else {
        to_big(x, PB);
        n = big_print(PB, numdig, NUMDIG);
        for (i = 0; i < n; i++) out(numdig[i]);
    }
}

/* a token that is an integer in base 10 (or 16), or 0 */
static int parse_int(const char *s, u32 len, int base, obj *v)
{
    u32 i = 0;
    int neg = 0;
    if (len && (s[0] == '-' || s[0] == '+')) { neg = s[0] == '-'; i = 1; }
    if (i == len) return 0;
    big_set(B3, 0);
    for (; i < len; i++) {
        int d = hexdigit(s[i]);
        if (d < 0 || d >= base) return 0;
        too_big(big_muladd(B3, (u32)base, (u32)d));
    }
    B3->neg = neg && B3->n;
    *v = from_big(B3);
    return 1;
}

static int parse_number(const char *s, u32 len, obj *v)
{
    u32 i;
    double d;
    if (len > 2 && s[0] == '#' && (s[1] == 'x' || s[1] == 'X')) {
        if (!parse_int(s + 2, len - 2, 16, v)) fail0("bad hex number");
        return 1;
    }
    if (!len || !(s[0] == '-' || s[0] == '+' || s[0] == '.' || (s[0] >= '0' && s[0] <= '9')))
        return 0;
    if (parse_int(s, len, 10, v)) return 1;
    for (i = 1; i + 1 < len; i++)                 /* 22/7 */
        if (s[i] == '/') {
            obj n, dn;
            if (!parse_int(s, i, 10, &n) || !parse_int(s + i + 1, len - i - 1, 10, &dn)) return 0;
            if (s[i + 1] == '-' || s[i + 1] == '+') return 0;
            *v = make_rat(n, dn);
            return 1;
        }
    if (f_parse(s, len, &d)) { *v = mkflo(d); return 1; }
    return 0;
}

/* ---------- printer ---------- */

static void print_num(i32 n)
{
    char b[12];
    int i = 0;
    u32 u = n < 0 ? -(u32)n : (u32)n;
    if (n < 0) out('-');
    do b[i++] = '0' + u % 10; while (u /= 10);
    while (i) out(b[--i]);
}

static void print(obj x)
{
    if (stack_low()) {
        if (saving) fail0("too deeply nested to save");
        puts_("...");
        return;
    }
    if (FIXP(x)) print_num(FIXVAL(x));
    else if (BOXP(x)) print_number(x);
    else if (SYMP(x)) puts_(names + syms[IDX(x)].name);
    else if (x == UNBOUND) puts_("#<unbound>");
    else {
        out('(');
        for (;;) {
            print(CAR(x));
            x = CDR(x);
            if (x == NIL) break;
            if (!CONSP(x)) { puts_(" . "); print(x); break; }
            out(' ');
        }
        out(')');
    }
}

/* ---------- reader ---------- */

static int delim(int c)
{
    return c == 0 || c == ' ' || c == '\n' || c == '\r' || c == '\t' ||
           c == '(' || c == ')' || c == '\'' || c == ';';
}

static void skip(void)
{
    for (;;) {
        while (*rp == ' ' || *rp == '\n' || *rp == '\r' || *rp == '\t') rp++;
        if (*rp != ';') return;
        while (*rp && *rp != '\n') rp++;
    }
}

static obj read_list(void)
{
    obj head = NIL, tail = NIL, x;
    for (;;) {
        skip();
        if (!*rp) fail0("unexpected end of input");
        if (*rp == ')') { rp++; return head; }
        if (*rp == '.' && delim(rp[1])) {
            rp++;
            if (tail == NIL) fail0("bad dotted list");
            x = read_obj();
            skip();
            if (*rp != ')') fail0("bad dotted list");
            rp++;
            CDR(tail) = x;
            return head;
        }
        x = read_obj();
        x = cons(x, NIL);
        if (tail == NIL) head = x; else CDR(tail) = x;
        tail = x;
    }
}

static int hexdigit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static obj read_obj(void)
{
    const char *s;
    char up[64];
    u32 len, i;
    obj v;
    if (stack_low()) fail0("too deeply nested");
    skip();
    if (!*rp) fail0("unexpected end of input");
    if (*rp == '(') { rp++; return read_list(); }
    if (*rp == ')') { rp++; fail0("unexpected )"); }
    if (*rp == '\'') {
        obj x;
        rp++;
        x = read_obj();
        x = cons(x, NIL);
        return cons(MKSYM(S_QUOTE), x);
    }
    s = rp;
    while (!delim(*rp)) rp++;
    len = rp - s;
    if (parse_number(s, len, &v)) return v;
    if (len > sizeof up) fail0("symbol name too long");
    for (i = 0; i < len; i++)
        up[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
    return intern(up, len);
}

/* ---------- evaluator ---------- */

static obj lookup(obj s, obj env)
{
    struct sym *p;
    if (s == NIL || s == T) return s;
    for (; env != NIL; env = CDR(env))
        if (CAR(CAR(env)) == s) return CDR(CAR(env));
    p = &syms[IDX(s)];
    if (p->val != UNBOUND) return p->val;
    if (p->prim) return s;           /* primitives evaluate to themselves */
    fail("unbound symbol", s);
}

static obj bind(obj params, obj args, obj env)
{
    while (CONSP(params)) {
        if (!CONSP(args)) fail0("too few arguments");
        env = cons(cons(CAR(params), CAR(args)), env);
        params = CDR(params);
        args = CDR(args);
    }
    if (params != NIL) {             /* (LAMBDA ARGS ...) takes any number */
        if (!SYMP(params)) fail("bad parameter list", params);
        env = cons(cons(params, args), env);
    } else if (args != NIL) fail0("too many arguments");
    return env;
}

static obj evlis(obj l, obj env)
{
    obj head = NIL, tail = NIL, v;
    for (; CONSP(l); l = CDR(l)) {
        v = eval(CAR(l), env);
        v = cons(v, NIL);
        if (tail == NIL) head = v; else CDR(tail) = v;
        tail = v;
    }
    if (l != NIL) fail0("bad argument list");
    return head;
}

/* Evaluate all forms but the last; return the last unevaluated so the
   caller can loop on it (tail call). */
static obj progn(obj body, obj env)
{
    if (body == NIL) return NIL;
    while (cdr(body) != NIL) {
        eval(car(body), env);
        body = CDR(body);
    }
    return car(body);
}

/* If f is a function made of lists, split it into params, body and env. */
static int lambda_parts(obj f, obj *params, obj *body, obj *env)
{
    obj lam = f;
    *env = NIL;
    if (!CONSP(f) || f == UNBOUND) return 0;
    if (CAR(f) == MKSYM(S_CLOSURE)) {
        *env = car(cdr(f));
        lam = car(cdr(cdr(f)));
    }
    if (!CONSP(lam) || CAR(lam) != MKSYM(S_LAMBDA)) return 0;
    *params = car(CDR(lam));
    *body = cdr(CDR(lam));
    return 1;
}

static obj prim(u32 n, obj a);

static obj apply(obj f, obj args)
{
    obj params, body, env;
    if (SYMP(f) && syms[IDX(f)].prim) return prim(syms[IDX(f)].prim, args);
    if (!lambda_parts(f, &params, &body, &env)) fail("not a function", f);
    env = bind(params, args, env);
    return eval(progn(body, env), env);
}

static obj eval(obj x, obj env)
{
    obj h, r, f, args, params, body, cenv;
    if (stack_low()) fail0("too deep");
    for (;;) {
        if (!(++ticks & 1023) && plat_break()) fail0("interrupted");
        if (NUMP(x)) return x;
        if (SYMP(x)) return lookup(x, env);
        h = CAR(x);
        r = CDR(x);
        if (SYMP(h) && IDX(h) < NSPECIAL) switch (IDX(h)) {
        case S_QUOTE:
            return car(r);
        case S_IF:
            x = eval(car(r), env) != NIL ? car(cdr(r)) : car(cdr(cdr(r)));
            continue;
        case S_COND:
            for (;; r = cdr(r)) {
                obj cl, t;
                if (r == NIL) return NIL;
                cl = car(r);
                t = eval(car(cl), env);
                if (t != NIL) {
                    if (cdr(cl) == NIL) return t;
                    x = progn(CDR(cl), env);
                    break;
                }
            }
            continue;
        case S_LAMBDA:
            if (env == NIL) return x;
            return cons(MKSYM(S_CLOSURE), cons(env, cons(x, NIL)));
        case S_DEFINE: {
            obj name = car(r), v;
            if (!SYMP(name) || name == NIL || name == T) fail("can't define", name);
            v = eval(car(cdr(r)), env);
            syms[IDX(name)].val = v;
            return name;
        }
        case S_PROGN:
            x = progn(r, env);
            continue;
        case S_LET: {
            obj newenv = env, bs, b, v;
            for (bs = car(r); bs != NIL; bs = cdr(bs)) {
                b = car(bs);
                v = eval(car(cdr(b)), env);
                newenv = cons(cons(car(b), v), newenv);
            }
            env = newenv;
            x = progn(cdr(r), env);
            continue;
        }
        case S_AND:
            if (r == NIL) return T;
            while (cdr(r) != NIL) {
                if (eval(car(r), env) == NIL) return NIL;
                r = CDR(r);
            }
            x = car(r);
            continue;
        case S_OR:
            if (r == NIL) return NIL;
            while (cdr(r) != NIL) {
                obj v = eval(car(r), env);
                if (v != NIL) return v;
                r = CDR(r);
            }
            x = car(r);
            continue;
        default:
            break;                   /* NIL, T, CLOSURE: not callable */
        }
        f = eval(h, env);
        args = evlis(r, env);
        if (SYMP(f) && syms[IDX(f)].prim) return prim(syms[IDX(f)].prim, args);
        if (!lambda_parts(f, &params, &body, &cenv)) fail("not a function", f);
        env = bind(params, args, cenv);
        x = progn(body, env);
    }
}

/* ---------- save / load ---------- */

static void tput(int c)
{
    if (tlen >= TBUF_SIZE - 1) fail0("too much to save");
    tbuf[tlen++] = c;
}

#define SAVED "saved.lisp"

/* Write every definition, as text, into saved.lisp. */
static obj save(void)
{
    u32 i, n = 0;
    int err;
    tlen = 0;
    out = tput;
    saving = 1;
    puts_("; definitions written by (SAVE)\n");
    for (i = NSPECIAL; i < nsyms; i++) {
        obj v = syms[i].val;
        if (v == UNBOUND || v == syms[i].boot) continue;   /* built in: not yours */
        n++;
        puts_("(DEFINE ");
        puts_(names + syms[i].name);
        out(' ');
        if (NUMP(v) || (CONSP(v) && CAR(v) == MKSYM(S_LAMBDA))) print(v);
        else { puts_("(QUOTE "); print(v); out(')'); }
        puts_(")\n");
    }
    out = console;
    saving = 0;
    err = fs_write(SAVED, tbuf, tlen);
    if (err) fail0(fs_error(err));
    return MKFIX(n);
}

/* Evaluate every form in a string, return how many there were. */
static u32 run_text(const char *text)
{
    const char *saved = rp;
    u32 n = 0;
    rp = text;
    for (;;) {
        skip();
        if (!*rp) break;
        eval(read_obj(), NIL);
        n++;
    }
    rp = saved;
    return n;
}

/* Run a file. Each load takes the next piece of loadbuf, so a file may
   load another; an error resets everything at the prompt. */
static u32 load_file(const char *name)
{
    int f = fs_find(name), size;
    const char *outer = loading;
    u32 n, top = loadtop;
    if (f < 0) fail0("no such file");
    if (fs_size(f) >= LOADBUF_SIZE - loadtop) fail0("file too big to load");
    size = fs_read(f, loadbuf + loadtop, LOADBUF_SIZE - loadtop - 1);
    if (size < 0) fail0("disk error");
    loadbuf[loadtop + size] = 0;
    loadtop += size + 1;
    loading = fs_name(f);
    n = run_text(loadbuf + top);
    loading = outer;
    loadtop = top;
    return n;
}

static const char *file_arg(obj a)
{
    if (!SYMP(a) || a == NIL) fail("not a file name:", a);
    return names + syms[IDX(a)].name;
}

static obj dir(void)
{
    static int order[FS_FILES];
    int n = fs_list(order), i;
    obj r = NIL;
    for (i = n - 1; i >= 0; i--) {
        const char *s = fs_name(order[i]);
        r = cons(intern(s, str_len(s)), r);
    }
    return r;
}

#include "infix.c"

/* ---------- maths mode ---------- */

static u32 math_n = 1;               /* the next input/output label */
static char math_prompt[16];

static void make_prompt(void)
{
    char *p = math_prompt;
    char d[10];
    int k = 0;
    u32 n = math_n;
    *p++ = '('; *p++ = '%'; *p++ = 'i';
    do d[k++] = '0' + n % 10; while (n /= 10);
    while (k) *p++ = d[--k];
    *p++ = ')'; *p++ = ' '; *p = 0;
}

static void set_mode(int on)
{
    static int told;
    math_mode = on;
    make_prompt();
    if (plat_has_gui) { term_math(on, math_prompt); term_redraw(); }
    if (on && !told) {
        told = 1;
        color(DIM);
        puts_("Math: expressions like  diff(x^3*sin(x), x);  solve(x^2 = 4, x);\n"
              "plot2d(sin(x), [x, -5, 5]);  end with ; (or $ to hide the answer).\n"
              "F3 switches between Math and Lisp.\n");
        color(TEXT);
    }
}

static obj msym_val(const char *name)
{
    obj f = syms[IDX(msym(name))].val;
    if (f == UNBOUND) fail0("the algebra code isn't loaded");
    return f;
}

/* one line of maths: each statement through %MTOP (cas.lisp) */
static void run_math(void)
{
    obj stmts = parse_math(line), s, r;
    for (; stmts != NIL; stmts = CDR(stmts)) {
        int quiet = 0;
        u32 n = math_n++, k;
        char d[10];
        s = CAR(stmts);
        if (head_is(s, "%QUIET")) { quiet = 1; s = car(CDR(s)); }
        wipe_stack();
        r = apply(msym_val("%MTOP"), cons(s, cons(MKFIX(n), NIL)));
        if (r == msym("%NOTHING")) continue;
        {                               /* remember it as %oN and % */
            char nm[16];
            u32 j = 0, m = n;
            obj lab;
            nm[j++] = '%'; nm[j++] = 'O';
            k = 0;
            do d[k++] = '0' + m % 10; while (m /= 10);
            while (k) nm[j++] = d[--k];
            lab = intern(nm, j);
            apply(msym_val("MSET"), cons(lab, cons(r, NIL)));
            apply(msym_val("MSET"), cons(msym("%"), cons(r, NIL)));
        }
        if (quiet) continue;
        color(AQUA);
        puts_("(%o");
        k = 0;
        do d[k++] = '0' + n % 10; while (n /= 10);
        while (k) out(d[--k]);
        puts_(") ");
        color(BLUE);
        m_print(r, 0);
        color(TEXT);
        out('\n');
    }
}

/* ---------- graphics for plots: mode 13h, 320 x 200, one byte a pixel ---------- */

static void gpixel(i32 x, i32 y, u32 c)
{
    if (x >= 0 && x < 320 && y >= 0 && y < 200) plat_poke(0xA0000 + (u32)(y * 320 + x), c);
}

static void gline(i32 x0, i32 y0, i32 x1, i32 y1, u32 c)
{
    i32 dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    i32 dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, err = dx + dy;
    if (dx > 4000 || dy < -4000) return;            /* far off the screen */
    for (;;) {
        i32 e2 = 2 * err;
        gpixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) return;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static char gbuf[80];
static u32 glen;
static void gcapture(int c) { if (glen < sizeof gbuf - 1) gbuf[glen++] = c; }

static i32 gprint(i32 x, i32 y, obj v, u32 c)   /* gives back where the text ends */
{
    const u8 *font = plat_font8();
    void (*saved)(int) = out;
    u32 i, r, b;
    glen = 0;
    out = gcapture;
    if (SYMP(v) || NUMP(v) || CONSP(v)) m_print(v, 0);
    out = saved;
    if (!font) return x + 8 * (i32)glen;
    for (i = 0; i < glen; i++, x += 8)
        for (r = 0; r < 8; r++)
            for (b = 0; b < 8; b++)
                if (font[(u8)gbuf[i] * 8 + r] & (0x80 >> b)) gpixel(x + (i32)b, y + (i32)r, c);
    return x;
}

/* ---------- the GUI, and what it asks of the Lisp ---------- */

/* Show the home menu (0), the file browser (1) or the editor (2), then
   the Workbench again. If the user pressed F5 on a program, run it. */
static obj open_gui(int which, const char *name)
{
    if (plat_has_gui) term_hide(1);
    gui_run = 0;
    if (which == 0) {
        int r = gui_home();
        if (r) set_mode(r == 2);
    }
    else if (which == 1) gui_files();
    else gui_edit(name);
    plat_mode(3);
    if (plat_has_gui) term_redraw();
    if (gui_run) {
        const char *f = gui_run;
        u32 n;
        gui_run = 0;
        color(DIM); puts_("running "); puts_(f); out('\n'); color(TEXT);
        n = load_file(f);
        return MKFIX(n);
    }
    return T;
}

static char *cap;
static u32 caplen, capmax;
static void capture(int c) { if (caplen + 1 < capmax) { cap[caplen++] = c; cap[caplen] = 0; } }

int lisp_eval_capture(const char *src, u32 n, char *res, u32 max)
{
    static void *outer[5];
    static const char *saved_rp, *saved_loading;
    static u32 saved_top;
    static int err;
    u32 i;
    obj v = NIL;
    if (n + 1 >= LOADBUF_SIZE - loadtop) { res[0] = 0; return 1; }
    for (i = 0; i < 5; i++) outer[i] = errjmp[i];
    saved_rp = rp; saved_loading = loading; saved_top = loadtop;
    for (i = 0; i < n; i++) loadbuf[loadtop + i] = src[i];
    loadbuf[loadtop + n] = 0;
    cap = res; capmax = max; caplen = 0; res[0] = 0;
    out = err_out = capture;
    err = 0;
    if (__builtin_setjmp(errjmp)) {
        err = 1;
    } else {
        rp = loadbuf + loadtop;
        loadtop += n + 1;
        for (;;) {
            skip();
            if (!*rp) break;
            v = eval(read_obj(), NIL);
        }
        if (caplen && cap[caplen - 1] != ' ') capture(' ');
        puts_("=> ");
        print(v);
    }
    for (i = 0; i < 5; i++) errjmp[i] = outer[i];
    rp = saved_rp; loading = saved_loading; loadtop = saved_top;
    out = err_out = console;
    saving = 0;
    color(TEXT);
    return err;
}

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

u32 lisp_complete(const char *prefix, u32 n, char *add, u32 addmax,
                  char *list, u32 listmax)
{
    u32 i, j, count = 0, common = 0, ll = 0;
    const char *first = 0;
    int lowercase = n && prefix[n - 1] >= 'a' && prefix[n - 1] <= 'z';
    add[0] = list[0] = 0;
    for (i = 0; i < nsyms; i++) {
        const char *s = names + syms[i].name;
        if (syms[i].val == UNBOUND && !syms[i].prim && i >= NSPECIAL) continue;
        for (j = 0; j < n && s[j] && up(s[j]) == up(prefix[j]); j++) ;
        if (j < n) continue;
        if (!first) { first = s; for (common = 0; s[common]; common++) ; }
        else { for (j = 0; j < common && up(s[j]) == up(first[j]); j++) ; common = j; }
        count++;
        for (j = 0; s[j] && ll + 2 < listmax; j++)
            list[ll++] = lowercase && s[j] >= 'A' && s[j] <= 'Z' ? s[j] + 32 : s[j];
        if (ll + 2 < listmax) list[ll++] = ' ';
        list[ll] = 0;
    }
    if (first && common > n) {
        for (j = 0; n + j < common && j + 1 < addmax; j++) {
            char c = first[n + j];
            add[j] = lowercase && c >= 'A' && c <= 'Z' ? c + 32 : c;
        }
        add[j] = 0;
    }
    return count;
}

/* ---------- primitives ---------- */

static i32 num(obj x)
{
    if (!FIXP(x)) fail(NUMP(x) ? "not a small integer:" : "not a number:", x);
    return FIXVAL(x);
}

static obj boolean(int b) { return b ? T : NIL; }

static int equal(obj a, obj b)
{
    if (stack_low()) fail0("too deep");
    for (;;) {
        if (n_eqv(a, b)) return 1;
        if (!CONSP(a) || !CONSP(b) || a == UNBOUND || b == UNBOUND) return 0;
        if (!equal(CAR(a), CAR(b))) return 0;
        a = CDR(a);
        b = CDR(b);
    }
}

/* < > = <= >= over any number of arguments */
static obj compare(u32 n, obj a)
{
    obj x = car(a);
    level(x);
    for (a = cdr(a); a != NIL; a = cdr(a)) {
        obj y = car(a);
        int c = n_cmp(x, y);
        if (!(n == P_LT ? c < 0 : n == P_GT ? c > 0 : n == P_NUMEQ ? c == 0 :
              n == P_LE ? c <= 0 : c >= 0)) return NIL;
        x = y;
    }
    return T;
}

static double real(obj x) { return to_double(x); }

static u32 seed = 12345;

static obj prim(u32 n, obj a)
{
    obj a1 = car(a), a2 = car(cdr(a));
    i32 v;
    switch (n) {
    case P_CAR:     return car(a1);
    case P_CDR:     return cdr(a1);
    case P_CONS:    return cons(a1, a2);
    case P_ATOM:    return boolean(!CONSP(a1));
    case P_EQ:      return boolean(n_eqv(a1, a2));
    case P_EQUAL:   return boolean(equal(a1, a2));
    case P_NUMBERP: return boolean(NUMP(a1));
    case P_INTEGERP: return boolean(is_int(a1));
    case P_RATIONALP: return boolean(NUMP(a1) && level(a1) < 2);
    case P_FLOATP:  return boolean(NUMP(a1) && level(a1) == 2);
    case P_LIST:    return a;
    case P_NOT:     return boolean(a1 == NIL);
    case P_ADD: {
        obj r = MKFIX(0);
        for (; a != NIL; a = cdr(a)) r = n_add(r, car(a));
        return r;
    }
    case P_MUL: {
        obj r = MKFIX(1);
        for (; a != NIL; a = cdr(a)) r = n_mul(r, car(a));
        return r;
    }
    case P_SUB:
    case P_DIV: {
        obj r = a1;
        a = cdr(a);
        if (a == NIL) return n == P_SUB ? n_neg(r) : n_div(MKFIX(1), r);
        for (level(r); a != NIL; a = cdr(a))
            r = n == P_SUB ? n_sub(r, car(a)) : n_div(r, car(a));
        return r;
    }
    case P_QUOTIENT: return i_div(a1, a2, 0);
    case P_REM:     return i_div(a1, a2, 1);
    case P_MOD:     return i_floordiv(a1, a2, 1);
    case P_FLOOR:   return n_round(a2 == NIL ? a1 : n_div(a1, a2), R_FLOOR);
    case P_CEILING: return n_round(a2 == NIL ? a1 : n_div(a1, a2), R_CEILING);
    case P_ROUND:   return n_round(a2 == NIL ? a1 : n_div(a1, a2), R_ROUND);
    case P_TRUNCATE: return n_round(a2 == NIL ? a1 : n_div(a1, a2), R_TRUNCATE);
    case P_ABS:     return n_sign(a1) < 0 ? n_neg(a1) : a1;
    case P_MIN:
    case P_MAX: {
        obj r = a1;
        for (level(r), a = cdr(a); a != NIL; a = cdr(a)) {
            int c = n_cmp(car(a), r);
            if (n == P_MIN ? c < 0 : c > 0) r = car(a);
        }
        return r;
    }
    case P_GCD: {
        obj r = MKFIX(0);
        for (; a != NIL; a = cdr(a)) r = i_gcd(r, car(a));
        return r;
    }
    case P_NUMERATOR:   level(a1); return numer(a1);
    case P_DENOMINATOR: level(a1); return denom(a1);
    case P_FLOAT:   return level(a1) == 2 ? a1 : mkflo(to_double(a1));
    case P_RATIONAL: return n_rational(a1);
    case P_SQRT:    return n_sqrt(a1);
    case P_ISQRT:
        if (!is_int(a1) || i_sign(a1) < 0) fail("not a whole number >= 0:", a1);
        to_big(a1, B1); big_isqrt(B2, B1);
        return from_big(B2);
    case P_SIN:     return mkflo(f_sin(real(a1)));
    case P_COS:     return mkflo(f_cos(real(a1)));
    case P_TAN:     return mkflo(f_tan(real(a1)));
    case P_ATAN:    return mkflo(f_atan2(real(a1), a2 == NIL ? 1.0 : real(a2)));
    case P_EXP:     return mkflo(f_exp(real(a1)));
    case P_LOG: {
        double x = real(a1);
        if (x <= 0) fail("log of a number <= 0:", a1);
        if (a2 == NIL) return mkflo(f_log(x));
        return mkflo(f_log(x) / f_log(real(a2)));
    }
    case P_EXPT:    level(a2); return n_expt(a1, a2);
    case P_RANDOM:                               /* 0 <= result < a1 */
        seed = seed * 1103515245u + 12345u + plat_ticks();
        if (level(a1) == 2) return mkflo(real(a1) * (seed >> 8) / 16777216.0);
        if (!FIXP(a1) || FIXVAL(a1) <= 0) fail("RANDOM wants a whole number > 0:", a1);
        return MKFIX((i32)((seed >> 8) % (u32)FIXVAL(a1)));
    case P_LT: case P_GT: case P_NUMEQ: case P_LE: case P_GE:
        return compare(n, a);
    case P_LOGAND:  return MKFIX(num(a1) & num(a2));
    case P_LOGIOR:  return MKFIX(num(a1) | num(a2));
    case P_LOGXOR:  return MKFIX(num(a1) ^ num(a2));
    case P_ASH:
        v = num(a2);
        if (v > 30) return MKFIX(0);
        if (v < -30) return MKFIX(num(a1) < 0 ? -1 : 0);
        return MKFIX(v >= 0 ? (i32)((u32)num(a1) << v) : num(a1) >> -v);
    case P_PRINT:   print(a1); out('\n'); return a1;
    case P_PRINC:   print(a1); return a1;
    case P_EMIT:    out(num(a1)); return a1;
    case P_KEY:     return MKFIX(plat_getkey());
    case P_RAWKEY:  return MKFIX(plat_rawkey());
    case P_SYMBOLP: return boolean(SYMP(a1));
    case P_SYMLT: {
        const char *x, *y;
        if (!SYMP(a1) || !SYMP(a2)) fail0("SYMLT wants two symbols");
        x = names + syms[IDX(a1)].name; y = names + syms[IDX(a2)].name;
        while (*x && *x == *y) x++, y++;
        return boolean((u8)*x < (u8)*y);
    }
    case P_BOUNDP:  return boolean(SYMP(a1) && (syms[IDX(a1)].val != UNBOUND || syms[IDX(a1)].prim));
    case P_MPRINT:  m_print(a1, 0); return a1;
    case P_ERROR: {                 /* (ERROR 'CANNOT-SOLVE x): "cannot solve: x" */
        static char msg[64];
        const char *s = SYMP(a1) ? names + syms[IDX(a1)].name : "error";
        u32 i;
        for (i = 0; s[i] && i < sizeof msg - 2; i++)
            msg[i] = s[i] == '-' ? ' ' : (s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i];
        if (cdr(a) != NIL) msg[i++] = ':';
        msg[i] = 0;
        fail(msg, cdr(a) != NIL ? a2 : UNBOUND);
    }
    case P_MATH:    set_mode(a == NIL || a1 != NIL); return msym("%NOTHING");
    case P_LINE: {
        obj l = cdr(cdr(a));
        gline(num(a1), num(a2), num(car(l)), num(car(cdr(l))), num(car(cdr(cdr(l)))));
        return T;
    }
    case P_RECT: {
        obj l = cdr(cdr(a));
        i32 x, y, w = num(car(l)), h = num(car(cdr(l)));
        u32 c = num(car(cdr(cdr(l))));
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) gpixel(num(a1) + x, num(a2) + y, c);
        return T;
    }
    case P_GPRINT: {
        obj l = cdr(cdr(a));
        return MKFIX(gprint(num(a1), num(a2), car(l), num(car(cdr(l)))));
    }
    case P_RAWSCAN: {
        u8 b[16];
        int k = plat_scancodes(b);
        obj l = NIL;
        while (k-- > 0) l = cons(MKFIX(b[k]), l);
        return l;
    }
    case P_KEYP:    return boolean(plat_keyp());
    case P_PEEK:    return MKFIX(plat_peek(num(a1)));
    case P_POKE:    plat_poke(num(a1), num(a2)); return a2;
    case P_IN:      return MKFIX(plat_in(num(a1)));
    case P_OUT:     plat_out(num(a1), num(a2)); return a2;
    case P_MODE:
        plat_mode(num(a1));
        if (plat_has_gui) { if ((num(a1) & 0x7F) == 3) term_redraw(); else term_hide(2); }
        return a1;
    case P_TICKS:   return MKFIX(plat_ticks() & 0x3FFFFFFF);
    case P_EVAL:    return eval(a1, NIL);
    case P_APPLY:   return apply(a1, a2);
    case P_SAVE:    return save();
    case P_LOAD:    return MKFIX(load_file(a == NIL ? SAVED : file_arg(a1)));
    case P_DIR:     return dir();
    case P_ROOM:    gc(); return MKFIX(nfree);
    case P_DEFINED: {
        obj l = NIL;
        u32 i;
        for (i = nsyms; i-- > NSPECIAL;)
            if (syms[i].val != UNBOUND && syms[i].val != syms[i].boot) l = cons(MKSYM(i), l);
        return l;
    }
    case P_FILES: return open_gui(1, 0);
    case P_HOME:  return open_gui(0, 0);
    case P_EDIT:  return open_gui(2, file_arg(a1));
    }
    fail0("bad primitive");
}

/* ---------- line editor and REPL ---------- */

static void echo(int c) { if (plat_echo) plat_putc(c); }

static int input_done(void)
{
    const char *p;
    int depth = 0, any = 0;
    for (p = line; *p; p++) {
        if (*p == ';') { while (p[1] && p[1] != '\n') p++; continue; }
        if (*p == '(') depth++;
        else if (*p == ')') depth--;
        if (*p != ' ' && *p != '\n') any = 1;
    }
    return any && depth <= 0;
}

static void read_input(void)
{
    u32 len = 0, line_start = 0;
    int c;
    make_prompt();
    if (plat_has_gui) {
        for (;;) {
            int k;
            term_math(math_mode, math_prompt);
            k = term_read(line, LINEMAX);
            if (k == K_F1) open_gui(0, 0);
            else if (k == K_F3) set_mode(!math_mode);
            else return;
            make_prompt();
        }
    }
    puts_(math_mode ? math_prompt : "* ");
    for (;;) {
        c = plat_getkey();
        if (c == '\r' || c == '\n') {
            echo('\n');
            line[len++] = '\n';
            line[len] = 0;
            if (input_done()) return;
            if (len == 1) { len = 0; puts_("* "); }
            line_start = len;
        } else if (c == 8 || c == 127) {
            if (len > line_start) { len--; echo(8); echo(' '); echo(8); }
        } else if (c == K_F2) {         /* layout switched: say so, retype */
            u32 i;
            puts_(plat_layout() ? "\n[keyboard: Latin American]\n* "
                                : "\n[keyboard: US]\n* ");
            for (i = 0; i < len; i++) echo(line[i] == '\n' ? ' ' : line[i]);
        } else if (c == 27) {           /* ESC throws the input away */
            len = line_start = 0;
            echo('\n');
            puts_("* ");
        } else {
            if (c == '\t') c = ' ';
            if (c >= 32 && c < 127 && len < LINEMAX - 2) {
                line[len++] = c;
                echo(c);
            }
        }
    }
}

static const char prelude[] =
    "(DEFINE NULL (LAMBDA (X) (EQ X NIL)))"
    "(DEFINE CADR (LAMBDA (X) (CAR (CDR X))))"
    "(DEFINE LENGTH (LAMBDA (L) (%LEN L 0)))"
    "(DEFINE %LEN (LAMBDA (L N) (IF L (%LEN (CDR L) (+ N 1)) N)))"
    "(DEFINE APPEND (LAMBDA (A B) (IF A (CONS (CAR A) (APPEND (CDR A) B)) B)))"
    "(DEFINE REVERSE (LAMBDA (L) (%REV L NIL)))"
    "(DEFINE %REV (LAMBDA (L R) (IF L (%REV (CDR L) (CONS (CAR L) R)) R)))"
    "(DEFINE MAP (LAMBDA (F L) (IF L (CONS (F (CAR L)) (MAP F (CDR L))) NIL)))"
    "(DEFINE NTH (LAMBDA (N L) (IF (= N 0) (CAR L) (NTH (- N 1) (CDR L)))))"
    /* hardware */
    "(DEFINE PI 3.14159265358979)"
    "(DEFINE ZEROP (LAMBDA (X) (= X 0)))"
    "(DEFINE BEEP (LAMBDA (HZ) (LET ((D (QUOTIENT 1193180 (ROUND HZ))))"
    "  (OUT 67 182) (OUT 66 (LOGAND D 255)) (OUT 66 (ASH D -8))"
    "  (OUT 97 (LOGIOR (IN 97) 3)))))"
    "(DEFINE HUSH (LAMBDA () (OUT 97 (LOGAND (IN 97) 252))))"
    "(DEFINE WAIT (LAMBDA (N) (%WAIT (+ (TICKS) N))))"
    "(DEFINE %WAIT (LAMBDA (E) (IF (< (TICKS) E) (%WAIT E) E)))"
    /* what the BIOS says about each key, until Esc */
    "(DEFINE KEYTEST (LAMBDA () (RAWSCAN) (%KEYTEST)))"
    "(DEFINE %KEYTEST (LAMBDA () (LET ((K (RAWKEY)))"
    "  (PRINT (LIST 'SCAN (ASH K -8) 'CHAR (LOGAND K 255)"
    "               'FLAGS (PEEK 1047) (PEEK 1048) (PEEK 1174) 'RAW (RAWSCAN)))"
    "  (IF (= K 283) 'DONE (%KEYTEST)))))"
    "(DEFINE GRAPHICS (LAMBDA () (MODE 19)))"
    "(DEFINE TEXT (LAMBDA () (MODE 3)))"
    "(DEFINE PIXEL (LAMBDA (X Y C) (POKE (+ 655360 (+ X (* Y 320))) C)))";

/* Zero the unused stack below the caller. Left alone, stale words from
   earlier (or aborted) evaluations look like live objects to the GC and
   can pin large dead structures forever. */
static __attribute__((noinline)) void wipe_stack(void)
{
    volatile char here;
    volatile char *p = &here - 64;
    while ((uptr)p > stack_limit) *p-- = 0;
}

static int phase, boot_file, boot_count;
extern const char cas_src[];
static int boot_order[FS_FILES];

static int is_lisp_file(const char *s)
{
    u32 n = str_len(s);
    return n > 5 && fs_same_name(s + n - 5, ".lisp");
}

static __attribute__((noinline)) void run(void)
{
    obj x;
    loading = 0;
    loadtop = 0;
    if (phase == 0) {
        phase = 1;
        run_text(prelude);
        loading = "the algebra system";
        run_text(cas_src);
        loading = 0;
        {                               /* remember what's built in */
            u32 i;
            for (i = 0; i < nsyms; i++) syms[i].boot = syms[i].val;
        }
    }
    if (phase == 1) {
        int err = fs_mount();
        phase = 2;
        if (plat_has_gui) {
            int r;
            term_hide(1);
            r = gui_home();
            gui_run = 0;                /* every program is loaded below anyway */
            plat_mode(3);
            math_mode = r == 2;
            make_prompt();
            term_math(math_mode, math_prompt);
            term_redraw();
        }
        if (math_mode) set_mode(1);     /* opened as Math: its own help */
        else {
            color(DIM);
            puts_("MOTHLISP Workbench. (HOME) menu, (FILES) files, (SAVE) keeps definitions,\n"
                  "ESC stops a running program.\n");
            color(TEXT);
        }
        if (err) { color(RED); puts_("file system: "); puts_(fs_error(err)); out('\n'); color(TEXT); }
        /* every .lisp file is loaded at startup: saved.lisp first, so
           files you wrote yourself win over older saved definitions */
        boot_count = fs_list(boot_order);
        for (boot_file = 0; boot_file < boot_count; boot_file++)
            if (fs_same_name(fs_name(boot_order[boot_file]), SAVED)) {
                int t = boot_order[0];
                boot_order[0] = boot_order[boot_file];
                boot_order[boot_file] = t;
            }
        boot_file = 0;
    }
    while (boot_file < boot_count) {    /* resumes here after an error */
        const char *name = fs_name(boot_order[boot_file++]);
        if (!is_lisp_file(name)) continue;
        x = MKFIX(load_file(name));
        color(DIM);
        puts_("loaded ");
        puts_(name);
        puts_(": ");
        print(x);
        puts_(x == MKFIX(1) ? " form\n" : " forms\n");
        color(TEXT);
    }
    for (;;) {
        read_input();
        if (math_mode) { run_math(); continue; }
        rp = line;
        for (;;) {
            skip();
            if (!*rp) break;
            x = read_obj();
            wipe_stack();
            x = eval(x, NIL);
            if (x == msym("%NOTHING")) continue;
            color(BLUE);
            print(x);
            color(TEXT);
            out('\n');
        }
    }
}

static void init(void)
{
    u8 *m = plat_arena();
    u32 i;
    cells = (obj *)m;      m += ncells * 8;
    mstack = (obj *)m;     m += (ncells + 1) * 4;
    marks = m;             m += ncells;
    syms = (struct sym *)m; m += MAXSYMS * sizeof(struct sym);
    names = (char *)m;     m += NAMESZ;
    tbuf = (char *)m;      m += TBUF_SIZE;
    loadbuf = (char *)m;   m += LOADBUF_SIZE;
    line = (char *)m;      m += LINEMAX;
    B1 = (big *)m;         m += sizeof(big);
    B2 = (big *)m;         m += sizeof(big);
    B3 = (big *)m;         m += sizeof(big);
    PB = (big *)m;         m += sizeof(big);
    numdig = (char *)m;    m += NUMDIG;
    num_init(m);           m += NUM_MEMORY;
    gui_init(m);           m += GUI_MEMORY;
    term_init(m);          m += TERM_MEMORY;
    console = plat_has_gui ? term_putc : plat_putc;
    out = err_out = console;
    for (i = 0; i < ncells; i++) marks[i] = 0;
    sweep();
    for (i = 0; i < NSPECIAL; i++)
        intern(special_names[i], str_len(special_names[i]));
    for (i = 1; i < NPRIMS; i++)
        syms[IDX(intern(prim_names[i], str_len(prim_names[i])))].prim = i;
    syms[IDX(intern("NOTES", 5))].prim = P_FILES;      /* the old name */
}

void lisp_main(void)
{
    volatile char here = 0;
    stack_bottom = (uptr)&here;
    stack_limit = stack_bottom - plat_stack_size();
    init();
    __builtin_setjmp(errjmp);   /* errors land here, then run() resumes */
    /* After an error the callee-saved registers still hold values from
       the aborted computation; run() would save them on the stack, where
       the GC would see them forever. Zero them first. */
#if defined(__x86_64__)
    __asm__ volatile("xor %%ebx, %%ebx\n\txor %%r12d, %%r12d\n\t"
                     "xor %%r13d, %%r13d\n\txor %%r14d, %%r14d\n\t"
                     "xor %%r15d, %%r15d"
                     ::: "rbx", "r12", "r13", "r14", "r15");
#elif defined(__i386__)
    __asm__ volatile("xorl %%ebx, %%ebx\n\txorl %%esi, %%esi\n\t"
                     "xorl %%edi, %%edi" ::: "ebx", "esi", "edi");
#endif
    run();
}
