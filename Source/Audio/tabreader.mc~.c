// porres

#include <m_pd.h>
#include <g_canvas.h>
#include "buffer.h"

typedef struct _tabreadermc{
    t_object  x_obj;
    t_buffer *x_buffer;
    t_int     x_n;
    t_int     x_nchs;       // number of output channels (max of input ch and buffer ch)
    int       x_i_mode;
    int       x_idx;
    int       x_loop;
    t_float   x_bias;
    t_float   x_tension;
    t_symbol *x_arrname;    // current array name (needed to rebuild the buffer)
    t_symbol *x_bindname;   // "<arrayname>-msg" bound symbol (like tabplayer~)
}t_tabreadermc;

static t_class *tabreadermc_class;

static void tabreadermc_set_nointerp(t_tabreadermc *x){
    x->x_i_mode = 0;
}

static void tabreadermc_set_linear(t_tabreadermc *x){
    x->x_i_mode = 1;
}

static void tabreadermc_set_cos(t_tabreadermc *x){
    x->x_i_mode = 2;
}

static void tabreadermc_set_lagrange(t_tabreadermc *x){
    x->x_i_mode = 3;
}

static void tabreadermc_set_cubic(t_tabreadermc *x){
    x->x_i_mode = 4;
}

static void tabreadermc_set_spline(t_tabreadermc *x){
    x->x_i_mode = 5;
}

static void tabreadermc_set_hermite(t_tabreadermc *x, t_floatarg tension, t_floatarg bias){
    x->x_tension = 0.5 * (1. - tension);
    x->x_bias = bias;
    x->x_i_mode = 6;
}

// reads "<arrayname>-vch" value
static int tabreadermc_getch(t_symbol *arrname, int *nch){
    char buf[MAXPDSTRING];
    t_float f;
    snprintf(buf, MAXPDSTRING-1, "%s-vch", arrname->s_name);
    buf[MAXPDSTRING-1] = 0;
    if(value_getfloat(gensym(buf), &f))
        return(1);
    *nch = (int)f < 1 ? 1 : (int)f > BUFFER_MAXCHANS ? BUFFER_MAXCHANS : (int)f;
    return(0);
}

// a buffer's channel count (and so its array naming: "name" vs "0-name", "1-name"...)
// is fixed at buffer_init, so when it changes the buffer has to be rebuilt
static void tabreadermc_rebuffer(t_tabreadermc *x, int nch){
    buffer_free(x->x_buffer);
    x->x_buffer = buffer_init((t_class *)x, x->x_arrname, nch, 0);
    buffer_setminsize(x->x_buffer, 2);
    buffer_playcheck(x->x_buffer);
}

static void tabreadermc_set(t_tabreadermc *x, t_symbol *s){
    int bch;
    x->x_arrname = s;
    if(!tabreadermc_getch(s, &bch) && bch != x->x_buffer->c_numchans)
        tabreadermc_rebuffer(x, bch); // channel count changed, rebuild buffer with new naming
    else
        buffer_setarray(x->x_buffer, s);
    char buf[MAXPDSTRING];
    snprintf(buf, MAXPDSTRING-1, "%s-msg", s->s_name);
    buf[MAXPDSTRING-1] = 0;
    if(x->x_bindname)
        pd_unbind((t_pd *)x, x->x_bindname);
    pd_bind(&x->x_obj.ob_pd, x->x_bindname = gensym(buf));
}

static void tabreadermc_index(t_tabreadermc *x, t_floatarg f){
    x->x_idx = (int)(f != 0);
}

static void tabreadermc_loop(t_tabreadermc *x, t_floatarg f){
    x->x_loop = (int)(f != 0);
}

static void tabreadermc_sr(t_tabreadermc *x, t_floatarg f){ // dummy
    (void)f;
}

// a buffer's channel count is fixed at buffer_init, so it has to be rebuilt
static void tabreadermc_ch(t_tabreadermc *x, t_floatarg f){
    int nch = (int)f;
    if(nch < 1)
        nch = 1;
    if(nch > BUFFER_MAXCHANS)
        nch = BUFFER_MAXCHANS;
    if(nch != x->x_buffer->c_numchans){
        tabreadermc_rebuffer(x, nch);
        canvas_update_dsp();
    }
}

static t_int *tabreadermc_perform(t_int *w){
    t_tabreadermc *x = (t_tabreadermc *)(w[1]);
    t_sample *in = (t_float *)(w[2]);
    t_sample *out = (t_float *)(w[3]);
    t_buffer *buf = x->x_buffer;
    int nch = (int)(w[4]);
    int n_inch = (int)(w[5]);
    int npts = x->x_loop ? buf->c_npts : buf->c_npts - 1;
    int n = x->x_n;
    int buf_nch = buf->c_numchans;
    for(int j = 0; j < nch; j++){
        // per-channel buffer data, wrapping if output has more channels than the buffer
        t_word *chan_vp = buf->c_vectors[j % buf_nch];
        for(int i = 0; i < n; i++){
            if(buf->c_playable && chan_vp && buf->c_npts > 0){
                // per-channel position, wrapping if output has more channels than the input
                double index = (double)(in[(j % n_inch) * n + i]);
                if(!isfinite(index)){
                    out[j*n+i] = 0;
                    continue;
                }
                if(buf->c_npts == 1){
                    out[j*n+i] = chan_vp[0].w_float;
                    continue;
                }
                double xpos = x->x_idx ? index : index*npts;
                if(xpos < 0)
                    xpos = 0;
                if(xpos >= npts)
                    xpos = x->x_loop ? 0 : npts;
                int ndx = (int)xpos;
                double frac = xpos - ndx;
                int ndx1 = ndx + 1;
                if(x->x_loop ? ndx1 >= npts : ndx1 > npts)
                    ndx1 = x->x_loop ? 0 : npts;
                int ndxm1 = 0, ndx2 = 0;
                if(x->x_i_mode){
                    ndxm1 = ndx - 1;
                    if(ndxm1 < 0)
                        ndxm1 = x->x_loop ? npts - 1 : 0;
                    ndx2 = ndx1 + 1;
                    if(ndx2 >= npts)
                        ndx2 = x->x_loop ? ndx2 - npts : npts;
                }
                double a = 0, b = 0, c = 0, d = 0;
                b = (double)chan_vp[ndx].w_float;
                if(x->x_i_mode){
                    c = (double)chan_vp[ndx1].w_float;
                    if(x->x_i_mode > 2){
                        a = (double)chan_vp[ndxm1].w_float;
                        d = (double)chan_vp[ndx2].w_float;
                    }
                }
                switch(x->x_i_mode){
                    case 0: // no interpolation
                        out[j*n+i] = b;
                        break;
                    case 1: // linear
                        out[j*n+i] = interp_lin(frac, b, c);
                        break;
                    case 2: // cos
                        out[j*n+i] = interp_cos(frac, b, c);
                        break;
                    case 3: // lagrange
                        out[j*n+i] = interp_lagrange(frac, a, b, c, d);
                        break;
                    case 4: // cubic
                        out[j*n+i] = interp_cubic(frac, a, b, c, d);
                        break;
                    case 5: // spline
                        out[j*n+i] = interp_spline(frac, a, b, c, d);
                        break;
                    case 6: // hermite
                        out[j*n+i] = interp_hermite(frac, a, b, c, d, x->x_bias, x->x_tension);
                        break;
                    default:
                        out[j*n+i] = 0;
                        break;
                }
            }
            else
                out[j*n+i] = 0;
        }
    }
    return(w+6);
}

static void tabreadermc_dsp(t_tabreadermc *x, t_signal **sp){
    buffer_checkdsp(x->x_buffer);
    x->x_n = sp[0]->s_n;
    int buf_nch = x->x_buffer->c_numchans;
    if(buf_nch < 1)
        buf_nch = 1;
    int n_inch = sp[0]->s_nchans;
    if(n_inch < 1)
        n_inch = 1;
    // number of output channels is the maximum of input channels and buffer channels
    int nch = buf_nch > n_inch ? buf_nch : n_inch;
    x->x_nchs = nch;
    signal_setmultiout(&sp[1], nch);
    dsp_add(tabreadermc_perform, 5, x, sp[0]->s_vec, sp[1]->s_vec, nch, n_inch);
}

static void tabreadermc_free(t_tabreadermc *x){
    if(x->x_bindname)
        pd_unbind((t_pd *)x, x->x_bindname);
    buffer_free(x->x_buffer);
}

static void *tabreadermc_new(t_symbol *s, int ac, t_atom *av){
    t_tabreadermc *x = (t_tabreadermc *)pd_new(tabreadermc_class);
    t_symbol *name = NULL;
    int nameset = 0;
    int nch = 1;
    int ch_explicit = 0;
    x->x_idx = 0;
    x->x_loop = 0;
    x->x_bias = 0;
    x->x_tension = 0;
    x->x_i_mode = 5; // spline
    x->x_arrname = NULL;
    x->x_bindname = NULL;
    while(ac){
        if(av->a_type == A_SYMBOL){
            t_symbol *curarg = atom_getsymbolarg(0, ac, av);
            if(curarg == gensym("-none")){
                x->x_i_mode = 0, ac--, av++;
            }
            else if(curarg == gensym("-lin")){
                x->x_i_mode = 1, ac--, av++;
            }
            else if(curarg == gensym("-cos")){
                x->x_i_mode = 2, ac--, av++;
            }
            else if(curarg == gensym("-cubic")){
                x->x_i_mode = 4, ac--, av++;
            }
            else if(curarg == gensym("-lagrange")){
                x->x_i_mode = 3, ac--, av++;
            }
            else if(curarg == gensym("-hermite")){
                if(ac >= 3){
                    ac--, av++;
                    float tension = atom_getfloat(av);
                    ac--, av++;
                    float bias = atom_getfloat(av);
                    ac--, av++;
                    tabreadermc_set_hermite(x, tension, bias);
                }
                else
                    goto errstate;
            }
            else if(curarg == gensym("-index")){
                x->x_idx = 1, ac--, av++;
            }
            else if(curarg == gensym("-loop")){
                x->x_loop = 1, ac--, av++;
            }
            else if(!nameset){
                name = atom_getsymbol(av);
                nameset = 1, ac--, av++;
            }
            else
                goto errstate;
        }
        else{
            if(!nameset)
                goto errstate;
            nch = (int)atom_getfloat(av);
            ch_explicit = 1;
            ac--, av++;
        }
    }
    // channel count priority: explicit float arg > <arrayname>-vch > default 1
    if(!ch_explicit && name){
        if(!tabreadermc_getch(name, &nch)) // leaves nch alone if no binding
            ;
    }
    if(nch < 1)
        nch = 1;
    if(nch > BUFFER_MAXCHANS)
        nch = BUFFER_MAXCHANS;
    x->x_nchs = nch;
    x->x_arrname = name;
    x->x_buffer = buffer_init((t_class *)x, name, nch, 0);
    buffer_setminsize(x->x_buffer, 2);
    buffer_playcheck(x->x_buffer);
    if(name){
        char buf[MAXPDSTRING];
        snprintf(buf, MAXPDSTRING-1, "%s-msg", name->s_name);
        buf[MAXPDSTRING-1] = 0;
        pd_bind(&x->x_obj.ob_pd, x->x_bindname = gensym(buf));
    }
    outlet_new(&x->x_obj, gensym("signal"));
    return(x);
errstate:
    pd_error(x, "[tabreader.mc~]: improper args");
    return(NULL);
}

void setup_tabreader0x2emc_tilde(void){
    tabreadermc_class = class_new(gensym("tabreader.mc~"),
        (t_newmethod)(void *)tabreadermc_new,
        (t_method)tabreadermc_free, sizeof(t_tabreadermc),
        CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(tabreadermc_class, nullfn, gensym("signal"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set, gensym("set"), A_SYMBOL, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_index, gensym("index"), A_FLOAT, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_loop, gensym("loop"), A_FLOAT, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_ch, gensym("ch"), A_FLOAT, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_sr, gensym("sr"), A_FLOAT, 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_nointerp, gensym("none"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_linear, gensym("lin"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_cos, gensym("cos"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_lagrange, gensym("lagrange"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_cubic, gensym("cubic"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_spline, gensym("spline"), 0);
    class_addmethod(tabreadermc_class, (t_method)tabreadermc_set_hermite, gensym("hermite"),
        A_FLOAT, A_FLOAT, 0);
}
