// tim schoen and porres 2024

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <pthread.h>
#include <m_pd.h>
#include <g_canvas.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>

#define FRAMES 4096

static t_class *sfload_class;

typedef struct _sfload{
    t_object        x_obj;
#ifdef PDINSTANCE
    t_pdinstance   *x_pdinstance;
#endif
    t_outlet       *x_info_outlet;
    AVCodecContext *x_stream_ctx;
    int            x_stream_idx;
    AVPacket       *x_pkt;
    AVFrame        *x_frm;
    AVFormatContext *x_ic;
    unsigned int    x_nchans;
    int             x_ch;
    t_sample       *x_all_out[64];
    t_word         *x_words[64];    // private until the scheduler installs them
    int             x_word_count;
    float           x_srkhz;
    t_canvas       *x_canvas;
    t_symbol       *x_arr_name;
    pthread_t       x_process_thread;
    int             x_thread_created;
    t_symbol       *x_pending;  // newest load or download sent during a threaded load
    t_atom         *x_pending_av;
    int             x_pending_ac;
    int             x_threaded;
    long            x_nsamps;   // number of samples in the file
    long            x_arr_size; // number of samples in the array
    long            x_onset;
    _Atomic int     x_result_ready;
    char            x_worker_error[MAXPDSTRING];
    t_clock        *x_result_clock;
    char            x_path[MAXPDSTRING];
    t_atom          x_sfinfo[4];
}t_sfload;

// Keep decoder diagnostics local until Pd's scheduler joins the worker.
static void sfload_store_error(t_sfload *x, const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(x->x_worker_error, sizeof(x->x_worker_error), fmt, ap);
    va_end(ap);
}

static int sfload_append(t_sfload *x, t_sample **in, unsigned int nch,
    size_t *length, size_t *capacity, size_t count){
    if(!count)
        return(1);
    const size_t byte_limit = SIZE_MAX / sizeof(t_sample);
    const size_t max_samples = byte_limit < LONG_MAX ? byte_limit : LONG_MAX;
    if(count > max_samples - *length){
        sfload_store_error(x, "[sfload]: decoded audio is too large");
        return(0);
    }
    size_t needed = *length + count;
    if(needed > *capacity){
        size_t next = needed <= max_samples / 2 ? needed * 2 : max_samples;
        for(unsigned int ch = 0; ch < nch; ch++){
            t_sample *out = realloc(x->x_all_out[ch], next * sizeof(*out));
            if(!out){
                sfload_store_error(x, "[sfload]: could not grow decoded audio buffer");
                return(0);
            }
            x->x_all_out[ch] = out;
        }
        *capacity = next;
    }
    for(unsigned int ch = 0; ch < nch; ch++)
        memcpy(x->x_all_out[ch] + *length, in[ch], count * sizeof(t_sample));
    *length = needed;
    return(1);
}

static void sfload_trim(t_sfload *x, unsigned int nch, size_t length){
    size_t bytes = (length ? length : 1) * sizeof(t_sample);
    for(unsigned int ch = 0; ch < nch; ch++){
        t_sample *out = realloc(x->x_all_out[ch], bytes);
        if(out)
            x->x_all_out[ch] = out;
    }
}

static int sfload_check_channels(t_sfload *x, AVChannelLayout *layout){
    int nch = layout->nb_channels;
    if(nch > 0 && nch <= 64 && x->x_ch < nch)
        return(1);
    sfload_store_error(x, "[sfload]: unsupported channel count (%d) or channel selection (%d)", nch, x->x_ch);
    av_channel_layout_uninit(layout);
    avcodec_free_context(&x->x_stream_ctx);
    avformat_close_input(&x->x_ic);
    return(0);
}

void* sfload_read_audio_threaded(void *arg){ // read audio into array
    t_sfload *x = (t_sfload*)arg;
#ifdef PDINSTANCE
    pd_setinstance(x->x_pdinstance);
#endif
    x->x_ic = avformat_alloc_context();
    x->x_ic->probesize = 128;
    x->x_ic->max_probe_packets = 1;
    if(avformat_open_input(&x->x_ic, x->x_path, NULL, NULL) != 0){
        sfload_store_error(x, "[sfload]: Could not open file '%s'", x->x_path);
        return(NULL);
    }
    if(avformat_find_stream_info(x->x_ic, NULL) < 0){
        sfload_store_error(x, "[sfload]: Could not find stream information");
        return(NULL);
    }
    int audio_stream_index = -1;
    for(unsigned int i = 0; i < x->x_ic->nb_streams; i++){
        if(x->x_ic->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO){
            audio_stream_index = i;
            break;
        }
    }
    if(audio_stream_index == -1){
        sfload_store_error(x, "[sfload]: Could not find any audio stream in the file");
        return(NULL);
    }
    x->x_stream_idx = audio_stream_index;
    AVCodecParameters *codec_parameters = x->x_ic->streams[audio_stream_index]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(codec_parameters->codec_id);
    if(!codec){
        sfload_store_error(x, "[sfload]: Codec not found");
        return(NULL);
    }
    x->x_stream_ctx = avcodec_alloc_context3(codec);
    if(!x->x_stream_ctx){
        sfload_store_error(x, "[sfload]: Could not allocate audio codec context");
        return(NULL);
    }
    if(avcodec_parameters_to_context(x->x_stream_ctx, codec_parameters) < 0){
        sfload_store_error(x, "[sfload]: Could not copy codec parameters to context");
        return(NULL);
    }
    if(avcodec_open2(x->x_stream_ctx, codec, NULL) < 0){
        sfload_store_error(x, "[sfload]: Could not open codec");
        return(NULL);
    }
    AVChannelLayout layout;
    if(x->x_stream_ctx->ch_layout.u.mask)
        av_channel_layout_from_mask(&layout, x->x_stream_ctx->ch_layout.u.mask);
    else
        av_channel_layout_default(&layout, x->x_stream_ctx->ch_layout.nb_channels);
    unsigned int nch = layout.nb_channels;
    if(!sfload_check_channels(x, &layout))
        return(NULL);

    SwrContext *swr = NULL;
    swr_alloc_set_opts2(&swr, &layout, AV_SAMPLE_FMT_FLTP, x->x_stream_ctx->sample_rate,
        &layout, x->x_stream_ctx->sample_fmt, x->x_stream_ctx->sample_rate, 0, NULL);
    if(!swr || swr_init(swr) < 0){
        sfload_store_error(x, "[sfload]: Could not initialize the resampling context");
        return(NULL);
    }
    t_sample *x_out[64] = {0};
    size_t output_index = 0, capacity = 0;
    int success = 0;
    for(unsigned int ch = 0; ch < nch; ch++){
        x_out[ch] = av_mallocz(FRAMES * sizeof(t_sample));
        if(!x_out[ch]){
            sfload_store_error(x, "[sfload]: could not allocate conversion buffer");
            goto done;
        }
    }
    int ret;
    while(av_read_frame(x->x_ic, x->x_pkt) >= 0){
        if(x->x_pkt->stream_index == x->x_stream_idx){
            ret = avcodec_send_packet(x->x_stream_ctx, x->x_pkt);
            if(ret < 0 && ret != AVERROR(EAGAIN)){
                av_packet_unref(x->x_pkt);
                continue;
            }
            while(1){
                ret = avcodec_receive_frame(x->x_stream_ctx, x->x_frm);
                if(ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    break;
                if(ret < 0){
                    sfload_store_error(x, "[sfload]: Error receiving frame");
                    break;
                }
                int samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES,
                    (const uint8_t **)x->x_frm->extended_data, x->x_frm->nb_samples);
                if(samples_converted < 0){
                    sfload_store_error(x, "[sfload]: Error converting samples");
                    av_frame_unref(x->x_frm);
                    continue;
                }
                if(!sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
                    goto done;
                av_frame_unref(x->x_frm);
            }
        }
        av_packet_unref(x->x_pkt);
    }
    // flush decoder
    avcodec_send_packet(x->x_stream_ctx, NULL);
    while(avcodec_receive_frame(x->x_stream_ctx, x->x_frm) == 0){
        int samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES,
            (const uint8_t **)x->x_frm->extended_data, x->x_frm->nb_samples);
        if(samples_converted > 0 &&
            !sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
            goto done;
        av_frame_unref(x->x_frm);
    }
    // flush resampler
    int samples_converted;
    while((samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES, NULL, 0)) > 0){
        if(!sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
            goto done;
    }
    sfload_trim(x, nch, output_index);
    SETFLOAT(x->x_sfinfo + 0, output_index);
    SETFLOAT(x->x_sfinfo + 1, x->x_stream_ctx->sample_rate);
    SETFLOAT(x->x_sfinfo + 2, nch);
    SETFLOAT(x->x_sfinfo + 3, av_get_bytes_per_sample(x->x_stream_ctx->sample_fmt) * 8);
    x->x_nchans = nch;
    x->x_nsamps = (long)output_index;
    success = 1;
done:
    if(!success){
        av_frame_unref(x->x_frm);
        av_packet_unref(x->x_pkt);
    }
    for(unsigned int ch = 0; ch < nch; ch++)
        av_free(x_out[ch]);
    av_channel_layout_uninit(&layout);
    avcodec_free_context(&x->x_stream_ctx);
    avformat_close_input(&x->x_ic);
    swr_free(&swr);
    return(success ? x : NULL);
}

static void sfload_free_words(t_sfload *x){
    for(int ch = 0; ch < 64; ch++)
        if(x->x_words[ch]){
            freebytes(x->x_words[ch], (x->x_word_count + 1) * sizeof(t_word));
            x->x_words[ch] = NULL;
        }
}

static int sfload_array_size(const t_sfload *x, long *start){
    double onset = x->x_onset * x->x_srkhz;
    *start = onset < x->x_nsamps ? (long)onset : x->x_nsamps;
    double n = x->x_arr_size > 0 ? (double)(x->x_arr_size * x->x_srkhz)
        : (double)(x->x_nsamps - *start);
    // Pd computes the byte count for array_resize with signed int arithmetic.
    if(n >= INT_MAX / sizeof(t_word))
        return(-1);
    return((int)n);
}

static t_word *sfload_copy_samples(t_sfload *x, int ch, int n, long start, t_word *words){
    long available = x->x_nsamps - start;
    int readsize = available < n ? (int)available : n;
    if(!words){
        words = getbytes((n + 1) * sizeof(*words));
        if(!words)
            return(NULL);
    }
    else if(readsize < n)
        memset(words + readsize, 0, (n - readsize) * sizeof(*words));
    for(int i = 0; i < readsize; i++)
        words[i].w_float = x->x_all_out[ch][start + i];
    return(words);
}

static void *sfload_worker(void *arg){
    t_sfload *x = arg;
    x->x_worker_error[0] = 0;
    int success = sfload_read_audio_threaded(x) != NULL;
    if(success){
        long start;
        int n = x->x_word_count = sfload_array_size(x, &start);
        // A negative size is reported by sfload_update_arrays on Pd's thread.
        for(int ch = 0; n > 0 && ch < (int)x->x_nchans; ch++){
            if(x->x_ch != -1 && ch != x->x_ch)
                continue;
            x->x_words[ch] = sfload_copy_samples(x, ch, n, start, NULL);
            if(!x->x_words[ch]){
                success = 0;
                break;
            }
        }
    }
    x->x_result_ready = success ? 1 : -1;
    return(NULL);
}

static int sfload_update_arrays(t_sfload* x, int threaded){
    long start = 0;
    int arraysize = threaded ? x->x_word_count : sfload_array_size(x, &start);
    if(arraysize < 0){
        pd_error(x, "[sfload]: destination array is too large");
        return(0);
    }
    for(int ch = 0; ch < (int)x->x_nchans; ch++){
        if(x->x_ch != -1 && ch != x->x_ch) // given channel doesn't match, skip
            continue;
        char channel_name[MAXPDSTRING];
        snprintf(channel_name, MAXPDSTRING, "%i-%s", ch, x->x_arr_name->s_name);
        t_garray* garray = (t_garray*)pd_findbyclass(gensym(channel_name), garray_class);
        if(!garray){
            if(x->x_ch == -1 && ch > 0) // only load 1st channel
                break;
            garray = (t_garray*)pd_findbyclass(x->x_arr_name, garray_class);
        }
        int oldsize;
        t_word *old;
        if(!garray || !garray_getfloatwords(garray, &oldsize, &old))
            continue;
        if(!arraysize)
            garray_resize_long(garray, 1);
        else if(!threaded && oldsize == arraysize)
            sfload_copy_samples(x, ch, arraysize, start, old);
        else{
            t_word *words = threaded ? x->x_words[ch] : sfload_copy_samples(x, ch, arraysize, start, NULL);
            if(!words)
                return(0);
            t_array *a = garray_getarray(garray);
            // The spare word forces Pd to refit the graph, invalidate pointers
            // and refresh DSP readers even on a same-length replacement.
            a->a_vec = (char *)words;
            a->a_n = arraysize + 1;
            garray_resize_long(garray, arraysize);
            if(a->a_n != arraysize){
                // Even a shrinking realloc can fail. Restore the vector and
                // refresh any DSP readers that saw the temporary storage.
                a->a_vec = (char *)old;
                a->a_n = oldsize;
                canvas_update_dsp();
                if(!threaded)
                    freebytes(words, (arraysize + 1) * sizeof(*words));
                pd_error(x, "[sfload]: could not resize destination array");
                garray_redraw(garray);
                return(0);
            }
            x->x_words[ch] = NULL;
            freebytes(old, oldsize * sizeof(*old));
        }
        garray_redraw(garray);
    }
    return(1);
}

void* sfload_read_audio(t_sfload *x){
    x->x_ic = avformat_alloc_context();
    x->x_ic->probesize = 128;
    x->x_ic->max_probe_packets = 1;
    if(avformat_open_input(&x->x_ic, x->x_path, NULL, NULL) != 0){
        pd_error(x, "[sfload]: Could not open file '%s'", x->x_path);
        return(NULL);
    }
    if(avformat_find_stream_info(x->x_ic, NULL) < 0){
        pd_error(x, "[sfload]: Could not find stream information");
        return(NULL);
    }
    int audio_stream_index = -1;
    for(unsigned int i = 0; i < x->x_ic->nb_streams; i++){
        if(x->x_ic->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO){
            audio_stream_index = i;
            break;
        }
    }
    if(audio_stream_index == -1){
        pd_error(x, "[sfload]: Could not find any audio stream in the file");
        return(NULL);
    }
    x->x_stream_idx = audio_stream_index;
    AVCodecParameters *codec_parameters = x->x_ic->streams[audio_stream_index]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(codec_parameters->codec_id);
    if(!codec){
        pd_error(x, "[sfload]: Codec not found");
        return(NULL);
    }
    x->x_stream_ctx = avcodec_alloc_context3(codec);
    if(!x->x_stream_ctx){
        pd_error(x, "[sfload]: Could not allocate audio codec context");
        return(NULL);
    }
    if(avcodec_parameters_to_context(x->x_stream_ctx, codec_parameters) < 0){
        pd_error(x, "[sfload]: Could not copy codec parameters to context");
        return(NULL);
    }
    if(avcodec_open2(x->x_stream_ctx, codec, NULL) < 0){
        pd_error(x, "[sfload]: Could not open codec");
        return(NULL);
    }
    AVChannelLayout layout;
    if(x->x_stream_ctx->ch_layout.u.mask)
        av_channel_layout_from_mask(&layout, x->x_stream_ctx->ch_layout.u.mask);
    else
        av_channel_layout_default(&layout, x->x_stream_ctx->ch_layout.nb_channels);
    unsigned int nch = layout.nb_channels;
    if(!sfload_check_channels(x, &layout)){
        pd_error(x, "%s", x->x_worker_error);
        return(NULL);
    }
    SwrContext *swr = NULL;
    swr_alloc_set_opts2(&swr, &layout, AV_SAMPLE_FMT_FLTP, x->x_stream_ctx->sample_rate,
        &layout, x->x_stream_ctx->sample_fmt, x->x_stream_ctx->sample_rate, 0, NULL);
    if(!swr || swr_init(swr) < 0){
        pd_error(x, "[sfload]: Could not initialize the resampling context");
        return(NULL);
    }
    t_sample *x_out[64] = {0};
    size_t output_index = 0, capacity = 0;
    int success = 0;
    for(unsigned int ch = 0; ch < nch; ch++){
        x_out[ch] = av_mallocz(FRAMES * sizeof(t_sample));
        if(!x_out[ch]){
            sfload_store_error(x, "[sfload]: could not allocate conversion buffer");
            goto done;
        }
    }
    int ret;
    while(av_read_frame(x->x_ic, x->x_pkt) >= 0){
        if(x->x_pkt->stream_index == x->x_stream_idx){
            ret = avcodec_send_packet(x->x_stream_ctx, x->x_pkt);
            if(ret < 0 && ret != AVERROR(EAGAIN)){
                av_packet_unref(x->x_pkt);
                continue;
            }
            while(1){
                ret = avcodec_receive_frame(x->x_stream_ctx, x->x_frm);
                if(ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    break;
                if(ret < 0){
                    pd_error(x, "[sfload]: Error receiving frame");
                    break;
                }
                int samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES,
                    (const uint8_t **)x->x_frm->extended_data, x->x_frm->nb_samples);
                if(samples_converted < 0){
                    pd_error(x, "[sfload]: Error converting samples");
                    av_frame_unref(x->x_frm);
                    continue;
                }
                if(!sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
                    goto done;
                av_frame_unref(x->x_frm);
            }
        }
        av_packet_unref(x->x_pkt);
    }
    // flush decoder
    avcodec_send_packet(x->x_stream_ctx, NULL);
    while(avcodec_receive_frame(x->x_stream_ctx, x->x_frm) == 0){
        int samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES,
            (const uint8_t **)x->x_frm->extended_data, x->x_frm->nb_samples);
        if(samples_converted > 0 &&
            !sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
            goto done;
        av_frame_unref(x->x_frm);
    }
    // flush resampler
    int samples_converted;
    while((samples_converted = swr_convert(swr, (uint8_t **)x_out, FRAMES, NULL, 0)) > 0){
        if(!sfload_append(x, x_out, nch, &output_index, &capacity, samples_converted))
            goto done;
    }
    sfload_trim(x, nch, output_index);
    SETFLOAT(x->x_sfinfo + 0, output_index);
    SETFLOAT(x->x_sfinfo + 1, x->x_stream_ctx->sample_rate);
    SETFLOAT(x->x_sfinfo + 2, nch);
    SETFLOAT(x->x_sfinfo + 3, av_get_bytes_per_sample(x->x_stream_ctx->sample_fmt) * 8);
    x->x_nchans = nch;
    x->x_nsamps = (long)output_index;
    success = 1;
done:
    if(!success){
        av_frame_unref(x->x_frm);
        av_packet_unref(x->x_pkt);
        pd_error(x, "%s", x->x_worker_error);
    }
    for(unsigned int ch = 0; ch < nch; ch++)
        av_free(x_out[ch]);
    av_channel_layout_uninit(&layout);
    avcodec_free_context(&x->x_stream_ctx);
    avformat_close_input(&x->x_ic);
    swr_free(&swr);
    return(success ? x : NULL);
}

static int sfload_defer(t_sfload *x, t_symbol *s, int ac, t_atom *av){
    freebytes(x->x_pending_av, x->x_pending_ac * sizeof(*av));
    x->x_pending = NULL, x->x_pending_av = NULL, x->x_pending_ac = 0;
    if(!x->x_thread_created)
        return(0);
    x->x_pending = s;
    x->x_pending_av = copybytes(av, ac * sizeof(*av));
    x->x_pending_ac = ac;
    return(1);
}

void sfload_check_done(t_sfload* x){ // result clock
    int ready = x->x_result_ready;
    if(ready){
        pthread_join(x->x_process_thread, NULL);
        if(x->x_worker_error[0])
            pd_error(x, "%s", x->x_worker_error);
        int success = ready > 0 && sfload_update_arrays(x, 1);
        sfload_free_words(x);
        x->x_result_ready = 0;
        x->x_thread_created = 0;
        if(success)
            outlet_list(x->x_info_outlet, &s_, 4, x->x_sfinfo);
        t_symbol *s = x->x_pending;
        if(s){
            t_atom *av = x->x_pending_av;
            int ac = x->x_pending_ac;
            x->x_pending = NULL, x->x_pending_av = NULL, x->x_pending_ac = 0;
            pd_typedmess(&x->x_obj.ob_pd, s, ac, av);
            freebytes(av, ac * sizeof(*av));
        }
    }
    else
        clock_delay(x->x_result_clock, 20);
}

static int sfload_is_network_protocol(const char *filename){
    const char *protocols[] = { "http://", "https://", "tcp://", "ftp://", "sftp://", "rtsp://", "rtmp://", "udp://", "data://", "gopher://", "ws://", "wss://" };
    size_t num_protocols = sizeof(protocols) / sizeof(protocols[0]);
    for(size_t i = 0; i < num_protocols; i++){
        if(!strncmp(filename, protocols[i], strlen(protocols[i])))
            return(1); // Match found, it's a network protocol
    }
    return(0); // Not a network protocol
}

static int sfload_find_url(t_sfload *x, t_symbol* file, char* dir_out){
    if(sfload_is_network_protocol(file->s_name)){
        strcpy(dir_out, file->s_name);
        return(1);
    }
    else
        return(0);
}

static int sfload_find_file(t_sfload *x, t_symbol* file, char* dir_out){
    static char fname[MAXPDSTRING];
    char *bufptr;
    int fd = canvas_open(x->x_canvas, file->s_name, "", fname, &bufptr, MAXPDSTRING, 1);
    if(fd < 0){
        pd_error(x, "[sfload] file '%s' not found", file->s_name);
        return(0);
    }
    else{
        sys_close(fd);
        if(bufptr > fname)
            bufptr[-1] = '/';
        strcpy(dir_out, fname);
    }
    return(1);
}

void sfload_download(t_sfload* x, t_symbol* s, int ac, t_atom* av){
    if(sfload_defer(x, s, ac, av))
        return;
    if(x->x_arr_name == NULL){
        pd_error(x, "[sfload]: No array set");
        return;
    }
    if(!ac){
        pd_error(x, "[sfload]: no filename given to download");
        return;
    }
    t_symbol *path = NULL;
    if(av[0].a_type == A_SYMBOL)
        path = atom_getsymbol(av);
    else{
        pd_error(x, "[sfload]: 1st argument of 'load' must be a symbol");
        return;
    }
    x->x_ch = -1, x->x_arr_size = -1, x->x_onset = 0;
    if(ac >= 2 && av[1].a_type == A_FLOAT){
        x->x_ch = atom_getint(av+1);
        if(x->x_ch < 0)
            x->x_ch = -1;
    }
    if(ac >= 3 && av[2].a_type == A_FLOAT)
        x->x_arr_size = (long)atom_getint(av+2);
    if(ac >= 4 && av[3].a_type == A_FLOAT)
        x->x_onset = atom_getint(av+3);
    if(x->x_onset < 0)
        x->x_onset = 0;
    int ch = x->x_ch == -1 ? 0 : x->x_ch;
    char channel_zero_name[MAXPDSTRING];
    snprintf(channel_zero_name, MAXPDSTRING, "%i-%s", ch, x->x_arr_name->s_name);
    if(!pd_findbyclass(x->x_arr_name, garray_class) && !pd_findbyclass(gensym(channel_zero_name), garray_class)){
        pd_error(x, "[sfload]: Array \"%s\" or \"%i-%s\" not found",
            x->x_arr_name->s_name, ch, x->x_arr_name->s_name);
        return;
    }
    if(!sfload_find_url(x, path, x->x_path))
        return;
    x->x_srkhz = sys_getsr() * 0.001;
    if(x->x_threaded){
        if(pthread_create(&x->x_process_thread, NULL, sfload_worker, x) != 0){
            pd_error(x, "[sfload]: Error creating thread");
            return;
        }
        x->x_thread_created = 1;
        clock_delay(x->x_result_clock, 20);
    }
    else if(sfload_read_audio(x) && sfload_update_arrays(x, 0)){
        outlet_list(x->x_info_outlet, &s_, 4, x->x_sfinfo);
    }
}

void sfload_load(t_sfload* x, t_symbol* s, int ac, t_atom* av){
    if(sfload_defer(x, s, ac, av))
        return;
    if(x->x_arr_name == NULL){
        pd_error(x, "[sfload]: No array set");
        return;
    }
    if(!ac){
        pd_error(x, "[sfload]: no filename given");
        return;
    }
    t_symbol *path = NULL;
    if(av[0].a_type == A_SYMBOL)
        path = atom_getsymbol(av);
    else{
        pd_error(x, "[sfload]: 1st argument of 'load' must be a symbol");
        return;
    }
    x->x_ch = -1, x->x_arr_size = -1, x->x_onset = 0;
    if(ac >= 2 && av[1].a_type == A_FLOAT){
        x->x_ch = atom_getint(av+1);
        if(x->x_ch < 0)
            x->x_ch = -1;
    }
    if(ac >= 3 && av[2].a_type == A_FLOAT)
        x->x_arr_size = (long)atom_getint(av+2);
    if(ac >= 4 && av[3].a_type == A_FLOAT)
        x->x_onset = atom_getint(av+3);
    if(x->x_onset < 0)
        x->x_onset = 0;
    int ch = x->x_ch == -1 ? 0 : x->x_ch;
    char channel_zero_name[MAXPDSTRING];
    snprintf(channel_zero_name, MAXPDSTRING, "%i-%s", ch, x->x_arr_name->s_name);
    if(!pd_findbyclass(x->x_arr_name, garray_class) && !pd_findbyclass(gensym(channel_zero_name), garray_class)){
        pd_error(x, "[sfload]: Array \"%s\" or \"%i-%s\" not found",
            x->x_arr_name->s_name, ch, x->x_arr_name->s_name);
        return;
    }
    if(!sfload_find_file(x, path, x->x_path))
        return;
    x->x_srkhz = sys_getsr() * 0.001;
    if(x->x_threaded){
        if(pthread_create(&x->x_process_thread, NULL, sfload_worker, x) != 0){
            pd_error(x, "[sfload]: Error creating thread");
            return;
        }
        x->x_thread_created = 1;
        clock_delay(x->x_result_clock, 20);
    }
    else if(sfload_read_audio(x) && sfload_update_arrays(x, 0)){
        outlet_list(x->x_info_outlet, &s_, 4, x->x_sfinfo);
    }
}

void sfload_threaded(t_sfload* x, t_floatarg f){
    x->x_threaded = (f != 0);
}

void sfload_set(t_sfload* x, t_symbol* s){
    x->x_arr_name = s;
}

static void sfload_free(t_sfload *x){
    clock_free(x->x_result_clock);
    if(x->x_thread_created) pthread_join(x->x_process_thread, NULL);
    freebytes(x->x_pending_av, x->x_pending_ac * sizeof(t_atom));
    sfload_free_words(x);
    av_packet_free(&x->x_pkt);
    av_frame_free(&x->x_frm);
    for(int ch = 0; ch < 64; ch++)
        free(x->x_all_out[ch]);
}

static void *sfload_new(t_symbol *s, int ac, t_atom *av){
    t_sfload *x = (t_sfload *)pd_new(sfload_class);
#ifdef PDINSTANCE
    x->x_pdinstance = pd_this;
#endif
    x->x_arr_name = NULL;
    x->x_threaded = 0;
    if(ac && atom_getsymbol(av) == gensym("-t")){
        x->x_threaded = 1;
        av++, ac--;
    }
    if(ac && av->a_type == A_SYMBOL)
        x->x_arr_name = atom_getsymbol(av);
    x->x_pkt = av_packet_alloc();
    x->x_frm = av_frame_alloc();
    x->x_stream_ctx = NULL;
    x->x_ic = NULL;
    for(int ch = 0; ch < 64; ch++)
        x->x_all_out[ch] = malloc(sizeof(t_sample));
    x->x_canvas = canvas_getcurrent();
    x->x_result_ready = 0;
    x->x_thread_created = 0;
    x->x_result_clock = clock_new(x, (t_method)sfload_check_done);
    x->x_info_outlet = outlet_new(&x->x_obj, &s_list);
    return(x);
}

void sfload_setup(void){
    sfload_class = class_new(gensym("sfload"), (t_newmethod)sfload_new,
        (t_method)sfload_free, sizeof(t_sfload), 0, A_GIMME, 0);
    class_addmethod(sfload_class, (t_method)sfload_load, gensym("load"), A_GIMME, 0);
    class_addmethod(sfload_class, (t_method)sfload_download, gensym("download"), A_GIMME, 0);
    class_addmethod(sfload_class, (t_method)sfload_set, gensym("set"), A_SYMBOL, 0);
    class_addmethod(sfload_class, (t_method)sfload_threaded, gensym("threaded"), A_FLOAT, 0);
}
