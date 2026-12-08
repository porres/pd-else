// Porres 2018

#include <m_pd.h>
#include <buffer.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FBD_STACK   48000
#define FBD_MAXD    4294967294

static t_class *fbdelay_class;

typedef struct _fbdelay{
    t_object        x_obj;
    t_inlet        *x_dellet;
    t_inlet        *x_alet;
    t_outlet       *x_outlet;
    t_float         x_sr_khz;
    t_int           x_gain;
    t_int           x_alloc;
    t_float         x_maxdel;
    double         *x_ybuf;
    double         *x_fbstack;
    unsigned int   *x_wp;
    unsigned int    x_sz;
    unsigned int    x_nchans;
    unsigned int    x_ms;
    unsigned int    x_freeze;
}t_fbdelay;

static void fbdelay_clear(t_fbdelay *x){
    memset(x->x_ybuf, 0, x->x_nchans * x->x_sz * sizeof(*x->x_ybuf));
    for(unsigned int i = 0; i < x->x_nchans; i++)
        x->x_wp[i] = 0;
}

static void fbdelay_sz(t_fbdelay *x){
    unsigned int newsz = (unsigned int)ceil((double)x->x_maxdel *
        (double)x->x_sr_khz);
    newsz++;
    int alloc = x->x_alloc;
    unsigned int cursz = x->x_sz;
    if(newsz < 1)
        newsz = 1;
    else if(newsz > FBD_MAXD)
        newsz = FBD_MAXD;
    if(!alloc && newsz > FBD_STACK){
        x->x_ybuf = (double *)malloc(sizeof(double) * x->x_nchans * newsz);
        x->x_alloc = 1;
        x->x_sz = newsz;
    }
    else if(alloc && newsz > cursz){
        x->x_ybuf = (double *)realloc(x->x_ybuf,
            sizeof(double) * x->x_nchans * newsz);
        x->x_sz = newsz;
    }
    else if(alloc && newsz < FBD_STACK){
        free(x->x_ybuf);
        x->x_sz = FBD_STACK;
        x->x_ybuf = x->x_fbstack;
        x->x_alloc = 0;
    }
    fbdelay_clear(x);
}

static void fbdelay_nchans(t_fbdelay *x, unsigned int nchans){
    if(nchans < 1)
        nchans = 1;
    if(nchans == x->x_nchans)
        return;
    if(x->x_alloc)
        free(x->x_ybuf);
    free(x->x_fbstack);
    free(x->x_wp);
    x->x_nchans = nchans;
    x->x_alloc = 0;
    x->x_fbstack = (double *)malloc(sizeof(double) * x->x_nchans * FBD_STACK);
    x->x_ybuf = x->x_fbstack;
    x->x_wp = (unsigned int *)malloc(sizeof(unsigned int) * x->x_nchans);
    fbdelay_sz(x);
}

static void fbdelay_freeze(t_fbdelay *x, t_float f){
    x->x_freeze = (unsigned int)(f != 0);
}

static t_int *fbdelay_perform(t_int *w){
    t_fbdelay *x = (t_fbdelay *)(w[1]);
    t_int n = (int)(w[2]);
    t_float *xin = (t_float *)(w[3]);
    t_float *din = (t_float *)(w[4]);
    t_float *ain = (t_float *)(w[5]);
    t_float *out = (t_float *)(w[6]);
    unsigned int dnchans = (unsigned int)(w[7]);
    unsigned int anchan = (unsigned int)(w[8]);
    unsigned int innchans = (unsigned int)(w[9]);

    for(unsigned int ch = x->x_nchans; ch-- > 0;){
        t_float *in = xin + (ch % innchans) * n;
        t_float *delin = din + (ch % dnchans) * n;
        t_float *fb = ain + (ch % anchan) * n;
        t_float *outch = out + ch * n;
        double *ybuf = x->x_ybuf + ch * x->x_sz;
        unsigned int wp = x->x_wp[ch];

        for(t_int i = 0; i < n; i++){
            t_float del = delin[i];
            double y_n;

            if(!x->x_ms)
                del /= x->x_sr_khz;
            if(del > x->x_maxdel)
                del = x->x_maxdel;

            t_float ms = del;
            del *= x->x_sr_khz;
            if(del < 1)
                del = 1;

            if((del - floor(del)) == 0){
                double rp = (double)wp + ((double)x->x_sz - del);
                while(rp >= x->x_sz)
                    rp -= (double)x->x_sz;
                unsigned int ndx = (unsigned int)rp;
                if(ndx >= x->x_sz - 1)
                    ndx = x->x_sz - 1;
                y_n = ybuf[ndx];
            }
            else{
                double rp = (double)wp +
                    ((double)x->x_sz - (del + 1));
                while(rp >= x->x_sz)
                    rp -= (double)x->x_sz;
                double frac = 1 - ((double)del - floor(del));
                unsigned int ndxm1 = (unsigned int)rp;
                unsigned int ndx = ndxm1 + 1;
                unsigned int ndx1 = ndxm1 + 2;
                unsigned int ndx2 = ndxm1 + 3;
                if(ndx > x->x_sz - 1)
                    ndx = x->x_sz - 1;
                if(ndx1 > x->x_sz - 1)
                    ndx1 = x->x_sz - 1;
                if(ndx2 > x->x_sz - 1)
                    ndx2 = x->x_sz - 1;
                double a = ybuf[ndxm1];
                double b = ybuf[ndx];
                double c = ybuf[ndx1];
                double d = ybuf[ndx2];
                y_n = interp_spline(frac, a, b, c, d);
            }

            t_float gain = fb[i];
            if(!x->x_gain && gain != 0)
                gain = copysign(exp(log(0.001) * ms / fabs(gain)), gain);

            double output = (double)in[i] + y_n * gain;
            outch[i] = (t_float)output;

            if(!x->x_freeze)
                ybuf[wp] = output;

            wp = (wp + 1) % x->x_sz;
        }
        x->x_wp[ch] = wp;
    }
    return(w+10);
}

static void fbdelay_dsp(t_fbdelay *x, t_signal **sp){
    t_float sr_khz = (t_float)sp[0]->s_sr * 0.001;
    int in_chans = sp[0]->s_nchans;
    int delay_chans = sp[1]->s_nchans;
    int feedback_chans = sp[2]->s_nchans;
    int nchans = in_chans > delay_chans ? in_chans : delay_chans;
    if(feedback_chans > nchans)
        nchans = feedback_chans;

    if(sr_khz != x->x_sr_khz){
        x->x_sr_khz = sr_khz;
        fbdelay_sz(x);
    }
    fbdelay_nchans(x, nchans);

    signal_setmultiout(&sp[3], nchans);
    dsp_add(fbdelay_perform, 9, x, sp[0]->s_n, sp[0]->s_vec,
        sp[1]->s_vec, sp[2]->s_vec, sp[3]->s_vec,
        delay_chans, feedback_chans, in_chans);
}

static void fbdelay_size(t_fbdelay *x, t_floatarg f1){
    if(f1 < 0)
        f1 = 0;
    x->x_maxdel = f1;
    if(!x->x_ms)
        x->x_maxdel /= x->x_sr_khz;
    fbdelay_sz(x);
}

static void fbdelay_gain(t_fbdelay *x, t_floatarg f1){
    x->x_gain = f1 != 0;
}

static void *fbdelay_new(t_symbol *s, int argc, t_atom *argv){
    t_fbdelay *x = (t_fbdelay *)pd_new(fbdelay_class);
    t_symbol *cursym = s;
    x->x_sr_khz = sys_getsr() * 0.001;
    x->x_alloc = 0;
    x->x_nchans = 1;
    x->x_sz = FBD_STACK;
    x->x_fbstack = (double *)malloc(sizeof(double) * FBD_STACK);
    x->x_ybuf = x->x_fbstack;
    x->x_wp = (unsigned int *)malloc(sizeof(unsigned int));
    fbdelay_clear(x);
    float del_time = 0;
    float delsize = 1000;
    float fb = 0;
    x->x_freeze = 0;
    x->x_gain = 0;
    x->x_ms = 1;

    int argnum = 0;
    while(argc > 0){
        if(argv->a_type == A_SYMBOL && !argnum){
            cursym = atom_getsymbolarg(0, argc, argv);
            if(cursym == gensym("-size")){
                if(argc >= 2 && (argv+1)->a_type == A_FLOAT){
                    t_float curfloat = atom_getfloatarg(1, argc, argv);
                    delsize = curfloat < 0 ? 0 : curfloat;
                    argc-=2, argv+=2;
                }
                else
                    goto errstate;
            }
            else if(cursym == gensym("-samps")){
                x->x_ms = 0;
                argc--, argv++;
            }
            else if(cursym == gensym("-gain")){
                x->x_gain = 1;
                argc--, argv++;
            }
            else
                goto errstate;
        }
        else if(argv->a_type == A_FLOAT){
            t_float argval = atom_getfloatarg(0, argc, argv);
            switch(argnum){
                case 0:
                    del_time = (argval < 0 ? 0 : argval);
                    if(del_time > 0)
                        delsize = del_time;
                    break;
                case 1:
                    fb = argval;
                    break;
                case 2:
                    x->x_gain = argval != 0;
                    break;
                default:
                    break;
            }
            argc--, argv++;
            argnum++;
        }
        else
            goto errstate;
    }

    x->x_maxdel = delsize;
    if(!x->x_ms)
        x->x_maxdel /= x->x_sr_khz;
    fbdelay_sz(x);

    x->x_dellet = inlet_new((t_object *)x, (t_pd *)x,
        &s_signal, &s_signal);
    pd_float((t_pd *)x->x_dellet, del_time);
    x->x_alet = inlet_new((t_object *)x, (t_pd *)x,
        &s_signal, &s_signal);
    pd_float((t_pd *)x->x_alet, fb);
    x->x_outlet = outlet_new((t_object *)x, &s_signal);
    return(x);

errstate:
    pd_error(x, "[fbdelay~]: improper args");
    return(NULL);
}

static void *fbdelay_free(t_fbdelay *x){
    if(x->x_alloc)
        free(x->x_ybuf);
    free(x->x_fbstack);
    free(x->x_wp);
    inlet_free(x->x_dellet);
    inlet_free(x->x_alet);
    outlet_free(x->x_outlet);
    return(void *)x;
}

void fbdelay_tilde_setup(void){
    fbdelay_class = class_new(gensym("fbdelay~"),
        (t_newmethod)fbdelay_new, (t_method)fbdelay_free,
        sizeof(t_fbdelay), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_addmethod(fbdelay_class, nullfn, gensym("signal"), 0);
    class_addmethod(fbdelay_class, (t_method)fbdelay_dsp,
        gensym("dsp"), A_CANT, 0);
    class_addmethod(fbdelay_class, (t_method)fbdelay_clear,
        gensym("clear"), 0);
    class_addmethod(fbdelay_class, (t_method)fbdelay_size,
        gensym("size"), A_FLOAT, 0);
    class_addmethod(fbdelay_class, (t_method)fbdelay_gain,
        gensym("gain"), A_FLOAT, 0);
    class_addmethod(fbdelay_class, (t_method)fbdelay_freeze,
        gensym("freeze"), A_FLOAT, 0);
}