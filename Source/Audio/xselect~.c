// porres 2017-2026

#include <m_pd.h>
#include <buffer.h>
#include <string.h>

#define INPUTLIMIT 4096

static t_class *xselect_class;

typedef struct _xselect{
    t_object    x_obj;
    int         x_mc;                   // multichannel mode
    int         x_size;                 // channels per group (-n)
    int         x_ninputs;              // number of inputs (without -mc)
    int         x_ngroups, x_width;     // layout of the current DSP chain
    int         x_n;                    // block size
    int         x_channel, x_lastchannel;
    double      x_fade_in_samps;
    float       x_sr_khz, x_ms;
    int         x_active_channel[INPUTLIMIT];
    int         x_counter[INPUTLIMIT];
    double      x_fade[INPUTLIMIT];
    char        x_done[INPUTLIMIT];     // faded out, to be reported
    t_float   **x_ins, **x_outs;
    double     *x_frame;                // one output sample frame
    int         x_ins_size, x_width_size;
    t_clock    *x_clock;
    t_outlet   *x_out_status;
}t_xselect;

static void xselect_float(t_xselect *x, t_floatarg f){
    int max = x->x_mc ? INPUTLIMIT : x->x_ninputs;
    int ch = f < 0 ? 0 : f > max ? max : (int)f;
    x->x_channel = ch;
    if(x->x_channel != x->x_lastchannel){
        if(x->x_channel)
            x->x_active_channel[x->x_channel - 1] = 1;
        if(x->x_lastchannel)
            x->x_active_channel[x->x_lastchannel - 1] = 0;
        x->x_lastchannel = x->x_channel;
    }
}

static void xselect_n(t_xselect *x, t_floatarg f){
    if(!x->x_mc){
        pd_error(x, "[xselect~]: 'n' message only works with -mc");
        return;
    }
    int size = f < 1 ? 1 : f > INPUTLIMIT ? INPUTLIMIT : (int)f;
    if(size != x->x_size){
        x->x_size = size;
        canvas_update_dsp();
    }
}

static void xselect_time(t_xselect *x, t_floatarg ms){
    double last = x->x_fade_in_samps;
    x->x_ms = ms < 0 ? 0 : ms;
    x->x_fade_in_samps = x->x_sr_khz * x->x_ms + 1;
    for(int i = 0; i < INPUTLIMIT; i++)
        if(x->x_counter[i])
            x->x_counter[i] = x->x_counter[i] / last * x->x_fade_in_samps;
}

static void xselect_tick(t_xselect *x){
    for(int i = 0; i < INPUTLIMIT; i++){
        if(x->x_done[i]){
            x->x_done[i] = 0;
            t_atom at[2];
            SETFLOAT(at, i + 1);
            SETFLOAT(at + 1, 0);
            outlet_list(x->x_out_status, gensym("list"), 2, at);
        }
    }
}

static t_int *xselect_perform(t_int *w){
    t_xselect *x = (t_xselect *)(w[1]);
    int n = x->x_n, groups = x->x_ngroups, width = x->x_width;
    for(int i = 0; i < n; i++){
        for(int g = 0; g < groups; g++){
            if(x->x_active_channel[g] && x->x_counter[g] < x->x_fade_in_samps)
                x->x_counter[g]++;
            else if(!x->x_active_channel[g] && x->x_counter[g] > 0){
                if(--x->x_counter[g] == 0){
                    x->x_done[g] = 1;
                    clock_delay(x->x_clock, 0);
                }
            }
            x->x_fade[g] = read_sintab(x->x_counter[g] / x->x_fade_in_samps * 0.25);
        }
        // compute the whole frame before writing, outputs may share input vectors
        for(int k = 0; k < width; k++){
            double sum = 0;
            for(int g = 0; g < groups; g++){
                t_float *in = x->x_ins[g*width + k];
                if(in)
                    sum += in[i] * x->x_fade[g];
            }
            x->x_frame[k] = sum;
        }
        for(int k = 0; k < width; k++)
            x->x_outs[k][i] = x->x_frame[k];
    }
    return(w+2);
}

static void xselect_resize(t_xselect *x, int ins, int width){
    if(ins != x->x_ins_size){
        x->x_ins = (t_float **)resizebytes(x->x_ins,
            x->x_ins_size * sizeof(t_float *), ins * sizeof(t_float *));
        x->x_ins_size = ins;
    }
    if(width != x->x_width_size){
        x->x_outs = (t_float **)resizebytes(x->x_outs,
            x->x_width_size * sizeof(t_float *), width * sizeof(t_float *));
        x->x_frame = (double *)resizebytes(x->x_frame,
            x->x_width_size * sizeof(double), width * sizeof(double));
        x->x_width_size = width;
    }
}

static void xselect_dsp(t_xselect *x, t_signal **sp){
    int n = sp[0]->s_n, groups, width, g, k;
    float sr_khz = sp[0]->s_sr * 0.001;
    if(sr_khz != x->x_sr_khz){
        x->x_sr_khz = sr_khz;
        xselect_time(x, x->x_ms);
    }
    x->x_n = n;
    if(x->x_mc){ // one mc inlet and one mc outlet
        int chs = sp[0]->s_nchans;
        width = x->x_size;
        groups = (chs + width - 1) / width;
        if(groups > INPUTLIMIT)
            groups = INPUTLIMIT;
        signal_setmultiout(&sp[1], width);
        xselect_resize(x, groups*width, width);
        for(k = 0; k < groups*width; k++) // missing channels are silent
            x->x_ins[k] = k < chs ? sp[0]->s_vec + k*n : NULL;
        for(k = 0; k < width; k++)
            x->x_outs[k] = sp[1]->s_vec + k*n;
    }
    else{ // separate inlets and outlets, each one may be multichannel
        int size = x->x_size, c, offset;
        groups = x->x_ninputs, width = 0;
        int mismatch = 0;
        for(k = 0; k < size; k++){ // outlet 'k' follows inlet 'k' of the 1st input
            int chs = sp[k]->s_nchans;
            width += chs;
            signal_setmultiout(&sp[groups*size + k], chs);
            for(g = 1; g < groups; g++)
                if(sp[g*size + k]->s_nchans != chs)
                    mismatch = 1;
        }
        if(mismatch){
            pd_error(x, "[xselect~]: multichannel inputs don't match");
            for(k = 0; k < size; k++)
                dsp_add_zero(sp[groups*size + k]->s_vec, sp[k]->s_nchans*n);
            return;
        }
        xselect_resize(x, groups*width, width);
        for(k = 0, offset = 0; k < size; k++){
            int chs = sp[k]->s_nchans;
            for(c = 0; c < chs; c++){
                for(g = 0; g < groups; g++)
                    x->x_ins[g*width + offset + c] = sp[g*size + k]->s_vec + c*n;
                x->x_outs[offset + c] = sp[groups*size + k]->s_vec + c*n;
            }
            offset += chs;
        }
    }
    x->x_ngroups = groups, x->x_width = width;
    for(g = groups; g < INPUTLIMIT; g++) // settle groups that no longer exist
        x->x_counter[g] = x->x_active_channel[g] ? x->x_fade_in_samps : 0;
    dsp_add(xselect_perform, 1, x);
}

static void xselect_free(t_xselect *x){
    clock_free(x->x_clock);
    freebytes(x->x_ins, x->x_ins_size * sizeof(*x->x_ins));
    freebytes(x->x_outs, x->x_width_size * sizeof(*x->x_outs));
    freebytes(x->x_frame, x->x_width_size * sizeof(*x->x_frame));
}

static void *xselect_new(t_symbol *s, int ac, t_atom *av){
    s = NULL;
    t_xselect *x = (t_xselect *)pd_new(xselect_class);
    float inputs = 1, ms = 0, init_channel = 0;
    int i, argnum = 0;
    x->x_mc = 0;
    x->x_size = 1;
    while(ac && av->a_type == A_SYMBOL){ // flags
        const char *flag = atom_getsymbol(av)->s_name;
        if(!strcmp(flag, "-mc")){
            x->x_mc = 1;
            ac--, av++;
        }
        else if(!strcmp(flag, "-n") && ac >= 2){
            int size = atom_getint(av+1);
            x->x_size = size < 1 ? 1 : size > INPUTLIMIT ? INPUTLIMIT : size;
            ac -= 2, av += 2;
        }
        else
            break;
    }
    if(x->x_mc)
        argnum = 1; // no number of inputs argument
    for(; ac; ac--, av++, argnum++){
        if(av->a_type != A_FLOAT)
            continue;
        if(argnum == 0)
            inputs = atom_getfloat(av);
        else if(argnum == 1)
            ms = atom_getfloat(av);
        else if(argnum == 2)
            init_channel = atom_getfloat(av);
    }
    int max = INPUTLIMIT / x->x_size; // limit of signal inlets
    x->x_ninputs = inputs < 1 ? 1 : inputs > max ? max : (int)inputs;
    x->x_sr_khz = sys_getsr() * 0.001;
    x->x_ms = ms > 0 ? ms : 0;
    x->x_fade_in_samps = x->x_sr_khz * x->x_ms + 1;
    x->x_lastchannel = 0;
    for(i = 0; i < INPUTLIMIT; i++){
        x->x_active_channel[i] = x->x_counter[i] = x->x_done[i] = 0;
        x->x_fade[i] = 0;
    }
    x->x_ins = (t_float **)getbytes(0);
    x->x_outs = (t_float **)getbytes(0);
    x->x_frame = (double *)getbytes(0);
    x->x_ins_size = x->x_width_size = 0;
    x->x_clock = clock_new(x, (t_method)xselect_tick);
    if(!x->x_mc){
        for(i = 1; i < x->x_ninputs * x->x_size; i++)
            inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    }
    for(i = 0; i < (x->x_mc ? 1 : x->x_size); i++)
        outlet_new(&x->x_obj, &s_signal);
    x->x_out_status = outlet_new(&x->x_obj, &s_list);
    xselect_float(x, init_channel);
    return(x);
}

void xselect_tilde_setup(void){
    xselect_class = class_new(gensym("xselect~"), (t_newmethod)xselect_new,
        (t_method)xselect_free, sizeof(t_xselect), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addfloat(xselect_class, (t_method)xselect_float);
    class_addmethod(xselect_class, nullfn, gensym("signal"), 0);
    class_addmethod(xselect_class, (t_method)xselect_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(xselect_class, (t_method)xselect_time, gensym("time"), A_FLOAT, 0);
    class_addmethod(xselect_class, (t_method)xselect_n, gensym("n"), A_FLOAT, 0);
    init_sine_table();
}
