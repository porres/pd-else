// Porres 2026
// Klatt-style 2-pole resonator with selectable gain normalization.

#include <m_pd.h>
#include <stdlib.h>
#include <math.h>

#define PI 3.14159265358979323846
#define LOG001 (log(0.001) * 1000.0)

typedef struct _resonator2{
    t_object    x_obj;
    t_inlet    *x_inlet_excitation;
    t_inlet    *x_inlet_reson;
    t_outlet   *x_out;
    int         x_n;
    int         x_nchans;
    int         x_ch1;
    int         x_ch2;
    int         x_ch3;
    t_float     x_freq_signal;
    t_float     x_nyq;
    int         x_bypass;
    int         x_resmode;   // 0: t60(ms, default) / 1: bw(hz)
    int         x_gainmode;  // 0: dc (unity DC gain, default) / 1: norm (impulse peak = 1)
    double     *x_ynm1;
    double     *x_ynm2;
    double      x_sr;
    double      x_radcoeff;
    double      x_f;
    double      x_reson;
    double      x_a0;
    double      x_b1;
    double      x_b2;
}t_resonator2;

static t_class *resonator2_class;

static void update_coeffs(t_resonator2 *x, double f, double reson){
    x->x_f = f;
    x->x_reson = reson;
    if(reson < 1e-6){
        x->x_a0 = 1.0;
        x->x_b1 = 0.0;
        x->x_b2 = 0.0;
        return;
    }
    double omega = f * x->x_radcoeff;
    double r;
    if(x->x_resmode) // bandwidth in Hz
        r = exp(-PI * reson / x->x_sr);
    else // T60 in milliseconds
        r = exp(LOG001 / (reson * x->x_sr));
    if(r > 0.999999)
        r = 0.999999;
    if(r < 0.0)
        r = 0.0;
    x->x_b1 = 2.0 * cos(omega) * r;
    x->x_b2 = -r * r;
    x->x_a0 = x->x_gainmode ? sin(omega) : 1.0 - x->x_b1 - x->x_b2;
}

static t_int *resonator2_perform(t_int *w){
    t_resonator2 *x = (t_resonator2 *)(w[1]);
    t_float *in1 = (t_float *)(w[2]);   // frequency
    t_float *in2 = (t_float *)(w[3]);   // excitation
    t_float *in3 = (t_float *)(w[4]);   // resonance
    t_float *out = (t_float *)(w[5]);
    double *ynm1 = x->x_ynm1;
    double *ynm2 = x->x_ynm2;
    t_float nyq = x->x_nyq;
    int n = x->x_n;
    for(int j = 0; j < x->x_nchans; j++){
        for(int i = 0; i < n; i++){
            double f = x->x_ch1 == 1 ? in1[i] : in1[j*n + i];
            double xn = x->x_ch2 == 1 ? in2[i] : in2[j*n + i];
            double reson = x->x_ch3 == 1 ? in3[i] : in3[j*n + i];
            if(f < 0.000001)
                f = 0.000001;
            if(f > nyq - 0.000001)
                f = nyq - 0.000001;
            if(f != x->x_f || reson != x->x_reson)
                update_coeffs(x, f, reson);
            double yn = xn + x->x_b1 * ynm1[j] + x->x_b2 * ynm2[j];
            out[j*n + i] = x->x_bypass ? xn : x->x_a0 * yn;
            if(!x->x_bypass){
                ynm2[j] = ynm1[j];
                ynm1[j] = yn;
            }
        }
    }
    return(w+6);
}

static void resonator2_dsp(t_resonator2 *x, t_signal **sp){
    x->x_sr = sp[0]->s_sr;
    t_float nyq = x->x_sr * 0.5;
    x->x_n = sp[0]->s_n;
    if(nyq != x->x_nyq){
        x->x_nyq = nyq;
        x->x_radcoeff = PI / x->x_nyq;
        update_coeffs(x, x->x_f, x->x_reson);
    }
    x->x_ch1 = sp[0]->s_nchans;
    x->x_ch2 = sp[1]->s_nchans;
    x->x_ch3 = sp[2]->s_nchans;
    int chs = x->x_ch1;
    if(x->x_ch2 > chs)
        chs = x->x_ch2;
    if(x->x_ch3 > chs)
        chs = x->x_ch3;
    if(x->x_nchans != chs){
        x->x_ynm1 = (double *)resizebytes(x->x_ynm1,
            x->x_nchans * sizeof(double), chs * sizeof(double));
        x->x_ynm2 = (double *)resizebytes(x->x_ynm2,
            x->x_nchans * sizeof(double), chs * sizeof(double));
        for(int i = x->x_nchans; i < chs; i++)
            x->x_ynm1[i] = x->x_ynm2[i] = 0.0;
        x->x_nchans = chs;
    }
    signal_setmultiout(&sp[3], x->x_nchans);
    if((x->x_ch1 > 1 && x->x_ch1 != x->x_nchans)
    || (x->x_ch2 > 1 && x->x_ch2 != x->x_nchans)
    || (x->x_ch3 > 1 && x->x_ch3 != x->x_nchans)){
        dsp_add_zero(sp[3]->s_vec, x->x_nchans * x->x_n);
        pd_error(x, "[resonator2~]: channel sizes mismatch");
        return;
    }
    dsp_add(resonator2_perform, 5, x, sp[0]->s_vec, sp[1]->s_vec,
        sp[2]->s_vec, sp[3]->s_vec);
}

static void resonator2_clear(t_resonator2 *x){
    for(int i = 0; i < x->x_nchans; i++)
        x->x_ynm1[i] = x->x_ynm2[i] = 0.0;
}

static void resonator2_bypass(t_resonator2 *x, t_floatarg f){
    x->x_bypass = (int)(f != 0);
}

static void resonator2_t60(t_resonator2 *x){
    x->x_resmode = 0;
    update_coeffs(x, x->x_f, x->x_reson);
}

static void resonator2_bwhz(t_resonator2 *x){
    x->x_resmode = 1;
    update_coeffs(x, x->x_f, x->x_reson);
}

static void resonator2_norm(t_resonator2 *x, t_floatarg f){
    x->x_gainmode = (int)(f != 0);
    update_coeffs(x, x->x_f, x->x_reson);
}

static void *resonator2_free(t_resonator2 *x){
    inlet_free(x->x_inlet_excitation);
    inlet_free(x->x_inlet_reson);
    outlet_free(x->x_out);
    freebytes(x->x_ynm1, x->x_nchans * sizeof(*x->x_ynm1));
    freebytes(x->x_ynm2, x->x_nchans * sizeof(*x->x_ynm2));
    return(void *)x;
}

static void *resonator2_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_resonator2 *x = (t_resonator2 *)pd_new(resonator2_class);
    t_float freq = 0.000001;
    t_float reson = 0.0;
    int resmode = 0;
    int gainmode = 0;
    int argnum = 0;
    x->x_nchans = 1;
    x->x_ynm1 = (double *)getbytes(sizeof(*x->x_ynm1));
    x->x_ynm2 = (double *)getbytes(sizeof(*x->x_ynm2));
    x->x_ynm1[0] = x->x_ynm2[0] = 0.0;
    while(ac > 0){
        if(av->a_type == A_FLOAT){
            t_float aval = atom_getfloat(av);
            switch(argnum){
                case 0:
                    freq = aval;
                    break;
                case 1:
                    reson = aval;
                    break;
                default:
                    break;
            }
            argnum++;
            ac--, av++;
        }
        else if(av->a_type == A_SYMBOL && !argnum){
            if(atom_getsymbol(av) == gensym("-bwhz")){
                resmode = 1;
                ac--, av++;
            }
            else if(atom_getsymbol(av) == gensym("-norm")){
                gainmode = 1;
                ac--, av++;
            }
            else
                goto errstate;
        }
        else
            goto errstate;
    }
    x->x_freq_signal = freq;
    x->x_resmode = resmode;
    x->x_gainmode = gainmode;
    x->x_bypass = 0;
    x->x_sr = sys_getsr();
    if(x->x_sr <= 0)
        x->x_sr = 44100;
    x->x_nyq = x->x_sr * 0.5;
    x->x_radcoeff = PI / x->x_nyq;
    update_coeffs(x, (double)freq, (double)reson);
    x->x_inlet_excitation = inlet_new((t_object *)x, (t_pd *)x, &s_signal, &s_signal);
    x->x_inlet_reson = inlet_new((t_object *)x, (t_pd *)x, &s_signal, &s_signal);
    pd_float((t_pd *)x->x_inlet_reson, reson);
    x->x_out = outlet_new((t_object *)x, &s_signal);
    return(x);
errstate:
    pd_error(x, "[resonator2~]: improper args");
    return(NULL);
}

void resonator2_tilde_setup(void){
    resonator2_class = class_new(gensym("resonator2~"), (t_newmethod)resonator2_new,
        (t_method)resonator2_free, sizeof(t_resonator2), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(resonator2_class, (t_method)resonator2_dsp, gensym("dsp"), A_CANT, 0);
    CLASS_MAINSIGNALIN(resonator2_class, t_resonator2, x_freq_signal);
    class_addmethod(resonator2_class, (t_method)resonator2_clear, gensym("clear"), 0);
    class_addmethod(resonator2_class, (t_method)resonator2_bypass, gensym("bypass"), A_DEFFLOAT, 0);
    class_addmethod(resonator2_class, (t_method)resonator2_t60, gensym("t60"), 0);
    class_addmethod(resonator2_class, (t_method)resonator2_bwhz, gensym("bwhz"), 0);
    class_addmethod(resonator2_class, (t_method)resonator2_norm, gensym("norm"), A_FLOAT, 0);
}
