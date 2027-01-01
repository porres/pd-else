// porres 2024-2027

#include <m_pd.h>
#include <buffer.h>
#include <math.h>
#include <string.h>

#define MAXINTPUT 4096

typedef struct _xselect2{
    t_object    x_obj;
    t_float   **x_ins, **x_outs;        // x_ins[group*width + channel]
    t_float    *x_ch_select;            // position signal(s)
    int         x_npos, x_nspread;      // 1 or one per lane
    int        *x_lane;                 // position/spread lane of each channel
    t_float    *x_spread;               // spread signal
    t_float    *x_gains;                // gain of each group
    t_float    *x_frame;                // one output sample frame
    t_inlet    *x_inlet_spread;
    int         x_mc;                   // multichannel mode
    int         x_size;                 // channels per group (-n)
    int         x_n_ins;                // number of inputs (without -mc)
    int         x_ngroups, x_width;     // layout of the current DSP chain
    int         x_ins_size, x_groups_size, x_width_size;
    int         x_indexed;
    int         x_circular;
    int         x_n;
}t_xselect2;

static t_class *xselect2_class;

static void xselect2_index(t_xselect2 *x, t_floatarg f){
    x->x_indexed = f != 0;
}

static void xselect2_circular(t_xselect2 *x, t_floatarg f){
    x->x_circular = f != 0;
}

static void xselect2_n(t_xselect2 *x, t_floatarg f){
    if(!x->x_mc){
        pd_error(x, "[xselect2~]: 'n' message only works with -mc");
        return;
    }
    int size = f < 1 ? 1 : f > MAXINTPUT ? MAXINTPUT : (int)f;
    if(size != x->x_size){
        x->x_size = size;
        canvas_update_dsp();
    }
}

// gain of each group for one position and spread value
static void xselect2_gains(t_xselect2 *x, t_float pos, t_float spread){
    int groups = x->x_ngroups;
    if(spread < 0.1)
        spread = 0.1;
    if(!x->x_indexed)
        pos *= (groups - !x->x_circular);
    if(x->x_circular){
        pos = isfinite(pos) ? fmod(pos, groups) : 0;
        if(pos < 0)
            pos += groups;
    }
    pos += spread;
    spread *= 2;
    float range = (float)groups / spread;
    for(int j = 0; j < groups; j++){
        float chanpos = (pos - j) / spread;
        if(x->x_circular){
            chanpos = chanpos - range * floor(chanpos/range);
            x->x_gains[j] = chanpos >= 1 ? 0 : read_sintab(chanpos*0.5);
        }
        else{
            if(chanpos >= 1 || chanpos < 0)
                chanpos = 0;
            x->x_gains[j] = read_sintab(chanpos*0.5);
        }
    }
}

static t_int *xselect2_perform(t_int *w){
    t_xselect2 *x = (t_xselect2 *)(w[1]);
    int groups = x->x_ngroups, width = x->x_width, n = x->x_n;
    int npos = x->x_npos, nspread = x->x_nspread;
    for(int i = 0; i < n; i++){
        // compute the whole frame before writing, outputs may share input vectors
        for(int k = 0; k < width; k++){
            int lane = x->x_lane[k];
            if(k == 0 || lane != x->x_lane[k-1])
                xselect2_gains(x, x->x_ch_select[(npos > 1 ? lane*n : 0) + i],
                    x->x_spread[(nspread > 1 ? lane*n : 0) + i]);
            t_float sum = 0;
            for(int j = 0; j < groups; j++){
                t_float *in = x->x_ins[j*width + k];
                if(in)
                    sum += in[i] * x->x_gains[j];
            }
            x->x_frame[k] = sum;
        }
        for(int k = 0; k < width; k++)
            x->x_outs[k][i] = x->x_frame[k];
    }
    return(w+2);
}

static void xselect2_resize(t_xselect2 *x, int groups, int width){
    int ins = groups * width;
    if(ins != x->x_ins_size){
        x->x_ins = (t_float **)resizebytes(x->x_ins,
            x->x_ins_size * sizeof(t_float *), ins * sizeof(t_float *));
        x->x_ins_size = ins;
    }
    if(groups != x->x_groups_size){
        x->x_gains = (t_float *)resizebytes(x->x_gains,
            x->x_groups_size * sizeof(t_float), groups * sizeof(t_float));
        x->x_groups_size = groups;
    }
    if(width != x->x_width_size){
        x->x_outs = (t_float **)resizebytes(x->x_outs,
            x->x_width_size * sizeof(t_float *), width * sizeof(t_float *));
        x->x_frame = (t_float *)resizebytes(x->x_frame,
            x->x_width_size * sizeof(t_float), width * sizeof(t_float));
        x->x_lane = (int *)resizebytes(x->x_lane,
            x->x_width_size * sizeof(int), width * sizeof(int));
        x->x_width_size = width;
    }
}

static void xselect2_dsp(t_xselect2 *x, t_signal **sp){
    int n = sp[0]->s_n, size = x->x_size, groups, width, g, k, c;
    x->x_n = n;
    if(x->x_mc){ // inlets: signal, position, spread
        int chs = sp[0]->s_nchans;
        width = size;
        groups = (chs + width - 1) / width;
        signal_setmultiout(&sp[3], width);
        x->x_npos = sp[1]->s_nchans, x->x_nspread = sp[2]->s_nchans;
        if((x->x_npos > 1 && x->x_npos != size)
        || (x->x_nspread > 1 && x->x_nspread != size)){
            pd_error(x, "[xselect2~]: position and spread need 1 or %d channels", size);
            dsp_add_zero(sp[3]->s_vec, width*n);
            return;
        }
        xselect2_resize(x, groups, width);
        for(k = 0; k < groups*width; k++) // missing channels are silent
            x->x_ins[k] = k < chs ? sp[0]->s_vec + k*n : NULL;
        for(k = 0; k < width; k++)
            x->x_outs[k] = sp[3]->s_vec + k*n;
        for(k = 0; k < width; k++)
            x->x_lane[k] = k;
        x->x_ch_select = sp[1]->s_vec;
        x->x_spread = sp[2]->s_vec;
    }
    else{ // separate inlets and outlets, each one may be multichannel
        int mismatch = 0, offset, outlets;
        groups = x->x_n_ins, width = 0;
        outlets = groups*size + 2; // index of the 1st outlet
        for(k = 0; k < size; k++){ // outlet 'k' follows inlet 'k' of the 1st input
            int chs = sp[k]->s_nchans;
            width += chs;
            signal_setmultiout(&sp[outlets + k], chs);
            for(g = 1; g < groups; g++)
                if(sp[g*size + k]->s_nchans != chs)
                    mismatch = 1;
        }
        x->x_npos = sp[groups*size]->s_nchans;
        x->x_nspread = sp[groups*size + 1]->s_nchans;
        int lanes = size > 1 ? size : width; // one per outlet with -n
        int badctl = (x->x_npos > 1 && x->x_npos != lanes)
            || (x->x_nspread > 1 && x->x_nspread != lanes);
        if(mismatch || badctl){
            if(mismatch)
                pd_error(x, "[xselect2~]: multichannel inputs don't match");
            else
                pd_error(x, "[xselect2~]: position and spread need 1 or %d channels", lanes);
            for(k = 0; k < size; k++)
                dsp_add_zero(sp[outlets + k]->s_vec, sp[k]->s_nchans*n);
            return;
        }
        xselect2_resize(x, groups, width);
        for(k = 0, offset = 0; k < size; k++){
            int chs = sp[k]->s_nchans;
            for(c = 0; c < chs; c++){
                for(g = 0; g < groups; g++)
                    x->x_ins[g*width + offset + c] = sp[g*size + k]->s_vec + c*n;
                x->x_outs[offset + c] = sp[outlets + k]->s_vec + c*n;
                x->x_lane[offset + c] = size > 1 ? k : c;
            }
            offset += chs;
        }
        x->x_ch_select = sp[groups*size]->s_vec;
        x->x_spread = sp[groups*size + 1]->s_vec;
    }
    x->x_ngroups = groups, x->x_width = width;
    dsp_add(xselect2_perform, 1, x);
}

static void *xselect2_new(t_symbol *s, int ac, t_atom *av){
    s = NULL;
    int mc = 0, indexed = 0, circular = 0, size = 1, i;
    int n_ins = 2; // inputs, not counting position and spread
    float spread = 1;
    while(ac > 0 && av->a_type == A_SYMBOL){ // flags
        const char *flag = atom_getsymbol(av)->s_name;
        if(!strcmp(flag, "-mc"))
            mc = 1;
        else if(!strcmp(flag, "-index"))
            indexed = 1;
        else if(!strcmp(flag, "-circular"))
            circular = 1;
        else if(!strcmp(flag, "-n") && ac >= 2){
            ac--, av++;
            size = atom_getint(av);
            size = size < 1 ? 1 : size > MAXINTPUT/2 ? MAXINTPUT/2 : size;
        }
        else{
            pd_error(NULL, "[xselect2~]: improper args");
            return(NULL);
        }
        ac--, av++;
    }
    if(ac && !mc){ // number of inputs, not with -mc
        n_ins = atom_getint(av);
        ac--, av++;
    }
    if(ac)
        spread = atom_getfloat(av);
    t_xselect2 *x = (t_xselect2 *)pd_new(xselect2_class);
    x->x_mc = mc, x->x_indexed = indexed, x->x_circular = circular;
    x->x_size = size;
    if(n_ins > MAXINTPUT/size)
        n_ins = MAXINTPUT/size;
    x->x_n_ins = n_ins < 2 ? 2 : n_ins;
    x->x_ins = (t_float **)getbytes(0);
    x->x_outs = (t_float **)getbytes(0);
    x->x_gains = (t_float *)getbytes(0);
    x->x_frame = (t_float *)getbytes(0);
    x->x_lane = (int *)getbytes(0);
    x->x_ins_size = x->x_groups_size = x->x_width_size = 0;
    // the main inlet is the 1st signal input, then come the others and position
    for(i = 0; i < (mc ? 1 : x->x_n_ins * size); i++)
        inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    x->x_inlet_spread = inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_signal, &s_signal);
    pd_float((t_pd *)x->x_inlet_spread, spread);
    for(i = 0; i < (mc ? 1 : size); i++)
        outlet_new(&x->x_obj, &s_signal);
    return(x);
}

static void xselect2_free(t_xselect2 *x){
    freebytes(x->x_ins, x->x_ins_size * sizeof(*x->x_ins));
    freebytes(x->x_outs, x->x_width_size * sizeof(*x->x_outs));
    freebytes(x->x_gains, x->x_groups_size * sizeof(*x->x_gains));
    freebytes(x->x_frame, x->x_width_size * sizeof(*x->x_frame));
    freebytes(x->x_lane, x->x_width_size * sizeof(*x->x_lane));
    inlet_free(x->x_inlet_spread);
}

void xselect2_tilde_setup(void){
    xselect2_class = class_new(gensym("xselect2~"), (t_newmethod)xselect2_new,
        (t_method)xselect2_free, sizeof(t_xselect2), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(xselect2_class, (t_method)xselect2_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(xselect2_class, nullfn, gensym("signal"), 0);
    class_addmethod(xselect2_class, (t_method)xselect2_index, gensym("index"), A_FLOAT, 0);
    class_addmethod(xselect2_class, (t_method)xselect2_circular, gensym("circular"), A_FLOAT, 0);
    class_addmethod(xselect2_class, (t_method)xselect2_n, gensym("n"), A_FLOAT, 0);
    init_sine_table();
}
