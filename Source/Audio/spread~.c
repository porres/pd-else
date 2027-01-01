// porres 2024

#include <m_pd.h>
#include <buffer.h>
#include <math.h>

#define MAX_INOUT 4096

static t_class *spread_class;

typedef struct _spread{
    t_object    x_obj;
    int         x_mc;                    // multichannel mode
    int         x_n, x_n_ins, x_n_outs;
    int         x_n_spread;              // spread channels (1 or x_n_ins)
    int         x_ins_size, x_outs_size; // allocated channels
    t_float   **x_ins, **x_outs;         // inputs and outputs
    t_float    *x_input;                 // inputs and spread sample frames
    t_float    *x_spread;                // spread signal(s)
    t_inlet    *x_inlet_spread;
}t_spread;

static void spread_n(t_spread *x, t_floatarg f){
    if(!x->x_mc){
        pd_error(x, "[spread~]: 'n' message only works with -mc");
        return;
    }
    int n = f < 2 ? 2 : f > MAX_INOUT ? MAX_INOUT : (int)f;
    if(x->x_n_outs != n){
        x->x_n_outs = n;
        canvas_update_dsp();
    }
}

static t_int *spread_perform(t_int *w){
    t_spread *x = (t_spread *)w[1];
    int n, ch, i, o, n_ins = x->x_n_ins, n_outs = x->x_n_outs;
    int n_spread = x->x_n_spread;
    t_float *in = x->x_input;
    t_float *spreads = in + n_ins;
    float ratio = (float)(n_outs - 1) / (float)(n_ins - 1);
    for(n = 0; n < x->x_n; n++){ // block loop
        for(ch = 0; ch < n_ins; ch++) // copy input sample frames
            in[ch] = x->x_ins[ch][n];
        for(ch = 0; ch < n_spread; ch++) // copy spread sample frames
            spreads[ch] = x->x_spread[ch*x->x_n + n];
        for(ch = 0; ch < n_outs; ch++) // zero outs
            x->x_outs[ch][n] = 0.0;
        for(i = 0; i < n_ins; i++){ // in loop
            t_float spread = spreads[n_spread > 1 ? i : 0];
            if(spread < 0.1)
                spread = 0.1;
            float spread2 = spread*2;
            float range = n_outs / spread2;
            float pos = i * ratio + spread;
            for(o = 0; o < n_outs; o++){ // out loop
                float chanpos = (pos - o) / spread2;
                chanpos = chanpos - range * floor(chanpos/range);
                float g = chanpos >= 1 ? 0 : read_sintab(chanpos*0.5);
                x->x_outs[o][n] += in[i] * g;
            }
        }
    }
    return(w+2);
}

static void spread_resize(t_spread *x, int ins, int outs){
    if(ins != x->x_ins_size){
        x->x_input = (t_float *)resizebytes(x->x_input,
            2*x->x_ins_size * sizeof(t_float), 2*ins * sizeof(t_float));
        x->x_ins = (t_float **)resizebytes(x->x_ins,
            x->x_ins_size * sizeof(t_float *), ins * sizeof(t_float *));
        x->x_ins_size = ins;
    }
    if(outs != x->x_outs_size){
        x->x_outs = (t_float **)resizebytes(x->x_outs,
            x->x_outs_size * sizeof(t_float *), outs * sizeof(t_float *));
        x->x_outs_size = outs;
    }
}

static void spread_dsp(t_spread *x, t_signal **sp){
    int i, n = sp[0]->s_n;
    x->x_n = n;
    if(x->x_mc){ // inlets: signal, spread
        int ins = sp[0]->s_nchans, n_spread = sp[1]->s_nchans;
        int outs = x->x_n_outs;
        signal_setmultiout(&sp[2], outs);
        if(n_spread > 1 && n_spread != ins){
            dsp_add_zero(sp[2]->s_vec, outs*n);
            pd_error(x, "[spread~]: channel sizes mismatch");
            return;
        }
        if(ins < 2){
            dsp_add_zero(sp[2]->s_vec, outs*n);
            return;
        }
        spread_resize(x, ins, outs);
        x->x_n_ins = ins, x->x_n_spread = n_spread;
        for(i = 0; i < ins; i++)
            x->x_ins[i] = sp[0]->s_vec + i*n;
        x->x_spread = sp[1]->s_vec;
        for(i = 0; i < outs; i++)
            x->x_outs[i] = sp[2]->s_vec + i*n;
    }
    else{
        for(i = 0; i < x->x_n_ins; i++)  // 'n' inlets
            x->x_ins[i] = sp[i]->s_vec;
        x->x_spread = sp[x->x_n_ins]->s_vec;
        for(i = 0; i < x->x_n_outs; i++){ // 'n' outlets
            signal_setmultiout(&sp[x->x_n_ins+1+i], 1);
            x->x_outs[i] = sp[x->x_n_ins+1+i]->s_vec;
        }
    }
    dsp_add(spread_perform, 1, x);
}

static void spread_free(t_spread *x){
    freebytes(x->x_input, 2*x->x_ins_size * sizeof(*x->x_input));
    freebytes(x->x_ins, x->x_ins_size * sizeof(*x->x_ins));
    freebytes(x->x_outs, x->x_outs_size * sizeof(*x->x_outs));
    inlet_free(x->x_inlet_spread);
}

static void *spread_new(t_symbol *s, int ac, t_atom *av){
    s = NULL;
    t_spread *x = (t_spread *)pd_new(spread_class);
    int i, ins = 2, outs = 2;
    float spread = 1;
    x->x_mc = 0;
    if(ac && av->a_type == A_SYMBOL && atom_getsymbol(av) == gensym("-mc")){
        x->x_mc = 1;
        ac--, av++;
    }
    if(ac && !x->x_mc){ // number of inputs, only without -mc
        ins = atom_getint(av);
        ac--, av++;
    }
    if(ac){
        outs = atom_getint(av);
        ac--, av++;
    }
    if(ac)
        spread = atom_getfloat(av);
    x->x_n_ins = ins < 2 ? 2 : ins > MAX_INOUT ? MAX_INOUT : ins;
    x->x_n_outs = outs < 2 ? 2 : outs > MAX_INOUT ? MAX_INOUT : outs;
    x->x_n_spread = 1;
    x->x_ins_size = x->x_n_ins, x->x_outs_size = x->x_n_outs;
    x->x_input = (t_float *)getbytes(2*x->x_ins_size * sizeof(*x->x_input));
    x->x_ins = (t_float **)getbytes(x->x_ins_size * sizeof(*x->x_ins));
    x->x_outs = (t_float **)getbytes(x->x_outs_size * sizeof(*x->x_outs));
    if(!x->x_mc){
        for(i = 1; i < x->x_n_ins; i++)
            inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    }
    x->x_inlet_spread = inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    pd_float((t_pd *)x->x_inlet_spread, spread);
    for(i = 0; i < (x->x_mc ? 1 : x->x_n_outs); i++)
        outlet_new(&x->x_obj, &s_signal);
    return(x);
}

void spread_tilde_setup(void){
    spread_class = class_new(gensym("spread~"), (t_newmethod)spread_new,
        (t_method)spread_free, sizeof(t_spread), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(spread_class, nullfn, gensym("signal"), 0);
    class_addmethod(spread_class, (t_method)spread_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(spread_class, (t_method)spread_n, gensym("n"), A_DEFFLOAT, 0);
    init_sine_table();
}
