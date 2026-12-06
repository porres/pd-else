// based on SC's packet

#include "m_pd.h"
#include "buffer.h"
#include "magic.h"
#include <math.h>
#include <stdlib.h>

#define MAXLEN 1024

static t_class *packet_class;

typedef struct _packet {
    t_object    x_obj;
    float      *x_f0_list;
    float      *x_cf_list;
    float      *x_bw_list;
    t_int       x_f0_list_size;
    t_int       x_cf_list_size;
    t_int       x_bw_list_size;
    int         x_n;
    int         x_nchs;
    int         x_ch1;
    int         x_ch2;
    int         x_ch3;
    t_int       x_sig1;
    t_int       x_sig2;
    t_int       x_sig3;
    double     *x_fund_phase;
    double     *x_cf_phase;
    double     *x_bw_phase;
    float       x_sr_inv;
    t_glist    *x_glist;
    t_float    *x_sigscalar1;
    t_float    *x_sigscalar2;
    t_float    *x_sigscalar3;
    t_symbol   *x_ignore;
}t_packet;

static void packet_f0(t_packet *x, t_symbol *s, int ac, t_atom *av){
    x->x_ignore = s;
    if(ac == 0)
        return;
    if(ac > MAXLEN)
        ac = MAXLEN;
    for(int i = 0; i < ac; i++)
        x->x_f0_list[i] = atom_getfloat(av+i);
    if(x->x_f0_list_size != ac){
        x->x_f0_list_size = ac;
        canvas_update_dsp();
    }
    else_magic_setnan(x->x_sigscalar1);
}

static void packet_cf(t_packet *x, t_symbol *s, int ac, t_atom *av){
    x->x_ignore = s;
    if(ac == 0)
        return;
    if(ac > MAXLEN)
        ac = MAXLEN;
    for(int i = 0; i < ac; i++)
        x->x_cf_list[i] = atom_getfloat(av+i);
    if(x->x_cf_list_size != ac){
        x->x_cf_list_size = ac;
        canvas_update_dsp();
    }
    else_magic_setnan(x->x_sigscalar2);
}

static void packet_bw(t_packet *x, t_symbol *s, int ac, t_atom *av){
    x->x_ignore = s;
    if(ac == 0)
        return;
    if(ac > MAXLEN)
        ac = MAXLEN;
    for(int i = 0; i < ac; i++)
        x->x_bw_list[i] = atom_getfloat(av+i);
    if(x->x_bw_list_size != ac){
        x->x_bw_list_size = ac;
        canvas_update_dsp();
    }
    else_magic_setnan(x->x_sigscalar3);
}

double wrap_phase(double phase){
    return(phase -= floor(phase));
}

static t_int *packet_perform(t_int *w){
	t_packet *x = (t_packet *)(w[1]);
	t_sample *in1 = (t_sample *)(w[2]);
	t_sample *in2 = (t_sample *)(w[3]);
    t_sample *in3 = (t_sample *)(w[4]);
	t_sample *out = (t_sample *)(w[5]);
    int n = x->x_n;
	float sr_inv = x->x_sr_inv;
    double *cf_phase = x->x_cf_phase;
    double *fund_phase = x->x_fund_phase;
    double *bw_phase = x->x_bw_phase;
    if(!x->x_sig1){
        t_float *scalar = x->x_sigscalar1;
        if(!else_magic_isnan(*x->x_sigscalar1)){
            t_float f0 = *scalar;
            for(int j = 0; j < x->x_nchs; j++)
                x->x_f0_list[j] = f0;
            else_magic_setnan(x->x_sigscalar1);
        }
    }
    if(!x->x_sig2){
        t_float *scalar = x->x_sigscalar2;
        if(!else_magic_isnan(*x->x_sigscalar2)){
            t_float cf = *scalar;
            for(int j = 0; j < x->x_nchs; j++)
                x->x_cf_list[j] = cf;
            else_magic_setnan(x->x_sigscalar2);
        }
    }
    if(!x->x_sig3){
        t_float *scalar = x->x_sigscalar3;
        if(!else_magic_isnan(*x->x_sigscalar3)){
            t_float bw = *scalar;
            for(int j = 0; j < x->x_nchs; j++)
                x->x_bw_list[j] = bw;
            else_magic_setnan(x->x_sigscalar3);
        }
    }
    for(int i = 0; i < n; i++){
        for(int j = 0; j < x->x_nchs; j++){
            float fund;
            if(x->x_ch1 == 1)
                fund = x->x_sig1 ? in1[i] : x->x_f0_list[0];
            else
                fund = x->x_sig1 ? in1[j*n + i] : x->x_f0_list[j];
            float cf;
            if(x->x_ch2 == 1)
                cf = x->x_sig2 ? in2[i] : x->x_cf_list[0];
            else
                cf = x->x_sig2 ? in2[j*n + i] : x->x_cf_list[j];
            float bw;
            if(x->x_ch3 == 1)
                bw = x->x_sig3 ? in3[i] : x->x_bw_list[0];
            else
                bw = x->x_sig3 ? in3[j*n + i] : x->x_bw_list[j];
            float output = 0.0f;
            if(fund < 0)
                fund = 0;
            if(bw < 1)
                bw = 1;
            double fund_inc = fund*sr_inv; // fund phase step
            double cf_inc = cf*fund_inc; // cf phase step
            double bw_inc = bw*fund_inc; // bw phase step
            if(fund_inc > 1)
                fund_inc = 1;
            if(cf_inc > 1)
                cf_inc = 1;
            if(bw_inc > 1)
                bw_inc = 1;
            if(fund_phase[j] > 1){ // reset phases
                fund_phase[j] -= floor(fund_phase[j]);
                bw_phase[j] = fund_phase[j] * bw;
            }
            if(bw_phase[j] < 1){
                float cfphase = (fund_phase[j] - 0.5) * cf;
                if(cfphase > 1 || cfphase < 0)
                    cfphase -= floor(cfphase);
                float hann = (read_costab(wrap_phase(bw_phase[j] + 0.5)) + 1) * 0.5;
                output = read_costab(cfphase) * hann;
                bw_phase[j] += bw_inc;
            }
            else
                output = 0.0f;
            out[j*n + i] = output;
            fund_phase[j] += fund_inc;
        }
    }
	x->x_fund_phase = fund_phase;
    x->x_bw_phase = bw_phase;
	return(w+6);
}

static void packet_dsp(t_packet *x, t_signal **sp){
    x->x_n = sp[0]->s_n;
    x->x_sr_inv = 1./sp[0]->s_sr;
    x->x_sig1 = else_magic_inlet_connection((t_object *)x, x->x_glist, 0, &s_signal);
    x->x_sig2 = else_magic_inlet_connection((t_object *)x, x->x_glist, 1, &s_signal);
    x->x_sig3 = else_magic_inlet_connection((t_object *)x, x->x_glist, 2, &s_signal);
    int chs = x->x_ch1 = x->x_sig1 ? sp[0]->s_nchans : x->x_f0_list_size;
    x->x_ch2 = x->x_sig2 ? sp[1]->s_nchans : x->x_cf_list_size;
    if(x->x_ch2 > chs)
        chs = x->x_ch2;
    x->x_ch3 = x->x_sig3 ? sp[2]->s_nchans : x->x_bw_list_size;
    if(x->x_ch3 > chs)
        chs = x->x_ch3;
    if(x->x_nchs != chs){
        x->x_fund_phase = (double *)resizebytes(x->x_fund_phase,
            x->x_nchs * sizeof(double), chs * sizeof(double));
        x->x_cf_phase = (double *)resizebytes(x->x_cf_phase,
            x->x_nchs * sizeof(double), chs * sizeof(double));
        x->x_bw_phase = (double *)resizebytes(x->x_bw_phase,
            x->x_nchs * sizeof(double), chs * sizeof(double));
        x->x_nchs = chs;
        for(int i = 0; i < x->x_nchs; i++)
            x->x_fund_phase[i] = 1.0;
    }
    signal_setmultiout(&sp[3], x->x_nchs);
    if((x->x_ch1 > 1 && x->x_ch1 != x->x_nchs)
    || (x->x_ch2 > 1 && x->x_ch2 != x->x_nchs)
    || (x->x_ch3 > 1 && x->x_ch3 != x->x_nchs)){
        dsp_add_zero(sp[3]->s_vec, x->x_nchs*x->x_n);
        pd_error(x, "[packet~]: channel sizes mismatch");
        return;
    }
	dsp_add(packet_perform, 5, x, sp[0]->s_vec, sp[1]->s_vec, sp[2]->s_vec, sp[3]->s_vec);
}

static void *packet_free(t_packet *x){
    freebytes(x->x_fund_phase, x->x_nchs * sizeof(*x->x_fund_phase));
    freebytes(x->x_cf_phase, x->x_nchs * sizeof(*x->x_cf_phase));
    freebytes(x->x_bw_phase, x->x_nchs * sizeof(*x->x_bw_phase));
    free(x->x_f0_list);
    free(x->x_cf_list);
    free(x->x_bw_list);
    return(void *)x;
}

static void *packet_new(t_symbol *s, int ac, t_atom *av){
	t_packet *x = (t_packet *)pd_new(packet_class);
    x->x_ignore = s;
    x->x_sr_inv = 0.0;
    x->x_f0_list = (float*)malloc(MAXLEN * sizeof(float));
    x->x_cf_list = (float*)malloc(MAXLEN * sizeof(float));
    x->x_bw_list = (float*)malloc(MAXLEN * sizeof(float));
    x->x_f0_list_size = x->x_cf_list_size = x->x_bw_list_size = x->x_nchs = 1;
    x->x_f0_list[0] = x->x_cf_list[0] = x->x_bw_list[0] = 0;
    if(ac){
        x->x_f0_list[0] = atom_getfloat(av);
        ac--, av++;
        if(ac){
            x->x_cf_list[0] = atom_getfloat(av);
            ac--, av++;
            if(ac){
                x->x_bw_list[0] = atom_getfloat(av);
                ac--, av++;
            }
        }
    }
    x->x_fund_phase = (double *)getbytes(sizeof(*x->x_fund_phase));
    x->x_cf_phase = (double *)getbytes(sizeof(*x->x_cf_phase));
    x->x_bw_phase = (double *)getbytes(sizeof(*x->x_bw_phase));
    inlet_new((t_object *)x, (t_pd *)x, &s_signal, &s_signal);
    inlet_new((t_object *)x, (t_pd *)x, &s_signal, &s_signal);
    outlet_new(&x->x_obj, gensym("signal"));
    x->x_glist = canvas_getcurrent();
    x->x_sigscalar1 = obj_findsignalscalar((t_object *)x, 0);
    else_magic_setnan(x->x_sigscalar1);
    x->x_sigscalar2 = obj_findsignalscalar((t_object *)x, 1);
    else_magic_setnan(x->x_sigscalar2);
    x->x_sigscalar3 = obj_findsignalscalar((t_object *)x, 2);
    else_magic_setnan(x->x_sigscalar3);
	return(x);
}

void packet_tilde_setup(void){
    packet_class = class_new(gensym("packet~"), (t_newmethod)(void*)packet_new,
        (t_method)packet_free, sizeof(t_packet), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(packet_class, nullfn, gensym("signal"), 0);
    class_addmethod(packet_class, (t_method)packet_dsp, gensym("dsp"), A_CANT, 0);
    class_addlist(packet_class, packet_f0);
    class_addmethod(packet_class, (t_method)packet_cf, gensym("cf"), A_GIMME, 0);
    class_addmethod(packet_class, (t_method)packet_bw, gensym("bw"), A_GIMME, 0);
    init_cosine_table();
}
