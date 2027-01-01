// porres 2017-2026

#include <m_pd.h>
#include <buffer.h>

#define MAX_INOUT 4096

typedef struct _fadestate{ // fade state of one gate
    int       nleft;        // n samples left
    int       gate_on;
    int       lastkgate;
    float     inc;
    t_float   lastgate, lastfade, start, delta, phase;
}t_fadestate;

typedef struct _autofade{
    t_object  x_obj;
    int       x_mc;                          // multichannel mode
    int       x_n;                           // block size
    int       x_n_chans, x_n_gates, x_alloc_chans;
    int       x_control_gate;
    int       x_fade;           // fade size in samples
    float     x_ksr, x_fade_ms;    // sr in khz and fade size in ms
    t_float **x_ins, **x_outs;               // inputs and outputs
    t_float  *x_inputs;                      // inputs copy
    t_float  *x_gate;                        // gate signal(s)
    t_fadestate *x_state;                    // one per channel
    int       x_table;
}t_autofade;

static t_class *autofade_class;

static void autofade_float(t_autofade *x, t_floatarg f){
    x->x_control_gate = f != 0;
}

static void autofade_fade(t_autofade *x, t_floatarg f){
    x->x_fade_ms = f < 0 ? 0 : f;
    x->x_fade = (int)((x->x_fade_ms * x->x_ksr) + 0.5);
}

static void autofade_quartic(t_autofade *x){
    x->x_table = 0;
}

static void autofade_lin(t_autofade *x){
    x->x_table = 1;
}

static void autofade_linsin(t_autofade *x){
    x->x_table = 2;
}

static void autofade_sqrt(t_autofade *x){
    x->x_table = 3;
}

static void autofade_sin(t_autofade *x){
    x->x_table = 4;
}

static void autofade_hannsin(t_autofade *x){
    x->x_table = 5;
}

static void autofade_hann(t_autofade *x){
    x->x_table = 6;
}

static float autofade_gain(t_autofade *x, t_fadestate *s, t_float gate){
    int kgate = x->x_control_gate;
    if((gate <= 0 && s->lastgate > 0) || (gate > 0 && s->lastgate <= 0)
    || kgate != s->lastkgate){
        s->nleft = x->x_fade;
        float inc = s->nleft > 0 ? 1./s->nleft : 0;
        s->start = s->lastfade;
        s->delta = (kgate ? kgate : gate) - s->start;
        s->gate_on = gate > 0 || kgate;
        s->phase = s->gate_on ? 0. : 1.;
        s->inc = s->gate_on ? inc : -inc;
    }
    s->lastgate = gate;
    s->lastkgate = kgate;
    float fadeval = read_fadetab(s->phase, x->x_table);
    s->lastfade = fadeval;
    if(s->nleft > 0){
        s->phase += s->inc;
        s->nleft--;
    }
    else
        s->phase = s->gate_on;
    return(s->gate_on ? s->start + (fadeval * s->delta) : fadeval * s->start);
}

static t_int *autofade_perform(t_int *w){
    t_autofade *x = (t_autofade *)(w[1]);
    int chs = x->x_n_chans, ngates = x->x_n_gates, size = x->x_n;
    t_float *ins = x->x_inputs;
    for(int j = 0; j < chs; j++) // copy input
        for(int n = 0; n < size; n++)
            ins[j*size+n] = x->x_ins[j][n];
    for(int n = 0; n < size; n++){ // n sample in block
        float gain = 0;
        for(int i = 0; i < chs; i++){
            if(i == 0 || ngates > 1) // one gate for all or one per channel
                gain = autofade_gain(x, &x->x_state[i],
                    x->x_gate[(ngates > 1 ? i*size : 0) + n]);
            x->x_outs[i][n] = ins[i*size+n] * gain;
        }
    }
    return(w+2);
}

static void autofade_resize(t_autofade *x, int chs, int n){
    if(chs == x->x_alloc_chans && n == x->x_n)
        return;
    x->x_inputs = (t_float *)resizebytes(x->x_inputs,
        x->x_alloc_chans*x->x_n * sizeof(t_float), chs*n * sizeof(t_float));
    x->x_ins = (t_float **)resizebytes(x->x_ins,
        x->x_alloc_chans * sizeof(t_float *), chs * sizeof(t_float *));
    x->x_outs = (t_float **)resizebytes(x->x_outs,
        x->x_alloc_chans * sizeof(t_float *), chs * sizeof(t_float *));
    x->x_state = (t_fadestate *)resizebytes(x->x_state,
        x->x_alloc_chans * sizeof(t_fadestate), chs * sizeof(t_fadestate));
    x->x_alloc_chans = chs, x->x_n = n;
}

static void autofade_dsp(t_autofade *x, t_signal **sp){
    int i, n = sp[0]->s_n;
    float ksr = sp[0]->s_sr * .001;
    if(ksr != x->x_ksr){
        x->x_ksr = ksr;
        autofade_fade(x, x->x_fade_ms);
    }
    if(x->x_mc){ // inlets: signal, gate
        int chs = sp[0]->s_nchans, ngates = sp[1]->s_nchans;
        signal_setmultiout(&sp[2], chs);
        if(ngates > 1 && ngates != chs){
            dsp_add_zero(sp[2]->s_vec, chs*n);
            pd_error(x, "[autofade~]: channel sizes mismatch");
            return;
        }
        autofade_resize(x, chs, n);
        x->x_n_chans = chs, x->x_n_gates = ngates;
        for(i = 0; i < chs; i++){
            x->x_ins[i] = sp[0]->s_vec + i*n;
            x->x_outs[i] = sp[2]->s_vec + i*n;
        }
        x->x_gate = sp[1]->s_vec;
    }
    else{
        int chs = x->x_n_chans;
        autofade_resize(x, chs, n);
        for(i = 0; i < chs; i++){
            x->x_ins[i] = sp[i]->s_vec;
            signal_setmultiout(&sp[chs+1+i], 1);
            x->x_outs[i] = sp[chs+1+i]->s_vec;
        }
        x->x_gate = sp[chs]->s_vec;
    }
    dsp_add(autofade_perform, 1, x);
}

static void autofade_free(t_autofade *x){
    freebytes(x->x_inputs, x->x_alloc_chans*x->x_n * sizeof(*x->x_inputs));
    freebytes(x->x_ins, x->x_alloc_chans * sizeof(*x->x_ins));
    freebytes(x->x_outs, x->x_alloc_chans * sizeof(*x->x_outs));
    freebytes(x->x_state, x->x_alloc_chans * sizeof(*x->x_state));
}

static void *autofade_new(t_symbol *s, int ac, t_atom *av){
    s = NULL;
    t_autofade *x = (t_autofade *)pd_new(autofade_class);
    t_float fadems = 10.;
    int i, chs = 1;
    x->x_mc = 0;
    x->x_ksr = sys_getsr() * .001;
    x->x_table = 0; // quartic
    if(ac && av->a_type == A_SYMBOL && atom_getsymbol(av) == gensym("-mc")){
        x->x_mc = 1;
        ac--, av++;
    }
    if(ac && av->a_type == A_SYMBOL){ // optional curve symbol
        t_symbol *curarg = atom_getsymbol(av);
        if(curarg == gensym("quartic"))
            x->x_table = 0;
        else if(curarg == gensym("lin"))
            x->x_table = 1;
        else if(curarg == gensym("linsin"))
            x->x_table = 2;
        else if(curarg == gensym("sqrt"))
            x->x_table = 3;
        else if(curarg == gensym("sin"))
            x->x_table = 4;
        else if(curarg == gensym("hannsin"))
            x->x_table = 5;
        else if(curarg == gensym("hann"))
            x->x_table = 6;
        ac--, av++;
    }
    if(ac){
        fadems = atom_getfloat(av);
        ac--, av++;
    }
    if(ac && !x->x_mc){ // number of channels, ignored with -mc
        int ch = atom_getint(av);
        chs = ch < 1 ? 1 : ch > MAX_INOUT ? MAX_INOUT : ch;
    }
    autofade_fade(x, fadems);
    x->x_n_chans = chs, x->x_n_gates = 1;
    x->x_n = x->x_alloc_chans = 0;
    x->x_inputs = (t_float *)getbytes(0);
    x->x_ins = (t_float **)getbytes(0);
    x->x_outs = (t_float **)getbytes(0);
    x->x_state = (t_fadestate *)getbytes(0);
    autofade_resize(x, chs, sys_getblksize());
    for(i = 0; i < (x->x_mc ? 1 : chs); i++)
        inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    for(i = 0; i < (x->x_mc ? 1 : chs); i++)
        outlet_new(&x->x_obj, &s_signal);
    return(x);
}

void autofade_tilde_setup(void){
    autofade_class = class_new(gensym("autofade~"), (t_newmethod)autofade_new,
        (t_method)autofade_free, sizeof(t_autofade), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(autofade_class, nullfn, gensym("signal"), 0);
    class_addmethod(autofade_class, (t_method)autofade_dsp, gensym("dsp"), A_CANT, 0);
    class_addfloat(autofade_class, autofade_float); // undocumented feature for rec.file~
    class_addmethod(autofade_class, (t_method)autofade_fade, gensym("fade"), A_FLOAT, 0);
    class_addmethod(autofade_class, (t_method)autofade_quartic, gensym("quartic"), 0);
    class_addmethod(autofade_class, (t_method)autofade_lin, gensym("lin"), 0);
    class_addmethod(autofade_class, (t_method)autofade_linsin, gensym("linsin"), 0);
    class_addmethod(autofade_class, (t_method)autofade_sqrt, gensym("sqrt"), 0);
    class_addmethod(autofade_class, (t_method)autofade_sin, gensym("sin"), 0);
    class_addmethod(autofade_class, (t_method)autofade_hannsin, gensym("hannsin"), 0);
    class_addmethod(autofade_class, (t_method)autofade_hann, gensym("hann"), 0);
    init_fade_tables();
}
