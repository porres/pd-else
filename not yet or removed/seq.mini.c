/* seqmini.c -- Strudel/seqmini-style pattern sequencer for Pd
 *
 * Model: a Pattern is a pure function  query([b,e)) -> haps  with exact
 * rational time. '*' and '/' wrap the query (time * f) and the haps (time / f).
 *
 * Syntax
 *   - `*` / `/` take a step (a number or a word), a `[ ]` or a `< >` as the factor (Strudel's slice): `a*2`,
 *     `a*1.5`, `a*<2 3>`, `a/[1 2]`, `a*~`, `[a b]*<2 3>`, `a*<2 3>*<1 2>`. A space may come before a
 *     `[ ]` / `< >` argument (`a* <2 3>`). Each value of a patterned argument is the factor for the part of
 *     the cycle where it holds (Strudel's innerJoin): `a*[2 3]` plays a*2 in the first half and a*3 in the
 *     second, a hap is cut where the argument changes (`a/<2>` gives parts 0-1 and 1-2 of the whole 0-2; a
 *     plain `a/2` does not). Values are turned into times like fraction.js does (0.1 = 1/10, a word such as
 *     `1_0` is read as the string 10, `x` throws). A factor of 0 and `~` give silence; a negative factor
 *     reverses the query span, so `a*-1` is silent and `a*-1/-1` is `a` (only another `*` `/` or a stack
 *     passes a reversed span on). Infinity, NaN or a word that is no number is Strudel's error: for a plain
 *     argument (`a*b`, `a*Infinity`) a parse error, inside a pattern (`a*<b 2>`) an error when the query
 *     reaches it. Strudel then returns no haps for that query window; so does seqmini.c ("window dropped"),
 *     except that a step of a weighted sequence of 2+ steps, a branch of `<>` and a branch of `,` is
 *     dropped alone (Strudel's timeCat / stack catch the error). A factor that fraction.js reads as 0
 *     (`a*0_`, `a*1e-30`) throws when the pattern has a hap at the start of the query.
 *     A space may come before `*` / `/` after a step, a `[ ]` or `< >` group, or after another
 *     `*` / `/` / `..` ("bd *2", "[a b] /2", "a *2 *3"), but not after `@` `!` `_` ("a@2 *3" is an
 *     error, as in Strudel).
 *   - A step is made of letters, digits and `~ - # . ^ _` only (krill's step_char); any other character is a
 *     parse error.
 *     A word is a number as JS `Number()` reads it (so `inf`, `nan`, `0x1p3`, `1_0` are words; `Infinity`,
 *     `1e3`, `.5`, `5.`, `0x10`, `0b11`, `0o7` are numbers). A pattern needs at least one step ( `[]`, `a,`,
 *     an empty message are parse errors). `^` at the start of a sequence is Strudel's steps marker and is
 *     ignored. `\r` and U+00A0 are spaces.
 *   - `..` range: "0 .. 3" = 0 1 2 3 (also counting down, "3 .. 0"), squeezed into the step it
 *     follows (Strudel's range op). The stop is a single step (a number; a word, `~`, `-` give no
 *     values; 2.5 counts as 2) or, as in Strudel, a pattern: `0 .. <3 5>`, `[0 1] .. [2 3]`. Inner cycle
 *     c of the stop pattern is played inside the start step of cycle c, and the steps of the range are cut
 *     to the stop hap they come from ("0 .. [2 3]" = 0 1 | 2 3 with widths 1/3 1/6 1/4 1/4). At most 1024
 *     values per range (a longer one is "rational overflow" when the query reaches it). Like `*`, it may
 *     follow spaces after a step or group. `a..c` and `0..3` without spaces are plain words (as in
 *     Strudel), and a `..` with no step after it stays a word.
 *   - `~` and `-` are rests, "a!" = a a, "a!3" = a a a, "a ! !" = a a a
 *   - `,` inside or outside [] is a stack. In Pd it must be typed as "\,"
 *   - `a@3` / `_` elongate a step: @w adds w-1, `_` adds 1 ("a _ b" = "a@2 b"; "a@3 _" = 4).
 *     `!` resets the elongation and the extra length is shared by the copies:
 *     "a!2@2 b" = widths 3:3:2, "a@2!2 b" = thirds. @0 counts as 1 (and if every step has weight 0 the
 *     sequence is a plain one). The number after `@` `!` `_` follows krill's grammar (`-?(0|[1-9][0-9]*)(.[0-9]+)?([eE][-+]?[0-9]+)?`,
 *     optional: `a@` = `a@2`) and the weights are summed as JS doubles, as Strudel does; negative weights and
 *     repeats work as in Strudel (a step whose span falls outside the cycle is silent).
 *     (these rules were checked by running Strudel (1.4 sources), not from mini.mjs alone)
 *   - `<a b c>` alternation: one step per cycle. Each comma-separated branch is a
 *     sequence slowed by its total weight ("<a@3 b>" = a for 3 cycles, then b), the
 *     branches are stacked ("<a b, c d e>"). It is a term like `[ ]`: it takes
 *     `*` `/` `!` `@` `_`. An empty `< >` is a parse error (as in Strudel).
 *   - `.` (feet): `a . b c . d` = groups a | b c | d, each group gets an equal part of the
 *     cycle (weights inside a group do not matter). A `.` is a separator only where a step
 *     could start and it is followed by a space, end, or bracket (`[a b]. c`, `a!2. b` work);
 *     `a.b`, `0.5`, `a.`, `.b`, `..` stay words. Each group needs >= 1 step, and one bracket
 *     level cannot mix `.` with `,` nor use `.` inside `<>` (parse errors, as in Strudel).
 *     After `*` or `/`, `2.` is the number 2 (as in Strudel), so `a*2. b` = `a*2 . b`.
 *   - euclid `bd(3,8)` / `bd(3,8,2)`: pulses, steps, optional rotation (Strudel's bjorklund op, i.e.
 *     euclid / euclidRot of Strudel 1.2.6). Each argument is a pattern, as in Strudel: a step (a number, a
 *     word, `~`, `-`), a `[ ]` or a `< >`: `bd(<3 5>,8)`, `bd(3,[8 4])`, `bd(3,-8,<0 1>)`. Ops written
 *     after an argument are parsed and dropped (`bd(3*2,8)` is `bd(3,8)`, as mini.mjs only reads the
 *     argument's source); Spaces are allowed
 *     inside the parentheses; as in Strudel's grammar the comma before the rotation is optional
 *     (`bd(3,8 2)`) and a trailing comma is allowed (`bd(3,8,)`). A space may come before `(` like
 *     before `*` (after a step, a `[ ]` / `< >` group, or the argument of `*` `/` `..`), but not after
 *     `@` `!` `_` or after another `(...)`. Ops apply in the order written: `bd(3,8)*2` is (bd(3,8))*2,
 *     `bd*2(3,8)` is (bd*2)(3,8), `bd(3,8)!2` repeats the euclid step. Each pulse is a hap whose whole is
 *     its step, played from the step pattern (`[a b](3,5)` can split a pulse into two haps with the same
 *     whole).
 *     Meaning of the values (Strudel's _euclid): negative pulses invert the rhythm. Pulses > steps spread
 *     over ceil(|pulses|/|steps|) cycles. Pulses 0 or steps 0 give silence. Negative steps = euclidLegato
 *     (every pulse is held until the next one). A given rotation, even 0, is euclidRot; an absent one is
 *     euclid. `~` or `-` in any slot (also the rotation) gives silence. A rotation outside -steps..steps
 *     does not rotate (JS slice rules, as in Strudel); a fractional one truncates toward zero, but on the
 *     legato path it shifts exactly (a rational). A word, NaN or Infinity as rotation does not rotate on
 *     the normal path; on the legato path (negative steps) they are errors, as Fraction() throws.
 *     A word, NaN, Infinity, or a number that makes Array(n) fail in bjorklund (fractional pulses, or steps that
 *     give a fractional total: `bd(3,7.5)`, but not `bd(15,7.5)` = 15 steps over 2 cycles) is Strudel's
 *     "Invalid array length": a parse error if all arguments are plain steps, an error when the query reaches it
 *     (window dropped, or only that step / branch inside a sequence of 2+ steps / `<>` / `,`) if any argument
 *     is a pattern. At most 1024 steps in total (Strudel has no limit): a parse error for plain arguments,
 *     query-time "rational overflow" for patterned ones, also on the legato path.
 *     Plain arguments (all steps) build the euclid once. Otherwise it is Strudel's register() join,
 *     innerJoin(pulses.fmap(..).appLeft(steps).appLeft(rotation)): steps are queried over the WHOLE of each
 *     pulses hap and the parts are intersected, so a hap is cut where an argument's haps end (`bd/4(3,-8,<1 1>)`
 *     splits a whole 7/8-9/8 at 1; the plain form does not). The sign of steps can change per hap
 *     (`bd(3,<8 -8>)`: normal and legato).
 *     As in Strudel's struct, the kid is also queried on the empty steps (its haps are dropped), so a kid that
 *     throws throws there too: `bd*[2 x](1,8)` is an error although the pulse is in the first half.
 *   - `?` degrade (Strudel's op_degrade): `a?` drops each event with probability 0.5, `a?0.3` with 0.3 (the amount\
 *     is krill's `number`, no space before it: `a?0.3`; `a? 0.3` is `a?` and a step 0.3; `a?.3` is `a?` and the\
 *     step .3). The event is kept when rand > amount (strict), where rand is Strudel's default (legacy, xorshift)\
 *     signal sampled at the START of the event's whole, shifted by 0.0003 * seed cycles\
 *     (`rand.early(0.0003*seed)`, the offset read by fraction.js as a rational). The seed is one counter per\
 *     pattern string, from 0, in the order krill's actions run: the seed of a `?` is taken when its step\
 *     (slice_with_ops) is complete, so the `?`s inside the arguments of the step's ops (`a?*[b? c]`: b is 0, a is\
 *     1) come first, then the step's own `?`s from left to right. A `.` (feet) uses one seed too, when its last\
 *     group is complete (krill's dot_tail), though nothing is drawn with it. A `?` is an op like `*`: ops apply in\
 *     the order written (`a?!` repeats the degraded step, so the copies are alike; `a!?` degrades the copies one\
 *     by one; `a?*2`, `a*2?`, `a?(3,8)`, `a(3,8)?`, `[a b]?`, `<a b>?`, `~?` all work). A space may come before\
 *     `?` where it may before `*` (after a step, `[ ]`, `< >`, or the argument of `*` `/` `..`), not after\
 *     `@` `!` `_`, `)`, or another `?`; `?` itself leaves no room for a space before the next op (`a? *2` is an\
 *     error, as in Strudel). In the arguments of a euclid the ops are dropped but their `?` still takes a seed.\
 *   - `|` random choice (Strudel's choose_tail): `a | b c | d` picks ONE of the sequences each cycle, in `[ ]` and at
 *     the top level. It is  chooseInWith(rand.early(0.0003*seed).segment(1), sequences): rand is read at the start of
 *     the cycle plus the offset, index = floor(rand * count), and the chosen sequence is queried over the part of the
 *     query inside that cycle (its haps keep their own wholes, so `[a/2 | b]` can cut a long hap). The cycle is the
 *     choice's own: `[a|b]*4` draws 4 times per cycle, `[a|b]/2` every 2 cycles, `[a|b]!3` repeats one draw.
 *     The seed comes from the same counter as `?` and is taken after all the sequences are parsed (the `?`s inside
 *     them, and nested choices, come first). One level cannot mix `|` with `,` or `.`, and `|` is not allowed
 *     directly inside `<>` (`<[a|b] c>` is fine): parse errors, as in Strudel. Weights inside a choice only shape
 *     their own sequence (`a@3 b | c` = [a@3 b] or c), and the choice itself has no weight of its own.
 *   - `:` lists (Strudel's tail op): `a:1` is the list  a 1 , `bd:3:0.5` is  bd 3 0.5 , `60:100` is  60 100 . The\
 *     right side is a slice: a step, `[ ]` or `< >` (no ops of its own, so `a:1*2` is (a:1)*2 and `0 .. 3:1` is\
 *     (0..3):1). For every hap of the left side the right side is queried over that hap's WHOLE (appLeft): one hap\
 *     per overlap, the whole stays the left one, the part is cut to the right hap (`a:[1 2]` is two parts of one\
 *     whole, only the first is an onset; `a:<0 1>` alternates; `a:~`, `~:a`, `a:-` are silent). `[a b]:2` = a 2, b 2.\
 *     Ops apply in the order written (`a?:1`, `a:1?`, `a!2:<0 1>`, `a:<0 1>!2`, `bd(3,8):1`). A space may come\
 *     before `:` where it may before `*`, and after it (`a: 1`). Inside a euclid argument a `:` is parsed and\
 *     dropped like every op (`bd(3:1,8)` is `bd(3,8)`); `bd([3:1],8)` is a list argument.\
 *     `[a:b]:c` is  a b c  (a list on the left is appended to), `a:[b:c]` is  a [b, c] , a NESTED list as in\
 *     Strudel. The outlet (and `query`) writes a nested list between the symbols "[" and "]": the atoms\
 *     a [ b c ] ; numbers inside stay floats. The outermost list is the message itself and has no brackets.\
 *     A list where a number is expected behaves as in Strudel 1.3.0 (with fraction.js 5.3.4). As the factor of\
 *     `*` `/` it is the fraction first/second (`a*[1:2]` = `a*1/2`, further elements are ignored): the two must be\
 *     integers (a word, 0.5, Infinity or a nested list is the query error "Invalid argument"), second 0 is\
 *     "Division by Zero", first 0 is the factor 0 as a fraction (see above). As a euclid pulse or step count it is\
 *     NaN (the "Invalid array length" error, unless the other one is 0: silence); as a rotation it does not rotate,\
 *     and with negative steps it is an error. As a start or stop of `..` it gives no values.\
 *   - `{a b c, d e}` polymeter (Strudel's polymeter): every part moves at the same number of steps per cycle, the
 *     weight of the FIRST part (the sum of its step weights: 3 here), so the parts drift against the cycle. The
 *     parts are separated by `,` only (`|`, `.` and an empty `{}` or part are parse errors). `{ }` is a term like
 *     `[ ]`: it takes every op, and may be the argument of `*` `/` `..` `:` or of a euclid. A part's weight is
 *     counted as for `[ ]`: `@` `_` and `!` add to it (`a@3 b` = 4, `a!3` = 3), `a(3,8)` and a `[ ]` count 1,
 *     `0 .. 3` counts 1.
 *   - `{a b c, d e}%4` sets the steps per cycle (deprecated in Strudel). The `%` is written directly after the
 *     `}` (no space before it); its argument is a slice: a step, `[ ]`, `< >` or `{ }`, without ops of its own
 *     (`{a b}%4*2` is ({a b}%4)*2). Each value holds where its hap is: `{a b c}%<3 4>`, `{a b c}%[2 3]`; notes
 *     are cut there and only a cut piece that holds the start of the note is an onset. Each part is
 *     `part*(steps/weight)`, so fraction and list values work (`%[3:2]` = 3/2) and a negative value reverses
 *     the query span (usually silence). `~` and `-` give silence. The errors are Strudel's query errors and
 *     drop only that part: a word that is no number, `Infinity`; 0 (or a value fraction.js reads as 0) when the
 *     part has a note at time 0, otherwise 0 is silence. A part whose weights are all 0 (`a@0`, `a!0`) has no
 *     weight: it is always an error, and as the first part it makes the steps 0 for the others.
 *     `%` anywhere else is a parse error.
 *     Haps of `{ }` are cut at every cycle boundary (with or without `%`), as in Strudel.
 *     Its `,` parts are layers (see Layers below).
 *     A part of a `{ }` that is the whole pattern and throws is silent there and its layer reports rests (when the throw is in
 *     part of a cycle only, the rests are worked out '%' segment by segment).
 *
 * Layers: each has its own number in the third outlet and its own rests. They come from
 *   - a `,` outside every bracket: `a b, c d`;
 *   - a `,` inside `{ }`, wherever the `{ }` is: `{a, b}`, `{a, b} c`, `[{a, b} c]`, `{a, b}*2`.
 * Numbers follow the order written: in `{a, b} c, d` layer 0 plays a c, layer 1 plays b then rests, layer 2 plays d.
 * Any other `,` (`[a,b]`, `<a,b>`) is a chord inside one layer. Where only an argument has a `{ }` with `,`
 * (`0 .. {3, 5}`, `c*{1, 2}`) it makes the layers.
 *
 * Messages:  list <mini...> | start | continue | stop | reset | cps <f> | tick <ms>
 *            query <b> <e> [onsets]   (debug: prints haps to the Pd window;
 *                                      "onsets" keeps only haps starting in the window)
 *            dump            (debug: prints the parsed tree, indented)
 *            speed <percent> (multiplies cps/dur; default 100)
 *            pause           (stop the clock and keep the position; continue resumes; start begins again from 0,
 *                             or, if stopped, from the position given by set)
 *            set <position>  (cycle number + fraction, playing or not; set 0 = reset)
 * Outlets:   left: onset value (float, symbol, or a list for `:`);  second: whole duration in
 *            milliseconds (float), sent just before the value.
 *            A rest sends its length as a NEGATIVE float on the second outlet (ms), when it starts.
 *            Every layer has its own rests (see Layers above);
 *            consecutive rests are one value, split at cycle boundaries.
 *            Third outlet: onset of each note or rest, in cycles, as list [layer, float, fraction symbol, duration in cycles, duration fraction symbol].
 *            A rest is negative in both durations.
 *            Fourth outlet: phase, the cycle number plus the position in the cycle (float), every tick.
 *            Rightmost outlet: bang at the end of each cycle, before anything of the next one.
 */

#include "m_pd.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

// ======================= rational time =======================

typedef struct { int64_t n, d; } t_rat;      // normalized: d > 0, gcd = 1
static int g_rat_ovf;                        // sticky overflow flag
// A query-time failure of Strudel (a throw: queryArc logs it and returns []). The flag is set by the
// node that "throws" and is cleared by the nearest enclosing stack child (Strudel 1.2.6's `stack`
// catches per child) or reported by the caller of the root query (window dropped).
static int g_qerr;
static char g_qerr_msg[64];
static void qerr(const char *msg){
    if(!g_qerr){ g_qerr = 1; snprintf(g_qerr_msg, sizeof g_qerr_msg, "%s", msg); }
}

static double nan_val(void){ volatile double z = 0.0; return z / z; }
static double inf_val(void){ volatile double z = 1.0, o = 0.0; return z / o; }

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
// Strudel turns a pattern value into a time with fraction.js: Fraction(number). This is its algorithm
// for a JS number (Farey-sequence approximation, denominators up to 1e7), done in doubles like fraction.js,
// so that 0.1 gives 1/10 and 0.123456789 gives 10/81. Returns 0 for NaN / Infinity (a NaN fraction: nothing plays)
// and on overflow (g_rat_ovf).
static int rat_from_double(double x, t_rat *out) __attribute__((unused));
static int rat_from_double(double x, t_rat *out){
    if(x != x || x - x != 0) return 0;
    int neg = x < 0;
    double p = neg ? -x : x, n = 0, d = 1, z = 1;
    if(fmod(p, 1.0) == 0) n = p;
    else if(p > 0){
        if(p >= 1){ z = pow(10, floor(1 + log(p) / M_LN10)); p /= z; }
        double A = 0, B = 1, C = 1, D = 1, N = 10000000, M;
        while(B <= N && D <= N){
            M = (A + C) / (B + D);
            if(p == M){
                if(B + D <= N){ n = A + C; d = B + D; }
                else if(D > B){ n = C; d = D; }
                else { n = A; d = B; }
                break;
            }
            if(p > M){ A += C; B += D; } else { C += A; D += B; }
            if(B > N){ n = C; d = D; } else { n = A; d = B; }
        }
        n *= z;
    }
    if(n >= 9e18 || d >= 9e18){ g_rat_ovf = 1; return 0; }
    *out = rat_make((__int128)(neg ? -n : n), (__int128)d);
    return !g_rat_ovf;
}

// ======================= spans / haps =======================

typedef struct { t_rat b, e; } t_span;       // half-open [b, e)
// ---- list values (':') ----
// A list is a chain: `init` (the list without its last element, NULL for one element) and the last element, so that
// appending shares the prefix. An element is an atom (with its double) or a nested list (sub). Lists are made at
// query time only and live until the outermost query / window has been consumed (lists_release).
typedef struct _list t_list;
typedef struct { t_atom a; double d; const t_list *sub; } t_item;
struct _list { const t_list *init; t_item last; int n; t_list *gc; };
static t_list *g_lists;                      // every list made since the last release
static int g_lists_held;                     // > 0 while haps are being read (an outlet may call back into us)
static const t_list *list_append(const t_list *init, t_item x){
    t_list *l = (t_list *)malloc(sizeof(t_list));
    l->init = init; l->last = x; l->n = init ? init->n + 1 : 1;
    l->gc = g_lists; g_lists = l;
    return l;
}
static void lists_hold(void){ g_lists_held++; }
static void lists_release(void){
    if(--g_lists_held > 0) return;
    while(g_lists){ t_list *n = g_lists->gc; free(g_lists); g_lists = n; }
}
// element i of the list (0-based, i < n)
static const t_item *list_item(const t_list *l, int i){
    while(l->n > i + 1) l = l->init;
    return &l->last;
}
// the elements in order, as pointers; the caller frees the array
static const t_item **list_items(const t_list *l){
    const t_item **v = (const t_item **)malloc(sizeof(*v) * l->n);
    for(; l; l = l->init) v[l->n - 1] = &l->last;
    return v;
}

typedef struct {
    t_span whole; int has_whole;
    t_span part;
    t_atom value;
    double dv;                               // the value as a double (a float atom is only 32 bit); used as an argument
    const t_list *list;                      // non-NULL: the value is a list (value is then A_NULL)
    int layer;                               // comma branch of a stack or '{}' (0 = not stacked)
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

enum { PAT_SILENCE, PAT_PURE, PAT_FAST, PAT_SEQ, PAT_STACK, PAT_REPCYC, PAT_RANGE, PAT_EUCLID, PAT_INNER, PAT_EUCLIDP, PAT_DEGRADE, PAT_CHOOSE, PAT_TAIL, PAT_POLY };

typedef struct _pat t_pat;
typedef void (*t_pat_query)(const t_pat *p, t_span q, t_haps *out);

struct _pat {
    int kind;
    int rc;                                  // refcount: '!' shares nodes
    t_pat_query query;
    union {
        struct { t_atom value; double dval; }             pure;
        struct { t_pat *kid; t_rat factor; }              fast;   // factor > 0
        struct { t_pat *kid; t_atom stop; double stopd; t_pat *arg; }   range;  // "kid .. stop"; arg != NULL: the stop is a pattern (stop unused)
        struct { int n; t_pat **kid; t_rat *s, *w, *rw; int guard; } seq;    // start in [0,1), width, raw weight; guard: see seq_query
        struct { int n; t_pat **kid; int layers; }        stack;  // layers: '{}' or outer ',' (else a chord)
        struct { t_pat *kid; int n; t_rat *b, *e; t_rat period; long long pulses, steps, rot; unsigned char *on; } euc;
        struct { t_pat *arg, *kid; int mode; }            inner;  // patterned argument: innerJoin(arg.fmap(v -> f(v, kid)))
        struct { t_pat *kid; t_pat *arg[3]; }             eup;    // euclid with patterned arguments (arg[2] NULL: no rotation)
        struct { t_pat *kid; double amount; int seed; t_rat off; }   deg;   // degradeBy: rand.early(0.0003*seed) > amount keeps the hap
        struct { t_pat *kid, *friend; }                   tail;   // kid:friend
        struct { t_pat *kid, *spc; t_rat steps, weight; int has_w; } poly;  // one part of '{}' (spc NULL: constant steps)
        struct { t_pat **kid; int n, seed; t_rat off; }   cho;   // '|': rand.early(0.0003*seed) picks a kid per cycle
    } u;
};

static t_pat *pat_ref(t_pat *p){ p->rc++; return p; }

static void pat_unref(t_pat *p){
    if(!p || --p->rc > 0) return;
    switch(p->kind){
    case PAT_FAST: case PAT_REPCYC: pat_unref(p->u.fast.kid); break;
    case PAT_RANGE: pat_unref(p->u.range.kid); pat_unref(p->u.range.arg); break;
    case PAT_INNER: pat_unref(p->u.inner.arg); pat_unref(p->u.inner.kid); break;
    case PAT_EUCLIDP: pat_unref(p->u.eup.kid); for(int i = 0; i < 3; i++) pat_unref(p->u.eup.arg[i]); break;
    case PAT_DEGRADE: pat_unref(p->u.deg.kid); break;      // (kid is NULL for a node that was never applied)
    case PAT_TAIL: pat_unref(p->u.tail.kid); pat_unref(p->u.tail.friend); break;
    case PAT_POLY: pat_unref(p->u.poly.kid); pat_unref(p->u.poly.spc); break;
    case PAT_EUCLID: pat_unref(p->u.euc.kid); free(p->u.euc.b); free(p->u.euc.e); free(p->u.euc.on); break;
    case PAT_SEQ:
        for(int i = 0; i < p->u.seq.n; i++) pat_unref(p->u.seq.kid[i]);
        free(p->u.seq.kid); free(p->u.seq.s); free(p->u.seq.w); free(p->u.seq.rw);
        break;
    case PAT_STACK:
        for(int i = 0; i < p->u.stack.n; i++) pat_unref(p->u.stack.kid[i]);
        free(p->u.stack.kid);
        break;
    case PAT_CHOOSE:
        for(int i = 0; i < p->u.cho.n; i++) pat_unref(p->u.cho.kid[i]);
        free(p->u.cho.kid);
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
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf; ){
        int64_t c = rat_floor(b);
        t_rat e = rat_min(q.e, rat_int(c + 1));
        t_hap h;
        h.whole.b = rat_int(c); h.whole.e = rat_int(c + 1); h.has_whole = 1;
        h.part.b = b; h.part.e = e;
        h.value = p->u.pure.value; h.dv = p->u.pure.dval; h.list = NULL; h.layer = 0;
        haps_push(out, h);
        b = e;
    }
}

static int probe0(const t_pat *kid);         // a factor of 0: is there a hap at instant 0?
static void fast_query(const t_pat *p, t_span q, t_haps *out){
    t_rat f = p->u.fast.factor, z = rat_int(0);
    int from = out->n;
    if(f.n == 0){                                            // Fraction factor 0 (not the number 0): the query is squeezed to the
        if(probe0(p->u.fast.kid)) qerr("Division by Zero");   // instant 0 and the hap times are divided by 0: a throw if a hap is there
        return;
    }
    t_span iq = { rat_mul(q.b, f), rat_mul(q.e, f) };        /* query time * f (reversed if f < 0: only another fast can flip it back) */
    if(rat_cmp(iq.b, iq.e) > 0 && p->u.fast.kid->kind != PAT_FAST && p->u.fast.kid->kind != PAT_STACK
       && p->u.fast.kid->kind != PAT_TAIL) return;           // (appLeft passes it on to its left side)
    p->u.fast.kid->query(p->u.fast.kid, iq, out);
    remap(out, from, z, rat_div(rat_int(1), f), z);           /* hap time / f   */
}

// Strudel's repeatCycles(n): cycle c plays the kid's cycle floor(c/n), n > 0 rational.
// ('!' is repeatCycles(n) followed by fast(n))
static void repcyc_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_rat n = p->u.fast.factor;
    for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf; ){
        t_rat cc = rat_int(rat_floor(b)), e = rat_min(q.e, rat_add(cc, rat_int(1)));
        t_rat src = rat_int(rat_floor(rat_div(cc, n)));
        t_rat delta = rat_sub(cc, src);
        t_span iq = { rat_sub(b, delta), rat_sub(e, delta) };
        int from = out->n;
        p->u.fast.kid->query(p->u.fast.kid, iq, out);
        remap(out, from, rat_int(0), rat_int(1), delta);
        b = e;
    }
}

static int voices(const t_pat *p);           // how many layers p can put out, see 'layers' below
// Strudel's range op:  pat.squeezeBind(a => pure(b).bind(b => fastcat(...arrayRange(a, b)))).
// Each hap of the kid (value a, whole W) is replaced by the values a, a+1 .. b (or a, a-1 .. b)
// squeezed into W as equal steps. Non-numbers give no values (Strudel: length NaN -> fastcat() = silence).
#define MAXRANGE 1024                                        // longest range accepted (Strudel has no limit)
static int range_len(double a, double b){                    // Array.from({length: |b-a| + 1}): -1 = beyond our cap,
    double d = fabs(b - a) + 1;                              // -2 = Array.from throws RangeError (Infinity, or > 2^32-1)
    if(d != d) return 0;                                     // NaN
    if(d >= 4294967296.0) return -2;
    if(d > MAXRANGE) return -1;
    return (int)d;                                           // ToLength truncates: "0 .. 2.5" = 0 1 2
}
static void range_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_haps in = {0};
    p->u.range.kid->query(p->u.range.kid, q, &in);
    if(p->u.range.stop.a_type == A_FLOAT){
        double b = p->u.range.stopd;
        for(int k = 0; k < in.n && !g_rat_ovf; k++){
            t_hap *h = &in.v[k];
            if(!h->has_whole || h->value.a_type != A_FLOAT) continue;
            double a = h->dv;
            int n = range_len(a, b);
            if(n == -2){ qerr("Invalid array length"); break; }
            if(n < 0){ g_rat_ovf = 1; break; }
            t_rat wb = h->whole.b, w = rat_sub(h->whole.e, h->whole.b);
            for(int i = 0; i < n && !g_rat_ovf; i++){
                t_hap o;
                o.whole.b = rat_add(wb, rat_div(rat_mul(w, rat_int(i)), rat_int(n)));
                o.whole.e = rat_add(wb, rat_div(rat_mul(w, rat_int(i + 1)), rat_int(n)));
                o.has_whole = 1;
                o.part.b = rat_max(o.whole.b, h->part.b);
                o.part.e = rat_min(o.whole.e, h->part.e);
                if(rat_cmp(o.part.b, o.part.e) >= 0) continue;
                o.dv = a < b ? a + i : a - i;
                SETFLOAT(&o.value, (t_float)o.dv);
                o.list = NULL;
                o.layer = h->layer;
                haps_push(out, o);
            }
        }
    }
    free(in.v);
}

// The range op with a PATTERNED stop ("0 .. <3 5>", "[0 1] .. [2 3]"), exactly as mini.mjs builds it:
//   apat.squeezeBind(a => bpat.bind(b => fastcat(...arrayRange(a, b))))
// squeezeJoin focuses the inner pattern on the WHOLE W of every start hap (Strudel 1.2.6 focus:
// early(sam W.b).fast(1/|W|).late(W.b)), i.e. inner cycle sam(W.b) is stretched onto W, and queries it over the
// hap's part P. That asks the stop pattern bpat for cycle sam(W.b) only. For every stop hap B (value b), bind
// queries fastcat(a, a+1 .. b) over B's part and takes the whole as the intersection of B's whole and the step's
// whole, so the steps are clipped to the stop hap. Back in the start hap's time, squeezeJoin clips whole to W
// and part to P. A start or stop that is not a number makes the array length NaN: no values (not an error).
// Too long a range is reported like the literal one (g_rat_ovf, at query time); Strudel would throw RangeError.
static void range_arg_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_haps in = {0};
    p->u.range.kid->query(p->u.range.kid, q, &in);
    int own = voices(p->u.range.kid) > 1;
    for(int k = 0; k < in.n && !g_rat_ovf && !g_qerr; k++){
        const t_hap *h = &in.v[k];
        if(!h->has_whole) continue;                          // squeezeJoin: discreteOnly
        t_span W = h->whole, P = h->part;
        t_rat len = rat_sub(W.e, W.b);
        if(g_rat_ovf) break;
        if(len.n == 0){ qerr("Division by Zero"); break; }   // focus: 1 / (e - b)
        t_rat s = rat_int(rat_floor(W.b)), inv = rat_div(rat_int(1), len);
        t_span Q = { rat_aff(P.b, W.b, inv, s), rat_aff(P.e, W.b, inv, s) };   // the part, as a span of the stop's cycle s
        t_haps bh = {0};
        p->u.range.arg->query(p->u.range.arg, Q, &bh);
        double a = h->value.a_type == A_FLOAT ? h->dv : nan_val();
        for(int j = 0; j < bh.n && !g_rat_ovf && !g_qerr; j++){
            const t_hap *B = &bh.v[j];
            if(!B->has_whole) continue;
            double b = B->value.a_type == A_FLOAT ? B->dv : nan_val();
            int n = range_len(a, b);
            if(n == -2){ qerr("Invalid array length"); break; }
            if(n < 0){ g_rat_ovf = 1; break; }
            if(n == 0) continue;                             // fastcat() = silence
            // the steps of fastcat in cycle s that meet B's part: step i is [s + i/n, s + (i+1)/n)
            t_rat rel = rat_mul(rat_sub(B->part.b, s), rat_int(n));
            int64_t i0 = rat_floor(rel);
            if(i0 < 0) i0 = 0;
            for(int64_t i = i0; i < n && !g_rat_ovf; i++){
                t_rat ib = rat_add(s, rat_make(i, n)), ie = rat_add(s, rat_make(i + 1, n));
                if(rat_cmp(ib, B->part.e) >= 0) break;
                t_rat pb = rat_max(ib, B->part.b), pe = rat_min(ie, B->part.e);
                t_rat wb = rat_max(ib, B->whole.b), we = rat_min(ie, B->whole.e);
                if(rat_cmp(pb, pe) >= 0) continue;
                t_hap o;
                o.has_whole = 1;
                o.whole.b = rat_max(rat_aff(wb, s, len, W.b), W.b);
                o.whole.e = rat_min(rat_aff(we, s, len, W.b), W.e);
                o.part.b = rat_max(rat_aff(pb, s, len, W.b), P.b);
                o.part.e = rat_min(rat_aff(pe, s, len, W.b), P.e);
                if(g_rat_ovf || rat_cmp(o.whole.b, o.whole.e) >= 0 || rat_cmp(o.part.b, o.part.e) >= 0) continue;
                double v = a < b ? a + (double)i : a - (double)i;
                SETFLOAT(&o.value, (t_float)v);
                o.dv = v;
                o.list = NULL;
                o.layer = own ? h->layer : B->layer;
                haps_push(out, o);
            }
        }
        free(bh.v);
    }
    free(in.v);
}

// Strudel's euclid = pat.fast(C).struct(steps).slow(C) (keepif.out / appRight): for every pulse (a
// whole [B+c*C, E+c*C)) the kid is queried over that whole, each hap gets the pulse as its whole
// and the part is clipped to the pulse and the query. The fast(C) and slow(C) cancel, so the kid
// keeps its own time and only the pulses are stretched by the period C. Like Strudel's struct (appRight), the kid is
// also queried over the empty steps and the result dropped: only a kid that throws shows it.
static void euclid_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_rat C = p->u.euc.period;
    int64_t c0 = rat_floor(rat_div(q.b, C)) - 2, c1 = rat_floor(rat_div(q.e, C)) + 1;
    for(int64_t c = c0; c <= c1 && !g_rat_ovf; c++){
        t_rat base = rat_mul(rat_int(c), C);
        for(int i = 0; i < p->u.euc.n && !g_rat_ovf; i++){
            t_span w = { rat_add(p->u.euc.b[i], base), rat_add(p->u.euc.e[i], base) };
            t_span sect = { rat_max(w.b, q.b), rat_min(w.e, q.e) };
            if(rat_cmp(sect.b, sect.e) >= 0) continue;
            int from = out->n, m = from;
            p->u.euc.kid->query(p->u.euc.kid, w, out);
            if(p->u.euc.on && !p->u.euc.on[i]){ out->n = from; continue; }
            for(int j = from; j < out->n; j++){
                t_hap h = out->v[j];
                h.part.b = rat_max(h.part.b, sect.b);
                h.part.e = rat_min(h.part.e, sect.e);
                if(rat_cmp(h.part.b, h.part.e) >= 0) continue;
                h.whole = w; h.has_whole = 1;
                out->v[m++] = h;
            }
            out->n = m;
        }
    }
}

// ---- layers ----
// Layers come from the ',' of a '{ }', wherever it is, and from the outer ',' (outside every bracket). They are
// numbered in the order written: in  {a,b} c, d  a and c are 0, b is 1, d is 2. Any other ',' ([a,b], <a,b>) is a
// chord and makes no layer. Where only an argument has layers ([0 1] .. {3,5}, c*{1,2}) they give them.
// voices(p) = how many layers p can put out.
static int voices_or(const t_pat *subject, const t_pat *arg){     // the subject's parts, else the argument's
    int n = voices(subject);
    return n > 1 || !arg ? n : voices(arg);
}
static void layer_from(t_haps *out, int from, int layer){
    if(!layer) return;
    for(int j = from; j < out->n; j++) out->v[j].layer = layer;
}

static void stack_query(const t_pat *p, t_span q, t_haps *out){
    int first = 0;                                           // the layer number where part i's layers begin
    for(int i = 0; i < p->u.stack.n; i++){
        int from = out->n, outer = g_qerr;                   // Strudel 1.2.6 stack: a throwing child is dropped
        g_qerr = 0;
        p->u.stack.kid[i]->query(p->u.stack.kid[i], q, out);
        if(g_qerr) out->n = from;
        else if(p->u.stack.layers) for(int j = from; j < out->n; j++) out->v[j].layer += first;
        if(p->u.stack.layers) first += voices(p->u.stack.kid[i]);
        g_qerr = outer;
    }
}

// step i of cycle c plays CHILD CYCLE c squeezed into [c+s, c+s+w)
// (same as Strudel's fastcat = slowcat + fast, incl. the cycle offset).
// guard: krill gives every step a weight, so mini.mjs builds each sequence of 2+ steps with timeCat = a stack of
// compressed steps, and a stack drops a step whose query throws (g_qerr); the feet of "a b . c d" are a plain
// fastcat, which lets the throw reach the root.
static void seq_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    int base = out->n, nseg = 0, capseg = 0, failed = 0;
    int (*seg)[3] = NULL;                                    // guard: {from, to, step} of every step query
    char *fail = p->u.seq.guard ? (char *)calloc(p->u.seq.n, 1) : NULL;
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
            int from = out->n, outer = g_qerr;
            if(fail) g_qerr = 0;
            p->u.seq.kid[i]->query(p->u.seq.kid[i], iq, out);
            remap(out, from, cc, w, s);
            if(fail){
                if(g_qerr){ fail[i] = 1; failed = 1; }
                g_qerr = outer;
                if(nseg == capseg){ capseg = capseg ? capseg * 2 : 16; seg = (int (*)[3])realloc(seg, sizeof(int[3]) * capseg); }
                seg[nseg][0] = from; seg[nseg][1] = out->n; seg[nseg][2] = i; nseg++;
            }
        }
        b = e;
    }
    if(failed){                                              // drop every hap of a step that threw, in any cycle
        int m = base;
        for(int k = 0; k < nseg; k++){
            if(fail[seg[k][2]]) continue;
            for(int j = seg[k][0]; j < seg[k][1]; j++) out->v[m++] = out->v[j];
        }
        out->n = m;
    }
    free(seg); free(fail);
}

// ---- degrade: Strudel's  pat._degradeByWith(rand.early(0.0003 * seed), amount) ----
// = pat.fmap(a => _ => a).appLeft(rand.early(..).filterValues(v => v > amount)): the signal is queried over the WHOLE
// of each hap (its part when it has none), early() adds the offset (a Fraction) to the query, the signal reads the
// BEGIN of the span as a JS number (Fraction -> Number is n / d in doubles), and the hap part is intersected with the
// signal's part with TimeSpan.intersection (a zero-width result at the end of a span does not count).
// rand is the legacy generator (getRandsAtTime's default, RNG_MODE 'legacy'): 32-bit xorshift of the time
// stretched over 300 cycles, all integer ops as JS does them (<< and >> on int32).
static double js_rand_legacy(double t){                      // __timeToRands(t + 0, 1)
    double x = t / 300.0;
    x = x - trunc(x);                                        // __frac
    int32_t s = (int32_t)trunc(x * 536870912.0);             // |x| < 1: fits 2^29
    uint32_t u = (uint32_t)s;
    int32_t a = (int32_t)((u << 13) ^ u);                    // (x << 13) ^ x
    int32_t b = (a >> 17) ^ a;                               // (a >> 17) ^ a  (arithmetic shift)
    uint32_t bu = (uint32_t)b;
    int32_t c = (int32_t)((bu << 5) ^ bu);                   // (b << 5) ^ b
    return fabs((double)(c % 536870912) / 536870912.0);      // Math.abs((c % 2^29) / 2^29)
}
// TimeSpan.intersection: 0 = undefined
static int js_span_intersection(t_span a, t_span b, t_span *o){
    o->b = rat_max(a.b, b.b); o->e = rat_min(a.e, b.e);
    int c = rat_cmp(o->b, o->e);
    if(c > 0) return 0;
    if(c == 0){
        if(rat_cmp(o->b, a.e) == 0 && rat_cmp(a.b, a.e) < 0) return 0;
        if(rat_cmp(o->b, b.e) == 0 && rat_cmp(b.b, b.e) < 0) return 0;
    }
    return 1;
}
static t_pat *pat_alloc(int kind, t_pat_query q);

// ---- tail: Strudel's  pat.fmap(a => b => Array.isArray(a) ? [...a, b] : [a, b]).appLeft(friend) ----
// The left side is queried, then the friend over the WHOLE of each left hap; the part is the intersection of the
// two parts, the whole stays the left one. A throw on either side ends the query.
static t_item item_of(const t_hap *h){ t_item x = { h->value, h->dv, h->list }; return x; }
static void tail_query(const t_pat *p, t_span q, t_haps *out){
    t_haps in = {0};
    p->u.tail.kid->query(p->u.tail.kid, q, &in);
    int own = voices(p->u.tail.kid) > 1;
    for(int i = 0; i < in.n && !g_rat_ovf && !g_qerr; i++){
        const t_hap *a = &in.v[i];
        t_haps fr = {0};
        p->u.tail.friend->query(p->u.tail.friend, a->has_whole ? a->whole : a->part, &fr);
        for(int j = 0; j < fr.n && !g_rat_ovf && !g_qerr; j++){
            t_span np;
            if(!js_span_intersection(a->part, fr.v[j].part, &np)) continue;
            t_hap o = *a;
            o.part = np;
            if(!own) o.layer = fr.v[j].layer;
            o.list = list_append(a->list ? a->list : list_append(NULL, item_of(a)), item_of(&fr.v[j]));
            o.value.a_type = A_NULL; o.dv = 0;
            haps_push(out, o);
        }
        free(fr.v);
    }
    free(in.v);
}
static t_pat *mk_tail(t_pat *kid, t_pat *friend){           // steals both
    t_pat *p = pat_alloc(PAT_TAIL, tail_query);
    p->u.tail.kid = kid; p->u.tail.friend = friend;
    return p;
}

static void degrade_filter(const t_pat *p, int from, t_haps *out){
    int m = from;
    for(int j = from; j < out->n && !g_rat_ovf; j++){
        t_hap h = out->v[j];
        t_span w = h.has_whole ? h.whole : h.part;           // wholeOrPart
        t_rat t = rat_add(w.b, p->u.deg.off);                // early(): query time + offset
        if(g_rat_ovf) break;
        if(!(js_rand_legacy(rat_f(t)) > p->u.deg.amount)) continue;   // filterValues(v => v > amount)
        t_span np;
        if(!js_span_intersection(h.part, w, &np)) continue;  // the signal's part is the queried span: w
        h.part = np;
        out->v[m++] = h;
    }
    if(!g_rat_ovf) out->n = m;
}
static void degrade_query(const t_pat *p, t_span q, t_haps *out){
    int from = out->n;
    p->u.deg.kid->query(p->u.deg.kid, q, out);
    if(g_qerr) return;                                       // the kid threw: so does the degraded pattern
    degrade_filter(p, from, out);
}
static t_pat *mk_degrade(double amount){                     // kid and seed are set later (see step_degrade)
    t_pat *p = pat_alloc(PAT_DEGRADE, degrade_query);
    p->u.deg.amount = amount; p->u.deg.off = rat_int(0);
    return p;
}

// ---- choose: Strudel's  chooseInWith(rand.early(0.0003 * seed).segment(1), kids) ----
// = rand.early(off).segment(1).range(0, n).fmap(i => kids[clamp(floor(i), 0, n-1)]).innerJoin()
// segment(1) is struct(pure(true)._fast(1)): one hap per cycle c the query touches, part = query within c, and the
// signal is queried over the whole cycle, so it reads rand at c + off. range(0, n) is  r * (n - 0) + 0  in doubles.
// innerJoin queries the chosen kid over that part and keeps the kid's wholes and parts. A kid that throws ends the
// query (no stack here to catch it).
static void choose_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    int n = p->u.cho.n;
    for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf && !g_qerr; ){
        int64_t c = rat_floor(b);
        t_rat e = rat_min(q.e, rat_int(c + 1));
        t_rat t = rat_add(rat_int(c), p->u.cho.off);         // early(): query time + offset
        if(g_rat_ovf) break;
        double v = js_rand_legacy(rat_f(t)) * (double)n + 0.0;
        double k = floor(v);
        int i = k < 0 ? 0 : k > n - 1 ? n - 1 : (int)k;
        t_span part = { b, e };
        p->u.cho.kid[i]->query(p->u.cho.kid[i], part, out);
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
static t_pat *mk_pure_d(t_atom a, double d){
    t_pat *p = pat_alloc(PAT_PURE, pure_query);
    p->u.pure.value = a; p->u.pure.dval = d;
    return p;
}
static t_pat *mk_pure(t_atom a){ return mk_pure_d(a, a.a_type == A_FLOAT ? (double)a.a_w.w_float : 0); }
static t_pat *mk_fast(t_pat *kid, t_rat f){          // f != 0 (or 0: the probe node), a negative f reverses the span
    t_pat *p = pat_alloc(PAT_FAST, fast_query);
    p->u.fast.kid = kid; p->u.fast.factor = f;
    return p;
}
static t_pat *mk_range(t_pat *kid, t_atom stop, double stopd){
    t_pat *p = pat_alloc(PAT_RANGE, range_query);
    p->u.range.kid = kid; p->u.range.stop = stop; p->u.range.stopd = stopd;
    return p;
}
static t_pat *mk_range_arg(t_pat *kid, t_pat *arg){       // steals kid and arg
    t_pat *p = pat_alloc(PAT_RANGE, range_arg_query);
    p->u.range.kid = kid; p->u.range.arg = arg;
    return p;
}
static t_pat *mk_repcyc(t_pat *kid, t_rat n){          // n > 0
    t_pat *p = pat_alloc(PAT_REPCYC, repcyc_query);
    p->u.fast.kid = kid; p->u.fast.factor = n;
    return p;
}
// ---- patterned argument: Strudel's register() join path ----
// register() turns f(arg, pat) with a non-pure arg into  innerJoin(arg.fmap(v => f(v, pat))):  the argument
// is queried over the query, the inner pattern f(v, kid) over the PART of each argument hap, and a result
// hap keeps the inner whole and part. So parts are split wherever the argument's haps are (e.g. at cycle
// edges for <>), unlike the fast path for a pure argument (PAT_FAST etc.), which does not split.
// JS  Fraction(string)  (fraction.js) for a word: underscores are dropped, then  -? digits [. digits] | -? . digits ,
// and "-" alone is 0. Anything else throws (returns 0). Exact decimal, as fraction.js reads strings.
static int frac_from_string(const char *w, t_rat *out){
    char b[96]; int n = 0;
    for(const char *p = w; *p; p++){ if(*p == '_') continue; if(n >= 90) return 0; b[n++] = *p; }
    b[n] = 0;
    const char *p = b; int neg = 0;
    if(*p == '-'){
        neg = 1;
        p++;
        if(!*p){
            *out = rat_int(0); return 1;
        }
    }
    __int128 num = 0, den = 1;
    int nd = 0;
    while(*p >= '0' && *p <= '9'){
        num = num * 10 + (*p - '0');
        p++;
        nd++;
        if(nd > 24)
            return 0;
    }
//    int nf = 0;
    if(*p == '.'){
        p++;
        while(*p >= '0' && *p <= '9'){
            num = num * 10 + (*p - '0');
            den *= 10;
            p++;
            nd++;
//            nf++;
            if(nd > 24)
                return 0;
        }
    }
    if(*p || !nd) return 0;
    if(num > (__int128)9e18 || den > (__int128)9e18){ g_rat_ovf = 1; return 0; }
    *out = rat_make(neg ? -num : num, den);
    return 1;
}
enum { INNER_FAST, INNER_SLOW };
// the inner pattern for one argument hap, as a shallow node in *tmp; 0 = silence
// JS  Fraction(array)  (fraction.js): n = BigInt(a[0]), d = BigInt(a[1]); BigInt throws for anything but an integer
// number (a word, 0.5, Infinity, a nested list "1,2"). 0 = no value (the error flag is set).
static int frac_from_list(const t_list *l, t_rat *out){
    double v[2];
    for(int i = 0; i < 2; i++){                              // a list made by ':' has at least 2 elements
        const t_item *x = list_item(l, i);
        if(x->sub || x->a.a_type != A_FLOAT || x->d - x->d != 0 || x->d != floor(x->d)){ qerr("Invalid argument"); return 0; }
        v[i] = x->d;
    }
    if(v[1] == 0){ qerr("Division by Zero"); return 0; }
    if(fabs(v[0]) >= 9e18 || fabs(v[1]) >= 9e18){ g_rat_ovf = 1; return 0; }
    *out = rat_make((__int128)v[0], (__int128)v[1]);
    return !g_rat_ovf;
}
static int inner_derive(const t_pat *p, const t_hap *a, t_pat *tmp){
    t_rat r, f;
    if(a->list){                                             // never === 0, so a zero goes the "Fraction 0" way below
        if(!frac_from_list(a->list, &r)) return 0;
    }
    else if(a->value.a_type == A_SYMBOL){                         // a word: Fraction(string) may still read it ("1_0")
        if(!frac_from_string(a->value.a_w.w_symbol->s_name, &r)){ if(!g_rat_ovf) qerr("Invalid argument"); return 0; }
    }
    else {
        if(a->value.a_type != A_FLOAT || a->dv != a->dv || a->dv - a->dv != 0){ qerr("Invalid argument"); return 0; }   // NaN / Infinity throw
        if(a->dv == 0) return 0;                             // fast(0) / slow(0) = silence
        if(!rat_from_double(a->dv, &r)) return 0;
    }
    if(r.n == 0){                                            // Fraction(1e-9) = 0
        if(p->u.inner.mode == INNER_SLOW){ qerr("Division by Zero"); return 0; }
        // fast: the query is squeezed to the instant 0 and the hap times are divided by 0: Strudel throws
        // only if the pattern has a hap at that instant
        if(probe0(p->u.inner.kid)) qerr("Division by Zero");
        return 0;
    }
    f = p->u.inner.mode == INNER_SLOW ? rat_div(rat_int(1), r) : r;
    if(g_rat_ovf) return 0;
    memset(tmp, 0, sizeof *tmp);
    tmp->kind = PAT_FAST; tmp->rc = 1; tmp->query = fast_query;
    tmp->u.fast.kid = p->u.inner.kid; tmp->u.fast.factor = f;
    return 1;
}
static void inner_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_haps ob = {0};
    p->u.inner.arg->query(p->u.inner.arg, q, &ob);
    int own = voices(p->u.inner.kid) > 1;
    for(int k = 0; k < ob.n && !g_rat_ovf; k++){
        t_pat tmp;
        int from = out->n;
        if(inner_derive(p, &ob.v[k], &tmp)) tmp.query(&tmp, ob.v[k].part, out);
        if(!own) layer_from(out, from, ob.v[k].layer);
    }
    free(ob.v);
}
static t_pat *mk_inner(int mode, t_pat *arg, t_pat *kid){      // steals arg and kid
    t_pat *p = pat_alloc(PAT_INNER, inner_query);
    p->u.inner.arg = arg; p->u.inner.kid = kid; p->u.inner.mode = mode;
    return p;
}
// ---- euclid: Strudel's bjorklund (euclid.mjs), step by step ----
#define MAXEUCLID 1024                                       // most steps accepted (Strudel has no limit)
typedef struct { unsigned char *v; int len; } t_bg;           // a group of bits
static unsigned char *bg_cat(t_bg a, t_bg b){
    unsigned char *v = (unsigned char *)malloc(a.len + b.len);
    memcpy(v, a.v, a.len); memcpy(v + a.len, b.v, b.len);
    return v;
}
// bjorklund(ons, steps): array of `steps` 0/1 (negative ons invert)
static unsigned char *bjorklund(int64_t ons, int64_t steps){
    int64_t absOns = ons < 0 ? -ons : ons, offs = steps - absOns;
    int nx = (int)absOns, ny = (int)offs;
    t_bg *xs = (t_bg *)malloc(sizeof(t_bg) * (nx + 1)), *ys = (t_bg *)malloc(sizeof(t_bg) * (ny + 1));
    for(int i = 0; i < nx; i++){ xs[i].v = (unsigned char *)malloc(1); xs[i].v[0] = 1; xs[i].len = 1; }
    for(int i = 0; i < ny; i++){ ys[i].v = (unsigned char *)malloc(1); ys[i].v[0] = 0; ys[i].len = 1; }
    while((nx < ny ? nx : ny) > 1){
        if(nx > ny){                                          // left: zip the first `offs` xs with ys
            for(int i = 0; i < ny; i++){
                unsigned char *v = bg_cat(xs[i], ys[i]);
                int len = xs[i].len + ys[i].len;
                free(xs[i].v); free(ys[i].v);
                xs[i].v = v; xs[i].len = len;
            }
            t_bg *nys = (t_bg *)malloc(sizeof(t_bg) * (nx - ny + 1));
            for(int i = ny; i < nx; i++) nys[i - ny] = xs[i];
            free(ys); ys = nys;
            int nnx = ny; ny = nx - ny; nx = nnx;
        }
        else {                                                // right: zip xs with the first `ons` ys
            for(int i = 0; i < nx; i++){
                unsigned char *v = bg_cat(xs[i], ys[i]);
                int len = xs[i].len + ys[i].len;
                free(xs[i].v); free(ys[i].v);
                xs[i].v = v; xs[i].len = len;
            }
            t_bg *nys = (t_bg *)malloc(sizeof(t_bg) * (ny - nx + 1));
            for(int i = nx; i < ny; i++) nys[i - nx] = ys[i];
            free(ys); ys = nys;
            ny = ny - nx;
        }
    }
    unsigned char *r = (unsigned char *)malloc(steps > 0 ? steps : 1);
    int pos = 0;
    for(int i = 0; i < nx; i++){ memcpy(r + pos, xs[i].v, xs[i].len); pos += xs[i].len; free(xs[i].v); }
    for(int i = 0; i < ny; i++){ memcpy(r + pos, ys[i].v, ys[i].len); pos += ys[i].len; free(ys[i].v); }
    free(xs); free(ys);
    if(ons < 0) for(int i = 0; i < steps; i++) r[i] = 1 - r[i];
    return r;
}

// Strudel's  rotate(arr, m) = arr.slice(m).concat(arr.slice(0, m))  (JS slice rules): out[i] = arr[(q + i) % len]
/*static int js_rot_start(int64_t len, int64_t m){
    int64_t q = m < 0 ? (len + m > 0 ? len + m : 0) : (m < len ? m : len);
    return (int)q;
}*/

// ---- euclid parameters: Strudel's _euclid(pulses, steps, rotation, pat) (euclid.mjs), in JS number semantics ----
// An argument is a JS value: a number (num = 1, d) or a word (num = 0; every arithmetic on it is NaN).
typedef struct { int num; double d; const char *w; } t_jsv;   // w: the word (num = 0)
enum { EU_OK, EU_SILENCE, EU_THROW, EU_OVF };
typedef struct {
    int st;                                                  // EU_*
    int64_t C, pulses;                                       // cycles; signed pulses (an integer)
    int n, legato;                                           // steps per structure (C * |steps|), steps < 0
    double rot;                                              // finite: the rotation (0 = none)
    long long dp, ds, dr;                                    // for dump only
    int rotrat; t_rat rr;                                    // legato: a word rotation read by Fraction(word + firstOnset)
} t_eup;
static int jsv_len_ok(double x){                             // Array(x) does not throw
    return x == x && x >= 0 && x <= 4294967295.0 && x == floor(x);
}
static void euclid_derive(t_jsv p, t_jsv s, t_jsv r, t_eup *e){
    memset(e, 0, sizeof *e);
    if((s.num && s.d == 0) || (p.num && p.d == 0)){ e->st = EU_SILENCE; return; }   // steps === 0 || pulses === 0
    double pd = p.num ? p.d : nan_val(), sd = s.num ? s.d : nan_val();
    double cycles = ceil(fabs(pd) / fabs(sd)), total = cycles * sd;
    int legato = total < 0;
    double tot = legato ? -total : total, ons = fabs(pd), offs = tot - ons;
    if(!jsv_len_ok(ons) || !jsv_len_ok(offs)){ e->st = EU_THROW; return; }        // bjorklund: Array(n) RangeError
    if(legato){                                              // late(Fraction(rotation + firstOnset).div(steps))
        if((!r.num && !r.w) || (r.num && r.d - r.d != 0)){ e->st = EU_THROW; return; }   // NaN, Infinity: Fraction throws
    }
    if(tot > MAXEUCLID){ e->st = EU_OVF; return; }
    e->C = (int64_t)cycles; e->n = (int)tot; e->legato = legato; e->pulses = (int64_t)pd;
    if(legato && !r.num && r.w){                             // Fraction("1_" + firstOnset): the string may still be a number
        unsigned char *bin = bjorklund(e->pulses, e->n);
        int first = -1;
        for(int i = 0; i < e->n; i++) if(bin[i]){ first = i; break; }
        free(bin);
        char buf[160];
        snprintf(buf, sizeof buf, "%s%d", r.w, first);
        if(!frac_from_string(buf, &e->rr)){ e->st = EU_THROW; return; }
        e->rotrat = 1;
    }
    if(r.num && r.d == r.d && r.d - r.d == 0) e->rot = r.d;  // normal path: a word, NaN, Infinity do not rotate
    e->dp = (long long)pd; e->ds = (long long)sd; e->dr = (long long)e->rot;
    e->st = EU_OK;
}
// JS  arr.slice(m).concat(arr.slice(0, m))  with m = ToIntegerOrInfinity(-rot)  (rot finite)
static int js_rot_start_d(int64_t len, double rot){
    double m = -trunc(rot), L = (double)len, q;
    if(m < 0) q = (L + m > 0) ? L + m : 0;
    else q = m < L ? m : L;
    return (int)q;
}

static t_pat *mk_euclid_e(t_pat *kid, const t_eup *e){       // steals kid
    if(e->st != EU_OK){ pat_unref(kid); return mk_silence(); }
    int64_t C = e->C;
    int n = e->n, legato = e->legato;
    unsigned char *bin = bjorklund(e->pulses, n);
    t_rat *B = (t_rat *)malloc(sizeof(t_rat) * (n + 1)), *E = (t_rat *)malloc(sizeof(t_rat) * (n + 1));
    int k = 0;
    unsigned char *on = (unsigned char *)calloc(n + 1, 1);
    t_rat Cr = rat_int(C);
    if(!legato){                                                       // struct(_euclidRot(pulses, total, rot))
        int q = e->rot != 0 ? js_rot_start_d(n, e->rot) : 0;
        for(int i = 0; i < n; i++){
            on[k] = bin[(q + i) % n];
            B[k] = rat_mul(Cr, rat_make(i, n)); E[k] = rat_mul(Cr, rat_make(i + 1, n)); k++;
        }
    }
    else {                                                             // _euclidLegato: gapless timeCat, late
        int first = -1;
        for(int i = 0; i < n; i++) if(bin[i]){ first = i; break; }
        if(first >= 0){
            t_rat rr = rat_int(0);
            if(e->rotrat) rr = e->rr;
            else if(!rat_from_double(e->rot + (double)first, &rr)) rr = rat_int(0);     // (ovf: reported by the caller)
            t_rat d = rat_div(rr, rat_int(n));
            t_rat dm = rat_sub(d, rat_int(rat_floor(d)));              // the structure has period 1
            int *pos = (int *)malloc(sizeof(int) * (n + 1)), np = 0;
            for(int i = 0; i < n; i++) if(bin[(first + i) % n]) pos[np++] = i;
            pos[np] = n;
            for(int j = 0; j < np; j++){
                on[k] = 1;
                B[k] = rat_mul(Cr, rat_add(dm, rat_make(pos[j], n)));
                E[k] = rat_mul(Cr, rat_add(dm, rat_make(pos[j + 1], n))); k++;
            }
            free(pos);
        }
    }
    free(bin);
    if(!k || g_rat_ovf){ free(B); free(E); free(on); pat_unref(kid); return mk_silence(); }
    t_pat *p = pat_alloc(PAT_EUCLID, euclid_query);
    p->u.euc.kid = kid; p->u.euc.n = k; p->u.euc.b = B; p->u.euc.e = E; p->u.euc.period = Cr;
    p->u.euc.on = on; p->u.euc.pulses = e->dp; p->u.euc.steps = e->ds; p->u.euc.rot = e->dr;
    return p;
}

// Euclid with patterned arguments: Strudel's register() join path,
//   innerJoin(pulses.fmap(p => s => [r =>] _euclid(p, s, [r | 0], pat)).appLeft(steps) [.appLeft(rotation)])
// appLeft: the next argument is queried over the WHOLE of each hap of the previous one, the part is the
// intersection of the parts, the whole stays the first argument's. The function is applied to every
// combination whose part is not empty (a throw there is a query error); innerJoin queries the euclid pattern
// over that part, so haps are cut where the arguments' haps are. arg[2] NULL = euclid (no rotation).
typedef struct { t_span part; t_span whole; t_jsv v[3];  int layer; } t_etri;
// A list (2+ elements) is NaN in arithmetic, like a word; as a legato rotation "1,2" + firstOnset is never a number.
static t_jsv jsv_of(const t_hap *h){ if(h->list) return (t_jsv){0, 0, ","}; t_jsv v; v.num = h->value.a_type == A_FLOAT; v.d = v.num ? h->dv : 0; v.w = v.num ? NULL : h->value.a_w.w_symbol->s_name; return v; }
static int span_isect(t_span a, t_span b, t_span *o){
    o->b = rat_max(a.b, b.b); o->e = rat_min(a.e, b.e);
    return rat_cmp(o->b, o->e) < 0;
}
static void euclidp_query(const t_pat *p, t_span q, t_haps *out){
    if(rat_cmp(q.b, q.e) > 0) return;                        // a reversed span (negative factor): nothing, as spanCycles gives none
    t_etri *tr = NULL; int nt = 0, ct = 0;
    t_haps h0 = {0};
    p->u.eup.arg[0]->query(p->u.eup.arg[0], q, &h0);
    for(int i = 0; i < h0.n && !g_rat_ovf && !g_qerr; i++){
        const t_hap *a = &h0.v[i];
        t_span W = a->has_whole ? a->whole : a->part;
        t_haps h1 = {0};
        p->u.eup.arg[1]->query(p->u.eup.arg[1], W, &h1);
        t_haps h2 = {0};
        if(p->u.eup.arg[2]) p->u.eup.arg[2]->query(p->u.eup.arg[2], W, &h2);
        for(int j = 0; j < h1.n && !g_rat_ovf; j++){
            t_span s1;
            if(!span_isect(a->part, h1.v[j].part, &s1)) continue;
            if(!p->u.eup.arg[2]){
                if(nt == ct){ ct = ct ? ct * 2 : 16; tr = (t_etri *)realloc(tr, sizeof(t_etri) * ct); }
                tr[nt].part = s1; tr[nt].whole = W;
                tr[nt].layer = a->layer ? a->layer : h1.v[j].layer;
                tr[nt].v[0] = jsv_of(a); tr[nt].v[1] = jsv_of(&h1.v[j]); tr[nt].v[2] = (t_jsv){1, 0, NULL};
                nt++;
                continue;
            }
            for(int k = 0; k < h2.n; k++){
                t_span s2;
                if(!span_isect(s1, h2.v[k].part, &s2)) continue;
                if(nt == ct){ ct = ct ? ct * 2 : 16; tr = (t_etri *)realloc(tr, sizeof(t_etri) * ct); }
                tr[nt].part = s2; tr[nt].whole = W;
                tr[nt].layer = a->layer ? a->layer : h1.v[j].layer ? h1.v[j].layer : h2.v[k].layer;
                tr[nt].v[0] = jsv_of(a); tr[nt].v[1] = jsv_of(&h1.v[j]); tr[nt].v[2] = jsv_of(&h2.v[k]);
                nt++;
            }
        }
        free(h1.v); free(h2.v);
    }
    free(h0.v);
    // the function is applied to every combination first (a throw there ends the query)
    t_eup *eu = (t_eup *)malloc(sizeof(t_eup) * (nt + 1));
    for(int i = 0; i < nt && !g_rat_ovf && !g_qerr; i++){
        euclid_derive(tr[i].v[0], tr[i].v[1], tr[i].v[2], &eu[i]);
        if(eu[i].st == EU_THROW) qerr("Invalid array length");
        else if(eu[i].st == EU_OVF) g_rat_ovf = 1;           // too many steps: reported like any other overflow
    }
    for(int i = 0; i < nt && !g_rat_ovf && !g_qerr; i++){
        if(eu[i].st != EU_OK) continue;
        t_pat *node = mk_euclid_e(pat_ref(p->u.eup.kid), &eu[i]);
        int from = out->n;
        node->query(node, tr[i].part, out);
        if(voices(p->u.eup.kid) < 2) layer_from(out, from, tr[i].layer);
        pat_unref(node);
    }
    free(eu); free(tr);
}
static t_pat *mk_euclid_pat(t_pat *kid, t_pat *a0, t_pat *a1, t_pat *a2){      // steals everything; a2 may be NULL
    t_pat *p = pat_alloc(PAT_EUCLIDP, euclidp_query);
    p->u.eup.kid = kid; p->u.eup.arg[0] = a0; p->u.eup.arg[1] = a1; p->u.eup.arg[2] = a2;
    return p;
}
// ---- polymeter: Strudel's  stack(...parts.map(part => part.fast(stepsPerCycle.fmap(x => x.div(part.__weight))))) ----
// The fmap makes the factor a non-pure argument even without '%', so fast() is always register()'s innerJoin: the
// steps-per-cycle pattern is queried over the query (without '%' it is one value per cycle) and the part is played,
// sped up by steps / weight, over the PART of each of its haps. So haps are cut at every cycle boundary. The stack
// that holds the parts catches a throw of one part and keeps the others.

// Fraction(value) for a steps-per-cycle value; 0 = it throws (error flag set) or overflows
static int frac_of_hap(const t_hap *h, t_rat *r){
    if(h->list) return frac_from_list(h->list, r);
    if(h->value.a_type == A_SYMBOL){
        if(frac_from_string(h->value.a_w.w_symbol->s_name, r)) return 1;
        if(!g_rat_ovf) qerr("Invalid argument");
        return 0;
    }
    if(h->value.a_type != A_FLOAT || h->dv != h->dv || h->dv - h->dv != 0){ qerr("Invalid argument"); return 0; }
    return rat_from_double(h->dv, r);
}

// A factor of 0 makes Strudel query the part at the single instant 0 and divide the times of what it finds by 0:
// a throw if anything is there. at0() is that zero-width query. At instant 0 every time map (fast, slow, the step
// that starts at 0, cycle 0) is the identity, also a reversing one, so a tiny span would not do. Only the
// existence of a hap matters in the end; value and whole are kept for '?' '..' ':' and patterned arguments.
// The haps have part 0-0.
static void at0(const t_pat *p, t_haps *out);
static t_span span0(void){ t_span z = { {0, 1}, {0, 1} }; return z; }
static void at0_scaled(const t_pat *p, t_rat f, t_haps *out){     // fast(f), f != 0
    int from = out->n;
    at0(p, out);
    remap(out, from, rat_int(0), rat_div(rat_int(1), f), rat_int(0));
}
static void at0_times(const t_pat *p, t_rat f, t_haps *out){      // fast(f) with f a Fraction, which may be 0
    if(f.n){ at0_scaled(p, f, out); return; }
    t_haps ph = {0};
    at0(p, &ph);
    if(ph.n) qerr("Division by Zero");
    free(ph.v);
}
static void at0(const t_pat *p, t_haps *out){
    if(g_rat_ovf) return;
    switch(p->kind){
    case PAT_SILENCE: break;
    case PAT_PURE: {
        t_hap h;
        h.whole.b = rat_int(0); h.whole.e = rat_int(1); h.has_whole = 1;
        h.part = span0();
        h.value = p->u.pure.value; h.dv = p->u.pure.dval; h.list = NULL; h.layer = 0;
        haps_push(out, h);
        break;
    }
    case PAT_FAST: at0_times(p->u.fast.kid, p->u.fast.factor, out); break;
    case PAT_REPCYC: at0(p->u.fast.kid, out); break;
    case PAT_SEQ:
        for(int i = 0; i < p->u.seq.n; i++){
            if(p->u.seq.s[i].n || !p->u.seq.w[i].n) continue;       // only a step that starts at 0 holds instant 0
            int from = out->n, outer = g_qerr;
            if(p->u.seq.guard) g_qerr = 0;
            at0(p->u.seq.kid[i], out);
            remap(out, from, rat_int(0), p->u.seq.w[i], rat_int(0));
            if(p->u.seq.guard){
                if(g_qerr) out->n = from;
                g_qerr = outer;
            }
        }
        break;
    case PAT_STACK:
        for(int i = 0; i < p->u.stack.n; i++){
            int from = out->n, outer = g_qerr;
            g_qerr = 0;
            at0(p->u.stack.kid[i], out);
            if(g_qerr) out->n = from;
            g_qerr = outer;
        }
        break;
    case PAT_CHOOSE: {
        int n = p->u.cho.n;
        double k = floor(js_rand_legacy(rat_f(p->u.cho.off)) * (double)n + 0.0);
        at0(p->u.cho.kid[k < 0 ? 0 : k > n - 1 ? n - 1 : (int)k], out);
        break;
    }
    case PAT_DEGRADE: {
        int from = out->n;
        at0(p->u.deg.kid, out);
        if(!g_qerr) degrade_filter(p, from, out);
        break;
    }
    case PAT_TAIL: {
        t_haps in = {0};
        at0(p->u.tail.kid, &in);
        for(int i = 0; i < in.n && !g_rat_ovf && !g_qerr; i++){
            const t_hap *a = &in.v[i];
            t_haps fr = {0};
            p->u.tail.friend->query(p->u.tail.friend, a->whole, &fr);
            for(int j = 0; j < fr.n && !g_rat_ovf && !g_qerr; j++){
                t_span np;
                if(!js_span_intersection(a->part, fr.v[j].part, &np)) continue;
                t_hap o = *a;
                o.list = list_append(a->list ? a->list : list_append(NULL, item_of(a)), item_of(&fr.v[j]));
                o.value.a_type = A_NULL; o.dv = 0;
                haps_push(out, o);
            }
            free(fr.v);
        }
        free(in.v);
        break;
    }
    case PAT_RANGE: {
        t_haps in = {0};
        at0(p->u.range.kid, &in);
        for(int k = 0; k < in.n && !g_rat_ovf && !g_qerr; k++){
            const t_hap *h = &in.v[k];
            t_span W = h->whole;
            t_rat len = rat_sub(W.e, W.b);
            if(!len.n){ qerr("Division by Zero"); break; }
            t_rat s = rat_int(rat_floor(W.b)), rel = rat_div(rat_sub(rat_int(0), W.b), len), t = rat_add(s, rel);
            t_haps bh = {0};
            if(!p->u.range.arg){
                t_hap B = *h;
                B.value = p->u.range.stop; B.dv = p->u.range.stopd; B.list = NULL;
                haps_push(&bh, B);
            }
            else if(!t.n) at0(p->u.range.arg, &bh);
            else {
                t_span tiny = { t, rat_add(t, rat_make(1, 1 << 20)) };
                p->u.range.arg->query(p->u.range.arg, tiny, &bh);
            }
            double a = h->value.a_type == A_FLOAT ? h->dv : nan_val();
            for(int j = 0; j < bh.n && !g_rat_ovf && !g_qerr; j++){
                double b = bh.v[j].value.a_type == A_FLOAT ? bh.v[j].dv : nan_val();
                int n = range_len(a, b);
                if(n == -2){ qerr("Invalid array length"); break; }
                if(n < 0){ g_rat_ovf = 1; break; }
                if(!n || len.n < 0) continue;                // a backwards whole (negative factor): squeezeJoin's
                int64_t i = rat_floor(rat_mul(rel, rat_int(n)));   // intersection with it is empty
                if(i < 0 || i >= n) continue;
                t_hap o = *h;
                o.whole.b = rat_add(W.b, rat_mul(len, rat_make(i, n)));
                o.whole.e = rat_add(W.b, rat_mul(len, rat_make(i + 1, n)));
                o.dv = a < b ? a + (double)i : a - (double)i;
                SETFLOAT(&o.value, (t_float)o.dv);
                o.list = NULL;
                haps_push(out, o);
            }
            free(bh.v);
        }
        free(in.v);
        break;
    }
    case PAT_EUCLID: {
        t_rat C = p->u.euc.period;
        for(int64_t c = -2; c <= 1 && !g_rat_ovf; c++){
            t_rat base = rat_mul(rat_int(c), C);
            for(int i = 0; i < p->u.euc.n && !g_rat_ovf; i++){
                t_span w = { rat_add(p->u.euc.b[i], base), rat_add(p->u.euc.e[i], base) };
                if(!(rat_cmp(w.b, rat_int(0)) <= 0 && rat_cmp(w.e, rat_int(0)) > 0)) continue;
                t_haps in = {0};
                p->u.euc.kid->query(p->u.euc.kid, w, &in);
                for(int j = 0; j < in.n; j++){
                    t_hap h = in.v[j];
                    t_span np;
                    if(p->u.euc.on && !p->u.euc.on[i]) break;
                    if(!js_span_intersection(span0(), h.part, &np)) continue;
                    h.part = np; h.whole = w; h.has_whole = 1;
                    haps_push(out, h);
                }
                free(in.v);
            }
        }
        break;
    }
    case PAT_INNER: {
        t_haps ob = {0};
        at0(p->u.inner.arg, &ob);
        for(int k = 0; k < ob.n && !g_rat_ovf; k++){
            t_pat tmp;
            if(inner_derive(p, &ob.v[k], &tmp)) at0(&tmp, out);
        }
        free(ob.v);
        break;
    }
    case PAT_EUCLIDP: {
        t_haps h0 = {0};
        at0(p->u.eup.arg[0], &h0);
        for(int i = 0; i < h0.n && !g_rat_ovf && !g_qerr; i++){
            const t_hap *a = &h0.v[i];
            t_haps h1 = {0}, h2 = {0};
            p->u.eup.arg[1]->query(p->u.eup.arg[1], a->whole, &h1);
            if(p->u.eup.arg[2]) p->u.eup.arg[2]->query(p->u.eup.arg[2], a->whole, &h2);
            for(int j = 0; j < h1.n && !g_rat_ovf && !g_qerr; j++){
                t_span np;
                if(!js_span_intersection(a->part, h1.v[j].part, &np)) continue;
                for(int k = 0; k < (p->u.eup.arg[2] ? h2.n : 1) && !g_rat_ovf && !g_qerr; k++){
                    t_jsv r = {1, 0, NULL};
                    if(p->u.eup.arg[2]){
                        if(!js_span_intersection(np, h2.v[k].part, &np)) continue;
                        r = jsv_of(&h2.v[k]);
                    }
                    t_eup e;
                    euclid_derive(jsv_of(a), jsv_of(&h1.v[j]), r, &e);
                    if(e.st == EU_THROW) qerr("Invalid array length");
                    else if(e.st == EU_OVF) g_rat_ovf = 1;
                    else if(e.st == EU_OK){
                        t_pat *node = mk_euclid_e(pat_ref(p->u.eup.kid), &e);
                        at0(node, out);
                        pat_unref(node);
                    }
                }
            }
            free(h1.v); free(h2.v);
        }
        free(h0.v);
        break;
    }
    case PAT_POLY: {
        if(!p->u.poly.spc){
            if(!p->u.poly.has_w) qerr("Division by Zero");
            else at0_times(p->u.poly.kid, rat_div(p->u.poly.steps, p->u.poly.weight), out);
            break;
        }
        t_haps ob = {0};
        at0(p->u.poly.spc, &ob);
        for(int k = 0; k < ob.n && !g_rat_ovf && !g_qerr; k++){
            t_rat r;
            if(!frac_of_hap(&ob.v[k], &r)) break;
            if(!p->u.poly.has_w){ qerr("Division by Zero"); break; }
            at0_times(p->u.poly.kid, rat_div(r, p->u.poly.weight), out);
        }
        free(ob.v);
        break;
    }
    }
}

// part.fast(f) over q. Unlike fast_query a reversed span is handed to every kid (each node answers it as it does).
static void poly_fast(const t_pat *kid, t_rat f, t_span q, t_haps *out){
    if(g_rat_ovf) return;
    if(!f.n){ at0_times(kid, f, out); return; }              // (a hap there throws; nothing else is left to output)
    int from = out->n;
    t_span iq = { rat_mul(q.b, f), rat_mul(q.e, f) };
    kid->query(kid, iq, out);
    remap(out, from, rat_int(0), rat_div(rat_int(1), f), rat_int(0));
}
static void poly_query(const t_pat *p, t_span q, t_haps *out){
    if(!p->u.poly.spc){                                      // no '%': the first part's weight, once per cycle
        if(rat_cmp(q.b, q.e) > 0) return;
        for(t_rat b = q.b; rat_cmp(b, q.e) < 0 && !g_rat_ovf && !g_qerr; ){
            t_rat e = rat_min(q.e, rat_int(rat_floor(b) + 1));
            if(!p->u.poly.has_w){ qerr("Division by Zero"); return; }     // x.div(undefined)
            t_span part = { b, e };
            poly_fast(p->u.poly.kid, rat_div(p->u.poly.steps, p->u.poly.weight), part, out);
            b = e;
        }
        return;
    }
    t_haps ob = {0};
    p->u.poly.spc->query(p->u.poly.spc, q, &ob);
    t_rat *r = (t_rat *)malloc(sizeof(t_rat) * (ob.n + 1));
    for(int k = 0; k < ob.n && !g_rat_ovf && !g_qerr; k++)   // every value is converted before any is played
        frac_of_hap(&ob.v[k], &r[k]);
    if(ob.n && !p->u.poly.has_w) qerr("Division by Zero");
    for(int k = 0; k < ob.n && !g_rat_ovf && !g_qerr; k++){
        int from = out->n;
        poly_fast(p->u.poly.kid, rat_div(r[k], p->u.poly.weight), ob.v[k].part, out);
        if(voices(p->u.poly.kid) < 2) layer_from(out, from, ob.v[k].layer);
    }
    free(r);
    free(ob.v);
}
// For the rests of a layer whose part throws somewhere in the cycle: what can still sound. The part is asked one
// '%' segment and one cycle of its own at a time, and a piece that throws is silent. (The notes themselves are
// Strudel's: a tick window that throws plays nothing of the part.) If the '%' pattern itself throws, the error stays.
static void poly_sounding(const t_pat *p, t_span q, t_haps *out){
    t_haps ob = {0};
    g_qerr = 0;
    if(p->u.poly.spc) p->u.poly.spc->query(p->u.poly.spc, q, &ob);
    else {
        t_hap h; memset(&h, 0, sizeof h);
        h.part = q;
        haps_push(&ob, h);
    }
    if(g_qerr || !p->u.poly.has_w){ free(ob.v); if(!p->u.poly.has_w) g_qerr = 0; return; }   // no weight: all silent
    for(int k = 0; k < ob.n && !g_rat_ovf; k++){
        t_rat r = p->u.poly.steps;
        g_qerr = 0;
        if(p->u.poly.spc && !frac_of_hap(&ob.v[k], &r)) continue;
        t_rat f = rat_div(r, p->u.poly.weight);
        if(f.n == 0) continue;                               // nothing, thrown or not
        t_span seg = ob.v[k].part;
        for(t_rat b = seg.b; rat_cmp(b, seg.e) < 0 && !g_rat_ovf; ){
            t_rat e = f.n > 0 ? rat_min(seg.e, rat_div(rat_int(rat_floor(rat_mul(b, f)) + 1), f)) : seg.e;
            t_span piece = { b, e };
            int from = out->n;
            g_qerr = 0;
            poly_fast(p->u.poly.kid, f, piece, out);
            if(g_qerr) out->n = from;
            b = e;
        }
    }
    g_qerr = 0;
    free(ob.v);
}
static t_pat *mk_poly(t_pat *kid, t_pat *spc, t_rat steps, int has_w, t_rat weight){   // steals kid and spc
    t_pat *p = pat_alloc(PAT_POLY, poly_query);
    p->u.poly.kid = kid; p->u.poly.spc = spc; p->u.poly.steps = steps;
    p->u.poly.has_w = has_w; p->u.poly.weight = weight;
    return p;
}
static int has_poly(const t_pat *p){
    if(!p) return 0;
    switch(p->kind){
    case PAT_POLY: return 1;
    case PAT_SILENCE: case PAT_PURE: return 0;
    case PAT_FAST: case PAT_REPCYC: return has_poly(p->u.fast.kid);
    case PAT_SEQ: for(int i = 0; i < p->u.seq.n; i++) if(has_poly(p->u.seq.kid[i])) return 1; return 0;
    case PAT_STACK: for(int i = 0; i < p->u.stack.n; i++) if(has_poly(p->u.stack.kid[i])) return 1; return 0;
    case PAT_CHOOSE: for(int i = 0; i < p->u.cho.n; i++) if(has_poly(p->u.cho.kid[i])) return 1; return 0;
    case PAT_DEGRADE: return has_poly(p->u.deg.kid);
    case PAT_TAIL: return has_poly(p->u.tail.kid) || has_poly(p->u.tail.friend);
    case PAT_RANGE: return has_poly(p->u.range.kid) || has_poly(p->u.range.arg);
    case PAT_EUCLID: return has_poly(p->u.euc.kid);
    case PAT_INNER: return has_poly(p->u.inner.kid) || has_poly(p->u.inner.arg);
    case PAT_EUCLIDP: return has_poly(p->u.eup.kid) || has_poly(p->u.eup.arg[0]) || has_poly(p->u.eup.arg[1])
                          || has_poly(p->u.eup.arg[2]);
    }
    return 0;
}
// Without '{ }' the probe stays a tiny span. With it, reversed spans are common, so ask for instant 0 itself.
static int probe0(const t_pat *kid){
    t_haps ph = {0};
    if(has_poly(kid)) at0(kid, &ph);
    else {
        t_span z = { rat_int(0), rat_make(1, 1 << 20) };
        kid->query(kid, z, &ph);
    }
    int n = ph.n;
    free(ph.v);
    return n != 0;
}

typedef struct { t_pat **v; t_rat *w; int n, cap; int nz; int sh; t_rat sw; } t_plist;   // nz: some step has a non-zero raw weight   // w: step weights (seq only)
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
// takes ownership of l->v and the refs inside; n >= 1, weights != 0 (may be negative), sum != 0.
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
        t_rat b = rat_div(acc, total), e = rat_div(rat_add(acc, l->w[i]), total);
        p->u.seq.rw[i] = l->w[i];
        // Strudel's compress(b, e) gives silence if b > e, or b or e is outside [0, 1]
        // (only reachable with negative weights); w = 0 makes seq_query skip the step
        if(rat_cmp(b, e) > 0 || rat_cmp(b, rat_int(1)) > 0 || rat_cmp(e, rat_int(1)) > 0
           || rat_cmp(b, rat_int(0)) < 0 || rat_cmp(e, rat_int(0)) < 0){
            p->u.seq.s[i] = rat_int(0); p->u.seq.w[i] = rat_int(0);
        }
        else { p->u.seq.s[i] = b; p->u.seq.w[i] = rat_sub(e, b); }
        acc = rat_add(acc, l->w[i]);
    }
    plist_detach(l, 1);
    return p;
}
static t_pat *mk_stack(t_plist *l){
    t_pat *p = pat_alloc(PAT_STACK, stack_query);
    p->u.stack.n = l->n; p->u.stack.kid = l->v;
    p->u.stack.layers = 0;                                   // set for '{}' and the outer ','
    plist_detach(l, 1);
    return p;
}

static t_pat *mk_choose(t_plist *l, int seed){
    t_pat *p = pat_alloc(PAT_CHOOSE, choose_query);
    p->u.cho.n = l->n; p->u.cho.kid = l->v; p->u.cho.seed = seed;
    p->u.cho.off = rat_int(0);
    if(!rat_from_double(0.0003 * (double)seed, &p->u.cho.off)) p->u.cho.off = rat_int(0);   // randOffset * seed, as fraction.js reads it
    plist_detach(l, 1);
    return p;
}

/* ======================= mini-notation parser ======================= */
/*   stack := seq (',' seq)*  |  seq ('|' seq)+  |  seq ('.' seq)+      (one kind of separator per level;
 *            '|' = random choice, '.' = feet: equal-width groups)
 *   seq   := step*
 *   step  := term ( '*' num | '/' num | ':' (word | [ ] | < >) | '..' (word | [ ] | < >) | '(' arg ',' arg [','] [arg] ')' ) *
 *            then any of  '!' num? | '@' num | '_'
 *            ('!' '@' '_' may also follow after spaces and apply to the previous step;
 *             so may '*' '/' '..' '(', unless the last thing was '!' '@' '_' or a ')')
 *   term  := word | '[' stack ']' | '<' stack '>' | '{' seq (',' seq)* '}' ('%' term)?     word '~' or '-' = rest
 *            '<' branch '>' = branch slowed by its total weight; each branch needs >= 1 step
 */

#define MAXDEPTH 64

typedef struct { const char *s; int i, depth; int np; int dry; char err[160];
                 int tw_has; t_rat tw;      // the term just parsed has Strudel's pat.__weight (a [ ] with weighted steps) = tw
                 int sq_has; t_rat sq_w;    // same for the sequence just parsed by parse_seq
                 int seed;                  // krill's `seed` counter (shared by ? . |)
                 t_pat **dn; int ndn, cdn;  // every degrade node made (one reference each), indexed by the step's pending list
               } t_parse;   // np: the last term is not pure (see parse_term)

static int p_fail(t_parse *P, const char *msg){
    if(!P->err[0]) snprintf(P->err, sizeof(P->err), "%s (at char %d)", msg, P->i);
    return 0;
}
static void p_ws(t_parse *P){ while(P->s[P->i] == ' ' || P->s[P->i] == '\t' || P->s[P->i] == '\n') P->i++; }
// krill.pegjs step_char: a letter, a digit, ~ - # . ^ _  (any non-ASCII byte is taken as a letter). Anything else in a step is a
// parse error.
static int is_step_char(unsigned char c){
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '~' || c == '-' || c == '#'
        || c == '.' || c == '^' || c == '_' || c >= 0x80;
}
static int p_word_ok(t_parse *P, int start, int len){
    for(int k = 0; k < len; k++){
        unsigned char c = (unsigned char)P->s[start + k];
        if(is_step_char(c)) continue;
        char m[48];
        snprintf(m, sizeof m, "unexpected '%c'", c);
        P->i = start + k;
        return p_fail(P, m);
    }
    return 1;
}
static t_pat *parse_slice_arg(t_parse *P, int *pure);
// JS  Number(str)  for a step token (mini.mjs: a step is a number iff !isNaN(Number(source))): decimal literals,
// "Infinity" / "-Infinity", and the unsigned 0x / 0b / 0o forms. Anything else (inf, nan, 0x1p3, 1_0, 1e) is a word.
static int js_number(const char *s, double *out){
    const char *p = s;
    if(*p == '+' || *p == '-') p++;
    if(!strcmp(p, "Infinity")){ *out = (*s == '-') ? -inf_val() : inf_val(); return 1; }
    if(p == s && p[0] == '0' && p[1] && strchr("xXbBoO", p[1])){
        int base = (p[1] == 'x' || p[1] == 'X') ? 16 : (p[1] == 'b' || p[1] == 'B') ? 2 : 8;
        const char *q = p + 2;
        if(!*q) return 0;
        double v = 0;
        for(; *q; q++){
            int d = (*q >= '0' && *q <= '9') ? *q - '0' : (*q >= 'a' && *q <= 'f') ? *q - 'a' + 10 : (*q >= 'A' && *q <= 'F') ? *q - 'A' + 10 : 99;
            if(d >= base) return 0;
            v = v * base + d;
        }
        *out = v; return 1;
    }
    const char *q = p; int nd = 0;
    while(*q >= '0' && *q <= '9'){ q++; nd++; }
    if(*q == '.'){ q++; while(*q >= '0' && *q <= '9'){ q++; nd++; } }
    if(!nd) return 0;
    if(*q == 'e' || *q == 'E'){
        q++; if(*q == '+' || *q == '-') q++;
        if(!(*q >= '0' && *q <= '9')) return 0;
        while(*q >= '0' && *q <= '9') q++;
    }
    if(*q) return 0;
    *out = strtod(s, NULL);
    return 1;
}

static int is_delim(char c){
    return c == 0 || c == ' ' || c == '\t' || c == '\n' || c == '[' || c == ']'
        || c == '<' || c == '>' || c == ',' || c == '*' || c == '/' || c == '!' || c == '@'
        || c == '(' || c == ')' || c == '?' || c == '|' || c == ':' || c == '{' || c == '}' || c == '%';
}

// '.' as a foot separator, tested where a new term would start: a '.' followed by whitespace,
// end, or a bracket. ('.5', '..', '...', '.b' are words/numbers; 'a.' and 'a.b' never get here)
static int dot_ends(char nx){
    return nx == 0 || nx == ' ' || nx == '\t' || nx == '\n' || nx == '[' || nx == ']' || nx == '<' || nx == '>'
        || nx == '{' || nx == '}' || nx == '%';
}
static int is_lone_dot(const t_parse *P){
    return P->s[P->i] == '.' && dot_ends(P->s[P->i + 1]);
}

// exact decimal -> rational, no floats. digits[.digits]
// krill.pegjs:  number = minus? int frac? exp?  with  int = "0" / [1-9][0-9]*,  frac = "." [0-9]+,
// exp = [eE] [-+]? [0-9]+, read with parseFloat. Returns 0 (nothing consumed) when there is no number here.
static int p_gnum(t_parse *P, double *out){
    const char *s = P->s + P->i;
    int i = 0;
    if(s[i] == '-') i++;
    if(s[i] == '0') i++;
    else if(s[i] >= '1' && s[i] <= '9'){ while(s[i] >= '0' && s[i] <= '9') i++; }
    else return 0;
    if(s[i] == '.' && s[i + 1] >= '0' && s[i + 1] <= '9'){ i++; while(s[i] >= '0' && s[i] <= '9') i++; }
    if(s[i] == 'e' || s[i] == 'E'){
        int j = i + 1;
        if(s[j] == '-' || s[j] == '+') j++;
        if(s[j] >= '0' && s[j] <= '9'){ while(s[j] >= '0' && s[j] <= '9') j++; i = j; }
    }
    char buf[80];
    if(i >= (int)sizeof buf) return p_fail(P, "number too long") - 1;   // (never 1)
    memcpy(buf, s, i); buf[i] = 0;
    *out = strtod(buf, NULL);
    P->i += i;
    return 1;
}

static t_pat *parse_stack(t_parse *P);
static t_pat *parse_seq(t_parse *P, t_rat *total, int *nz);
static t_pat *parse_term(t_parse *P);

// '{' at P->i: krill's  polymeter = "{" polymeter_stack "}" ("%" slice)?  -- sequences separated by ',' only, the
// '%' directly after the '}'. Each part is played at  steps / weight,  its weight being the sum of its step
// weights (Strudel's __weight) and steps the '%' pattern or else the weight of the first part.
static t_pat *parse_polymeter(t_parse *P){
    P->i++;
    if(++P->depth > MAXDEPTH){ p_fail(P, "nesting too deep"); return NULL; }
    t_plist L = {0};                                         // w: the part's weight, or 0 = none
    for(;;){
        t_rat tot = rat_int(0);
        t_pat *s = parse_seq(P, &tot, NULL);
        if(!s) goto fail;
        p_ws(P);
        if(tot.n == 0){ pat_unref(s); p_fail(P, "step expected"); goto fail; }
        // a part has no weight if every step weighs 0, unless it is a single weighted [ ] (sequence(x) is x)
        plist_pushw(&L, s, P->sq_has ? P->sq_w : rat_int(0));
        if(P->s[P->i] == ','){ P->i++; continue; }
        break;
    }
    if(P->s[P->i] != '}'){ p_fail(P, "missing '}'"); goto fail; }
    P->i++;
    t_pat *spc = NULL;
    if(P->s[P->i] == '%'){
        P->i++;
        p_ws(P);
        if(!(spc = parse_term(P))) goto fail;
    }
    P->depth--;
    t_rat steps = L.w[0];
    for(int i = 0; i < L.n; i++)
        L.v[i] = mk_poly(L.v[i], spc ? pat_ref(spc) : NULL, steps, L.w[i].n != 0, L.w[i]);
    pat_unref(spc);
    t_pat *st = mk_stack(&L);                                // a stack even for one part
    st->u.stack.layers = 1;
    return st;
fail:
    plist_free(&L);
    P->depth--;
    return NULL;
}

static t_pat *parse_term(t_parse *P){
    char c = P->s[P->i];
    P->tw_has = 0;
    if(c == '['){
        P->i++;
        if(++P->depth > MAXDEPTH){ p_fail(P, "nesting too deep"); return NULL; }
        t_pat *p = parse_stack(P);
        P->depth--;
        if(!p) return NULL;
        P->tw_has = P->sq_has; P->tw = P->sq_w;
        P->np = 1;                      // Strudel: a [ ] is never pure (even around one step: timeCat -> withSteps copies it)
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
            int nz = 0;
            t_pat *s = parse_seq(P, &tot, &nz);
            if(!s){ plist_free(&L); P->depth--; return NULL; }
            if(tot.n == 0){                              // no steps: Strudel's grammar needs one
                pat_unref(s); plist_free(&L); P->depth--;
                p_fail(P, "empty branch in '<>'");
                return NULL;
            }
            if(!nz){                                     // every weight 0: a plain sequence, which has no __weight to slow by ...
                if(P->sq_has) tot = P->sq_w;             // ... unless it is one step that is itself a weighted [ ] (sequence(x) is x)
                else {
                    pat_unref(s); plist_free(&L); P->depth--;
                    p_fail(P, "all steps in '<>' have weight 0");
                    return NULL;
                }
            }
            if(tot.n != 1 || tot.d != 1) s = mk_fast(s, rat_div(rat_int(1), tot));   // _slow(weight sum); a negative one reverses the span
            plist_push(&L, s);
            p_ws(P);
            if(is_lone_dot(P)){ plist_free(&L); P->depth--; p_fail(P, "'.' not allowed inside '<>'"); return NULL; }
            if(P->s[P->i] == '|'){ plist_free(&L); P->depth--; p_fail(P, "'|' not allowed inside '<>'"); return NULL; }
            if(P->s[P->i] == ','){ P->i++; continue; }
            break;
        }
        P->depth--;
        if(P->s[P->i] != '>'){ plist_free(&L); p_fail(P, "missing '>'"); return NULL; }
        P->i++;
        P->np = 1;                                       // Strudel: <> is a stack of slowed branches (even one), never pure
        P->tw_has = 0;                                   // and a stack has no __weight (the branches set it while parsing)
        return mk_stack(&L);
    }
    if(c == '{'){
        t_pat *p = parse_polymeter(P);
        if(!p) return NULL;
        P->np = 1;                                           // a stack: never pure, and it has no __weight
        P->tw_has = 0;
        return p;
    }
    int st = P->i;
    while(!is_delim(P->s[P->i])) P->i++;
    int len = P->i - st;
    if(!len){ char m[40]; snprintf(m, sizeof m, "unexpected '%c'", c ? c : '$'); p_fail(P, m); return NULL; }
    P->np = 0;
    if(!p_word_ok(P, st, len)) return NULL;
    char buf[MAXPDSTRING];
    if(len >= MAXPDSTRING) len = MAXPDSTRING - 1;
    memcpy(buf, P->s + st, len); buf[len] = 0;
    if(!strcmp(buf, "~") || !strcmp(buf, "-")){ P->np = 1; return mk_silence(); }
    if(!strcmp(buf, ".") || !strcmp(buf, "_")){ P->i = st; p_fail(P, "unexpected '.'"); return NULL; }   // krill: a step is never just "." or "_"
    t_atom a;
    double f;
    if(js_number(buf, &f)){ SETFLOAT(&a, (t_float)f); return mk_pure_d(a, f); }
    SETSYMBOL(&a, gensym(buf));
    return mk_pure(a);
}

// One step as Strudel resolves it (mini.mjs + krill.pegjs): a pattern with a weight and a
// list of ops applied in order.
//   '@w' adds w-1 to the weight, '_' adds 1, '_n' adds n-1.
//   '!' / '!n' set reps += n-1 (n may be 0 or fractional), reset the extra weight, and place
//   the replicate op *after* the ops written before it; ops written after the last '!'
//   apply to the whole repeated step ("a!/3" = (a!)/3, not (a/3)!).
//   weight = reps + extra; weight 0 counts as 1 (`weight || 1`); reps 0 = silence.
// an op written after the last '!': a '*' '/' factor (kind 0), '.. stop' (kind 1) or '(p,s,r)' (kind 2);
// kind 3: '*' '/' with a patterned argument; kind 4: '..' with a patterned stop (arg); kind 5: '(p,s[,r])' with
// patterned arguments (arg, arg2, arg3 or NULL); kind 6: '?' (arg = the node); kind 7: ':' (arg = the right side)
typedef struct { int kind; t_rat f; t_atom stop; double stopd; t_eup eu; t_pat *arg, *arg2, *arg3; int mode; } t_pop;
static void pop_release(t_pop *o){ pat_unref(o->arg); pat_unref(o->arg2); pat_unref(o->arg3); o->arg = o->arg2 = o->arg3 = NULL; }
static t_pat *pop_apply(t_pat *p, t_pop *o){
    if(o->kind == 7){ t_pat *a = o->arg; o->arg = NULL; return mk_tail(p, a); }
    if(o->kind == 6){ t_pat *n = o->arg; o->arg = NULL; n->u.deg.kid = p; return n; }   // degrade: arg is the node
    if(o->kind == 5){ t_pat *a = o->arg, *b = o->arg2, *c = o->arg3; o->arg = o->arg2 = o->arg3 = NULL; return mk_euclid_pat(p, a, b, c); }
    if(o->kind == 3){ t_pat *a = o->arg; o->arg = NULL; return mk_inner(o->mode, a, p); }
    if(o->kind == 4){ t_pat *a = o->arg; o->arg = NULL; return mk_range_arg(p, a); }
    if(o->kind == 2) return mk_euclid_e(p, &o->eu);
    return o->kind ? mk_range(p, o->stop, o->stopd) : mk_fast(p, o->f);
}

typedef struct {
    t_pat *cur;
    t_rat reps;
    double wd, rd;                  // krill's options_.weight and options_.reps (JS doubles)
    int bang;                       // a '!' was seen
    t_pop *post; int npost, cap;    // ops ('*' '/' '..') written after the last '!'
    int pzero;                      // a "*0" / "/..." gave silence after the last '!'
    int zfrom;                      // post[zfrom..] are the (patterned) ops written after that silence
    int wsok;                       // a space may come before '*' '/' '..' (see parse_seq)
    t_pat *t0; int tw_has; t_rat tw;   // the term, and its __weight (kept only while no op built a new pattern on it)
    int *qi; int nq, cq;            // the '?' ops of this step (indexes into P->dn), seeded when the step is complete
} t_step;

static void st_post_release(t_step *st){          // drop the argument patterns of ops that were never applied
    for(int i = 0; i < st->npost; i++) pop_release(&st->post[i]);
}
static void st_clear(t_step *st){
    st_post_release(st);
    free(st->post); free(st->qi);
    memset(st, 0, sizeof *st);
}
static void st_begin(t_step *st, t_pat *cur){
    st->cur = cur; st->reps = rat_int(1); st->wd = 1; st->rd = 1; st->bang = 0;
    st->npost = 0; st->pzero = 0; st->zfrom = 0; st->wsok = 1;
    st->t0 = cur; st->tw_has = 0; st->tw = rat_int(0);
}
static void st_free(t_step *st){ if(st->cur) pat_unref(st->cur); st_clear(st); }

static void st_post_push(t_step *st, t_pop o){
    if(st->npost == st->cap){
        st->cap = st->cap ? st->cap * 2 : 4;
        st->post = (t_pop *)realloc(st->post, sizeof(t_pop) * st->cap);
    }
    st->post[st->npost++] = o;
}
// apply the ops that follow the last '!' to cur (needed when another '!' comes)
// apply the ops after a '!' to child. After a zero factor everything before it is dropped (Strudel's fast(0) is
// silence without looking at its pattern), but a patterned '*' written later still looks at its argument
// (Strudel evaluates the argument even for a silent pattern: "a!2*0*<~ b>" throws).
static t_pat *st_apply_post(t_step *st, t_pat *child){
    int from = 0;
    if(st->pzero){
        pat_unref(child); child = mk_silence();
        from = st->zfrom;
        for(int i = 0; i < from; i++) pop_release(&st->post[i]);
    }
    for(int i = from; i < st->npost; i++) child = pop_apply(child, &st->post[i]);
    return child;
}
static void st_fold_post(t_step *st){
    st->cur = st_apply_post(st, st->cur);
    st->npost = 0; st->pzero = 0;
}

// krill's op_degrade is a closure that takes `seed++` when slice_with_ops applies its ops, i.e. once the whole step
// (including the `?`s inside its ops' arguments) is parsed: seeds are given here, in the order the `?`s were written.
static void st_seed(t_parse *P, t_step *st){
    for(int i = 0; i < st->nq; i++){
        t_pat *n = P->dn[st->qi[i]];
        n->u.deg.seed = P->seed++;
        t_rat off = rat_int(0);
        if(!rat_from_double(0.0003 * (double)n->u.deg.seed, &off)) off = rat_int(0);   // randOffset * seed, as fraction.js reads it
        n->u.deg.off = off;
    }
    st->nq = 0;
}

static int seq_flush(t_parse *P, t_plist *L, t_step *st){
    if(!st->cur) return 1;
    st_seed(P, st);
    t_pat *cur = st->cur;
    t_rat total = rat_int(0);                                // Strudel's weight (a double, as Fraction() sees it)
    if(st->wd != 0 && !rat_from_double(st->wd, &total)) g_rat_ovf = 1;
    if(g_rat_ovf){ st_free(st); return p_fail(P, "rational overflow"); }
    if(total.n != 0) L->nz = 1;
    if(total.n == 0) total = rat_int(1);                      // `weight || 1`
    // a single-step sequence is its step itself, so it keeps the step's __weight unless an op built a new pattern on it
    L->sh = st->tw_has && cur == st->t0 && !st->bang && st->reps.n == 1; L->sw = st->tw;
    if(st->reps.n == 0){                                      // "a!0": fast(0) is silence; a negative reps is a real (reversing) pattern
        pat_unref(cur); st->cur = NULL;
        t_pat *sil = mk_silence();
        if(st->bang) sil = st_apply_post(st, sil);            // ops written after the '!0' still look at their arguments
        plist_pushw(L, sil, total);
        st_clear(st);
        return 1;
    }
    if(!st->bang){                                            // no '!': one plain step
        plist_pushw(L, cur, total);
        st->cur = NULL; st_clear(st);
        return 1;
    }
    // '!': ONE step of weight reps+extra holding repeatCycles(reps).fast(reps) and the later ops
    // (not reps separate steps: they differ when negative weights make a span invalid)
    t_pat *child = mk_fast(mk_repcyc(cur, st->reps), st->reps);   // also for reps = 1: it splits at cycle edges
    st->cur = NULL;
    child = st_apply_post(st, child);
    plist_pushw(L, child, total);
    st_clear(st);
    return 1;
}

// '*' / '/' attached to the current step, with the number r already read (or the value of a pure argument)
static int step_stretch_rat(t_parse *P, t_step *st, char m, t_rat r){
    st->wsok = 1;                                            // Strudel: the argument eats the spaces after it
    if(P->dry) return 1;                                     // an op written after a euclid argument: parsed, never applied
    if(r.n == 0){                                            // fast 0 = silence
        if(st->bang){ if(!st->pzero){ st->pzero = 1; st->zfrom = st->npost; } }
        else { pat_unref(st->cur); st->cur = mk_silence(); }
        return 1;
    }
    t_rat f = m == '*' ? r : rat_div(rat_int(1), r);
    if(g_rat_ovf) return p_fail(P, "rational overflow");
    if(st->pzero) return 1;
    if(st->bang) st_post_push(st, (t_pop){ .kind = 0, .f = f });
    else st->cur = mk_fast(st->cur, f);
    return 1;
}

// '*' / '/' : a positive rational literal (as before), or Strudel's  slice  as a pattern: a word, '~' or '-',
// '[ ]', '< >'. Strudel's register() calls fast/slow with the plain value when the argument is pure (a step, or
// a [ ] around one unweighted step) and otherwise joins (PAT_INNER: parts are split where the argument's haps
// are). Zero, a negative value, Infinity, '~' give silence. A word or NaN is Strudel's "Invalid argument": a
// parse error for a plain argument, a query error (the window is dropped) inside a pattern.
static int step_stretch(t_parse *P, t_step *st){
    char m = P->s[P->i++];
    int j = P->i;
    while(P->s[j] == ' ' || P->s[j] == '\t' || P->s[j] == '\n') j++;
    char c = P->s[j];
    (void)c;                                                 // the argument is a slice: a step (any word or number), [ ] or < >
    int pure = 0;
    t_pat *arg = parse_slice_arg(P, &pure);
    if(!arg) return 0;
    st->wsok = 1;
    if(P->dry){ pat_unref(arg); return 1; }
    if(arg->kind == PAT_SILENCE){ pat_unref(arg); return step_stretch_rat(P, st, m, rat_int(0)); }
    if(pure){
        const t_atom *a = &arg->u.pure.value;
        double v = arg->u.pure.dval;
        t_rat r = rat_int(0);
        int bad, ok;
        if(a->a_type != A_FLOAT){ bad = !frac_from_string(a->a_w.w_symbol->s_name, &r); ok = !bad; }   // Fraction("1_0") reads it
        else { bad = v != v || (v - v != 0); ok = !bad && v != 0 && rat_from_double(v, &r); }   // NaN, Infinity throw; 0: silence
        pat_unref(arg);
        if(bad) return p_fail(P, "invalid argument");
        if(g_rat_ovf) return p_fail(P, "rational overflow");
        if(!ok) r = rat_int(0);                              // the number 0: silence (a negative factor reverses the span)
        else if(r.n == 0){                                   // Fraction(1e-9) = 0: Strudel divides by zero
            if(m == '/') return p_fail(P, "division by zero");
            st->wsok = 1;                                    // fast: Fraction 0, not the number 0: a pattern with a hap at 0 throws
            if(P->dry || st->pzero) return 1;
            if(st->bang) st_post_push(st, (t_pop){ .kind = 0, .f = rat_int(0) });
            else st->cur = mk_fast(st->cur, rat_int(0));
            return 1;
        }
        return step_stretch_rat(P, st, m, r);
    }
    int mode = m == '*' ? INNER_FAST : INNER_SLOW;
    if(st->bang) st_post_push(st, (t_pop){ .kind = 3, .f = rat_int(0), .arg = arg, .mode = mode });
    else st->cur = mk_inner(mode, arg, st->cur);
    return 1;
}

// '..' at P->i: Strudel's  op_range = ".." slice  (the stop is a slice: no ops of its own, so "0 .. 3*2" is
// "(0 .. 3)*2"). A single step ("0 .. 3", "0 ..3", "[0 1]..3") keeps the literal fast path (mk_range); a
// '[ ]', '< >' or '{ }' stop is a pattern (mk_range_arg: bind over the stop, see range_arg_query). The spaces
// before the stop are skipped here. If no step follows, the '..' is not a range but a word of its own, as in
// Strudel's PEG (nothing is consumed: returns 0).
// Returns 1 when applied, 0 when '..' is not a range here, -1 on error.
static int step_range(t_parse *P, t_step *st){
    int j = P->i + 2;
    while(P->s[j] == ' ' || P->s[j] == '\t' || P->s[j] == '\n') j++;
    int w0 = j;
    if(P->s[j] == '[' || P->s[j] == '<' || P->s[j] == '{'){
        int pure = 0;
        P->i += 2;
        t_pat *arg = parse_slice_arg(P, &pure);              // skips the spaces
        if(!arg) return -1;
        st->wsok = 1;                                        // the stop eats the spaces after it
        if(st->pzero){ pat_unref(arg); return 1; }           // after a silent '*0' nothing is queried: arg is never looked at
        if(st->bang) st_post_push(st, (t_pop){ .kind = 4, .f = rat_int(0), .arg = arg });
        else st->cur = mk_range_arg(st->cur, arg);
        return 1;
    }
    while(!is_delim(P->s[j])) j++;
    int len = j - w0;
    if(!len || (len == 1 && (P->s[w0] == '.' || P->s[w0] == '_'))) return 0;   // no step (a lone '.' / '_' is none)
    if(!p_word_ok(P, w0, len)) return -1;
    char buf[MAXPDSTRING];
    if(len >= MAXPDSTRING) len = MAXPDSTRING - 1;
    memcpy(buf, P->s + w0, len); buf[len] = 0;
    t_atom a;
    double f;
    if(js_number(buf, &f)) SETFLOAT(&a, (t_float)f);
    else SETSYMBOL(&a, gensym(buf));                         // a word or '~' '-': no values
    if(!P->dry && st->cur->kind == PAT_PURE && st->cur->u.pure.value.a_type == A_FLOAT && a.a_type == A_FLOAT
       && range_len(st->cur->u.pure.dval, f) == -1){
        P->i = w0; p_fail(P, "range too long"); return -1;
    }
    P->i = j;
    st->wsok = 1;                                            // the step eats the spaces after it
    if(st->pzero) return 1;
    if(st->bang) st_post_push(st, (t_pop){ .kind = 1, .f = rat_int(0), .stop = a, .stopd = f });
    else st->cur = mk_range(st->cur, a, f);
    return 1;
}

static t_pat *parse_arg_elem(t_parse *P, int *pure);

// Before a euclid argument: the two errors of a plain integer that keep their old text (nothing where an argument
// should be; more than 9 digits). Anything else is parsed by parse_arg_elem.
static int euclid_arg_start(t_parse *P){
    p_ws(P);
    int st = P->i;
    char c = P->s[st];
    if(c == '[' || c == '<' || c == '{') return 1;
    int j = st;
    while(!is_delim(P->s[j])) j++;
    if(j == st) return p_fail(P, "euclid: integer expected");
    int k = st, nd = 0;
    if(P->s[k] == '-') k++;
    while(P->s[k] >= '0' && P->s[k] <= '9'){ k++; nd++; }
    if(k == j && nd > 9){ P->i = st; return p_fail(P, "euclid: number too long"); }
    return 1;
}

// '(' at P->i: Strudel's  op_bjorklund = "(" ws p:slice_with_ops ws comma ws s:slice_with_ops ws comma? ws r:slice_with_ops? ws ")"
// Each argument is a pattern (parse_arg_elem). If they are all pure (a step, or a [ ] around one unweighted step) the
// euclid is built directly, as register() calls the function with plain values: a JS throw (a word, NaN,
// Infinity, a fraction that makes Array(n) fail) is a parse error. Otherwise the arguments are joined at query time
// (PAT_EUCLIDP). A given rotation, even 0, is euclidRot; an absent one is euclid.
static int step_euclid(t_parse *P, t_step *st){
    t_pat *a[3] = {NULL, NULL, NULL};
    int pure[3] = {0, 0, 0};
    P->i++;                                                  // '('
    if(!euclid_arg_start(P)) goto fail;
    if(!(a[0] = parse_arg_elem(P, &pure[0]))) goto fail;
    p_ws(P);
    if(P->s[P->i] != ','){ p_fail(P, "euclid: ',' expected"); goto fail; }
    P->i++;
    if(!euclid_arg_start(P)) goto fail;
    if(!(a[1] = parse_arg_elem(P, &pure[1]))) goto fail;
    p_ws(P);
    if(P->s[P->i] == ','){ P->i++; p_ws(P); }                // the comma before the rotation is optional
    if(P->s[P->i] != ')'){
        if(!euclid_arg_start(P)) goto fail;
        if(!(a[2] = parse_arg_elem(P, &pure[2]))) goto fail;
        p_ws(P);
    }
    if(P->s[P->i] != ')'){ p_fail(P, "euclid: missing ')'"); goto fail; }
    if(P->dry){                                              // written after a euclid argument: parsed, dropped
        for(int i = 0; i < 3; i++) pat_unref(a[i]);
        P->i++; st->wsok = 0;
        return 1;
    }
    if(pure[0] && pure[1] && (!a[2] || pure[2])){
        t_jsv v[3] = {{1, 0, NULL}, {1, 0, NULL}, {1, 0, NULL}};
        for(int i = 0; i < 3; i++) if(a[i]){
            v[i].num = a[i]->u.pure.value.a_type == A_FLOAT;
            v[i].d = v[i].num ? a[i]->u.pure.dval : 0;
            v[i].w = v[i].num ? NULL : a[i]->u.pure.value.a_w.w_symbol->s_name;
        }
        t_eup e;
        euclid_derive(v[0], v[1], v[2], &e);
        for(int i = 0; i < 3; i++){ pat_unref(a[i]); a[i] = NULL; }
        if(e.st == EU_THROW) return p_fail(P, "euclid: Invalid array length");
        if(e.st == EU_OVF) return p_fail(P, "euclid: too many steps");
        P->i++;                                              // ')'
        st->wsok = 0;                                        // ')' eats no spaces
        if(st->pzero) return 1;
        if(st->bang) st_post_push(st, (t_pop){ .kind = 2, .f = rat_int(0), .eu = e });
        else st->cur = mk_euclid_e(st->cur, &e);
        return !g_rat_ovf || p_fail(P, "rational overflow");
    }
    P->i++;                                                  // ')'
    st->wsok = 0;
    if(st->bang) st_post_push(st, (t_pop){ .kind = 5, .f = rat_int(0), .arg = a[0], .arg2 = a[1], .arg3 = a[2] });
    else st->cur = mk_euclid_pat(st->cur, a[0], a[1], a[2]);
    return 1;
fail:
    for(int i = 0; i < 3; i++) pat_unref(a[i]);
    return 0;
}

// '?' at P->i: krill's  op_degrade = "?" number?  (no space before the number; the amount defaults to 0.5).
// The node is made now (it is applied to the step, or after the last '!', as the other ops), its seed later (st_seed).
static int step_degrade(t_parse *P, t_step *st){
    P->i++;
    double amt = 0.5;
    int r = p_gnum(P, &amt);
    if(r < 0) return 0;                                      // a number of 80+ characters (p_gnum's limit)
    if(!r) amt = 0.5;
    st->wsok = 0;                                            // '?' and its number eat no spaces: no ' *2' after them
    if(P->ndn == P->cdn){ P->cdn = P->cdn ? P->cdn * 2 : 16; P->dn = (t_pat **)realloc(P->dn, sizeof(t_pat *) * P->cdn); }
    t_pat *n = mk_degrade(amt);
    P->dn[P->ndn] = n;                                       // this reference is released by mini_parse
    if(st->nq == st->cq){ st->cq = st->cq ? st->cq * 2 : 4; st->qi = (int *)realloc(st->qi, sizeof(int) * st->cq); }
    st->qi[st->nq++] = P->ndn++;
    if(P->dry) return 1;                                     // written after a euclid argument: dropped (the seed is still taken)
    if(st->bang) st_post_push(st, (t_pop){ .kind = 6, .f = rat_int(0), .arg = pat_ref(n) });
    else { n->u.deg.kid = st->cur; st->cur = pat_ref(n); }
    return 1;
}

// ':' at P->i: krill's  op_tail = ":" slice
static int step_tail(t_parse *P, t_step *st){
    P->i++;
    int pure = 0;
    t_pat *arg = parse_slice_arg(P, &pure);                  // skips the spaces
    if(!arg) return 0;
    st->wsok = 1;                                            // the slice eats the spaces after it
    if(P->dry){ pat_unref(arg); return 1; }                  // written after a euclid argument: dropped
    if(st->bang) st_post_push(st, (t_pop){ .kind = 7, .f = rat_int(0), .arg = arg });
    else st->cur = mk_tail(st->cur, arg);
    return 1;
}

// '@', '_' or '!' at P->i, applied to the current step
static int step_op(t_parse *P, t_step *st){
    char m = P->s[P->i++];
    st->wsok = 0;                                            // '@' '!' '_' leave no space for '*' '/' '..'
    double a = 2;                                            // krill: a ?? 2;  weight = (weight + a) - 1 in JS doubles
    if(!p_gnum(P, &a)) a = 2;
    if(m == '_' || m == '@'){
        st->wd = (st->wd + a) - 1;
        return 1;
    }
    st_fold_post(st);                                        // ops so far come before the repeat
    st->rd = (st->rd + a) - 1;
    st->wd = st->rd;                                         // options_.weight = reps
    t_rat r = rat_int(0);
    if(!rat_from_double(st->rd, &r)){ if(P->dry) return 1; return p_fail(P, "rational overflow"); }
    st->reps = r;
    if(!P->dry && g_rat_ovf) return p_fail(P, "rational overflow");
    if(!P->dry && rat_cmp(st->reps, rat_int(1024)) > 0) return p_fail(P, "too many repeats");
    st->bang = 1;
    return 1;
}
static int step_attached(t_parse *P, t_step *st){
    for(;;){
        char m = P->s[P->i];
        if(m == '*' || m == '/'){ if(!step_stretch(P, st)) return 0; }
        else if(m == '!' || m == '@'){ if(!step_op(P, st)) return 0; }
        else if(m == '('){ if(!step_euclid(P, st)) return 0; }
        else if(m == '?'){ if(!step_degrade(P, st)) return 0; }
        else if(m == ':'){ if(!step_tail(P, st)) return 0; }
        else if(m == '.' && P->s[P->i + 1] == '.'){
            int r = step_range(P, st);
            if(r < 0) return 0;
            if(!r) return 1;                                 // a word of its own: parse_seq reads it
        }
        else return 1;
    }
}

// The argument of '*' '/' '..': Strudel's  slice = step / sub_cycle / polymeter / slow_sequence  (leading
// spaces allowed). *pure: Strudel's register() calls the function directly only for a pure argument
// (a step, or a [ ] holding one step without weight); anything else is joined (PAT_INNER).
static t_pat *parse_slice_arg(t_parse *P, int *pure){
    p_ws(P);
    t_pat *t = parse_term(P);
    if(!t) return NULL;
    *pure = t->kind == PAT_PURE && !P->np;
    return t;
}

static int step_stretch(t_parse *P, t_step *st);
static int step_range(t_parse *P, t_step *st);
static int step_euclid(t_parse *P, t_step *st);
static int step_op(t_parse *P, t_step *st);
static int step_attached(t_parse *P, t_step *st);

// A euclid argument: Strudel's  slice_with_ops. mini.mjs patternifies an `element` as its source only, so
// the ops written after the slice are parsed and then dropped ("bd(3*2,8)" is "bd(3,8)"). Returns the
// slice; *pure as for parse_slice_arg.
static t_pat *parse_arg_elem(t_parse *P, int *pure){
    p_ws(P);
    t_pat *t = parse_term(P);
    if(!t) return NULL;
    int np = P->np, ovf0 = g_rat_ovf;
    t_pat *src = pat_ref(t);
    t_step st = {0};
    st_begin(&st, t);
    P->dry++;                                                // the ops below are only parsed: no semantic error, no overflow
    if(!step_attached(P, &st)) goto fail;
    for(;;){
        p_ws(P);
        char c = P->s[P->i];
        if(c == '!' || c == '@' || c == '_'){
            if(!step_op(P, &st) || !step_attached(P, &st)) goto fail;
            continue;
        }
        if(st.wsok && (c == '*' || c == '/')){ if(!step_stretch(P, &st)) goto fail; continue; }
        if(st.wsok && c == ':'){ if(!step_tail(P, &st)) goto fail; continue; }
        if(st.wsok && c == '('){ if(!step_euclid(P, &st) || !step_attached(P, &st)) goto fail; continue; }
        if(st.wsok && c == '?'){ if(!step_degrade(P, &st) || !step_attached(P, &st)) goto fail; continue; }
        if(st.wsok && c == '.' && P->s[P->i + 1] == '.'){
            int r = step_range(P, &st);
            if(r < 0) goto fail;
            if(r) continue;
        }
        break;
    }
    P->dry--; g_rat_ovf = ovf0;
    st_seed(P, &st);                                         // the argument is a slice_with_ops: its `?`s take seeds
    st_free(&st);
    *pure = src->kind == PAT_PURE && !np;
    return src;
fail:
    P->dry--; g_rat_ovf = ovf0;
    st_free(&st);
    pat_unref(src);
    return NULL;
}

static t_pat *parse_seq(t_parse *P, t_rat *total, int *nz){
    t_plist L = {0};
    t_step st = {0};
    {   // krill: sequence = '^'? slice_with_ops+  (the marker only matters for steps counting; the spaces before it were
        // eaten by the bracket / comma / foot that opened the sequence, except at the very start of the pattern)
        int j = P->i;
        while(P->s[j] == ' ' || P->s[j] == '\t' || P->s[j] == '\n') j++;
        if(P->s[j] == '^' && (P->i != 0 || j == 0)) P->i = j + 1;
    }
    for(;;){
        p_ws(P);
        char c = P->s[P->i];
        if(c == 0 || c == ']' || c == '>' || c == '}' || c == ',' || c == '|') break;
        if(c == '.' && is_lone_dot(P)) break;                // feet separator: parse_stack handles it
        // operator on the previous step; whitespace before it is fine ("a !2", "a _ _", "a _2")
        if(c == '!' || c == '@' || (c == '_' && (st.cur || is_delim(P->s[P->i + 1])))){
            if(!st.cur){ char m[48]; snprintf(m, sizeof m, "'%c' with nothing before it", c); p_fail(P, m); goto fail; }
            if(!step_op(P, &st) || !step_attached(P, &st)) goto fail;
            continue;
        }
        // '*' '/' '..' after spaces: Strudel's step, '[]' and '<>' eat the spaces after them (and so do
        // the argument of '*' '/' and the stop of '..'), but '@' '!' '_' and their numbers do not
        if(st.cur && st.wsok && (c == '*' || c == '/')){
            if(!step_stretch(P, &st)) goto fail;
            continue;
        }
        if(st.cur && st.wsok && c == ':'){
            if(!step_tail(P, &st)) goto fail;
            continue;
        }
        if(st.cur && st.wsok && c == '('){
            if(!step_euclid(P, &st) || !step_attached(P, &st)) goto fail;   // ')' eats no spaces: ops stick to it
            continue;
        }
        if(st.cur && st.wsok && c == '?'){
            if(!step_degrade(P, &st) || !step_attached(P, &st)) goto fail;  // '?' eats no spaces either
            continue;
        }
        if(st.cur && st.wsok && c == '.' && P->s[P->i + 1] == '.'){
            int r = step_range(P, &st);
            if(r < 0) goto fail;
            if(r){ continue; }                               // else: '..' is a word, read below
        }
        if(!seq_flush(P, &L, &st)) goto fail_nocur;
        t_pat *t = parse_term(P);
        if(!t) goto fail;
        st_begin(&st, t);
        st.tw_has = P->tw_has; st.tw = P->tw;
        if(!step_attached(P, &st)) goto fail;
    }
    if(!seq_flush(P, &L, &st)) goto fail_nocur;
    if(total){                                           // sum of step weights (0 = no steps)
        t_rat t = rat_int(0);
        for(int i = 0; i < L.n; i++) t = rat_add(t, L.w[i]);
        *total = t;
    }
    if(nz) *nz = L.nz;
    P->sq_has = 0;                                       // the sequence's own __weight (see t_parse)
    if(L.nz){ P->sq_has = 1; P->sq_w = rat_int(0); for(int i = 0; i < L.n; i++) P->sq_w = rat_add(P->sq_w, L.w[i]); }
    else if(L.n == 1 && L.sh){ P->sq_has = 1; P->sq_w = L.sw; }
    st_clear(&st);
    if(L.n == 0){ plist_free(&L); return mk_silence(); }
    if(L.n == 1){ t_pat *p = L.v[0]; plist_detach(&L, 0); return p; }
    { t_rat t = rat_int(0);
      for(int i = 0; i < L.n; i++) t = rat_add(t, L.w[i]);
      if(t.n == 0){ plist_free(&L); p_fail(P, "step weights add up to 0"); return NULL; } }
    { int guard = L.n >= 2 && L.nz;                      // weighted steps are a stack of compress (the stack catches); all weights 0: a plain fastcat
      t_pat *sq = mk_seq(&L); sq->u.seq.guard = guard; return sq; }
fail:
    st_free(&st);
    plist_free(&L);
    return NULL;
fail_nocur:                                              // seq_flush already released the step
    st_clear(&st);
    plist_free(&L);
    return NULL;
}

static t_pat *parse_stack(t_parse *P){
    t_plist L = {0};
    char sep = 0;                               // the separator of this level: ',' '|' or '.' (feet)
    for(;;){
        t_rat tot = rat_int(0);
        t_pat *s = parse_seq(P, &tot, NULL);
        if(!s){ plist_free(&L); return NULL; }
        p_ws(P);
        if(tot.n == 0){ pat_unref(s); plist_free(&L); p_fail(P, "step expected"); return NULL; }   // krill: a sequence needs a step
        plist_push(&L, s);
        char c = P->s[P->i];
        if(is_lone_dot(P)) c = '.';
        else if(c != ',' && c != '|') break;
        if(sep && c != sep){                    // krill: stack_tail / choose_tail / dot_tail exclude each other
            char m[48];
            if(c == '.' || sep == '.') snprintf(m, sizeof m, "'.' cannot be mixed with '%c'", c == '.' ? sep : c);
            else snprintf(m, sizeof m, "'|' cannot be mixed with ','");
            plist_free(&L); p_fail(P, m); return NULL;
        }
        sep = c; P->i++;
    }
    if(L.n == 1){t_pat *p = L.v[0]; plist_detach(&L, 0); return p;}
    P->sq_has = 0;                              // a stack / choice / feet has no __weight
    if(sep == '|') return mk_choose(&L, P->seed++);   // krill's choose_tail: the seed after all its sequences
    if(sep == '.'){                             // Strudel: fastcat(...groups) = equal weights
        P->seed++;                              // krill's dot_tail takes a seed (unused) when its last group is parsed
        return mk_seq(&L);
    }
    return mk_stack(&L);
}

// returns NULL + err filled on failure
// is there a ',' outside every bracket?
static int outer_comma(const char *s){
    int depth = 0;
    for(; *s; s++){
        if(strchr("[{<(", *s)) depth++;
        else if(strchr("]}>)", *s)) depth--;
        else if(*s == ',' && !depth) return 1;
    }
    return 0;
}
static t_pat *mini_parse(const char *src0, char *err, size_t errn){
    char *src = strdup(src0);                                // krill's ws also has \r and U+00A0: same-length spaces (positions kept)
    for(char *q = src; *q; q++){
        if(*q == '\r') *q = ' ';
        else if((unsigned char)q[0] == 0xC2 && (unsigned char)q[1] == 0xA0){ q[0] = ' '; q[1] = ' '; q++; }
    }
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
    for(int i = 0; i < P.ndn; i++) pat_unref(P.dn[i]);
    free(P.dn);
    if(!p)
        snprintf(err, errn, "%s", P.err[0] ? P.err : "parse error");
    else if(p->kind == PAT_STACK && outer_comma(src)) p->u.stack.layers = 1;
    free(src);
    return(p);
}

// ======================= Pd object =======================
#define QGRID 65536 // window edges are quantized to 1/QGRID cycle

static t_class *seqmini_class;

typedef struct _seqmini {
    t_object  x_obj;
    t_clock  *x_clock;
    t_pat    *x_root;
    t_haps    x_haps;
    t_rat    *x_until;                      // per layer: end of the notes still ringing
    t_outlet *x_out_onset;                  // list: onset as float and fraction
    unsigned  x_jump;                       // counts pause/stop/set, to abandon a window in progress
    int       x_paused;                     // continue only works from here
    t_outlet *x_out_phase;                  // float: cycle position, every tick
    t_outlet *x_out_cycle;                  // bang at the end of each cycle
    int64_t   x_banged;                     // last boundary banged
    int       x_in_bang;                    // inside a window: a stop or pause from an outlet must not flush
    t_rat     x_prev;           // end of the last queried window (exact)
    t_rat     x_anchor_cycle;
    double    x_anchor_time;    // logical time of the anchor
    double    x_speed;          // multiplier on cps (1 = 100%)
    double    x_cps;
    double    x_tick_ms;
    int       x_running;
    t_outlet *x_out_val, *x_out_dur;
} t_seqmini;

// the single float -> rational conversion: where "now" lands in cycle time
static t_rat seqmini_now_cycle(t_seqmini *x){
    if(!x->x_running) return x->x_anchor_cycle;
    double ms = clock_gettimesince(x->x_anchor_time);
    int64_t q = (int64_t)(ms * x->x_cps * x->x_speed * (QGRID / 1000.0));
    return rat_add(x->x_anchor_cycle, rat_make(q, QGRID));
}

static int hap_cmp(const void *a, const void *b){
    const t_hap *ha = (const t_hap *)a, *hb = (const t_hap *)b;
    return rat_cmp(ha->has_whole ? ha->whole.b : ha->part.b,
                   hb->has_whole ? hb->whole.b : hb->part.b);
}

// a list as Pd atoms. A nested list keeps Strudel's structure: its elements go between the symbols "[" and "]"
// ([a, [b, c]] is  a [ b c ] ; a word can't be a bracket, so this is unambiguous). The caller frees.
static void atoms_push(t_atom **v, int *n, int *cap, t_atom a){
    if(*n == *cap){ *cap = *cap ? *cap * 2 : 8; *v = (t_atom *)realloc(*v, sizeof(t_atom) * *cap); }
    (*v)[(*n)++] = a;
}
static void list_to_atoms(const t_list *l, t_atom **v, int *n, int *cap){
    const t_item **it = list_items(l);
    for(int i = 0; i < l->n; i++){
        if(!it[i]->sub){ atoms_push(v, n, cap, it[i]->a); continue; }
        t_atom br;
        SETSYMBOL(&br, gensym("["));
        atoms_push(v, n, cap, br);
        list_to_atoms(it[i]->sub, v, n, cap);
        SETSYMBOL(&br, gensym("]"));
        atoms_push(v, n, cap, br);
    }
    free(it);
}
static t_atom *list_atoms(const t_list *l, int *n){
    t_atom *v = NULL;
    int cap = 0;
    *n = 0;
    list_to_atoms(l, &v, n, &cap);
    return v;
}
// for 'query': the same text as the outlet's atoms; cut with "..." when the buffer is full
static void list_str(const t_list *l, char *buf, size_t size, size_t *pos){
    const t_item **it = list_items(l);
    for(int i = 0; i < l->n && *pos + 8 < size; i++){
        if(i) buf[(*pos)++] = ' ';
        if(it[i]->sub){
            buf[(*pos)++] = '[';
            buf[(*pos)++] = ' ';
            list_str(it[i]->sub, buf, size, pos);
            if(*pos + 3 < size){ buf[(*pos)++] = ' '; buf[(*pos)++] = ']'; }
        }
        else {
            char v[MAXPDSTRING];
            atom_string((t_atom *)&it[i]->a, v, sizeof v);
            size_t len = strlen(v);
            if(*pos + len + 8 >= size){ *pos += snprintf(buf + *pos, size - *pos, "..."); break; }
            memcpy(buf + *pos, v, len); *pos += len;
        }
    }
    buf[*pos] = 0;
    free(it);
}

// ---- rests: the silences of each layer (a child of the top comma stack), split at cycle boundaries ----
typedef struct { t_rat b, e; int layer; } t_rest;
typedef struct { t_rest *v; int n, cap; } t_rests;
static int rest_cmp(const void *a, const void *b){
    return rat_cmp(((const t_rest *)a)->b, ((const t_rest *)b)->b);
}
static void rests_push(t_rests *r, t_rat b, t_rat e, int layer){
    if(r->n == r->cap){
        r->cap = r->cap ? r->cap * 2 : 16;
        r->v = (t_rest *)realloc(r->v, sizeof(t_rest) * r->cap);
    }
    r->v[r->n++] = (t_rest){b, e, layer};
}
// add the rests of one layer that start inside [w.b, w.e). The whole cycle is queried, so that
// the full length of a rest is known at the moment it starts. Only notes that are really sent
// (their onset is here) count as sound. *until: where the notes of earlier cycles stop ringing.
static int voices(const t_pat *p){
    int n = 1, m;
    switch(p->kind){
    case PAT_STACK:
        n = 0;                                               // layers add up; a chord has as many as its richest part
        for(int i = 0; i < p->u.stack.n; i++){
            m = voices(p->u.stack.kid[i]);
            if(p->u.stack.layers) n += m;
            else if(m > n) n = m;
        }
        return n;
    case PAT_SEQ: for(int i = 0; i < p->u.seq.n; i++) if((m = voices(p->u.seq.kid[i])) > n) n = m; return n;
    case PAT_CHOOSE: for(int i = 0; i < p->u.cho.n; i++) if((m = voices(p->u.cho.kid[i])) > n) n = m; return n;
    case PAT_FAST: case PAT_REPCYC: return voices(p->u.fast.kid);
    case PAT_DEGRADE: return voices(p->u.deg.kid);
    case PAT_EUCLID: return voices(p->u.euc.kid);
    case PAT_TAIL: return voices_or(p->u.tail.kid, p->u.tail.friend);
    case PAT_RANGE: return voices_or(p->u.range.kid, p->u.range.arg);
    case PAT_INNER: return voices_or(p->u.inner.kid, p->u.inner.arg);
    case PAT_POLY: return voices_or(p->u.poly.kid, p->u.poly.spc);
    case PAT_EUCLIDP:
        n = voices(p->u.eup.kid);
        for(int i = 0; i < 3 && n < 2; i++) if(p->u.eup.arg[i]) n = voices(p->u.eup.arg[i]);
        return n;
    default: return 1;
    }
}
// only >= 0: p holds all the layers, and the rests are those of the haps of layer 'only'
static void layer_rests(const t_pat *p, t_span w, t_rests *out, t_rat *until, int layer, int only){
    t_haps h = {0};
    for(int64_t c = rat_floor(w.b); rat_cmp(rat_int(c), w.e) < 0; c++){
        t_span cyc = { rat_int(c), rat_int(c + 1) };
        h.n = 0; g_rat_ovf = 0; g_qerr = 0;
        p->query(p, cyc, &h);
        if(p->kind == PAT_POLY && g_qerr && !g_rat_ovf){ h.n = 0; poly_sounding(p, cyc, &h); }
        if(g_rat_ovf || g_qerr) continue;              // already reported by the onset query
        if(h.n) qsort(h.v, h.n, sizeof(t_hap), hap_cmp);
        t_rat t = rat_max(cyc.b, *until);              // silent from t, as far as we know
        t_rat ring = *until;
        for(int i = 0; i <= h.n; i++){
            t_rat b = cyc.e, e = cyc.e;                // i == h.n: the end of the cycle
            if(i < h.n){
                if(only >= 0 && h.v[i].layer != only) continue;
                if(!h.v[i].has_whole || rat_cmp(h.v[i].part.b, h.v[i].whole.b) != 0) continue;   /* onsets only */
                b = h.v[i].whole.b;
                e = h.v[i].whole.e;
                ring = rat_max(ring, e);
            }
            if(rat_cmp(b, t) > 0 && rat_cmp(t, w.b) >= 0 && rat_cmp(t, w.e) < 0)
                rests_push(out, t, b, layer);
            t = rat_max(t, e);
        }
        if(rat_cmp(w.e, cyc.e) >= 0) *until = ring;    // remember only once the cycle is over
    }
    free(h.v);
}

// forget the ringing notes (stop, reset, new pattern)
static void rests_forget(t_seqmini *x){
    free(x->x_until);
    x->x_until = NULL;
}

static t_float dur_ms(const t_seqmini *x, t_float cycles){
    return (t_float)(cycles * 1000. / (x->x_cps * x->x_speed));
}

// list: layer, onset in cycles as float, the same as an exact fraction symbol ("3/2", "1/1"), duration in cycles
// as float and as fraction (negative for a rest)
static void onset_out(t_seqmini *x, t_rat t, t_rat dur, int layer){
    char s[48];
    snprintf(s, sizeof s, "%lld/%lld", (long long)t.n, (long long)t.d);
    char d[48];
    snprintf(d, sizeof d, "%lld/%lld", (long long)dur.n, (long long)dur.d);
    t_atom a[5];
    SETFLOAT(a, (t_float)layer);
    SETFLOAT(a + 1, (t_float)rat_f(t));
    SETSYMBOL(a + 2, gensym(s));
    SETFLOAT(a + 3, (t_float)rat_f(dur));
    SETSYMBOL(a + 4, gensym(d));
    outlet_list(x->x_out_onset, &s_list, 5, a);
}

static void rest_out(t_seqmini *x, const t_rest *r){
    t_rat length = rat_sub(r->b, r->e);                // begin - end: negative
    t_float dur = (t_float)rat_f(length);
    onset_out(x, r->b, length, r->layer);
    outlet_float(x->x_out_dur, dur_ms(x, dur));
}

static void seqmini_segment(t_seqmini *x, t_rat end){
    if(rat_cmp(end, x->x_prev) <= 0) return;
    x->x_haps.n = 0; g_rat_ovf = 0; g_qerr = 0;
    t_span w = { x->x_prev, end };
    lists_hold();
    x->x_root->query(x->x_root, w, &x->x_haps);
    if(g_rat_ovf){
        pd_error(x, "seqmini: rational overflow, window dropped");
        x->x_prev = end;
        lists_release();
        return;
    }
    if(g_qerr){                                        // Strudel: the query throws, queryArc returns []
        pd_error(x, "seqmini: %s, window dropped", g_qerr_msg);
        x->x_prev = end;
        lists_release();
        return;
    }
    if(x->x_haps.n) qsort(x->x_haps.v, x->x_haps.n, sizeof(t_hap), hap_cmp);
    t_rests rests = {0};                               // local: an outlet may call back into us
    int layers = voices(x->x_root);
    // a ',' or '{}' at the root whose parts are one layer each (one part '{}' too): each part is asked by itself
    int stack = x->x_root->kind == PAT_STACK && x->x_root->u.stack.n == layers
                && (x->x_root->u.stack.layers || layers == 1);
    if(!x->x_until){
        x->x_until = (t_rat *)malloc(sizeof(t_rat) * (layers + 1));
        for(int i = 0; i < layers; i++) x->x_until[i] = rat_int(0);
    }
    for(int i = 0; i < layers; i++)
        layer_rests(stack ? x->x_root->u.stack.kid[i] : x->x_root, w, &rests, &x->x_until[i], i,
                    !stack && layers > 1 ? i : -1);
    if(rests.n) qsort(rests.v, rests.n, sizeof(t_rest), rest_cmp);
    x->x_prev = end;       // before any output: a pause or set sent from an outlet keeps its position
    int r = 0;
    for(int i = 0; i < x->x_haps.n; i++){
        t_hap *h = &x->x_haps.v[i];
        if(!h->has_whole || rat_cmp(h->part.b, h->whole.b) != 0) continue;   /* onsets only */
        while(r < rests.n && rat_cmp(rests.v[r].b, h->whole.b) <= 0) rest_out(x, &rests.v[r++]);
        t_rat length = rat_sub(h->whole.e, h->whole.b);
        t_float dur = (t_float)rat_f(length);
        t_rat onset = h->whole.b;                          // copy first: an outlet may call back and reuse x_haps
        int layer = h->layer;
        t_atom value = h->value;
        if(h->list){
            int n;
            t_atom *av = list_atoms(h->list, &n);
            onset_out(x, onset, length, layer);
            outlet_float(x->x_out_dur, dur_ms(x, dur));
            outlet_list(x->x_out_val, &s_list, n, av);
            free(av);
            continue;
        }
        onset_out(x, onset, length, layer);
        outlet_float(x->x_out_dur, dur_ms(x, dur));
        if(value.a_type == A_FLOAT) outlet_float(x->x_out_val, value.a_w.w_float);
        else outlet_symbol(x->x_out_val, value.a_w.w_symbol);
    }
    while(r < rests.n) rest_out(x, &rests.v[r++]);
    free(rests.v);
    lists_release();
}

// output everything up to now, stopping at each cycle boundary: the bang for the ended cycle
// goes out before anything of the new one, and a pattern sent from that bang plays from its start
static void seqmini_run(t_seqmini *x){
    t_rat end = seqmini_now_cycle(x);
    unsigned jump = x->x_jump;
    int64_t k = rat_floor(x->x_prev);
    if(rat_cmp(rat_int(k), x->x_prev) < 0) k++;
    for(; rat_cmp(rat_int(k), end) <= 0; k++){
        if(k <= x->x_banged) continue;                     // no cycle ends at 0, never bang twice
        if(rat_cmp(x->x_prev, rat_int(k)) < 0) seqmini_segment(x, rat_int(k));
        if(x->x_jump != jump) return;
        x->x_banged = k;
        outlet_bang(x->x_out_cycle);
        if(x->x_jump != jump) return;                      // paused, stopped or moved from the bang
    }
    // phase (cycle number + fraction), after any bang and before this tick's notes
    outlet_float(x->x_out_phase, (t_float)rat_f(end));
    if(x->x_jump != jump) return;
    seqmini_segment(x, end);
}
static void seqmini_window(t_seqmini *x){
    int was_in = x->x_in_bang;
    x->x_in_bang = 1;
    seqmini_run(x);
    x->x_in_bang = was_in;
}

static void seqmini_tick(t_seqmini *x){
    if(!x->x_running) return;
    seqmini_window(x);
    clock_delay(x->x_clock, x->x_tick_ms);
}

// move to a position, playing or not
static void seqmini_goto(t_seqmini *x, t_rat pos){
    x->x_banged = rat_floor(pos);
    rests_forget(x);
    x->x_prev = x->x_anchor_cycle = pos;
    x->x_anchor_time = clock_getlogicaltime();
    x->x_jump++;
}
/*static void seqmini_reset(t_seqmini *x){
    seqmini_goto(x, rat_int(0));
}*/
static void seqmini_start(t_seqmini *x){
    // from the beginning; when stopped, from where `set` put it (stop and reset leave that at 0)
    int stopped = !x->x_running && !x->x_paused;
    seqmini_goto(x, stopped ? x->x_prev : rat_int(0));
    x->x_paused = 0;
    x->x_running = 1;
    clock_delay(x->x_clock, 0);
}
static void seqmini_continue(t_seqmini *x){           // only resumes a pause
    if(!x->x_paused) return;
    x->x_paused = 0;
    x->x_anchor_cycle = x->x_prev;
    x->x_anchor_time = clock_getlogicaltime();
    x->x_running = 1;
    clock_delay(x->x_clock, 0);
}
static void seqmini_stop(t_seqmini *x){
    if(x->x_running && !x->x_in_bang)                      // flush what is due, unless sent from an outlet
        seqmini_window(x);
    clock_unset(x->x_clock);
    x->x_running = 0;
    x->x_paused = 0;
    seqmini_goto(x, rat_int(0));
}
static void seqmini_pause(t_seqmini *x){
    if(!x->x_running) return;
    if(!x->x_in_bang)
        seqmini_window(x);
    if(!x->x_running) return;                              // stopped or paused during that flush
    clock_unset(x->x_clock);
    x->x_running = 0;
    x->x_paused = 1;
    x->x_anchor_cycle = x->x_prev;                         // continue resumes here
    x->x_jump++;
}
static void seqmini_set_phase(t_seqmini *x, t_floatarg f){
    if(!(f >= 0 && f < 1e9)){ pd_error(x, "seqmini: set needs a position >= 0"); return; }
    // a float near a simple fraction (2.333333) means that fraction, so its note is not skipped
    double n = f * 720720., near = floor(n + 0.5);
    t_rat pos = fabs(n - near) <= n * 1.2e-7 && fabs(n - near) < 0.45 ? rat_make((int64_t)near, 720720)
                                                        : rat_make((int64_t)(f * (double)QGRID + 0.5), QGRID);
    seqmini_goto(x, pos);
}



static void seqmini_float(t_seqmini *x, t_floatarg f){
    f != 0 ? seqmini_start(x) : seqmini_stop(x);
}

static void seqmini_cps(t_seqmini *x, t_floatarg f){
    if(f <= 0){
        pd_error(x, "seqmini: cps must be > 0");
        return;
    }
    if(x->x_running){                                  /* re-anchor, no jump */
        x->x_anchor_cycle = seqmini_now_cycle(x);
        x->x_anchor_time = clock_getlogicaltime();
    }
    x->x_cps = f;
}

static void seqmini_dur(t_seqmini *x, t_floatarg f){
    if(f <= 0){
        pd_error(x, "seqmini: dur must be > 0");
        return;
    }
    seqmini_cps(x, 1000. / f);
}

// speed in percent, on top of cps / dur: 100 = no change, 200 = twice as fast
static void seqmini_speed(t_seqmini *x, t_floatarg f){
    if(f <= 0){
        pd_error(x, "seqmini: speed must be > 0 (use pause to halt)");
        return;
    }
    if(x->x_running){                                  /* re-anchor, no jump */
        x->x_anchor_cycle = seqmini_now_cycle(x);
        x->x_anchor_time = clock_getlogicaltime();
    }
    x->x_speed = f / 100.;
}

static void seqmini_tickms(t_seqmini *x, t_floatarg f){
    x->x_tick_ms = f < 0.5 ? 0.5 : f;
}

static void seqmini_set(t_seqmini *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    char src[4096]; int pos = 0;
    src[0] = 0;
    for(int i = 0; i < ac; i++){
        char tmp[MAXPDSTRING];
        const char *str = tmp;
        if(av[i].a_type == A_SYMBOL) str = av[i].a_w.w_symbol->s_name;
        else if(av[i].a_type == A_COMMA) str = ",";
        else if(av[i].a_type == A_FLOAT){                         // %g prints 1e+06: '+' is no step character, 1e06 is the same number
            atom_string(&av[i], tmp, MAXPDSTRING);
            char *w = tmp; for(char *r = tmp; ; r++){ if(*r != '+') *w++ = *r; if(!*r) break; }
        }
        else { pd_error(x, "seqmini: unsupported atom type"); return; }
        int n = (int)strlen(str);
        if(pos + n + 2 >= (int)sizeof(src)){ pd_error(x, "seqmini: pattern too long"); return; }
        memcpy(src + pos, str, n); pos += n; src[pos++] = ' '; src[pos] = 0;
    }
    char err[200];
    t_pat *p = mini_parse(src, err, sizeof err);
    if(!p){ pd_error(x, "seqmini: %s", err); return; }      /* keep the old pattern */
    t_pat *old = x->x_root;
    x->x_root = p;
    pat_unref(old);
    rests_forget(x);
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
    case PAT_REPCYC:
        rat_str(p->u.fast.factor, a, sizeof a);
        post("%*srepeatCycles %s", ind, "", a);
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
    case PAT_EUCLID:
        post("%*seuclid %lld %lld %lld", ind, "", p->u.euc.pulses, p->u.euc.steps, p->u.euc.rot);
        pat_dump(p->u.euc.kid, depth + 1);
        break;
    case PAT_EUCLIDP:
        post("%*seuclid pattern%s", ind, "", p->u.eup.arg[2] ? " (rotation)" : "");
        pat_dump(p->u.eup.kid, depth + 1);
        for(int i = 0; i < 3; i++) if(p->u.eup.arg[i]) pat_dump(p->u.eup.arg[i], depth + 1);
        break;
    case PAT_RANGE:
        if(p->u.range.arg){
            post("%*srange .. pattern", ind, "");
            pat_dump(p->u.range.kid, depth + 1);
            pat_dump(p->u.range.arg, depth + 1);
            break;
        }
        atom_string((t_atom *)&p->u.range.stop, v, sizeof v);
        post("%*srange .. %s", ind, "", v);
        pat_dump(p->u.range.kid, depth + 1);
        break;
    case PAT_INNER:
        post("%*sinner%s", ind, "", p->u.inner.mode == INNER_SLOW ? "Slow" : "Fast");
        pat_dump(p->u.inner.arg, depth + 1);
        pat_dump(p->u.inner.kid, depth + 1);
        break;
    case PAT_DEGRADE:
        post("%*sdegrade %g seed %d", ind, "", p->u.deg.amount, p->u.deg.seed);
        pat_dump(p->u.deg.kid, depth + 1);
        break;
    case PAT_TAIL:
        post("%*stail", ind, "");
        pat_dump(p->u.tail.kid, depth + 1);
        pat_dump(p->u.tail.friend, depth + 1);
        break;
    case PAT_CHOOSE:
        post("%*schoose[%d] seed %d", ind, "", p->u.cho.n, p->u.cho.seed);
        for(int i = 0; i < p->u.cho.n; i++) pat_dump(p->u.cho.kid[i], depth + 1);
        break;
    case PAT_POLY:
        rat_str(p->u.poly.weight, a, sizeof a);
        if(p->u.poly.spc){
            post("%*spoly weight %s, steps pattern", ind, "", p->u.poly.has_w ? a : "none");
            pat_dump(p->u.poly.spc, depth + 1);
        }
        else {
            char st[48];
            rat_str(p->u.poly.steps, st, sizeof st);
            post("%*spoly weight %s, steps %s", ind, "", p->u.poly.has_w ? a : "none", st);
        }
        pat_dump(p->u.poly.kid, depth + 1);
        break;
    case PAT_STACK:
        post("%*sstack[%d]", ind, "", p->u.stack.n);
        for(int i = 0; i < p->u.stack.n; i++) pat_dump(p->u.stack.kid[i], depth + 1);
        break;
    }
}

static void seqmini_dump(t_seqmini *x){ pat_dump(x->x_root, 0); }

// debug: print haps for [b, e) as exact fractions (grid-quantized inputs).
// "onsets": only haps whose whole starts inside the window (same test as seqmini_window)
static void seqmini_query(t_seqmini *x, t_floatarg b, t_floatarg e, t_symbol *mode){
    int onsets = 0;
    if(mode && mode->s_name[0]){
        if(strcmp(mode->s_name, "onsets")){ pd_error(x, "seqmini: query: unknown option '%s'", mode->s_name); return; }
        onsets = 1;
    }
    t_rat rb = rat_make((int64_t)(b * QGRID + (b < 0 ? -0.5 : 0.5)), QGRID);
    t_rat re = rat_make((int64_t)(e * QGRID + (e < 0 ? -0.5 : 0.5)), QGRID);
    t_haps h = {0};
    g_rat_ovf = 0; g_qerr = 0;
    t_span q = { rb, re };
    lists_hold();
    x->x_root->query(x->x_root, q, &h);
    if(g_rat_ovf){ pd_error(x, "seqmini: rational overflow"); free(h.v); lists_release(); return; }
    if(g_qerr){ pd_error(x, "seqmini: %s", g_qerr_msg); free(h.v); lists_release(); return; }
    if(h.n) qsort(h.v, h.n, sizeof(t_hap), hap_cmp);
    for(int i = 0; i < h.n; i++){
        char v[MAXPDSTRING], a[48], bb[48], c[48], d[48];
        if(onsets && !(h.v[i].has_whole && rat_cmp(h.v[i].part.b, h.v[i].whole.b) == 0)) continue;
        if(h.v[i].list){ size_t pos = 0; v[0] = 0; list_str(h.v[i].list, v, sizeof v - 80, &pos); }
        else atom_string(&h.v[i].value, v, sizeof v);
        rat_str(h.v[i].whole.b, a, sizeof a); rat_str(h.v[i].whole.e, bb, sizeof bb);
        rat_str(h.v[i].part.b, c, sizeof c);  rat_str(h.v[i].part.e, d, sizeof d);
        post("%s  whole %s-%s  part %s-%s", v, a, bb, c, d);
    }
    free(h.v);
    lists_release();
}

static void seqmini_free(t_seqmini *x){
    clock_free(x->x_clock);
    pat_unref(x->x_root);
    free(x->x_haps.v);
    rests_forget(x);
}

static void *seqmini_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_seqmini *x = (t_seqmini *)pd_new(seqmini_class);
    x->x_clock = clock_new(x, (t_method)seqmini_tick);
    x->x_root = mk_silence();
    memset(&x->x_haps, 0, sizeof x->x_haps);
    x->x_until = NULL;
    x->x_cps = 0.5; // 1 cycle = 2s
    x->x_tick_ms = 1;
    x->x_running = 0;
    x->x_prev = x->x_anchor_cycle = rat_int(0);
    x->x_anchor_time = clock_getlogicaltime();
    x->x_out_val = outlet_new(&x->x_obj, &s_anything);
    x->x_out_dur = outlet_new(&x->x_obj, &s_float);
    x->x_in_bang = 0;
    x->x_jump = 0;
    x->x_paused = 0;
    x->x_speed = 1.;
    x->x_out_onset = outlet_new(&x->x_obj, &s_list);
    x->x_out_phase = outlet_new(&x->x_obj, &s_float);
    x->x_out_cycle = outlet_new(&x->x_obj, &s_bang);
    x->x_banged = 0;
    while(ac){
        t_symbol *sym = atom_getsymbol(av);
        if(sym == gensym("-cps")){
            if(ac >= 2){
                av++, ac--;
                if(av->a_type == A_FLOAT){
                    x->x_cps = atom_getfloat(av);
                    av++, ac--;
                }
                else
                    goto errstate;
            }
            else
                goto errstate;
        }
        else if(sym == gensym("-dur")){
            if(ac >= 2){
                av++, ac--;
                if(av->a_type == A_FLOAT){
                    x->x_cps = 1000. / atom_getfloat(av);
                    av++, ac--;
                }
                else
                    goto errstate;
            }
            else
                goto errstate;
        }
        else if(sym == gensym("-rate")){
            if(ac >= 2){
                av++, ac--;
                if(av->a_type == A_FLOAT){
                    float rate = atom_getfloat(av);
                    x->x_tick_ms = rate < 0.5 ? 0.5 : rate;
                    av++, ac--;
                }
                else
                    goto errstate;
            }
            else
                goto errstate;
        }
        else{
            seqmini_set(x, &s_list, ac, av);
            ac = 0;
        }
    }
    return(x);
errstate:
    pd_error(x, "[seq.mini]: improper creation arguments");
    return(NULL);
}

void setup_seq0x2emini(void){
    seqmini_class = class_new(gensym("seq.mini"), (t_newmethod)(void *)seqmini_new,
        (t_method)seqmini_free, sizeof(t_seqmini), CLASS_DEFAULT, A_GIMME, 0);
    class_addlist(seqmini_class, seqmini_set);
    class_addfloat(seqmini_class, seqmini_float);
    class_addmethod(seqmini_class, (t_method)seqmini_start, gensym("start"), 0);
    class_addmethod(seqmini_class, (t_method)seqmini_continue, gensym("continue"), 0);
    class_addmethod(seqmini_class, (t_method)seqmini_stop, gensym("stop"),  0);
    class_addmethod(seqmini_class, (t_method)seqmini_pause, gensym("pause"), 0);
    class_addmethod(seqmini_class, (t_method)seqmini_set_phase, gensym("set"), A_FLOAT, 0);
//    class_addmethod(seqmini_class, (t_method)seqmini_reset, gensym("reset"), 0);
    class_addmethod(seqmini_class, (t_method)seqmini_cps, gensym("cps"), A_FLOAT, 0);
    class_addmethod(seqmini_class, (t_method)seqmini_speed, gensym("speed"), A_FLOAT, 0);
    class_addmethod(seqmini_class, (t_method)seqmini_dur, gensym("dur"), A_FLOAT, 0);
    class_addmethod(seqmini_class, (t_method)seqmini_tickms, gensym("rate"), A_FLOAT, 0);
    class_addmethod(seqmini_class, (t_method)seqmini_query, gensym("query"), A_FLOAT, A_FLOAT, A_DEFSYM, 0);
    class_addmethod(seqmini_class, (t_method)seqmini_dump, gensym("dump"), 0);
//    post("[seqmini]: prototype, mini-notation milestone 1");
}
