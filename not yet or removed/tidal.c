/* tidal.c -- Strudel/Tidal-style pattern sequencer for Pd
 *
 * Model: a Pattern is a pure function  query([b,e)) -> haps  with exact
 * rational time. '*' and '/' wrap the query (time * f) and the haps (time / f).
 *
 * Syntax
 *   - `*` / `/` take a positive rational literal (3, 1.5, 0.25 ... parsed exactly)
 *   - `~` and `-` are rests, "a!" = a a, "a!3" = a a a, "a ! !" = a a a
 *   - `,` inside or outside [] is a stack. In Pd it must be typed as "\,"
 *   - `a@3` / `_` elongate a step: @w adds w-1, `_` adds 1 ("a _ b" = "a@2 b"; "a@3 _" = 4).
 *     `!` resets the elongation and the extra length is shared by the copies:
 *     "a!2@2 b" = widths 3:3:2, "a@2!2 b" = thirds. @0 counts as 1.
 *     (these rules were taken from running Strudel 1.1.0, not from mini.mjs alone)
 *   - `<a b c>` alternation: one step per cycle. Each comma-separated branch is a
 *     sequence slowed by its total weight ("<a@3 b>" = a for 3 cycles, then b), the
 *     branches are stacked ("<a b, c d e>"). It is a term like `[ ]`: it takes
 *     `*` `/` `!` `@` `_`. An empty `< >` is a parse error (as in Strudel).
 * Deferred: %  {}  patterned arguments  ?  (  ) euclid
 *
 * Messages:  list <mini...> | start | stop | reset | cps <f> | tick <ms>
 *            query <b> <e> [onsets]   (debug: prints haps to the Pd window;
 *                                      "onsets" keeps only haps starting in the window)
 *            dump            (debug: prints the parsed tree, indented)
 * Outlets:   left: onset value (float or symbol);  right: whole duration in
 *            cycles (float), sent just before the value.
 */

#include "m_pd.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ======================= rational time =======================

typedef struct { int64_t n, d; } t_rat;      // normalized: d > 0, gcd = 1
static int g_rat_ovf;                        // sticky overflow flag

static t_rat rat_make(__int128 n, __int128 d){
    if(d == 0){ g_rat_ovf = 1; return (t_rat){0, 1}; }
    if(d < 0){ n = -n; d = -d; }
    __int128 a = n < 0 ? -n : n, b = d;
    while(b){ __int128 t = a % b; a = b; b = t; }
    if(a > 1){ n /= a; d /= a; }
    if(n > INT64_MAX || n < INT64_MIN || d > INT64_MAX){
        g_rat_ovf = 1;
        return (t_rat){0, 1};
    }
    return (t_rat){(int64_t)n, (int64_t)d};
}
static t_rat rat_int(int64_t n){ return (t_rat){n, 1}; }
static t_rat rat_add(t_rat a, t_rat b){ return rat_make((__int128)a.n*b.d + (__int128)b.n*a.d, (__int128)a.d*b.d); }
static t_rat rat_sub(t_rat a, t_rat b){ return rat_make((__int128)a.n*b.d - (__int128)b.n*a.d, (__int128)a.d*b.d); }
static t_rat rat_mul(t_rat a, t_rat b){ return rat_make((__int128)a.n*b.n, (__int128)a.d*b.d); }
static t_rat rat_div(t_rat a, t_rat b){ return rat_make((__int128)a.n*b.d, (__int128)a.d*b.n); }
static int rat_cmp(t_rat a, t_rat b){
    __int128 l = (__int128)a.n*b.d, r = (__int128)b.n*a.d;
    return (l > r) - (l < r);
}
static int64_t rat_floor(t_rat a){
    int64_t q = a.n / a.d;
    return (a.n % a.d != 0 && a.n < 0) ? q - 1 : q;
}
static t_rat rat_min(t_rat a, t_rat b){ return rat_cmp(a, b) <= 0 ? a : b; }
static t_rat rat_max(t_rat a, t_rat b){ return rat_cmp(a, b) >= 0 ? a : b; }
static double rat_f(t_rat a){ return (double)a.n / (double)a.d; }
/* (t - src0) * k + dst0 : fast and seq steps are both this map */
static t_rat rat_aff(t_rat t, t_rat src0, t_rat k, t_rat dst0){
    return rat_add(rat_mul(rat_sub(t, src0), k), dst0);
}
static void rat_str(t_rat a, char *buf, size_t n){
    if(a.d == 1) snprintf(buf, n, "%lld", (long long)a.n);
    else snprintf(buf, n, "%lld/%lld", (long long)a.n, (long long)a.d);
}

// ======================= spans / haps =======================

typedef struct { t_rat b, e; } t_span;       // half-open [b, e)
typedef struct {
    t_span whole; int has_whole;
    t_span part;
    t_atom value;
} t_hap;
typedef struct { t_hap *v; int n, cap; } t_haps;

static void haps_push(t_haps *h, t_hap x){
    if(h->n == h->cap){
        h->cap = h->cap ? h->cap * 2 : 64;
        h->v = (t_hap *)realloc(h->v, sizeof(t_hap) * h->cap);
    }
    h->v[h->n++] = x;
}

static void remap(t_haps *out, int from, t_rat src0, t_rat k, t_rat dst0){
    for(int i = from; i < out->n; i++){
        t_hap *h = &out->v[i];
        h->part.b = rat_aff(h->part.b, src0, k, dst0);
        h->part.e = rat_aff(h->part.e, src0, k, dst0);
        if(h->has_whole){
            h->whole.b = rat_aff(h->whole.b, src0, k, dst0);
            h->whole.e = rat_aff(h->whole.e, src0, k, dst0);
        }
    }
}

// ======================= pattern nodes =======================

enum { PAT_SILENCE, PAT_PURE, PAT_FAST, PAT_SEQ, PAT_STACK };

typedef struct _pat t_pat;
typedef void (*t_pat_query)(const t_pat *p, t_span q, t_haps *out);

struct _pat {
    int kind;
    int rc;                                  // refcount: '!' shares nodes
    t_pat_query query;
    union {
        struct { t_atom value; }                          pure;
        struct { t_pat *kid; t_rat factor; }              fast;   // factor > 0
        struct { int n; t_pat **kid; t_rat *s, *w, *rw; } seq;    // start in [0,1), width, raw weight
        struct { int n; t_pat **kid; }                    stack;
    } u;
};

static t_pat *pat_ref(t_pat *p){ p->rc++; return p; }

static void pat_unref(t_pat *p){
    if(!p || --p->rc > 0) return;
    switch(p->kind){
    case PAT_FAST: pat_unref(p->u.fast.kid); break;
    case PAT_SEQ:
        for(int i = 0; i < p->u.seq.n; i++) pat_unref(p->u.seq.kid[i]);
        free(p->u.seq.kid); free(p->u.seq.s); free(p->u.seq.w); free(p->u.seq.rw);
        break;
    case PAT_STACK:
        for(int i = 0; i < p->u.stack.n; i++) pat_unref(p->u.stack.kid[i]);
        free(p->u.stack.kid);
        break;
    default: break;
    }
    free(p);
}

// ---- queries ----

static void silence_query(const t_pat *p, t_span q, t_haps *out){
    (void)p; (void)q; (void)out;
}

static void pure_query(const t_pat *p, t_span q, t_haps *out){
    for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf; ){
        int64_t c = rat_floor(b);
        t_rat e = rat_min(q.e, rat_int(c + 1));
        t_hap h;
        h.whole.b = rat_int(c); h.whole.e = rat_int(c + 1); h.has_whole = 1;
        h.part.b = b; h.part.e = e;
        h.value = p->u.pure.value;
        haps_push(out, h);
        b = e;
    }
}

static void fast_query(const t_pat *p, t_span q, t_haps *out){
    t_rat f = p->u.fast.factor, z = rat_int(0);
    int from = out->n;
    t_span iq = { rat_mul(q.b, f), rat_mul(q.e, f) };        /* query time * f */
    p->u.fast.kid->query(p->u.fast.kid, iq, out);
    remap(out, from, z, rat_div(rat_int(1), f), z);           /* hap time / f   */
}

static void stack_query(const t_pat *p, t_span q, t_haps *out){
    for(int i = 0; i < p->u.stack.n; i++)
        p->u.stack.kid[i]->query(p->u.stack.kid[i], q, out);
}

// step i of cycle c plays CHILD CYCLE c squeezed into [c+s, c+s+w)
// (same as Strudel's fastcat = slowcat + fast, incl. the cycle offset).
static void seq_query(const t_pat *p, t_span q, t_haps *out){
    for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf; ){
        int64_t c = rat_floor(b);
        t_rat cc = rat_int(c), e = rat_min(q.e, rat_int(c + 1));
        for(int i = 0; i < p->u.seq.n; i++){
            t_rat s = rat_add(cc, p->u.seq.s[i]), w = p->u.seq.w[i];
            t_span sub = { rat_max(b, s), rat_min(e, rat_add(s, w)) };
            if(rat_cmp(sub.b, sub.e) >= 0)
                continue;
            t_rat inv = rat_div(rat_int(1), w);
            t_span iq = { rat_aff(sub.b, s, inv, cc), rat_aff(sub.e, s, inv, cc) };
            int from = out->n;
            p->u.seq.kid[i]->query(p->u.seq.kid[i], iq, out);
            remap(out, from, cc, w, s);
        }
        b = e;
    }
}

// ---- constructors (steal references of their children) ----

static t_pat *pat_alloc(int kind, t_pat_query q){
    t_pat *p = (t_pat *)calloc(1, sizeof(t_pat));
    p->kind = kind; p->rc = 1; p->query = q;
    return p;
}
static t_pat *mk_silence(void){ return pat_alloc(PAT_SILENCE, silence_query); }
static t_pat *mk_pure(t_atom a){
    t_pat *p = pat_alloc(PAT_PURE, pure_query);
    p->u.pure.value = a;
    return p;
}
static t_pat *mk_fast(t_pat *kid, t_rat f){          // f > 0
    t_pat *p = pat_alloc(PAT_FAST, fast_query);
    p->u.fast.kid = kid; p->u.fast.factor = f;
    return p;
}
typedef struct { t_pat **v; t_rat *w; int n, cap; } t_plist;   // w: step weights (seq only)
static void plist_pushw(t_plist *l, t_pat *p, t_rat w){
    if(l->n == l->cap){
        l->cap = l->cap ? l->cap * 2 : 8;
        l->v = (t_pat **)realloc(l->v, sizeof(t_pat *) * l->cap);
        l->w = (t_rat *)realloc(l->w, sizeof(t_rat) * l->cap);
    }
    l->v[l->n] = p; l->w[l->n++] = w;
}
static void plist_push(t_plist *l, t_pat *p){ plist_pushw(l, p, rat_int(1)); }
// forget the arrays; keep_v: the caller took over v and the refs inside
static void plist_detach(t_plist *l, int keep_v){
    free(l->w);
    if(!keep_v) free(l->v);
    l->v = NULL; l->w = NULL; l->n = l->cap = 0;
}
static void plist_free(t_plist *l){
    for(int i = 0; i < l->n; i++) pat_unref(l->v[i]);
    plist_detach(l, 0);
}
// takes ownership of l->v and the refs inside; weights > 0, n >= 1.
// Same layout as Strudel's timeCat: step i = [sum(w[<i]), sum(w[<=i])) / sum(w)
static t_pat *mk_seq(t_plist *l){
    t_pat *p = pat_alloc(PAT_SEQ, seq_query);
    int n = l->n;
    t_rat total = rat_int(0), acc = rat_int(0);
    for(int i = 0; i < n; i++) total = rat_add(total, l->w[i]);
    p->u.seq.n = n; p->u.seq.kid = l->v;
    p->u.seq.s = (t_rat *)malloc(sizeof(t_rat) * n);
    p->u.seq.w = (t_rat *)malloc(sizeof(t_rat) * n);
    p->u.seq.rw = (t_rat *)malloc(sizeof(t_rat) * n);
    for(int i = 0; i < n; i++){
        p->u.seq.rw[i] = l->w[i];
        p->u.seq.s[i] = rat_div(acc, total);
        p->u.seq.w[i] = rat_div(l->w[i], total);
        acc = rat_add(acc, l->w[i]);
    }
    plist_detach(l, 1);
    return p;
}
static t_pat *mk_stack(t_plist *l){
    t_pat *p = pat_alloc(PAT_STACK, stack_query);
    p->u.stack.n = l->n; p->u.stack.kid = l->v;
    plist_detach(l, 1);
    return p;
}

/* ======================= mini-notation parser ======================= */
/*   stack := seq (',' seq)*
 *   seq   := step*
 *   step  := term ( '*' num | '/' num ) *   then any of  '!' num? | '@' num | '_'
 *            ('!' '@' '_' may also follow after spaces and apply to the previous step)
 *   term  := word | '[' stack ']' | '<' stack '>'     word '~' or '-' = rest
 *            '<' branch '>' = branch slowed by its total weight; each branch needs >= 1 step
 */

#define MAXDEPTH 64

typedef struct { const char *s; int i, depth; char err[160]; } t_parse;

static int p_fail(t_parse *P, const char *msg){
    if(!P->err[0]) snprintf(P->err, sizeof(P->err), "%s (at char %d)", msg, P->i);
    return 0;
}
static void p_ws(t_parse *P){ while(P->s[P->i] == ' ' || P->s[P->i] == '\t' || P->s[P->i] == '\n') P->i++; }
static int is_delim(char c){
    return c == 0 || c == ' ' || c == '\t' || c == '\n' || c == '[' || c == ']'
        || c == '<' || c == '>' || c == ',' || c == '*' || c == '/' || c == '!' || c == '@';
}

// exact decimal -> rational, no floats. digits[.digits]
static int p_num(t_parse *P, t_rat *out){
    int i = P->i;
    __int128 n = 0, d = 1;
    int nd = 0;
    while(P->s[i] >= '0' && P->s[i] <= '9'){ n = n * 10 + (P->s[i] - '0'); i++; nd++; if(nd > 15) return p_fail(P, "number too long"); }
    if(P->s[i] == '.'){
        i++;
        int nf = 0;
        while(P->s[i] >= '0' && P->s[i] <= '9'){
            n = n * 10 + (P->s[i] - '0'); d *= 10; i++; nf++; nd++;
            if(nf > 9) return p_fail(P, "too many decimals");
        }
        if(!nf) return p_fail(P, "digits expected after '.'");
    }
    if(!nd) return p_fail(P, "number expected");
    P->i = i;
    *out = rat_make(n, d);
    return !g_rat_ovf;
}

static t_pat *parse_stack(t_parse *P);
static t_pat *parse_seq(t_parse *P, t_rat *total);

static t_pat *parse_term(t_parse *P){
    char c = P->s[P->i];
    if(c == '['){
        P->i++;
        if(++P->depth > MAXDEPTH){ p_fail(P, "nesting too deep"); return NULL; }
        t_pat *p = parse_stack(P);
        P->depth--;
        if(!p) return NULL;
        p_ws(P);
        if(P->s[P->i] != ']'){ pat_unref(p); p_fail(P, "missing ']'"); return NULL; }
        P->i++;
        return p;
    }
    if(c == '<'){
        P->i++;
        if(++P->depth > MAXDEPTH){ p_fail(P, "nesting too deep"); return NULL; }
        t_plist L = {0};
        for(;;){
            t_rat tot = rat_int(0);
            t_pat *s = parse_seq(P, &tot);
            if(!s){ plist_free(&L); P->depth--; return NULL; }
            if(tot.n == 0){                              // no steps: Strudel's grammar needs one
                pat_unref(s); plist_free(&L); P->depth--;
                p_fail(P, "empty branch in '<>'");
                return NULL;
            }
            if(tot.n != 1 || tot.d != 1) s = mk_fast(s, rat_div(rat_int(1), tot));   // _slow(weight sum)
            plist_push(&L, s);
            p_ws(P);
            if(P->s[P->i] == ','){ P->i++; continue; }
            break;
        }
        P->depth--;
        if(P->s[P->i] != '>'){ plist_free(&L); p_fail(P, "missing '>'"); return NULL; }
        P->i++;
        if(L.n == 1){ t_pat *p = L.v[0]; plist_detach(&L, 0); return p; }
        return mk_stack(&L);
    }
    int st = P->i;
    while(!is_delim(P->s[P->i])) P->i++;
    int len = P->i - st;
    if(!len){ char m[40]; snprintf(m, sizeof m, "unexpected '%c'", c ? c : '$'); p_fail(P, m); return NULL; }
    char buf[MAXPDSTRING];
    if(len >= MAXPDSTRING) len = MAXPDSTRING - 1;
    memcpy(buf, P->s + st, len); buf[len] = 0;
    if(!strcmp(buf, "~") || !strcmp(buf, "-")) return mk_silence();
    t_atom a;
    char *end;
    double f = strtod(buf, &end);
    if(*end == 0 && end != buf) SETFLOAT(&a, (t_float)f);
    else SETSYMBOL(&a, gensym(buf));
    return mk_pure(a);
}

// One step as Strudel resolves it: a pattern with a copy count and an extra length.
//   '@w' adds w-1, '_' adds 1; '!' / '!n' add 1 / n-1 copies and reset the extra length.
// Every copy gets weight 1 + extra/copies (0 counts as 1, like `weight || 1` in mini.mjs).
// Rules checked against the output of Strudel 1.1.0, e.g. "a!2@2 b" = widths 3:3:2.
static int seq_flush(t_parse *P, t_plist *L, t_pat *cur, int reps, t_rat extra){
    if(!cur) return 1;
    t_rat w = rat_add(rat_int(1), rat_div(extra, rat_int(reps)));
    if(g_rat_ovf){ pat_unref(cur); return p_fail(P, "rational overflow"); }
    if(w.n == 0) w = rat_int(1);
    if(w.n < 0){ pat_unref(cur); return p_fail(P, "bad weight"); }
    plist_pushw(L, cur, w);
    for(int k = 1; k < reps; k++) plist_pushw(L, pat_ref(cur), w);
    return 1;
}

// '@', '_' or '!' at P->i, applied to the current step
static int step_op(t_parse *P, int *reps, t_rat *extra){
    char m = P->s[P->i++];
    if(m == '_'){ *extra = rat_add(*extra, rat_int(1)); return 1; }
    if(m == '@'){
        t_rat r;
        if(!p_num(P, &r)) return 0;
        *extra = rat_add(*extra, rat_sub(r, rat_int(1)));
        return !g_rat_ovf;
    }
    int add = 1;                                         // m == '!'
    if(P->s[P->i] >= '0' && P->s[P->i] <= '9'){
        t_rat r;
        if(!p_num(P, &r) || r.d != 1 || r.n < 1 || r.n > 1024) return p_fail(P, "bad '!' count");   // "!0" not supported
        add = (int)r.n - 1;
    }
    *reps += add;
    if(*reps > 1024) return p_fail(P, "too many repeats");
    *extra = rat_int(0);
    return 1;
}

static t_pat *parse_seq(t_parse *P, t_rat *total){
    t_plist L = {0};
    t_pat *cur = NULL;                                   // step being built
    int reps = 1;
    t_rat extra = rat_int(0);
    for(;;){
        p_ws(P);
        char c = P->s[P->i];
        if(c == 0 || c == ']' || c == '>' || c == ',') break;
        if(c == '!' || c == '@' || (c == '_' && is_delim(P->s[P->i + 1]))){
            // operator on the previous step; whitespace before it is fine ("a !2", "a _ _")
            if(!cur){ char m[48]; snprintf(m, sizeof m, "'%c' with nothing before it", c); p_fail(P, m); goto fail; }
            if(!step_op(P, &reps, &extra)) goto fail;
            continue;
        }
        { int ok = seq_flush(P, &L, cur, reps, extra); cur = NULL; if(!ok) goto fail; }
        cur = parse_term(P);
        if(!cur) goto fail;
        reps = 1; extra = rat_int(0);
        for(;;){                                         // operators attached to the term
            char m = P->s[P->i];
            if(m == '*' || m == '/'){
                P->i++;
                t_rat r;
                if(!p_num(P, &r)) goto fail;
                if(r.n == 0){ pat_unref(cur); cur = mk_silence(); continue; }   // fast 0 = silence
                cur = mk_fast(cur, m == '*' ? r : rat_div(rat_int(1), r));
            }
            else if(m == '!' || m == '@'){ if(!step_op(P, &reps, &extra)) goto fail; }
            else break;
        }
    }
    if(!seq_flush(P, &L, cur, reps, extra)){ cur = NULL; goto fail; }
    if(total){                                           // sum of step weights (0 = no steps)
        t_rat t = rat_int(0);
        for(int i = 0; i < L.n; i++) t = rat_add(t, L.w[i]);
        *total = t;
    }
    if(L.n == 0){ plist_free(&L); return mk_silence(); }
    if(L.n == 1){ t_pat *p = L.v[0]; plist_detach(&L, 0); return p; }
    return mk_seq(&L);
fail:
    if(cur) pat_unref(cur);
    plist_free(&L);
    return NULL;
}

static t_pat *parse_stack(t_parse *P){
    t_plist L = {0};
    for(;;){
        t_pat *s = parse_seq(P, NULL);
        if(!s){ plist_free(&L); return NULL; }
        plist_push(&L, s);
        p_ws(P);
        if(P->s[P->i] == ','){ P->i++; continue; }
        break;
    }
    if(L.n == 1){t_pat *p = L.v[0]; plist_detach(&L, 0); return p;}
    return mk_stack(&L);
}

// returns NULL + err filled on failure
static t_pat *mini_parse(const char *src, char *err, size_t errn){
    t_parse P; memset(&P, 0, sizeof P); P.s = src;
    g_rat_ovf = 0;
    t_pat *p = parse_stack(&P);
    if(p){
        p_ws(&P);
        if(P.s[P.i]){
            char m[40]; snprintf(m, sizeof m, "unexpected '%c'", P.s[P.i]);
            p_fail(&P, m);
            pat_unref(p); p = NULL;
        }
    }
    if(p && g_rat_ovf){ p_fail(&P, "rational overflow"); pat_unref(p); p = NULL; }
    if(!p)
        snprintf(err, errn, "%s", P.err[0] ? P.err : "parse error");
    return(p);
}

// ======================= Pd object =======================
#define QGRID 65536 // window edges are quantized to 1/QGRID cycle

static t_class *tidal_class;

typedef struct _tidal {
    t_object  x_obj;
    t_clock  *x_clock;
    t_pat    *x_root;
    t_haps    x_haps;
    t_rat     x_prev;           // end of the last queried window (exact)
    t_rat     x_anchor_cycle;
    double    x_anchor_time;    // logical time of the anchor
    double    x_cps;
    double    x_tick_ms;
    int       x_running;
    t_outlet *x_out_val, *x_out_dur;
} t_tidal;

// the single float -> rational conversion: where "now" lands in cycle time
static t_rat tidal_now_cycle(t_tidal *x){
    if(!x->x_running) return x->x_anchor_cycle;
    double ms = clock_gettimesince(x->x_anchor_time);
    int64_t q = (int64_t)(ms * x->x_cps * (QGRID / 1000.0));
    return rat_add(x->x_anchor_cycle, rat_make(q, QGRID));
}

static int hap_cmp(const void *a, const void *b){
    const t_hap *ha = (const t_hap *)a, *hb = (const t_hap *)b;
    return rat_cmp(ha->has_whole ? ha->whole.b : ha->part.b,
                   hb->has_whole ? hb->whole.b : hb->part.b);
}

static void tidal_window(t_tidal *x){
    t_rat end = tidal_now_cycle(x);
    if(rat_cmp(end, x->x_prev) <= 0) return;
    x->x_haps.n = 0; g_rat_ovf = 0;
    t_span w = { x->x_prev, end };
    x->x_root->query(x->x_root, w, &x->x_haps);
    if(g_rat_ovf){
        pd_error(x, "tidal: rational overflow, window dropped");
        x->x_prev = end;
        return;
    }
    qsort(x->x_haps.v, x->x_haps.n, sizeof(t_hap), hap_cmp);
    for(int i = 0; i < x->x_haps.n; i++){
        t_hap *h = &x->x_haps.v[i];
        if(!h->has_whole || rat_cmp(h->part.b, h->whole.b) != 0) continue;   /* onsets only */
        outlet_float(x->x_out_dur, (t_float)rat_f(rat_sub(h->whole.e, h->whole.b)));
        if(h->value.a_type == A_FLOAT) outlet_float(x->x_out_val, h->value.a_w.w_float);
        else outlet_symbol(x->x_out_val, h->value.a_w.w_symbol);
    }
    x->x_prev = end;
}

static void tidal_tick(t_tidal *x){
    if(!x->x_running) return;
    tidal_window(x);
    clock_delay(x->x_clock, x->x_tick_ms);
}

static void tidal_start(t_tidal *x){
    if(x->x_running) return;
    x->x_anchor_cycle = x->x_prev;
    x->x_anchor_time = clock_getlogicaltime();
    x->x_running = 1;
    clock_delay(x->x_clock, 0);
}

static void tidal_stop(t_tidal *x){
    if(!x->x_running) return;
    tidal_window(x);
    clock_unset(x->x_clock);
    x->x_running = 0;
    x->x_anchor_cycle = x->x_prev;
}

static void tidal_reset(t_tidal *x){
    x->x_prev = rat_int(0);
    x->x_anchor_cycle = rat_int(0);
    x->x_anchor_time = clock_getlogicaltime();
}

static void tidal_cps(t_tidal *x, t_floatarg f){
    if(f <= 0){ pd_error(x, "tidal: cps must be > 0"); return; }
    if(x->x_running){                                  /* re-anchor, no jump */
        x->x_anchor_cycle = tidal_now_cycle(x);
        x->x_anchor_time = clock_getlogicaltime();
    }
    x->x_cps = f;
}

static void tidal_tickms(t_tidal *x, t_floatarg f){
    x->x_tick_ms = f < 0.5 ? 0.5 : f;
}

static void tidal_set(t_tidal *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    char src[4096]; int pos = 0;
    src[0] = 0;
    for(int i = 0; i < ac; i++){
        char tmp[MAXPDSTRING];
        const char *str = tmp;
        if(av[i].a_type == A_SYMBOL) str = av[i].a_w.w_symbol->s_name;
        else if(av[i].a_type == A_COMMA) str = ",";
        else if(av[i].a_type == A_FLOAT) atom_string(&av[i], tmp, MAXPDSTRING);
        else { pd_error(x, "tidal: unsupported atom type"); return; }
        int n = (int)strlen(str);
        if(pos + n + 2 >= (int)sizeof(src)){ pd_error(x, "tidal: pattern too long"); return; }
        memcpy(src + pos, str, n); pos += n; src[pos++] = ' '; src[pos] = 0;
    }
    char err[200];
    t_pat *p = mini_parse(src, err, sizeof err);
    if(!p){ pd_error(x, "tidal: %s", err); return; }      /* keep the old pattern */
    t_pat *old = x->x_root;
    x->x_root = p;
    pat_unref(old);
}

// debug: print the parsed tree, one node per line, children indented
static void pat_dump(const t_pat *p, int depth){
    char a[48], v[MAXPDSTRING];
    int ind = 2 * depth;
    switch(p->kind){
    case PAT_SILENCE: post("%*ssilence", ind, ""); break;
    case PAT_PURE:
        atom_string((t_atom *)&p->u.pure.value, v, sizeof v);
        post("%*spure %s", ind, "", v);
        break;
    case PAT_FAST:
        rat_str(p->u.fast.factor, a, sizeof a);
        post("%*sfast %s", ind, "", a);
        pat_dump(p->u.fast.kid, depth + 1);
        break;
    case PAT_SEQ: {
        char ws[256]; int pos = 0, uneven = 0;
        for(int i = 0; i < p->u.seq.n; i++){
            if(rat_cmp(p->u.seq.rw[i], p->u.seq.rw[0])) uneven = 1;
            rat_str(p->u.seq.rw[i], a, sizeof a);
            if(pos < (int)sizeof(ws) - 50) pos += snprintf(ws + pos, sizeof(ws) - pos, " %s", a);
        }
        ws[pos] = 0;
        if(uneven) post("%*sseq[%d] weights%s", ind, "", p->u.seq.n, ws);
        else post("%*sseq[%d]", ind, "", p->u.seq.n);
        for(int i = 0; i < p->u.seq.n; i++) pat_dump(p->u.seq.kid[i], depth + 1);
        break;
    }
    case PAT_STACK:
        post("%*sstack[%d]", ind, "", p->u.stack.n);
        for(int i = 0; i < p->u.stack.n; i++) pat_dump(p->u.stack.kid[i], depth + 1);
        break;
    }
}

static void tidal_dump(t_tidal *x){ pat_dump(x->x_root, 0); }

// debug: print haps for [b, e) as exact fractions (grid-quantized inputs).
// "onsets": only haps whose whole starts inside the window (same test as tidal_window)
static void tidal_query(t_tidal *x, t_floatarg b, t_floatarg e, t_symbol *mode){
    int onsets = 0;
    if(mode && mode->s_name[0]){
        if(strcmp(mode->s_name, "onsets")){ pd_error(x, "tidal: query: unknown option '%s'", mode->s_name); return; }
        onsets = 1;
    }
    t_rat rb = rat_make((int64_t)(b * QGRID + (b < 0 ? -0.5 : 0.5)), QGRID);
    t_rat re = rat_make((int64_t)(e * QGRID + (e < 0 ? -0.5 : 0.5)), QGRID);
    t_haps h = {0};
    g_rat_ovf = 0;
    t_span q = { rb, re };
    x->x_root->query(x->x_root, q, &h);
    if(g_rat_ovf){ pd_error(x, "tidal: rational overflow"); free(h.v); return; }
    qsort(h.v, h.n, sizeof(t_hap), hap_cmp);
    for(int i = 0; i < h.n; i++){
        char v[MAXPDSTRING], a[48], bb[48], c[48], d[48];
        if(onsets && !(h.v[i].has_whole && rat_cmp(h.v[i].part.b, h.v[i].whole.b) == 0)) continue;
        atom_string(&h.v[i].value, v, sizeof v);
        rat_str(h.v[i].whole.b, a, sizeof a); rat_str(h.v[i].whole.e, bb, sizeof bb);
        rat_str(h.v[i].part.b, c, sizeof c);  rat_str(h.v[i].part.e, d, sizeof d);
        post("%s  whole %s-%s  part %s-%s", v, a, bb, c, d);
    }
    free(h.v);
}

static void tidal_free(t_tidal *x){
    clock_free(x->x_clock);
    pat_unref(x->x_root);
    free(x->x_haps.v);
}

static void *tidal_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_tidal *x = (t_tidal *)pd_new(tidal_class);
    x->x_clock = clock_new(x, (t_method)tidal_tick);
    x->x_root = mk_silence();
    memset(&x->x_haps, 0, sizeof x->x_haps);
    x->x_cps = 0.5; // 1 cycle = 2s
    x->x_tick_ms = 1;
    x->x_running = 0;
    x->x_prev = x->x_anchor_cycle = rat_int(0);
    x->x_anchor_time = clock_getlogicaltime();
    x->x_out_val = outlet_new(&x->x_obj, &s_anything);
    x->x_out_dur = outlet_new(&x->x_obj, &s_float);
    if(ac)
        tidal_set(x, &s_list, ac, av);
    return(x);
}

void tidal_setup(void){
    tidal_class = class_new(gensym("tidal"), (t_newmethod)tidal_new,
        (t_method)tidal_free, sizeof(t_tidal), CLASS_DEFAULT, A_GIMME, 0);
    class_addlist(tidal_class, tidal_set);
    class_addmethod(tidal_class, (t_method)tidal_start, gensym("start"), 0);
    class_addmethod(tidal_class, (t_method)tidal_stop, gensym("stop"),  0);
    class_addmethod(tidal_class, (t_method)tidal_reset, gensym("reset"), 0);
    class_addmethod(tidal_class, (t_method)tidal_cps, gensym("cps"),   A_FLOAT, 0);
    class_addmethod(tidal_class, (t_method)tidal_tickms, gensym("tick"),  A_FLOAT, 0);
    class_addmethod(tidal_class, (t_method)tidal_query, gensym("query"), A_FLOAT, A_FLOAT, A_DEFSYM, 0);
    class_addmethod(tidal_class, (t_method)tidal_dump, gensym("dump"), 0);
//    post("[tidal]: prototype, mini-notation milestone 1");
}
