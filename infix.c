/* Maxima-style maths notation, included by lisp.c.

   Reading turns  2*x^2 - sin(x)/3  into the Lisp tree the algebra code
   (cas.lisp) works on:
     a + b   (+ a b)            a - b   (+ a (* -1 b))     -a  (* -1 a)
     a * b   (* a b)            a / b   (* a (^ b -1))     a^b (^ a b)
     f(a, b) (F A B)            [a, b]  (%LIST A B)        n!  (FACTORIAL N)
     a = b   (= a b)   also # < > <= >=
     x : e   (%SET X E)         f(x) := e   (%DEFINE (F X) E)
     e, x=2, numer              (%EV E (= X 2) NUMER)
   Statements end with ; (show the result) or $ (don't).

   Printing does the reverse, in one line: polynomials from the highest
   power down, negative powers as division, sqrt for ^(1/2). */

static const char *mp;              /* reader position */

static int m_space(int c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
static int m_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '%'; }
static int m_digit(int c) { return c >= '0' && c <= '9'; }

static void m_skip(void) { while (m_space(*mp)) mp++; }

static int m_peek(const char *op)          /* is the next token op? */
{
    u32 i;
    m_skip();
    for (i = 0; op[i]; i++) if (mp[i] != op[i]) return 0;
    if (op[0] == ':' && !op[1] && mp[1] == '=') return 0;
    if ((op[0] == '<' || op[0] == '>') && !op[1] && mp[1] == '=') return 0;
    if (op[0] == '*' && !op[1] && mp[1] == '*') return 0;
    return 1;
}

static int m_eat(const char *op)
{
    u32 n = 0;
    if (!m_peek(op)) return 0;
    while (op[n]) n++;
    mp += n;
    return 1;
}

static void m_expect(const char *op, const char *what)
{
    if (!m_eat(op)) fail0(what);
}

static obj list2(obj a, obj b) { return cons(a, cons(b, NIL)); }
static obj list3(obj a, obj b, obj c) { return cons(a, list2(b, c)); }
static obj msym(const char *s) { u32 n = 0; while (s[n]) n++; return intern(s, n); }

static obj reverse_list(obj l)
{
    obj r = NIL;
    for (; CONSP(l) && l != UNBOUND; l = CDR(l)) r = cons(CAR(l), r);
    return r;
}

static obj m_neg(obj x)
{
    if (NUMP(x)) return n_neg(x);
    return list3(msym("*"), MKFIX(-1), x);
}

static obj m_expr(void);

static obj m_args(const char *close)       /* a, b, c ) */
{
    obj head = NIL, tail = NIL, x;
    if (m_eat(close)) return NIL;
    for (;;) {
        x = m_expr();
        x = cons(x, NIL);
        if (tail == NIL) head = x; else CDR(tail) = x;
        tail = x;
        if (m_eat(close)) return head;
        m_expect(",", close[0] == ')' ? "expected , or )" : "expected , or ]");
    }
}

static obj m_primary(void)
{
    obj x;
    m_skip();
    if (m_eat("(")) { x = m_expr(); m_expect(")", "expected )"); return x; }
    if (m_eat("[")) return cons(msym("%LIST"), m_args("]"));
    if (m_digit(*mp) || (*mp == '.' && m_digit(mp[1]))) {
        const char *s = mp;
        while (m_digit(*mp)) mp++;
        if (*mp == '.') { mp++; while (m_digit(*mp)) mp++; }
        if ((*mp == 'e' || *mp == 'E') &&
            (m_digit(mp[1]) || ((mp[1] == '-' || mp[1] == '+') && m_digit(mp[2])))) {
            mp += 2;
            while (m_digit(*mp)) mp++;
        }
        if (!parse_number(s, (u32)(mp - s), &x)) fail0("bad number");
        return x;
    }
    if (m_alpha(*mp)) {
        char up[64];
        u32 n = 0;
        while (m_alpha(*mp) || m_digit(*mp)) {
            if (n >= sizeof up) fail0("name too long");
            up[n++] = (*mp >= 'a' && *mp <= 'z') ? *mp - 32 : *mp;
            mp++;
        }
        x = intern(up, n);
        if (x == T) x = msym("%T");             /* t and nil are ordinary names here */
        else if (x == NIL) x = msym("%NIL");
        else if (x == msym("TRUE")) x = T;
        else if (x == msym("FALSE")) x = NIL;
        if (m_peek("(") ) { mp++; m_skip(); return cons(x, m_args(")")); }
        return x;
    }
    if (*mp == '\'') { mp++; return list2(MKSYM(S_QUOTE), m_primary()); }
    if (!*mp || *mp == ';' || *mp == '$') fail0("expression ends too soon");
    {
        static char msg[] = "unexpected  ";
        msg[11] = *mp;
        fail0(msg);
    }
}

static obj m_postfix(void)
{
    obj x = m_primary();
    while (m_peek("!") ) { mp++; x = list2(msym("FACTORIAL"), x); }
    return x;
}

static obj m_unary(void);

static obj m_power(void)
{
    obj x = m_postfix();
    if (m_eat("^") || m_eat("**")) {
        obj e = m_unary();                  /* right to left: 2^3^2 is 2^9 */
        return list3(msym("^"), x, e);
    }
    return x;
}

static obj m_unary(void)
{
    if (m_eat("-")) return m_neg(m_unary());
    if (m_eat("+")) return m_unary();
    return m_power();
}

static obj m_term(void)
{
    obj x = m_unary();
    for (;;) {
        if (m_eat("*")) x = list3(msym("*"), x, m_unary());
        else if (m_eat("/")) {
            obj d = m_unary();
            x = list3(msym("*"), x, list3(msym("^"), d, MKFIX(-1)));
        } else return x;
    }
}

static obj m_sum(void)
{
    obj x = m_term();
    for (;;) {
        if (m_eat("+")) x = list3(msym("+"), x, m_term());
        else if (m_eat("-")) x = list3(msym("+"), x, m_neg(m_term()));
        else return x;
    }
}

static obj m_relation(void)
{
    static const char *const ops[6] = { "<=", ">=", "=", "#", "<", ">" };
    static const char *const names[6] = { "<=", ">=", "=", "%NEQ", "<", ">" };
    obj x = m_sum();
    int i;
    for (i = 0; i < 6; i++)
        if (m_eat(ops[i])) return list3(msym(names[i]), x, m_sum());
    return x;
}

static obj m_expr(void)                     /* assignment is the loosest */
{
    obj x = m_relation();
    if (m_eat(":=")) return list3(msym("%DEFINE"), x, m_expr());
    if (m_eat(":")) return list3(msym("%SET"), x, m_expr());
    return x;
}

/* A whole input: statements separated by ; or $. Returns a list of
   them; a statement ending in $ is wrapped as (%QUIET e). */
static obj parse_math(const char *s)
{
    obj head = NIL, tail = NIL, x;
    mp = s;
    for (;;) {
        m_skip();
        if (!*mp) return head;
        x = m_expr();
        if (m_peek(",")) {                  /* e, x=2, numer */
            obj l = cons(x, NIL), t = l;
            while (m_eat(",")) { CDR(t) = cons(m_expr(), NIL); t = CDR(t); }
            x = cons(msym("%EV"), l);
        }
        m_skip();
        if (*mp == '$') { mp++; x = list2(msym("%QUIET"), x); }
        else if (*mp == ';') mp++;
        else if (*mp) {
            static char msg[] = "unexpected  ";
            msg[11] = *mp;
            fail0(msg);
        }
        x = cons(x, NIL);
        if (tail == NIL) head = x; else CDR(tail) = x;
        tail = x;
    }
}

/* ---------- printing ---------- */

static int is(obj x, const char *name)
{
    const char *n;
    u32 i;
    if (!SYMP(x)) return 0;
    n = names + syms[IDX(x)].name;
    for (i = 0; name[i]; i++) if (n[i] != name[i]) return 0;
    return !n[i];
}

static int head_is(obj x, const char *name) { return CONSP(x) && x != UNBOUND && is(CAR(x), name); }

static void m_print(obj e, int ctx);

static int half(obj x) { return NUMP(x) && level(x) == 1 && numer(x) == MKFIX(1) && denom(x) == MKFIX(2); }

static void m_name(obj s)
{
    const char *n = names + syms[IDX(s)].name;
    if (s == T) { puts_("true"); return; }
    if (s == NIL) { puts_("false"); return; }
    if (s == msym("%T")) { puts_("t"); return; }
    if (s == msym("%NIL")) { puts_("nil"); return; }
    for (; *n; n++) out(*n >= 'A' && *n <= 'Z' ? *n + 32 : *n);
}

/* how tightly an expression holds together, for brackets */
static int strength(obj e)
{
    if (NUMP(e)) {
        if (n_sign(e) < 0) return 30;
        if (level(e) == 1) return 20;
        return 100;
    }
    if (!CONSP(e) || e == UNBOUND) return 100;
    if (head_is(e, "+")) return 10;
    if (head_is(e, "*")) {
        obj c = car(CDR(e));
        return NUMP(c) && n_sign(c) < 0 ? 30 : 20;
    }
    if (head_is(e, "^")) {
        obj x = car(cdr(CDR(e)));
        if (NUMP(x) && n_sign(x) < 0) return 20;        /* printed as 1/... */
        if (half(x)) return 100;                        /* sqrt(...) */
        return 40;
    }
    if (head_is(e, "=") || head_is(e, "<") || head_is(e, ">") || head_is(e, "<=") ||
        head_is(e, ">=") || head_is(e, "%NEQ")) return 5;
    return 100;
}

static void m_wrap(obj e, int ctx)
{
    if (strength(e) < ctx) { out('('); m_print(e, 0); out(')'); }
    else m_print(e, ctx);
}

/* print factor lists: numerator over denominator */
static void m_factors(obj l, int in_den)
{
    int first = 1;
    for (; l != NIL; l = CDR(l)) {
        if (!first) out('*');
        first = 0;
        m_wrap(CAR(l), 21);
    }
    (void)in_den;
}

/* a product (list of factors), its sign flipped if negate */
static void m_product(obj f, int negate)
{
    obj c = MKFIX(1), num = NIL, den = NIL, l;
    u32 nn = 0, nd = 0;
    if (f != NIL && NUMP(CAR(f))) { c = CAR(f); f = CDR(f); }
    if (negate) c = n_neg(c);
    if (n_sign(c) < 0) { out('-'); c = n_neg(c); }
    for (l = f; l != NIL; l = CDR(l)) {            /* split, keeping order */
        obj x = CAR(l), e = head_is(x, "^") ? car(cdr(CDR(x))) : UNBOUND;
        if (e != UNBOUND && NUMP(e) && n_sign(e) < 0) {
            obj b = car(CDR(x)), p = n_neg(e);
            den = cons(p == MKFIX(1) ? b : list3(CAR(x), b, p), den);
            nd++;
        } else { num = cons(x, num); nn++; }
    }
    num = reverse_list(num);
    den = reverse_list(den);
    if (level(c) == 2) { num = cons(c, num); nn++; }
    else if (numer(c) != MKFIX(1) || !nn) { num = cons(numer(c), num); nn++; }
    if (level(c) < 2 && denom(c) != MKFIX(1)) { den = cons(denom(c), den); nd++; }
    m_factors(num, 0);
    if (nd) {
        out('/');
        if (nd == 1) m_wrap(CAR(den), 40);
        else { out('('); m_factors(den, 1); out(')'); }
    }
}

static int term_negative(obj t)
{
    if (NUMP(t)) return n_sign(t) < 0;
    if (head_is(t, "*")) { obj c = car(CDR(t)); return NUMP(c) && n_sign(c) < 0; }
    return 0;
}

static void m_term_print(obj t, int negate)
{
    if (NUMP(t)) { m_print(negate ? n_neg(t) : t, 21); return; }
    if (head_is(t, "*")) { m_product(CDR(t), negate); return; }
    m_wrap(t, 11);
}

static void m_args_print(obj l)
{
    for (; l != NIL; l = cdr(l)) {
        m_print(CAR(l), 0);
        if (CDR(l) != NIL) puts_(", ");
    }
}

static void m_print(obj e, int ctx)
{
    (void)ctx;
    if (stack_low()) { puts_("..."); return; }
    if (NUMP(e)) { print(e); return; }
    if (SYMP(e)) { m_name(e); return; }
    if (!CONSP(e) || e == UNBOUND) { print(e); return; }
    if (head_is(e, "+")) {                         /* highest powers first */
        obj t = reverse_list(CDR(e)), l;
        int first = 1;
        if (term_negative(CAR(t)) && CDR(t) != NIL && CDR(CDR(t)) == NIL)   /* 1 - x, not -x */
            for (l = CDR(t); l != NIL; l = CDR(l))
                if (!term_negative(CAR(l))) {
                    obj p = CAR(l), r = NIL, k;
                    for (k = t; k != NIL; k = CDR(k)) if (k != l) r = cons(CAR(k), r);
                    t = cons(p, reverse_list(r));
                    break;
                }
        for (; t != NIL; t = CDR(t)) {
            int neg = term_negative(CAR(t));
            if (first) { if (neg) out('-'); }
            else puts_(neg ? " - " : " + ");
            m_term_print(CAR(t), neg);
            first = 0;
        }
        return;
    }
    if (head_is(e, "*")) { m_product(CDR(e), 0); return; }
    if (head_is(e, "^")) {
        obj b = car(CDR(e)), x = car(cdr(CDR(e)));
        if (half(x)) { puts_("sqrt("); m_print(b, 0); out(')'); return; }
        if (NUMP(x) && n_sign(x) < 0) { m_product(cons(e, NIL), 0); return; }
        m_wrap(b, 41);
        out('^');
        m_wrap(x, 41);
        return;
    }
    if (head_is(e, "%LIST")) { out('['); m_args_print(CDR(e)); out(']'); return; }
    if (strength(e) == 5) {
        static const char *const ops[6] = { "=", "<", ">", "<=", ">=", "%NEQ" };
        static const char *const shown[6] = { " = ", " < ", " > ", " <= ", " >= ", " # " };
        int i;
        m_wrap(car(CDR(e)), 6);
        for (i = 0; i < 6; i++) if (is(CAR(e), ops[i])) puts_(shown[i]);
        m_wrap(car(cdr(CDR(e))), 6);
        return;
    }
    if (head_is(e, "%DEFINE")) { m_print(car(CDR(e)), 0); puts_(" := "); m_print(car(cdr(CDR(e))), 0); return; }
    if (head_is(e, "FACTORIAL")) { m_wrap(car(CDR(e)), 41); out('!'); return; }
    if (head_is(e, "QUOTE")) { out('\''); m_print(car(CDR(e)), 100); return; }
    if (SYMP(CAR(e))) { m_name(CAR(e)); out('('); m_args_print(CDR(e)); out(')'); return; }
    print(e);
}
