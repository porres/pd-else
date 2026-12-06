// porres 2020

#include <m_pd.h>
#include "magic.h"
#include "buffer.h"

typedef struct _tabplayer{
    t_object    x_obj;
    t_buffer   *x_buffer;
    t_glist    *x_glist;
    t_symbol   *x_bindname;
    int         x_hasfeeders;       // if there's a signal coming in the main inlet
    int         x_interp;
    int         x_trig_mode;
    float       x_lastin;
    float       x_sr_khz;           // pd's sample rate
    float       x_array_sr_khz;     // array's sample rate
    float       x_range_start;
    float       x_range_end;
    double      x_sr_ratio;         // sample rate ratio (array/pd)
    float       x_stms;             // start position in ms
    float       x_endms;            // end pos in ms
    unsigned long long x_npts;      // array size in samples
    unsigned long long x_start;     // start position in samp
    unsigned long long x_end;       // end pos in samp
    unsigned long long x_rangesamp; // length of loop in samples
    unsigned long long x_fadesamp;  // length of fade in samples
    int         x_isneg;
    int         x_first;
    float       x_fadems;           // fade time (fade-in starts at stms, fade-out at endms in xfade mode)
    double      x_rate;             // rate of playback
    double      x_phase;
    double      x_fade_point;
    int         x_xfade;            // flag to set to xfade mode
    int         x_fading_in;        // flag to see if we're fading
    int         x_fading_out;       // flag to see if we're fading
    int         x_position;         // phase/play position
    int         x_loop;             // if loop or not
    int         x_playing;          // if playing
    int         x_playnew;          // if started playing this particular block
    int         x_n_ch;
    int         x_mc;               // multichannel mode (-mc flag)
    int         x_ch_explicit;      // channel count given explicitly with -mc <float>
    t_symbol   *x_arrname;          // current array name (needed to rebuild the buffer)
    t_symbol   *x_errsym;           // last missing array reported (so we only report it once)
    t_clock    *x_clock;            // delays the missing array error (arrays may be mid-replacement)
    t_float    *x_ivec;             // input vector
    t_float   **x_ovecs;            // output vectors
    t_outlet   *x_donelet;
}t_play;

static t_class *tabplayer_class;

static void tabplayer_fade_check(t_play *x, t_floatarg f){
    x->x_fadesamp  = (unsigned long long)(f * x->x_array_sr_khz);
    if(x->x_fadesamp > (x->x_rangesamp / 2))
        x->x_fadesamp = (x->x_rangesamp / 2);
}

static void tabplayer_fade(t_play *x, t_floatarg f){
    x->x_fadems = f < 0 ? 0 : f;
    tabplayer_fade_check(x, x->x_fadems);
}

static void tabplayer_xfade(t_play *x, t_floatarg f){
    x->x_xfade = f != 0;
}

static void tabplayer_range_check(t_play *x){
    if(x->x_start > x->x_end){
        unsigned long long temp = x->x_start;
        x->x_start = x->x_end;
        x->x_end = temp;
    }
    x->x_rangesamp = x->x_end - x->x_start;
    tabplayer_fade_check(x, x->x_fadems);
}

static void tabplayer_range(t_play *x, t_floatarg f1, t_floatarg f2){
    x->x_range_start = f1 < 0 ? 0 : f1 > 1 ? 1 : f1;
    x->x_range_end = f2 < 0 ? 0 : f2 > 1 ? 1 : f2;
    x->x_start = (unsigned long long)(x->x_range_start * x->x_npts);
    x->x_end = (unsigned long long)(x->x_range_end * x->x_npts);
    tabplayer_range_check(x);
}

static unsigned long long tabplayer_ms2samp(t_play *x, t_floatarg f){
    unsigned long long samp = (unsigned long long)(f * x->x_array_sr_khz);
    if(samp > x->x_npts)
        samp = x->x_npts;
    else if(samp < 0)
        samp = 0;
    return(samp);
}

static void tabplayer_start(t_play *x, t_floatarg f){
    x->x_start = tabplayer_ms2samp(x, f);
    tabplayer_range_check(x);
}

static void tabplayer_end(t_play *x, t_floatarg f){
    x->x_end = tabplayer_ms2samp(x, f);
    tabplayer_range_check(x);
}

static void tabplayer_reset(t_play *x){
    x->x_start = 0;
    x->x_end = x->x_rangesamp = x->x_npts;
    tabplayer_fade_check(x, x->x_fadems);
}

static void tabplayer_speed(t_play *x, t_floatarg f){
    x->x_rate = f / 100;
    x->x_isneg = x->x_rate < 0;
}

static void tabplayer_arraysr(t_play *x, t_floatarg f){
    float srkhz = f * 0.001;
    if(x->x_array_sr_khz == srkhz)
        return;
    x->x_array_sr_khz = srkhz;
    if(x->x_array_sr_khz < 8)
        x->x_array_sr_khz = 8;
    x->x_sr_ratio = x->x_array_sr_khz/x->x_sr_khz;
    x->x_start = tabplayer_ms2samp(x, x->x_start);
    x->x_end = tabplayer_ms2samp(x, x->x_end);
    tabplayer_range_check(x);
    tabplayer_fade_check(x, x->x_fadems);
}

// reads "<arrayname>-vch" value
static int tabplayer_getch(t_symbol *arrname, int *nch){
//    post("getch");
    char buf[MAXPDSTRING];
    t_float f;
    snprintf(buf, MAXPDSTRING-1, "%s-vch", arrname->s_name);
    buf[MAXPDSTRING-1] = 0;
    if(value_getfloat(gensym(buf), &f))
        return(1);
    *nch = (int)f < 1 ? 1 : (int)f > BUFFER_MAXCHANS ? BUFFER_MAXCHANS : (int)f;
    return(0);
}

static void tabplayer_arraych(t_play *x, t_floatarg f){
    if(x->x_mc){
        int nch = f < 1 ? 1 : (int)f;
        if(nch > BUFFER_MAXCHANS)
            nch = BUFFER_MAXCHANS;
        if(nch != x->x_n_ch){
            x->x_n_ch = nch;
            canvas_update_dsp();
        }
    }
}

// a buffer's channel count (and so its array naming: "name" vs "0-name", "1-name"...)
// is fixed at buffer_init, so when it changes the buffer has to be rebuilt
static void tabplayer_rebuffer(t_play *x, int nch){
    buffer_free(x->x_buffer);
    x->x_buffer = buffer_init((t_class *)x, x->x_arrname, nch, 0);
}

static void tabplayer_set(t_play *x, t_symbol *s){
    int bch;
    x->x_arrname = s;
    if(x->x_mc && !x->x_ch_explicit && !tabplayer_getch(s, &bch) && bch != x->x_buffer->c_numchans)
        tabplayer_rebuffer(x, bch); // channel count changed, rebuild buffer with new naming
    else
        buffer_setarray(x->x_buffer, s);
    x->x_npts = x->x_buffer->c_npts;
    tabplayer_range(x, x->x_range_start, x->x_range_end);
    char buf[MAXPDSTRING];
    snprintf(buf, MAXPDSTRING-1, "%s-msg", s->s_name);
    buf[MAXPDSTRING-1] = 0;
    if(x->x_bindname)
        pd_unbind((t_pd *)x, x->x_bindname);
    pd_bind(&x->x_obj.ob_pd, x->x_bindname = gensym(buf));
    snprintf(buf, MAXPDSTRING-1, "%s-vsr", s->s_name);
    buf[MAXPDSTRING-1] = 0;
    t_float sr;
    if(!value_getfloat(gensym(buf), &sr))
        tabplayer_arraysr(x, sr);
    if(x->x_mc && !x->x_ch_explicit){ // re-check <arrayname>-ch binding
        int nch;
        if(!tabplayer_getch(s, &nch) && nch != x->x_n_ch){
            if(nch != x->x_n_ch){
                x->x_n_ch = nch;
                canvas_update_dsp();
            }
        }
    }
}

static void tabplayer_pos(t_play *x, t_floatarg f){
    x->x_position = 1;
    double position = f < 0 ? 0 : f > 1 ? 1 : (double)f;
    x->x_phase = position * x->x_rangesamp + x->x_start;
    x->x_playing = x->x_playnew = 1; // start playing
}

static void tabplayer_bang(t_play *x){
    x->x_position = 0;
    x->x_playing = x->x_playnew = 1; // start playing
}

static void tabplayer_play(t_play *x, t_symbol *s, int ac, t_atom *av){
    s = NULL;
    float stms = 0, endms = 0;
    x->x_rate = 1;
    x->x_isneg = 0;
    int argnum = 0;
    while(ac){
        if(av->a_type == A_FLOAT){
            switch(argnum){
                case 0:
                    stms = atom_getfloatarg(0, ac, av);
                    break;
                case 1:
                    endms = atom_getfloatarg(0, ac, av);
                    break;
                case 2:
                    x->x_rate = (double)atom_getfloatarg(0, ac, av) * 0.01;
                    x->x_isneg = (int)(x->x_rate < 0);
                    break;
                default:
                    break;
            };
            argnum++;
        };
        ac--, av++;
    };
    x->x_start = tabplayer_ms2samp(x, stms);
    x->x_end = endms == 0 ? x->x_npts : tabplayer_ms2samp(x, endms);
    tabplayer_range_check(x);
    tabplayer_bang(x);
}

static void tabplayer_spline(t_play *x){
    x->x_interp = 0;
}

static void tabplayer_lagrange(t_play *x){
    x->x_interp = 1;
}

static void tabplayer_stop(t_play *x){
    if(x->x_playing){
        x->x_playing = x->x_playnew = 0;
        outlet_bang(x->x_donelet);
    };
}

static void tabplayer_float(t_play *x, t_floatarg f){
    f > 0 ? tabplayer_bang(x) : tabplayer_stop(x);
}

static void tabplayer_pause(t_play *x){
    x->x_playing = 0;
}

static void tabplayer_resume(t_play *x){
    x->x_playing = 1;
}

static void tabplayer_loop(t_play *x, t_floatarg f){
    x->x_loop = f > 0 ? 1 : 0;
}

static void tabplayer_trigger(t_play *x, t_floatarg f){
    x->x_trig_mode = f > 0 ? 1 : 0;
}

static double tabplayer_fade_gain(t_play *x, double phase){
    double fadegain = 1;
    x->x_fading_in = x->x_fading_out = 0;
    if(x->x_isneg){
        if(phase < (x->x_start + x->x_fadesamp)){ // fade in
            x->x_fade_point = (phase - x->x_start) / x->x_fadesamp;
            fadegain = sin(x->x_fade_point * HALF_PI);
            x->x_fading_in = 1;
        }
        else if(phase > (x->x_end - x->x_fadesamp)){ // fade out
            if(x->x_xfade && !x->x_first)
                return(1);
            else{
                x->x_fade_point = (phase - (x->x_end - x->x_fadesamp)) / x->x_fadesamp;
                fadegain = cos(x->x_fade_point * HALF_PI);
                x->x_fading_out = 1;
            }
        }
    }
    else{
        if(phase < (x->x_start + x->x_fadesamp)){ // fade in
            if(x->x_xfade && !x->x_first)
                return(1);
            else{
                x->x_fade_point = (phase - x->x_start) / x->x_fadesamp;
                fadegain = sin(x->x_fade_point * HALF_PI);
                x->x_fading_in = 1;
            }
        }
        else if(phase > (x->x_end - x->x_fadesamp)){ // fade out
            x->x_fade_point = (phase - (x->x_end - x->x_fadesamp)) / x->x_fadesamp;
            fadegain = cos(x->x_fade_point * HALF_PI);
            x->x_fading_out = 1;
        }
    }
    return(fadegain);
}

static double tabplayer_interp(t_play *x, int ch, double phase){
    double out = 0.;
    if(x->x_mc && ch >= x->x_buffer->c_numchans) // -ch binding > channels in buffer
        return(out);
    t_word **vectable = x->x_buffer->c_vectors; // ??
    t_word *vp = vectable[ch]; // ??
    if(vp && x->x_npts > 3){ // the interpolation reads 4 points
        float f;
        int maxindex = x->x_npts - 3;
        if(phase < 0 || phase > maxindex)
            phase = 0;  // CHECKED: a value 0, not ndx 0 (???)
        int ndx = (int)phase;
        if(ndx < 1){
            ndx = 1;
            f = 0;
        }
        else if(ndx > maxindex){
            ndx = maxindex;
            f = 1;
        }
        else
            f = phase - ndx;
        vp += ndx;
        double a = vp[-1].w_float;
        double b = vp[0].w_float;
        double c = vp[1].w_float;
        double d = vp[2].w_float;
        if(x->x_interp)
            out = interp_lagrange(f, a, b, c, d);
        else
            out = interp_spline(f, a, b, c, d);
    }
    return(out);
}

static t_int *tabplayer_perform(t_int *w){
    t_play *x = (t_play *)(w[1]);
    t_buffer *buffer = x->x_buffer;
    int n = (int)(w[2]);
    int ch, i;
    t_float *xin = x->x_ivec;
    float last_sig_input = x->x_lastin;
    if(buffer->c_playable){
        if(x->x_hasfeeders){ // signal input present
            for(i = 0; i < n; i++){
                float sig_input = *xin++;
                for(ch = 0; ch < x->x_n_ch; ch++){
                    t_float *output = *(x->x_ovecs+ch);
                    if(sig_input != 0 && last_sig_input == 0){ // bang
                        x->x_position = 0;
                        x->x_playing = x->x_playnew = 1; // start playing
                    }
                    else if(!x->x_trig_mode && sig_input == 0 && last_sig_input != 0){
                        if(x->x_playing){
                            x->x_playing = x->x_playnew = 0;
                            outlet_bang(x->x_donelet);
                        };
                    }
                    if(!x->x_playing) // not playing, out zeros
                        output[i] = 0;
                    else{ // PLAYING
                        if(x->x_playnew){
                            if(!x->x_position)
                                x->x_phase = x->x_isneg ? (double)x->x_end : (double)x->x_start;
                            else
                                x->x_position = 0;
                            x->x_playnew = 0;
                                x->x_first = 1;
                        };
                        double phase = x->x_phase;
                        if(x->x_isneg){ // bounds checking backwards
                            if(phase < x->x_start){
                                if(x->x_loop){
                                    double dif = (double)x->x_start - phase;
                                    phase = (double)(x->x_end) - dif;
                                    x->x_first = 0;
                                    outlet_bang(x->x_donelet);
                                }
                                else{ // done playing
                                    if(x->x_playing)
                                        outlet_bang(x->x_donelet);
                                    x->x_playing = 0;
                                };
                            }
                        }
                        else{ // bounds checking forwards
                            if(phase > x->x_end){
                                if(x->x_loop){
                                    phase = (double)x->x_start + phase - (double)x->x_end;
                                    x->x_first = 0;
                                    outlet_bang(x->x_donelet);
                                }
                                else{ //we're done
                                    if(x->x_playing)
                                        outlet_bang(x->x_donelet);
                                    x->x_playing = 0;
                                };
                            }
                        };
                        output[i] = tabplayer_interp(x, ch, phase);
                        if(x->x_fadesamp > 0){
                            output[i] *= tabplayer_fade_gain(x, phase);
                            if(x->x_xfade && x->x_loop){
                                if(x->x_isneg){
                                    if(x->x_fading_in){
                                        double xphase = phase - (double)(x->x_start) + (double)(x->x_end);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * cos(x->x_fade_point * HALF_PI));
                                    }
                                }
                                else{
                                    if(x->x_fading_out){
                                        double xphase = phase - (double)(x->x_end - x->x_fadesamp) + (double)(x->x_start - x->x_fadesamp);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * sin(x->x_fade_point * HALF_PI));
                                    }
                                }
                            }
                        }
                        x->x_phase = phase + x->x_sr_ratio*x->x_rate; // increment phase
                    }
                };
                last_sig_input = sig_input;
            };
        }
        else{ // no signal input present, auto playback mode
            last_sig_input = 0;
            if(!x->x_playing) // not playing, out zeros
                goto nullstate;
            else{ // PLAYING
                if(x->x_playnew){
                    if(!x->x_position)
                        x->x_phase = x->x_isneg ? (double)x->x_end : (double)x->x_start;
                    else
                        x->x_position = 0;
                    x->x_playnew = 0;
                    x->x_first = 1;
                };
                for(i = 0; i < n; i++){
                    double phase = x->x_phase;
                    if(x->x_isneg){ // bounds checking backwards
                        if(phase < x->x_start){
                            if(x->x_loop){
                                double dif = (double)x->x_start - phase;
                                phase = (double)(x->x_end) - dif;
                                x->x_first = 0;
                                outlet_bang(x->x_donelet);
                            }
                            else{ // done playing
                                if(x->x_playing)
                                    outlet_bang(x->x_donelet);
                                x->x_playing = 0;
                            };
                        }
                    }
                    else{ // bounds checking forwards
                        if(phase > x->x_end){
                            if(x->x_loop){
                                phase = (double)x->x_start + phase - (double)x->x_end;
                                x->x_first = 0;
                                outlet_bang(x->x_donelet);
                            }
                            else{ //we're done
                                if(x->x_playing)
                                    outlet_bang(x->x_donelet);
                                x->x_playing = 0;
                            };
                        }
                    };
                    for(ch = 0; ch < x->x_n_ch; ch++){ // get output
                        t_float *output = *(x->x_ovecs+ch);
                        output[i] = tabplayer_interp(x, ch, phase);
                        if(x->x_fadesamp > 0){
                            output[i] *= tabplayer_fade_gain(x, phase);
                            if(x->x_xfade && x->x_loop){
                                if(x->x_isneg){
                                    if(x->x_fading_in){
                                        double xphase = phase - (double)(x->x_start) + (double)(x->x_end);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * cos(x->x_fade_point * HALF_PI));
                                    }
                                }
                                else{
                                    if(x->x_fading_out){
                                        double xphase = phase - (double)(x->x_end - x->x_fadesamp) + (double)(x->x_start - x->x_fadesamp);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * sin(x->x_fade_point * HALF_PI));
                                    }
                                }
                            }
                        }
                    };
                    x->x_phase = phase + x->x_sr_ratio*x->x_rate; // increment phase
                };
            }
        };
    }
    else{
        nullstate:
            for(ch = 0; ch < x->x_n_ch; ch++){
                t_float *output = *(x->x_ovecs+ch);
                int nblock = n;
                while(nblock--)
                    *output++ = 0;
            };
    };
    x->x_lastin = last_sig_input;
    return(w+3);
}

static t_int *tabplayer_perform_mc(t_int *w){
    t_play *x = (t_play *)(w[1]);
    t_buffer *buffer = x->x_buffer;
    t_float *out = (t_float *)(w[2]); // contiguous mc output, channel stride n
    int n = (int)(w[3]);
    int nch = (int)(w[4]);
    int ch, i;
    t_float *xin = x->x_ivec;
    float last_sig_input = x->x_lastin;
    if(buffer->c_playable){
        if(x->x_hasfeeders){ // signal input present
            for(i = 0; i < n; i++){
                float sig_input = *xin++;
                for(ch = 0; ch < nch; ch++){
                    t_float *output = out + ch * n;
                    if(sig_input != 0 && last_sig_input == 0){ // bang
                        x->x_position = 0;
                        x->x_playing = x->x_playnew = 1; // start playing
                    }
                    else if(!x->x_trig_mode && sig_input == 0 && last_sig_input != 0){
                        if(x->x_playing){
                            x->x_playing = x->x_playnew = 0;
                            outlet_bang(x->x_donelet);
                        };
                    }
                    if(!x->x_playing) // not playing, out zeros
                        output[i] = 0;
                    else{ // PLAYING
                        if(x->x_playnew){
                            if(!x->x_position)
                                x->x_phase = x->x_isneg ? (double)x->x_end : (double)x->x_start;
                            else
                                x->x_position = 0;
                            x->x_playnew = 0;
                                x->x_first = 1;
                        };
                        double phase = x->x_phase;
                        if(x->x_isneg){ // bounds checking backwards
                            if(phase < x->x_start){
                                if(x->x_loop){
                                    double dif = (double)x->x_start - phase;
                                    phase = (double)(x->x_end) - dif;
                                    x->x_first = 0;
                                    outlet_bang(x->x_donelet);
                                }
                                else{ // done playing
                                    if(x->x_playing)
                                        outlet_bang(x->x_donelet);
                                    x->x_playing = 0;
                                };
                            }
                        }
                        else{ // bounds checking forwards
                            if(phase > x->x_end){
                                if(x->x_loop){
                                    phase = (double)x->x_start + phase - (double)x->x_end;
                                    x->x_first = 0;
                                    outlet_bang(x->x_donelet);
                                }
                                else{ //we're done
                                    if(x->x_playing)
                                        outlet_bang(x->x_donelet);
                                    x->x_playing = 0;
                                };
                            }
                        };
                        output[i] = tabplayer_interp(x, ch, phase);
                        if(x->x_fadesamp > 0){
                            output[i] *= tabplayer_fade_gain(x, phase);
                            if(x->x_xfade && x->x_loop){
                                if(x->x_isneg){
                                    if(x->x_fading_in){
                                        double xphase = phase - (double)(x->x_start) + (double)(x->x_end);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * cos(x->x_fade_point * HALF_PI));
                                    }
                                }
                                else{
                                    if(x->x_fading_out){
                                        double xphase = phase - (double)(x->x_end - x->x_fadesamp) + (double)(x->x_start - x->x_fadesamp);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * sin(x->x_fade_point * HALF_PI));
                                    }
                                }
                            }
                        }
                        x->x_phase = phase + x->x_sr_ratio*x->x_rate; // increment phase
                    }
                };
                last_sig_input = sig_input;
            };
        }
        else{ // no signal input present, auto playback mode
            last_sig_input = 0;
            if(!x->x_playing) // not playing, out zeros
                goto nullstate;
            else{ // PLAYING
                if(x->x_playnew){
                    if(!x->x_position)
                        x->x_phase = x->x_isneg ? (double)x->x_end : (double)x->x_start;
                    else
                        x->x_position = 0;
                    x->x_playnew = 0;
                    x->x_first = 1;
                };
                for(i = 0; i < n; i++){
                    double phase = x->x_phase;
                    if(x->x_isneg){ // bounds checking backwards
                        if(phase < x->x_start){
                            if(x->x_loop){
                                double dif = (double)x->x_start - phase;
                                phase = (double)(x->x_end) - dif;
                                x->x_first = 0;
                                outlet_bang(x->x_donelet);
                            }
                            else{ // done playing
                                if(x->x_playing)
                                    outlet_bang(x->x_donelet);
                                x->x_playing = 0;
                            };
                        }
                    }
                    else{ // bounds checking forwards
                        if(phase > x->x_end){
                            if(x->x_loop){
                                phase = (double)x->x_start + phase - (double)x->x_end;
                                x->x_first = 0;
                                outlet_bang(x->x_donelet);
                            }
                            else{ //we're done
                                if(x->x_playing)
                                    outlet_bang(x->x_donelet);
                                x->x_playing = 0;
                            };
                        }
                    };
                    for(ch = 0; ch < nch; ch++){ // get output
                        t_float *output = out + ch * n;
                        output[i] = tabplayer_interp(x, ch, phase);
                        if(x->x_fadesamp > 0){
                            output[i] *= tabplayer_fade_gain(x, phase);
                            if(x->x_xfade && x->x_loop){
                                if(x->x_isneg){
                                    if(x->x_fading_in){
                                        double xphase = phase - (double)(x->x_start) + (double)(x->x_end);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * cos(x->x_fade_point * HALF_PI));
                                    }
                                }
                                else{
                                    if(x->x_fading_out){
                                        double xphase = phase - (double)(x->x_end - x->x_fadesamp) + (double)(x->x_start - x->x_fadesamp);
                                        output[i] += (tabplayer_interp(x, ch, xphase) * sin(x->x_fade_point * HALF_PI));
                                    }
                                }
                            }
                        }
                    };
                    x->x_phase = phase + x->x_sr_ratio*x->x_rate; // increment phase
                };
            }
        };
    }
    else{
        nullstate:
            for(ch = 0; ch < nch; ch++){
                t_float *output = out + ch * n;
                int nblock = n;
                while(nblock--)
                    *output++ = 0;
            };
    };
    x->x_lastin = last_sig_input;
    return(w+5);
}

// checks if the buffer's array exists, like buffer_validate does: mono looks for "name" (or "0-name"),
// multichannel looks for "0-name" (other channels can be missing). Only complains if asked to (once per name)
static int tabplayer_arrays_ok(t_play *x, int complain){
    if(!x->x_arrname || x->x_arrname == &s_)
        return(1);
    char buf[MAXPDSTRING];
    snprintf(buf, MAXPDSTRING-1, "0-%s", x->x_arrname->s_name);
    buf[MAXPDSTRING-1] = 0;
    t_symbol *ch0 = gensym(buf);
    int mono = x->x_buffer->c_numchans <= 1;
    if(pd_findbyclass(ch0, garray_class) || (mono && pd_findbyclass(x->x_arrname, garray_class))){
        x->x_errsym = NULL;
        return(1);
    }
    if(complain && x->x_errsym != ch0){
        x->x_errsym = ch0;
        if(mono)
            pd_error(x, "[tabplayer~]: no such array '%s' (or '%s')", x->x_arrname->s_name, buf);
        else
            pd_error(x, "[tabplayer~]: no such array '%s'", buf);
    }
    return(0);
}

// arrays still missing after the delay: now it's a real problem
static void tabplayer_missing_tick(t_play *x){
    tabplayer_arrays_ok(x, 1);
}

static void tabplayer_dsp(t_play *x, t_signal **sp){
    if(x->x_mc && x->x_buffer->c_numchans != x->x_n_ch){ // channel count changed
        tabplayer_rebuffer(x, x->x_n_ch);
        if(x->x_buffer->c_numchans < x->x_n_ch)
            x->x_n_ch = x->x_buffer->c_numchans;
    }
    if(tabplayer_arrays_ok(x, 0)){
//        buffer_checkdsp(x->x_buffer);
        buffer_validate(x->x_buffer, 0);
        buffer_playcheck(x->x_buffer);
    }
    else{ // array missing (maybe just being replaced): don't let perform touch stale vectors
        x->x_buffer->c_playable = 0;
        clock_delay(x->x_clock, 100); // complain later if it's still missing
    }
    unsigned long long npts = x->x_buffer->c_npts;
    x->x_hasfeeders = else_magic_inlet_connection((t_object *)x, x->x_glist, 0, &s_signal);
    t_float pdksr = sp[0]->s_sr * 0.001;
    if(x->x_sr_khz != pdksr)
        x->x_sr_ratio = (double)(x->x_array_sr_khz/(x->x_sr_khz = pdksr));
    if(npts != x->x_npts){
        x->x_npts = npts;
        tabplayer_reset(x); // recalculate sample equivalents
    };
    t_signal **sigp = sp;
    x->x_ivec = (*sigp++)->s_vec;
    if(x->x_mc){
        signal_setmultiout(&sp[1], x->x_n_ch);
        dsp_add(tabplayer_perform_mc, 4, x, sp[1]->s_vec, sp[0]->s_n, x->x_n_ch);
    }
    else{
        for(int i = 0; i < x->x_n_ch; i++){ //input vectors first
            signal_setmultiout(sigp, 1); // CLASS_MULTICHANNEL: outs must be allocated, even mono
            *(x->x_ovecs+i) = (*sigp++)->s_vec;
        }
        dsp_add(tabplayer_perform, 2, x, sp[0]->s_n);
    }
}

static void *tabplayer_free(t_play *x){
    if(x->x_bindname)
        pd_unbind((t_pd *)x, x->x_bindname);
    clock_free(x->x_clock);
    buffer_free(x->x_buffer);
    if(!x->x_mc)
        freebytes(x->x_ovecs, x->x_n_ch * sizeof(*x->x_ovecs));
    outlet_free(x->x_donelet);
    return(void *)x;
}

static void *tabplayer_new(t_symbol * s, int ac, t_atom *av){
    t_play *x = (t_play *)pd_new(tabplayer_class);
    t_symbol *arrname = x->x_bindname = NULL;
    t_float channels = 1;
    t_float fade = 0;
    x->x_interp = 0;
    t_float range_start = 0;
    t_float range_end = 1;
    x->x_xfade = 0;
    x->x_lastin = 0;
    float sr = (float)sys_getsr();
    x->x_sr_khz = sr * 0.001;
    x->x_array_sr_khz = 0;
    x->x_loop = 0;
    x->x_rate = 1.f;
    x->x_trig_mode = 0;
    x->x_mc = 0;
    x->x_ch_explicit = 0;
    x->x_ovecs = NULL;
    int nameset = 0;
    int argn = 0;
    while(ac){
        if(av->a_type == A_SYMBOL){ // if name not passed so far, count arg as array name
            s = atom_getsymbolarg(0, ac, av);
            if(s == gensym("-loop") && !argn){
                x->x_loop = 1;
                ac--, av++;
            }
            else if(s == gensym("-xfade") && !argn){
                x->x_xfade = 1;
                ac--, av++;
            }
            else if(s == gensym("-tr") && !argn){
                x->x_trig_mode = 1;
                ac--, av++;
            }
            else if(s == gensym("-fade") && ac >= 2  && !argn){
                fade = atom_getfloatarg(1, ac, av);
                ac-=2, av+=2;
            }
            else if(s == gensym("-sr") && ac >= 2 && !argn){
                sr = atom_getfloatarg(1, ac, av);
                ac-=2, av+=2;
            }
            else if(s == gensym("-speed") && ac >= 2 && !argn){
                x->x_rate = (double)atom_getfloatarg(1, ac, av) * 0.01;
                ac-=2, av+=2;
            }
            else if(s == gensym("-range") && ac >= 3 && !argn){
                range_start = atom_getfloatarg(1, ac, av);
                range_end = atom_getfloatarg(2, ac, av);
                ac-=3, av+=3;
            }
            else if(s == gensym("-lagrange") && !argn){
                x->x_interp = 1;
                ac--, av++;
            }
            else if(s == gensym("-mc") && !argn){
                x->x_mc = 1;
                    ac--, av++;
            }
            else if(!nameset){
                arrname = s;
                ac--, av++;
                nameset = 1;
                argn = 1;
            }
            else
                goto errstate;
        }
        else{ // float
            channels = atom_getfloatarg(0, ac, av);
            if(x->x_mc)
                x->x_ch_explicit = 1;
            argn = 1;
            ac--, av++;
        }
    };
    x->x_isneg = (int)(x->x_rate < 0);
    // one auxiliary signal:  position input
    int chn_n = (int)channels > BUFFER_MAXCHANS ? BUFFER_MAXCHANS : (int)channels;
    if(x->x_mc){ // explicit -mc <float> > <arrayname>-ch > buffer's channels
        if(!x->x_ch_explicit && arrname){
//            post("mc no ch in new");
            tabplayer_getch(arrname, &chn_n); // leaves chn_n alone if no binding
        }
        if(chn_n < 1)
            chn_n = 1;
//        post("chn_n = %d", chn_n);
    }
    x->x_glist = canvas_getcurrent();
    x->x_hasfeeders = 0;
    x->x_arrname = arrname;
    x->x_errsym = NULL;
    x->x_clock = clock_new(x, (t_method)tabplayer_missing_tick);
    x->x_buffer = buffer_init((t_class *)x, arrname, chn_n, 0);
    if(x->x_buffer){
        int ch = x->x_buffer->c_numchans;
        x->x_npts = x->x_buffer->c_npts;
        if(ch > BUFFER_MAXCHANS)
            ch = BUFFER_MAXCHANS;
        x->x_n_ch = ch;
//        post("if(x->x_buffer) x->x_n_ch = %d", x->x_n_ch);
        if(x->x_mc) // one multichannel outlet, no x_ovecs
            outlet_new((t_object *)x, &s_signal);
        else{
            x->x_ovecs = getbytes(x->x_n_ch * sizeof(*x->x_ovecs));
            while(ch--)
                outlet_new((t_object *)x, &s_signal);
        }
        x->x_donelet = outlet_new(&x->x_obj, &s_bang);
        x->x_playing = 0;
        x->x_playnew = 0;
        tabplayer_range(x, range_start, range_end);
        tabplayer_fade(x, fade);
    }
    if(arrname){
        char buf[MAXPDSTRING];
        snprintf(buf, MAXPDSTRING-1, "%s-msg", arrname->s_name);
        buf[MAXPDSTRING-1] = 0;
        pd_bind(&x->x_obj.ob_pd, x->x_bindname = gensym(buf));
        snprintf(buf, MAXPDSTRING-1, "%s-vsr", s->s_name);
        buf[MAXPDSTRING-1] = 0;
        t_float vsr;
        if(!value_getfloat(gensym(buf), &vsr))
            sr = vsr;
    }
    tabplayer_arraysr(x, sr);
    return(x);
    errstate:
        pd_error(x, "[tabplayer~]: improper args");
        return(NULL);
}

void tabplayer_tilde_setup(void){
    tabplayer_class = class_new(gensym("tabplayer~"), (t_newmethod)tabplayer_new, (t_method)tabplayer_free,
        sizeof(t_play), CLASS_MULTICHANNEL, A_GIMME, 0);
    class_domainsignalin(tabplayer_class, -1);
    class_addbang(tabplayer_class, tabplayer_bang);
    class_addfloat(tabplayer_class, tabplayer_float);
    class_addmethod(tabplayer_class, (t_method)tabplayer_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_set, gensym("set"), A_SYMBOL, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_pos, gensym("pos"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_play, gensym("play"), A_GIMME, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_lagrange, gensym("lagrange"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_spline, gensym("spline"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_stop, gensym("stop"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_pause, gensym("pause"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_resume, gensym("resume"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_reset, gensym("reset"), 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_start, gensym("start"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_end, gensym("end"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_range, gensym("range"), A_FLOAT, A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_speed, gensym("speed"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_loop, gensym("loop"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_trigger, gensym("tr"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_fade, gensym("fade"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_xfade, gensym("xfade"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_arraysr, gensym("sr"), A_FLOAT, 0);
    class_addmethod(tabplayer_class, (t_method)tabplayer_arraych, gensym("ch"), A_FLOAT, 0);
}
