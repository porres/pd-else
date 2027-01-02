/*
  [sc~] - Pure Data external embedding the SuperCollider server engine
  (scsynth core + built-in UGens, statically linked, no Qt/IDE/sclang, no
  CoreAudio device, no network, no plugin loading from disk).

  Inlets:  1 multichannel signal inlet (in_channels channels; control
           messages also go here)
  Outlets: 1 multichannel signal outlet (out_channels channels),
           then 1 list outlet for OSC replies/events from the engine
           (/done, /fail, /n_end, /n_go, /n_set, ...) and engine log text.

  Creation: [sc~ <in_channels> <out_channels>]   (default 2 2, max 64)
*/
#include "m_pd.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "sc_bridge.h"

#define SC_MAX_CHANS 64
#define SC_BLOCK SC_HOST_BLOCK_SIZE /* 64 frames per engine block */
#define SC_CMD_QUEUE 64
#define SC_CMD_MAX 768
#define SC_EVT_QUEUE 256
#define SC_EVT_MAX 512

/* ------------------------------------------------------------------ */
/* OSC helpers (message thread only)                                   */

static void osc_put_raw(std::vector<char> &b, const void *p, size_t n) {
    const char *c = (const char *)p;
    b.insert(b.end(), c, c + n);
}

static void osc_put_str(std::vector<char> &b, const char *s) {
    size_t len = strlen(s) + 1;
    b.insert(b.end(), s, s + len);
    while (b.size() & 3)
        b.push_back('\0');
}

static void osc_put_i(std::vector<char> &b, int32_t v) {
    uint32_t u = (uint32_t)v;
    unsigned char x[4] = {(unsigned char)(u >> 24), (unsigned char)(u >> 16), (unsigned char)(u >> 8),
                          (unsigned char)u};
    b.insert(b.end(), x, x + 4);
}

static void osc_put_f(std::vector<char> &b, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    osc_put_i(b, (int32_t)u);
}

static void osc_put_d(std::vector<char> &b, double d) {
    uint64_t u;
    memcpy(&u, &d, 8);
    for (int i = 7; i >= 0; i--)
        b.push_back((char)(u >> (i * 8)));
}

static void osc_start(std::vector<char> &b, const char *addr) {
    b.clear();
    osc_put_str(b, addr);
}

static void osc_types(std::vector<char> &b, const std::string &tags) {
    std::string t = "," + tags;
    osc_put_str(b, t.c_str());
}

static int32_t osc_get_i(const char *p) {
    const unsigned char *u = (const unsigned char *)p;
    return (int32_t)(((uint32_t)u[0] << 24) | ((uint32_t)u[1] << 16) | ((uint32_t)u[2] << 8) | u[3]);
}

static float osc_get_f(const char *p) {
    int32_t i = osc_get_i(p);
    float f;
    memcpy(&f, &i, 4);
    return f;
}

static double osc_get_d(const char *p) {
    const unsigned char *u = (const unsigned char *)p;
    uint64_t v = 0;
    for (int i = 0; i < 8; i++)
        v = (v << 8) | u[i];
    double d;
    memcpy(&d, &v, 8);
    return d;
}

static int osc_to_atoms(const char *data, int size, t_atom *argv, int maxargs) {
    int argc = 0, pos = 0;
    char buf[SC_EVT_MAX];
    while (pos < size && data[pos])
        pos++;
    if (pos >= size)
        return 0;
    if (argc < maxargs) {
        int len = pos < SC_EVT_MAX - 1 ? pos : SC_EVT_MAX - 1;
        memcpy(buf, data, len);
        buf[len] = 0;
        SETSYMBOL(&argv[argc], gensym(buf));
        argc++;
    }
    pos++;
    pos = (pos + 3) & ~3;
    if (pos >= size || data[pos] != ',')
        return argc;
    const char *tags = data + pos + 1;
    while (pos < size && data[pos])
        pos++;
    pos++;
    pos = (pos + 3) & ~3;
    for (const char *t = tags; *t && pos < size; t++) {
        switch (*t) {
        case 'i':
            if (pos + 4 > size)
                return argc;
            if (argc < maxargs) {
                SETFLOAT(&argv[argc], (t_float)osc_get_i(data + pos));
                argc++;
            }
            pos += 4;
            break;
        case 'f':
            if (pos + 4 > size)
                return argc;
            if (argc < maxargs) {
                SETFLOAT(&argv[argc], (t_float)osc_get_f(data + pos));
                argc++;
            }
            pos += 4;
            break;
        case 'd':
            if (pos + 8 > size)
                return argc;
            if (argc < maxargs) {
                SETFLOAT(&argv[argc], (t_float)osc_get_d(data + pos));
                argc++;
            }
            pos += 8;
            break;
        case 's': {
            int start = pos;
            while (pos < size && data[pos])
                pos++;
            if (pos >= size)
                return argc;
            if (argc < maxargs) {
                int len = pos - start;
                if (len > SC_EVT_MAX - 1)
                    len = SC_EVT_MAX - 1;
                memcpy(buf, data + start, len);
                buf[len] = 0;
                SETSYMBOL(&argv[argc], gensym(buf));
                argc++;
            }
            pos++;
            pos = (pos + 3) & ~3;
            break;
        }
        case 'b': {
            if (pos + 4 > size)
                return argc;
            int bs = osc_get_i(data + pos);
            pos += 4 + ((bs + 3) & ~3);
            break;
        }
        case 'T':
        case 'F':
            if (argc < maxargs) {
                SETFLOAT(&argv[argc], (*t == 'T') ? 1 : 0);
                argc++;
            }
            break;
        default:
            return argc;
        }
    }
    return argc;
}

/* ------------------------------------------------------------------ */
/* Engine core: audio-thread state + lock-free queues                  */

enum { SC_OP_OSC = 0, SC_OP_RESET = 1 };
enum { SC_EVT_OSC = 0, SC_EVT_LOG = 1 };

struct ScCmd {
    int op;
    int size;
    char data[SC_CMD_MAX];
};

struct ScEvt {
    int kind;
    int size;
    char data[SC_EVT_MAX];
};

class ScCore {
  public:
    ScCore(int ins_, int outs_) : ins(ins_), outs(outs_) {
        memset(inbuf, 0, sizeof(inbuf));
        memset(outbuf, 0, sizeof(outbuf));
        for (int c = 0; c < SC_MAX_CHANS; c++) {
            in_ptr[c] = inbuf + c * SC_BLOCK;
            out_ptr[c] = outbuf + c * SC_BLOCK;
        }
    }
    ~ScCore() {
        if (engine)
            sc_host_free(engine);
    }

    sc_host *engine = nullptr;
    int ins, outs;
    double sr = 0;
    std::atomic<bool> run{true};
    bool was_running = true;

    /* message thread -> audio thread */
    ScCmd cmds[SC_CMD_QUEUE];
    std::atomic<uint32_t> cmd_head{0};
    std::atomic<uint32_t> cmd_tail{0};

    /* audio thread -> message thread (drained by the Pd clock) */
    ScEvt evts[SC_EVT_QUEUE];
    std::atomic<uint32_t> evt_head{0};
    std::atomic<uint32_t> evt_tail{0};

    /* audio buffers: channel-major, SC_BLOCK frames per channel */
    float inbuf[SC_MAX_CHANS * SC_BLOCK];
    float outbuf[SC_MAX_CHANS * SC_BLOCK];
    const float *in_ptr[SC_MAX_CHANS];
    float *out_ptr[SC_MAX_CHANS];
    int inpos = 0;
    int outpos = SC_BLOCK;

    static void reply_cb(void *ctx, const char *osc, int size) {
        ((ScCore *)ctx)->push_event(SC_EVT_OSC, osc, size);
    }
    static void log_cb(void *ctx, const char *text) { ((ScCore *)ctx)->push_event(SC_EVT_LOG, text, (int)strlen(text)); }

    void push_event(int kind, const char *data, int size) {
        uint32_t tail = evt_tail.load(std::memory_order_relaxed);
        uint32_t head = evt_head.load(std::memory_order_acquire);
        if (tail - head >= SC_EVT_QUEUE)
            return; /* drop rather than block the audio thread */
        ScEvt &e = evts[tail % SC_EVT_QUEUE];
        e.kind = kind;
        if (size > SC_EVT_MAX)
            size = SC_EVT_MAX;
        e.size = size;
        memcpy(e.data, data, (size_t)size);
        evt_tail.store(tail + 1, std::memory_order_release);
    }

    bool create(double newsr) {
        sr = newsr;
        engine = sc_host_new(ins, outs, newsr, reply_cb, log_cb, this);
        inpos = 0;
        outpos = SC_BLOCK;
        memset(inbuf, 0, sizeof(inbuf));
        memset(outbuf, 0, sizeof(outbuf));
        return engine != nullptr;
    }

    void recreate(double newsr) {
        if (engine) {
            sc_host_free(engine);
            engine = nullptr;
        }
        create(newsr);
    }

    bool enqueue(int op, const void *data, int size) {
        uint32_t tail = cmd_tail.load(std::memory_order_relaxed);
        uint32_t head = cmd_head.load(std::memory_order_acquire);
        if (tail - head >= SC_CMD_QUEUE)
            return false;
        ScCmd &c = cmds[tail % SC_CMD_QUEUE];
        c.op = op;
        c.size = 0;
        if (data && size > 0) {
            if (size > SC_CMD_MAX)
                return false;
            c.size = size;
            memcpy(c.data, data, (size_t)size);
        }
        cmd_tail.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool enqueue_osc(const std::vector<char> &msg) { return enqueue(SC_OP_OSC, msg.data(), (int)msg.size()); }

    /* audio thread */
    void apply_commands() {
        uint32_t head = cmd_head.load(std::memory_order_relaxed);
        uint32_t tail = cmd_tail.load(std::memory_order_acquire);
        while (head != tail) {
            ScCmd &c = cmds[head % SC_CMD_QUEUE];
            if (c.op == SC_OP_RESET) {
                if (engine)
                    sc_host_reset(engine);
                inpos = 0;
                outpos = SC_BLOCK;
                memset(outbuf, 0, sizeof(outbuf));
            } else if (engine) {
                sc_host_osc(engine, c.data, c.size);
            }
            head++;
            cmd_head.store(head, std::memory_order_release);
        }
    }
};

/* ------------------------------------------------------------------ */
/* Pd object                                                           */

struct ScPdState {
    std::map<std::string, int> names; /* name -> node id */
};

typedef struct _sc {
    t_object x_obj;
    t_float x_f;
    t_sample **x_insig;
    t_sample **x_outsig;
    t_outlet **x_outlets;
    t_outlet *x_evout;
    t_clock *x_clock;
    ScCore *x_core;
    ScPdState *x_state;
    t_canvas *x_canvas;
    int x_ins;
    int x_outs;
    int x_nextid;
} t_sc;

static t_class *sc_class = nullptr;

static void sc_enqueue_osc(t_sc *x, const std::vector<char> &msg) {
    if (!x->x_core->enqueue_osc(msg))
        pd_error(x, "[sc~]: command queue full, message dropped");
}

static void sc_enqueue_notify(t_sc *x) {
    std::vector<char> msg;
    osc_start(msg, "/notify");
    osc_types(msg, "i");
    osc_put_i(msg, 1);
    sc_enqueue_osc(x, msg);
}

static void sc_tick(t_sc *x);

/* ---------------- setup / teardown ---------------- */

static void *sc_new(t_symbol *s, int ac, t_atom *av) {
    (void)s;
    int ins = 2, outs = 2;
    if (ac >= 1 && av[0].a_type == A_FLOAT)
        ins = (int)atom_getfloat(av);
    if (ac >= 2 && av[1].a_type == A_FLOAT)
        outs = (int)atom_getfloat(av + 1);
    if (ins < 1)
        ins = 1;
    if (ins > SC_MAX_CHANS)
        ins = SC_MAX_CHANS;
    if (outs < 1)
        outs = 1;
    if (outs > SC_MAX_CHANS)
        outs = SC_MAX_CHANS;

    t_sc *x = (t_sc *)pd_new(sc_class);
    x->x_state = new ScPdState();
    x->x_canvas = canvas_getcurrent();
    x->x_ins = ins;
    x->x_outs = outs;
    x->x_nextid = 1000;
    x->x_core = new ScCore(ins, outs);

    x->x_insig = (t_sample **)getbytes(x->x_ins * sizeof(t_sample *));
    x->x_outsig = (t_sample **)getbytes(x->x_outs * sizeof(t_sample *));
    for (int i = 1; i < x->x_ins; i++)
        pd_float((t_pd *)inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal), 0);
    x->x_outlets = (t_outlet **)getbytes(x->x_outs * sizeof(t_outlet *));
    for (int i = 0; i < x->x_outs; i++)
        x->x_outlets[i] = outlet_new(&x->x_obj, &s_signal);
    x->x_evout = outlet_new(&x->x_obj, &s_list);

    double sr = (double)sys_getsr();
    if (sr <= 0)
        sr = 44100.;
    if (!x->x_core->create(sr))
        pd_error(x, "[sc~]: could not start embedded SuperCollider engine");
    sc_enqueue_notify(x);

    x->x_clock = clock_new(x, (t_method)sc_tick);
    clock_delay(x->x_clock, 10);
    post("[sc~] SuperCollider %s engine (scsynth core, %d in / %d out)", SC_HOST_VERSION, ins, outs);
    return (void *)x;
}

static void sc_free(t_sc *x) {
    if (x->x_clock)
        clock_free(x->x_clock);
    delete x->x_core;
    x->x_core = nullptr;
    freebytes(x->x_insig, x->x_ins * sizeof(t_sample *));
    freebytes(x->x_outsig, x->x_outs * sizeof(t_sample *));
    freebytes(x->x_outlets, x->x_outs * sizeof(t_outlet *));
    delete x->x_state;
}

/* ---------------- DSP ---------------- */

static t_int *sc_perform(t_int *w) {
    t_sc *x = (t_sc *)w[1];
    int n = (int)(t_int)w[2];
    ScCore *c = x->x_core;
    const int ins = c->ins;
    const int outs = c->outs;

    c->apply_commands();
    bool running = c->run.load(std::memory_order_relaxed) && c->engine != nullptr;
    if (running != c->was_running) {
        c->inpos = 0;
        c->outpos = SC_BLOCK;
        c->was_running = running;
    }
    if (!running) {
        for (int ch = 0; ch < outs; ch++) {
            t_sample *out = x->x_outsig[ch];
            for (int i = 0; i < n; i++)
                out[i] = 0;
        }
        return w + 3;
    }

    for (int f = 0; f < n; f++) {
        for (int ch = 0; ch < ins; ch++)
            c->inbuf[ch * SC_BLOCK + c->inpos] = (float)x->x_insig[ch][f];
        c->inpos++;
        if (c->inpos == SC_BLOCK) {
            sc_host_block(c->engine, c->in_ptr, c->out_ptr);
            c->inpos = 0;
            c->outpos = 0;
        }
        if (c->outpos < SC_BLOCK) {
            for (int ch = 0; ch < outs; ch++)
                x->x_outsig[ch][f] = (t_sample)c->outbuf[ch * SC_BLOCK + c->outpos];
            c->outpos++;
        } else {
            for (int ch = 0; ch < outs; ch++)
                x->x_outsig[ch][f] = 0;
        }
    }
    return w + 3;
}

static void sc_dsp(t_sc *x, t_signal **sp) {
    ScCore *c = x->x_core;
    int n = (int)sp[0]->s_n;
    double sr = (double)sp[0]->s_sr;
    if (!c->engine) {
        if (!c->create(sr))
            pd_error(x, "[sc~]: could not start embedded SuperCollider engine");
    } else if (fabs(sr - c->sr) > 0.5) {
        c->recreate(sr);
        c->inpos = 0;
        c->outpos = SC_BLOCK;
        c->was_running = c->run.load(std::memory_order_relaxed);
    }
    for (int i = 0; i < x->x_ins; i++)
        x->x_insig[i] = sp[i]->s_vec;
    for (int i = 0; i < x->x_outs; i++)
        x->x_outsig[i] = sp[x->x_ins + i]->s_vec;
    dsp_add(sc_perform, 2, x, (t_int)n);
}

/* ---------------- event / log pump (main thread) ---------------- */

static void sc_tick(t_sc *x) {
    ScCore *c = x->x_core;
    t_atom argv[SC_EVT_MAX / 4];
    while (true) {
        uint32_t head = c->evt_head.load(std::memory_order_relaxed);
        uint32_t tail = c->evt_tail.load(std::memory_order_acquire);
        if (head == tail)
            break;
        ScEvt &e = c->evts[head % SC_EVT_QUEUE];
        if (e.kind == SC_EVT_LOG) {
            char buf[SC_EVT_MAX + 1];
            int len = e.size < SC_EVT_MAX ? e.size : SC_EVT_MAX;
            memcpy(buf, e.data, (size_t)len);
            buf[len] = 0;
            while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
                buf[--len] = 0;
            if (len > 0)
                post("[sc~] %s", buf);
        } else {
            int argc = osc_to_atoms(e.data, e.size, argv, (int)(sizeof(argv) / sizeof(argv[0])));
            if (argc > 0)
                outlet_list(x->x_evout, &s_list, argc, argv);
        }
        c->evt_head.store(head + 1, std::memory_order_release);
    }
    clock_delay(x->x_clock, 10);
}

/* ---------------- control messages ---------------- */

static void sc_run(t_sc *x, t_symbol *s, int ac, t_atom *av) {
    (void)s;
    bool on = (ac == 0) || (atom_getfloat(av) != 0);
    x->x_core->run.store(on, std::memory_order_relaxed);
}

static void sc_stop(t_sc *x) { x->x_core->run.store(false, std::memory_order_relaxed); }

static void sc_reset(t_sc *x) {
    x->x_core->enqueue(SC_OP_RESET, nullptr, 0);
    sc_enqueue_notify(x);
    x->x_state->names.clear();
    x->x_nextid = 1000;
}

static void sc_load(t_sc *x, t_symbol *s) {
    const char *name = s ? s->s_name : "";
    if (!name || !*name) {
        pd_error(x, "[sc~]: load <path/to/synthdef.scsyndef>");
        return;
    }
    char path[SC_CMD_MAX];
    if (name[0] == '/' || name[0] == '~') {
        snprintf(path, sizeof(path), "%s", name);
    } else {
        const char *filename = name;
        const char *ext = strrchr(filename, '.');
        char realdir[MAXPDSTRING], *realname = NULL;
        int fd = -1;
        if (ext && !strchr(ext, '/')) { /* extension supplied */
            fd = canvas_open(x->x_canvas, filename, "", realdir, &realname, MAXPDSTRING, 0);
        } else {
            fd = canvas_open(x->x_canvas, filename, ".scsyndef", realdir, &realname, MAXPDSTRING, 0);
        }
        if (fd < 0) {
            pd_error(x, "[sc~]: can't find synthdef %s", name);
            return;
        }
        sys_close(fd);
        snprintf(path, sizeof(path), "%s/%s", realdir, realname);
    }
    if (strlen(path) > SC_CMD_MAX - 32) {
        pd_error(x, "[sc~]: path too long");
        return;
    }
    std::vector<char> msg;
    osc_start(msg, "/d_load");
    osc_types(msg, "s");
    osc_put_str(msg, path);
    sc_enqueue_osc(x, msg);
}

/* synth <name> <defname> [key value ...]  (alias: event) */
static void sc_synth(t_sc *x, t_symbol *s, int ac, t_atom *av) {
    (void)s;
    if (ac < 2 || av[0].a_type != A_SYMBOL || av[1].a_type != A_SYMBOL || ((ac - 2) % 2)) {
        pd_error(x, "[sc~]: synth <name> <defname> [key value ...]");
        return;
    }
    const char *name = atom_getsymbol(av)->s_name;
    const char *def = atom_getsymbol(av + 1)->s_name;
    int npairs = (ac - 2) / 2;
    std::string tags = "siii";
    for (int i = 0; i < npairs; i++)
        tags += "sf";
    std::vector<char> msg;
    osc_start(msg, "/s_new");
    osc_types(msg, tags);
    osc_put_str(msg, def);
    int id = x->x_nextid++;
    if (x->x_nextid >= 0x3fffffff)
        x->x_nextid = 1000;
    x->x_state->names[name] = id;
    osc_put_i(msg, id);
    osc_put_i(msg, 0); /* addToHead */
    osc_put_i(msg, 0); /* group 0 */
    for (int i = 0; i < npairs; i++) {
        t_atom *k = av + 2 + 2 * i;
        t_atom *v = k + 1;
        if (k->a_type != A_SYMBOL || v->a_type != A_FLOAT) {
            pd_error(x, "[sc~]: synth pairs must be <symbol> <float>");
            return;
        }
        osc_put_str(msg, atom_getsymbol(k)->s_name);
        osc_put_f(msg, (float)atom_getfloat(v));
    }
    sc_enqueue_osc(x, msg);
}

static int sc_resolve_node(t_sc *x, t_atom *a, int *id) {
    if (a->a_type == A_FLOAT) {
        *id = (int)atom_getfloat(a);
        return 1;
    }
    if (a->a_type == A_SYMBOL) {
        const char *name = atom_getsymbol(a)->s_name;
        auto it = x->x_state->names.find(name);
        if (it == x->x_state->names.end()) {
            pd_error(x, "[sc~]: unknown synth name '%s'", name);
            return 0;
        }
        *id = it->second;
        return 1;
    }
    pd_error(x, "[sc~]: expected node id or synth name");
    return 0;
}

static void sc_set(t_sc *x, t_symbol *s, int ac, t_atom *av) {
    (void)s;
    if (ac < 3 || ((ac - 1) % 2)) {
        pd_error(x, "[sc~]: set <node-id|name> <key> <value> [<key> <value> ...]");
        return;
    }
    int id = 0;
    if (!sc_resolve_node(x, av, &id))
        return;
    int npairs = (ac - 1) / 2;
    std::string tags = "i";
    for (int i = 0; i < npairs; i++)
        tags += "sf";
    std::vector<char> msg;
    osc_start(msg, "/n_set");
    osc_types(msg, tags);
    osc_put_i(msg, (int32_t)id);
    for (int i = 0; i < npairs; i++) {
        t_atom *k = av + 1 + 2 * i;
        t_atom *v = k + 1;
        if (k->a_type != A_SYMBOL || v->a_type != A_FLOAT) {
            pd_error(x, "[sc~]: set pairs must be <symbol> <float>");
            return;
        }
        osc_put_str(msg, atom_getsymbol(k)->s_name);
        osc_put_f(msg, (float)atom_getfloat(v));
    }
    sc_enqueue_osc(x, msg);
}

static void sc_free_node(t_sc *x, t_symbol *s, int ac, t_atom *av) {
    (void)s;
    if (ac < 1) {
        pd_error(x, "[sc~]: free <node-id|name>");
        return;
    }
    int id = 0;
    if (!sc_resolve_node(x, av, &id))
        return;
    if (av->a_type == A_SYMBOL)
        x->x_state->names.erase(atom_getsymbol(av)->s_name);
    std::vector<char> msg;
    osc_start(msg, "/n_free");
    osc_types(msg, "i");
    osc_put_i(msg, (int32_t)id);
    sc_enqueue_osc(x, msg);
}

static void sc_freeall(t_sc *x) {
    x->x_state->names.clear();
    std::vector<char> msg;
    osc_start(msg, "/g_freeAll");
    osc_types(msg, "i");
    osc_put_i(msg, 0);
    sc_enqueue_osc(x, msg);
}

/* msg /address [args...]
   atoms: number -> float ('f'); symbol -> string ('s') unless prefixed:
   i:<int> sends int32, f:<float> sends float32, d:<double> sends float64,
   s:<text> sends string. Example: msg /n_set 1000 freq 330
            msg /n_free i:1000 */
struct ScArg {
    char type;
    int32_t i;
    float f;
    double d;
    std::string s;
};

static void sc_msg(t_sc *x, t_symbol *s, int ac, t_atom *av) {
    (void)s;
    if (ac < 1 || av[0].a_type != A_SYMBOL) {
        pd_error(x, "[sc~]: msg <osc-address> [args ...]");
        return;
    }
    std::vector<ScArg> args;
    std::string tags;
    for (int n = 1; n < ac; n++) {
        ScArg a;
        a.i = 0;
        a.f = 0;
        a.d = 0;
        if (av[n].a_type == A_FLOAT) {
            a.type = 'f';
            a.f = (float)atom_getfloat(av + n);
        } else if (av[n].a_type == A_SYMBOL) {
            const char *t = atom_getsymbol(av + n)->s_name;
            if (t[0] == 'i' && t[1] == ':') {
                a.type = 'i';
                a.i = (int32_t)strtol(t + 2, nullptr, 10);
            } else if (t[0] == 'f' && t[1] == ':') {
                a.type = 'f';
                a.f = (float)strtod(t + 2, nullptr);
            } else if (t[0] == 'd' && t[1] == ':') {
                a.type = 'd';
                a.d = strtod(t + 2, nullptr);
            } else if (t[0] == 's' && t[1] == ':') {
                a.type = 's';
                a.s = t + 2;
            } else {
                a.type = 's';
                a.s = t;
            }
        } else {
            continue;
        }
        tags += a.type;
        args.push_back(a);
    }
    std::vector<char> msg;
    osc_start(msg, atom_getsymbol(av)->s_name);
    osc_types(msg, tags);
    for (size_t n = 0; n < args.size(); n++) {
        ScArg &a = args[n];
        switch (a.type) {
        case 'i':
            osc_put_i(msg, a.i);
            break;
        case 'f':
            osc_put_f(msg, a.f);
            break;
        case 'd':
            osc_put_d(msg, a.d);
            break;
        case 's':
            osc_put_str(msg, a.s.c_str());
            break;
        }
    }
    sc_enqueue_osc(x, msg);
}

/* ---------------- setup ---------------- */

extern "C" void sc_tilde_setup(void) {
    sc_class = class_new(gensym("sc~"), (t_newmethod)sc_new, (t_method)sc_free, sizeof(t_sc),
        CLASS_DEFAULT, A_GIMME, 0);
    class_addmethod(sc_class, (t_method)nullfn, gensym("signal"), A_NULL, 0);
    class_addmethod(sc_class, (t_method)sc_dsp, gensym("dsp"), A_CANT, A_NULL);
    class_addmethod(sc_class, (t_method)sc_run, gensym("run"), A_GIMME, A_NULL);
    class_addmethod(sc_class, (t_method)sc_stop, gensym("stop"), A_NULL);
    class_addmethod(sc_class, (t_method)sc_reset, gensym("reset"), A_NULL);
    class_addmethod(sc_class, (t_method)sc_load, gensym("load"), A_DEFSYMBOL, A_NULL);
    class_addmethod(sc_class, (t_method)sc_synth, gensym("synth"), A_GIMME, A_NULL);
    class_addmethod(sc_class, (t_method)sc_synth, gensym("event"), A_GIMME, A_NULL);
    class_addmethod(sc_class, (t_method)sc_set, gensym("set"), A_GIMME, A_NULL);
    class_addmethod(sc_class, (t_method)sc_free_node, gensym("free"), A_GIMME, A_NULL);
    class_addmethod(sc_class, (t_method)sc_freeall, gensym("freeall"), A_NULL);
    class_addmethod(sc_class, (t_method)sc_msg, gensym("msg"), A_GIMME, A_NULL);
}
