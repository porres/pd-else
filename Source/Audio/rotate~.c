// porres 2023

#include <m_pd.h>
#include <buffer.h>
#include <math.h>

#define ROTATE_MAX_CHANS 4096

static t_class *rotate_class;

typedef struct _rotate{
    t_object    x_obj;
    int         x_mc;       // multichannel mode
    int         x_n;        // block size
    int         x_ch;       // number of channels
    int         x_npos;     // number of position channels (1 or x_ch)
    t_float    *x_inbuf;    // copy of inputs + positions
    t_float   **x_ins;      // input vectors
    t_float   **x_outs;     // output vectors
    t_float    *x_posvec;   // position vector(s)
    t_inlet    *x_inlet_pos;
}t_rotate;

static t_int *rotate_perform(t_int *w){
    t_rotate *x = (t_rotate *)w[1];
    int chs = x->x_ch, npos = x->x_npos, n = x->x_n;
    t_float *in = x->x_inbuf;
    t_float *position = in + chs*n;
    for(int ch = 0; ch < chs; ch++) // copy inputs
        for(int i = 0; i < n; i++)
            in[ch*n + i] = x->x_ins[ch][i];
    for(int i = 0; i < npos*n; i++) // copy positions
        position[i] = x->x_posvec[i];
    for(int i = 0; i < n; i++){
        for(int ch = 0; ch < chs; ch++)
            x->x_outs[ch][i] = 0;
        int offset = 0;
        double amp1 = 0, amp2 = 0;
        for(int ch = 0; ch < chs; ch++){
            if(ch == 0 || npos > 1){ // one position for all or one per channel
                double idx = position[(npos > 1 ? ch*n : 0) + i] * (double)chs;
                if(idx <= -chs || idx >= chs)
                    idx = 0;
                if(idx < 0)
                    idx += chs;
                if(idx >= chs) // rounding of tiny negative values
                    idx = 0;
                offset = (int)floor(idx);
                double pos = (idx - offset) * 0.25;
                amp1 = read_sintab(pos + 0.25), amp2 = read_sintab(pos);
            }
            x->x_outs[(ch+offset) % chs][i] += amp1 * in[ch*n + i];
            x->x_outs[(ch+offset+1) % chs][i] += amp2 * in[ch*n + i];
        }
    }
    return(w+2);
}

static void rotate_resize(t_rotate *x, int chs, int n){
    if(chs == x->x_ch && n == x->x_n)
        return;
    x->x_inbuf = (t_float *)resizebytes(x->x_inbuf,
        2*x->x_ch*x->x_n * sizeof(t_float), 2*chs*n * sizeof(t_float));
    x->x_ins = (t_float **)resizebytes(x->x_ins,
        x->x_ch * sizeof(t_float *), chs * sizeof(t_float *));
    x->x_outs = (t_float **)resizebytes(x->x_outs,
        x->x_ch * sizeof(t_float *), chs * sizeof(t_float *));
    x->x_ch = chs, x->x_n = n;
}

static void rotate_dsp(t_rotate *x, t_signal **sp){
    int i, n = sp[0]->s_n;
    if(x->x_mc){ // inlets: signal, position
        int chs = sp[0]->s_nchans, npos = sp[1]->s_nchans;
        signal_setmultiout(&sp[2], chs);
        if(npos > 1 && npos != chs){
            dsp_add_zero(sp[2]->s_vec, chs*n);
            pd_error(x, "[rotate~]: channel sizes mismatch");
            return;
        }
        x->x_npos = npos;
        rotate_resize(x, chs, n);
        for(i = 0; i < chs; i++){
            x->x_ins[i] = sp[0]->s_vec + i*n;
            x->x_outs[i] = sp[2]->s_vec + i*n;
        }
        x->x_posvec = sp[1]->s_vec;
    }
    else{
        int chs = x->x_ch;
        rotate_resize(x, chs, n);
        for(i = 0; i < chs; i++){
            x->x_ins[i] = sp[i]->s_vec;
            signal_setmultiout(&sp[chs+1+i], 1);
            x->x_outs[i] = sp[chs+1+i]->s_vec;
        }
        x->x_posvec = sp[chs]->s_vec;
    }
    dsp_add(rotate_perform, 1, x);
}

static void rotate_free(t_rotate *x){
    freebytes(x->x_inbuf, 2*x->x_ch*x->x_n * sizeof(*x->x_inbuf));
    freebytes(x->x_ins, x->x_ch * sizeof(*x->x_ins));
    freebytes(x->x_outs, x->x_ch * sizeof(*x->x_outs));
}

static void *rotate_new(t_symbol *s, int ac, t_atom *av){
    s = NULL;
    t_rotate *x = (t_rotate *)pd_new(rotate_class);
    x->x_mc = 0;
    int ch = 2;
    if(ac && av->a_type == A_SYMBOL && atom_getsymbol(av) == gensym("-mc")){
        x->x_mc = 1;
        ac--, av++;
    }
    else if(ac){ // number of channels, only without -mc
        ch = atom_getint(av);
        ch = ch < 2 ? 2 : ch > ROTATE_MAX_CHANS ? ROTATE_MAX_CHANS : ch;
        ac--, av++;
    }
    float pos = ac ? atom_getfloat(av) : 0;
    x->x_ch = ch; // in -mc mode it follows the input
    x->x_npos = 1;
    x->x_n = sys_getblksize();
    x->x_inbuf = (t_float *)getbytes(2*ch*x->x_n * sizeof(*x->x_inbuf));
    x->x_ins = (t_float **)getbytes(ch * sizeof(*x->x_ins));
    x->x_outs = (t_float **)getbytes(ch * sizeof(*x->x_outs));
    if(!x->x_mc){
        for(int i = 1; i < ch; i++)
            inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    }
    x->x_inlet_pos = inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    pd_float((t_pd *)x->x_inlet_pos, pos);
    for(int i = 0; i < (x->x_mc ? 1 : ch); i++)
        outlet_new(&x->x_obj, &s_signal);
    return(x);
}

void rotate_tilde_setup(void){
    rotate_class = class_new(gensym("rotate~"), (t_newmethod)rotate_new,
        (t_method)rotate_free, sizeof(t_rotate), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(rotate_class, nullfn, gensym("signal"), 0);
    class_addmethod(rotate_class, (t_method)rotate_dsp, gensym("dsp"), A_CANT, 0);
    init_sine_table();
}
