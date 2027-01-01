/*
  Copyright (C) 2005-2024 Victor Lazzarini
  MIDI functionality (c) 2008 Peter Brinkmann

  [csound~]: a PD object that uses the Csound API from an installed
  Csound library. There's no embedded Csound.

  The Csound Library is free software; you can redistribute it
  and/or modify it under the terms of the GNU Lesser General Public
  License as published by the Free Software Foundation; either
  version 2.1 of the License, or (at your option) any later version.

  Csound is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU Lesser General Public License for more details.

  You should have received a copy of the GNU Lesser General Public
  License along with Csound; if not, write to the Free Software
  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA
  02111-1307 USA
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <m_pd.h>
#include <csound.h>
#include "elsefile.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef struct _csound_api{
    __typeof__(&csoundInitialize) p_csoundInitialize;
    __typeof__(&csoundCreate) p_csoundCreate;
    __typeof__(&csoundDestroy) p_csoundDestroy;
    __typeof__(&csoundCompile) p_csoundCompile;
    __typeof__(&csoundStart) p_csoundStart;
    __typeof__(&csoundReset) p_csoundReset;
    __typeof__(&csoundCompileOrc) p_csoundCompileOrc;
    __typeof__(&csoundPerformKsmps) p_csoundPerformKsmps;
    __typeof__(&csoundGetChannels) p_csoundGetChannels;
    __typeof__(&csoundGetKsmps) p_csoundGetKsmps;
    __typeof__(&csoundGetSpout) p_csoundGetSpout;
    __typeof__(&csoundGetSpin) p_csoundGetSpin;
    __typeof__(&csoundGet0dBFS) p_csoundGet0dBFS;
    __typeof__(&csoundEventString) p_csoundEventString;
    __typeof__(&csoundSetScoreOffsetSeconds) p_csoundSetScoreOffsetSeconds;
    __typeof__(&csoundRewindScore) p_csoundRewindScore;
    __typeof__(&csoundSetScorePending) p_csoundSetScorePending;
    __typeof__(&csoundGetTable) p_csoundGetTable;
    __typeof__(&csoundSetStringChannel) p_csoundSetStringChannel;
    __typeof__(&csoundSetControlChannel) p_csoundSetControlChannel;
    __typeof__(&csoundSetHostAudioIO) p_csoundSetHostAudioIO;
    __typeof__(&csoundSetInputChannelCallback) p_csoundSetInputChannelCallback;
    __typeof__(&csoundSetOutputChannelCallback) p_csoundSetOutputChannelCallback;
    __typeof__(&csoundSetHostMIDIIO) p_csoundSetHostMIDIIO;
    __typeof__(&csoundSetExternalMidiInOpenCallback) p_csoundSetExternalMidiInOpenCallback;
    __typeof__(&csoundSetExternalMidiReadCallback) p_csoundSetExternalMidiReadCallback;
    __typeof__(&csoundSetExternalMidiInCloseCallback) p_csoundSetExternalMidiInCloseCallback;
    __typeof__(&csoundSetMessageCallback) p_csoundSetMessageCallback;
    __typeof__(&csoundGetHostData) p_csoundGetHostData;
    __typeof__(&csoundGetVersion) p_csoundGetVersion;
}t_csound_api;

static t_csound_api csound_api;
static int csound_api_loaded = 0;

static void *csound_lib_open(const char *name){
#ifdef _WIN32
    return((void *) LoadLibraryA(name));
#else
    return(dlopen(name, RTLD_LAZY | RTLD_LOCAL));
#endif
}

static void *csound_lib_sym(void *lib, const char *name){
#ifdef _WIN32
    return((void *) GetProcAddress((HMODULE) lib, name));
#else
    return(dlsym(lib, name));
#endif
}

static int csound_load_library(void){
    if(csound_api_loaded)
        return(1);
    const char *paths[] = {
#ifdef __APPLE__
        "/Applications/Csound/CsoundLib64.framework/CsoundLib64",
        "/Library/Frameworks/CsoundLib64.framework/CsoundLib64",
        "CsoundLib64.framework/CsoundLib64",
        "libcsound64.dylib",
        "libcsound.dylib",
#elif defined(_WIN32)
        "csound64.dll",
        "CsoundLib64.dll",
        "csound.dll",
#else
        "libcsound64.so",
        "libcsound64.so.7",
        "libcsound.so",
#endif
        NULL
    };
    void *lib = NULL;
    for(int i = 0; paths[i] != NULL && lib == NULL; i++)
        lib = csound_lib_open(paths[i]);
    if(lib == NULL)
        return(0);
    int missing = 0;
#define CS_LOAD_SYM(fn) \
    csound_api.p_##fn = (__typeof__(csound_api.p_##fn)) csound_lib_sym(lib, #fn); \
    if(csound_api.p_##fn == NULL) missing = 1;
    CS_LOAD_SYM(csoundInitialize)
    CS_LOAD_SYM(csoundCreate)
    CS_LOAD_SYM(csoundDestroy)
    CS_LOAD_SYM(csoundCompile)
    CS_LOAD_SYM(csoundStart)
    CS_LOAD_SYM(csoundReset)
    CS_LOAD_SYM(csoundCompileOrc)
    CS_LOAD_SYM(csoundPerformKsmps)
    CS_LOAD_SYM(csoundGetChannels)
    CS_LOAD_SYM(csoundGetKsmps)
    CS_LOAD_SYM(csoundGetSpout)
    CS_LOAD_SYM(csoundGetSpin)
    CS_LOAD_SYM(csoundGet0dBFS)
    CS_LOAD_SYM(csoundEventString)
    CS_LOAD_SYM(csoundSetScoreOffsetSeconds)
    CS_LOAD_SYM(csoundRewindScore)
    CS_LOAD_SYM(csoundSetScorePending)
    CS_LOAD_SYM(csoundGetTable)
    CS_LOAD_SYM(csoundSetStringChannel)
    CS_LOAD_SYM(csoundSetControlChannel)
    CS_LOAD_SYM(csoundSetHostAudioIO)
    CS_LOAD_SYM(csoundSetInputChannelCallback)
    CS_LOAD_SYM(csoundSetOutputChannelCallback)
    CS_LOAD_SYM(csoundSetHostMIDIIO)
    CS_LOAD_SYM(csoundSetExternalMidiInOpenCallback)
    CS_LOAD_SYM(csoundSetExternalMidiReadCallback)
    CS_LOAD_SYM(csoundSetExternalMidiInCloseCallback)
    CS_LOAD_SYM(csoundSetMessageCallback)
    CS_LOAD_SYM(csoundGetHostData)
    CS_LOAD_SYM(csoundGetVersion)
#undef CS_LOAD_SYM
    if(missing)
        return(0);
    csound_api_loaded = 1;
    return(1);
}

#define csoundInitialize csound_api.p_csoundInitialize
#define csoundCreate csound_api.p_csoundCreate
#define csoundDestroy csound_api.p_csoundDestroy
#define csoundCompile csound_api.p_csoundCompile
#define csoundStart csound_api.p_csoundStart
#define csoundReset csound_api.p_csoundReset
#define csoundCompileOrc csound_api.p_csoundCompileOrc
#define csoundPerformKsmps csound_api.p_csoundPerformKsmps
#define csoundGetChannels csound_api.p_csoundGetChannels
#define csoundGetKsmps csound_api.p_csoundGetKsmps
#define csoundGetSpout csound_api.p_csoundGetSpout
#define csoundGetSpin csound_api.p_csoundGetSpin
#define csoundGet0dBFS csound_api.p_csoundGet0dBFS
#define csoundEventString csound_api.p_csoundEventString
#define csoundSetScoreOffsetSeconds csound_api.p_csoundSetScoreOffsetSeconds
#define csoundRewindScore csound_api.p_csoundRewindScore
#define csoundSetScorePending csound_api.p_csoundSetScorePending
#define csoundGetTable csound_api.p_csoundGetTable
#define csoundSetStringChannel csound_api.p_csoundSetStringChannel
#define csoundSetControlChannel csound_api.p_csoundSetControlChannel
#define csoundSetHostAudioIO csound_api.p_csoundSetHostAudioIO
#define csoundSetInputChannelCallback csound_api.p_csoundSetInputChannelCallback
#define csoundSetOutputChannelCallback csound_api.p_csoundSetOutputChannelCallback
#define csoundSetHostMIDIIO csound_api.p_csoundSetHostMIDIIO
#define csoundSetExternalMidiInOpenCallback csound_api.p_csoundSetExternalMidiInOpenCallback
#define csoundSetExternalMidiReadCallback csound_api.p_csoundSetExternalMidiReadCallback
#define csoundSetExternalMidiInCloseCallback csound_api.p_csoundSetExternalMidiInCloseCallback
#define csoundSetMessageCallback csound_api.p_csoundSetMessageCallback
#define csoundGetHostData csound_api.p_csoundGetHostData
#define csoundGetVersion csound_api.p_csoundGetVersion

#define CS_INIT_CHANS 64    // initial capacity of the in/out pointer arrays
#define CS_MAX_CHANS 4096   // hard cap on channels
#define MAXMESSTRING 16384

#define MIDI_QUEUE_MAX 1024
#define MIDI_QUEUE_MASK 1023

static t_class *csound_class = 0;

typedef struct _channelname{
    t_symbol   *name;
    MYFLT       value;
    struct      _channelname *next;
}channelname;

typedef struct _midi_queue{
    int             writep;
    int             readp;
    unsigned char   values[MIDI_QUEUE_MAX];
}midi_queue;

typedef struct t_csound_{
    t_object  x_obj;
    t_float   x_f;
    t_sample **x_outs;
    t_sample **x_ins;
    int     x_cap;          // allocated capacity of x_ins / x_outs
    int     x_vsize;
    int     x_pksmps;
    int     x_pos;
    int     x_end;
    int     x_num_in;
    int     x_num_out;
    int     x_dsp_in;       // channel counts of the current DSP chain
    int     x_dsp_out;
    int     x_mc;           // multichannel mode
    int     x_fixed;        // channel counts given as arguments
    int     x_check_pending;    // layout check scheduled
    int     x_layout_warned;    // already warned about this mismatch
    t_clock *x_dspclock;
    t_clock *x_bangclock;
    int     x_result;
    int     x_run;
    int     x_ver;
    int     x_argnum;
    int     x_verbose;
    char    **x_cmdl;
    channelname *x_iochannels;
    t_outlet *x_ctlout;
    t_outlet *x_bangout;
    CSOUND   *x_csound;
    char     *x_csmess;
    t_canvas *x_canvas;
    midi_queue *x_mq;
    char *x_orc;
    char *x_file;
    t_elsefile *x_editor;
}t_csound;

#define MIDI_COMMAND(N, M)                              \
  mm = ((int) N) - 1;                                   \
  if ((mm & 0x0f) != mm) {                              \
    pd_error(x, "[csound~]: MIDI channel out of range: %d", mm + 1);        \
    return;                                             \
  }                                                     \
  val[wp++ & MIDI_QUEUE_MASK] = (mm | M);

#define MIDI_DATA(N, M, S)                      \
  mm = (int) N;                                 \
  if ((mm & M) != mm) {                         \
    pd_error(x, "[csound~]: MIDI " S " out of range: %d", mm);      \
    return;                                     \
  }                                             \
  val[wp++ & MIDI_QUEUE_MASK] = mm;

#define MIDI_FINISH                             \
  mq->writep = wp & MIDI_QUEUE_MASK;


#define MIDI_COMMON                                                     \
  midi_queue *mq = x->x_mq;                                               \
  if (mq == NULL) {                                                     \
    post("[csound~]: WARNING: midi disabled (launch with"                          \
         " '-+rtmidi=null -M0' to enable)");                            \
    return;                                                             \
  }                                                                     \
  if (!canvas_dspstate) {                                               \
    post("[csound~]: WARNING: dsp off, midi event ignored");                       \
    return;                                                             \
  }                                                                     \
  int wp = mq->writep;                                                  \
  unsigned char *val = mq->values;                                      \
  int mm;

static int csound_require(t_csound *x){
    if(x->x_csound != NULL)
        return(1);
    pd_error(x, "[csound~]: Csound library not found, please install it");
    return(0);
}

static void free_midi_queue(t_csound *x){
    if(x->x_mq != NULL){
        free(x->x_mq);
        x->x_mq = NULL;
    }
}

static int is_csd_file(const char *in){
    const char *ext = strrchr(in, '.');
    if(ext == NULL)
        return(0);
    return(!strcmp(ext, ".csd") || !strcmp(ext, ".CSD"));
}

static void message_callback(CSOUND *csound, int attr, const char *format,va_list valist){
    int i;
    t_csound *x = (t_csound *) csoundGetHostData(csound);
    if(x->x_csmess != NULL){
        vsnprintf(x->x_csmess, MAXMESSTRING, format, valist);
        for(i = 0; i < MAXMESSTRING; i++)
            if(x->x_csmess[i] == '\0'){
                if(i > 0)
                    x->x_csmess[i-1] = ' ';
                break;
            }
        if(x->x_verbose)
            post("%s", x->x_csmess);
    }
}

static int isCsoundFile(const char *in){
    const char *extensions[6] = {".csd", ".orc", ".sco", ".CSD", ".ORC", ".SCO"};
    const char *ext = strrchr(in, '.'); // last dot
    if(ext == NULL)
        return(0);
    for(int i = 0; i < 6; i++)
        if(!strcmp(ext, extensions[i]))
            return(1);
    return(0);
}

static int csound_resolve_path(t_csound *x, const char *filename,
                               char *fullpath, size_t size){
    char realdir[MAXPDSTRING], *realname = NULL;
    int fd = canvas_open(x->x_canvas, filename, "", realdir, &realname,
                         MAXPDSTRING, 0);
    if(fd < 0)
        return 0;
    sys_close(fd);
    if(*realdir)
        snprintf(fullpath, size, "%s/%s", realdir, realname);
    else
        snprintf(fullpath, size, "%s", realname);
    return 1;
}

static void free_cmdl(char **cmdl, int argnum){
    if(cmdl == NULL)
        return;
    for(int i = 1; i < argnum; i++)
        free(cmdl[i]);
    free(cmdl);
}

static void csound_set_source(t_csound *x, const char *path){
    if(x->x_file != NULL){
        free(x->x_file);
        x->x_file = NULL;
    }
    if(path != NULL)
        x->x_file = strdup(path);
}

// grow x_ins/x_outs capacity to at least 'need' (capped at CS_MAX_CHANS)
static int csound_ensure_cap(t_csound *x, int need){
    if(need > CS_MAX_CHANS)
        need = CS_MAX_CHANS;
    if(need <= x->x_cap)
        return 1;
    int cap = x->x_cap;
    while(cap < need)
        cap *= 2;
    if(cap > CS_MAX_CHANS)
        cap = CS_MAX_CHANS;
    t_sample **ni = calloc(cap, sizeof(*ni));
    t_sample **no = calloc(cap, sizeof(*no));
    if(ni == NULL || no == NULL){
        free(ni);
        free(no);
        pd_error(x, "[csound~]: failed to allocate %d channel pointers", cap);
        return 0;
    }
    memcpy(ni, x->x_ins, x->x_cap * sizeof(*ni));
    memcpy(no, x->x_outs, x->x_cap * sizeof(*no));
    free(x->x_ins);
    free(x->x_outs);
    x->x_ins = ni;
    x->x_outs = no;
    x->x_cap = cap;
    return 1;
}

static t_int *csound_perform(t_int *w){
    t_csound *x = (t_csound *) w[1];
    int size = x->x_vsize, pos = x->x_pos, end = x->x_end, run = x->x_run;
    int nin = x->x_dsp_in, nout = x->x_dsp_out;
    int i, n, cin = 0, cout = 0, pksmps = 0;
    t_float scal = 1;
    const MYFLT *csout = NULL;
    MYFLT *csin = NULL;
    if(!x->x_result && x->x_csound != NULL){ // compiled
        scal = csoundGet0dBFS(x->x_csound);
        pksmps = csoundGetKsmps(x->x_csound);
        x->x_pksmps = pksmps;
        cin = csoundGetChannels(x->x_csound, 1);
        cout = csoundGetChannels(x->x_csound, 0);
        csout = csoundGetSpout(x->x_csound);
        csin = csoundGetSpin(x->x_csound);
        // Detect layout change from an async compile. Schedule the actual
        // rebuild/warning on the message thread (pd_error is not RT-safe).
        if(cin != nin || cout != nout){
            if((x->x_mc && !x->x_fixed) || !x->x_layout_warned){
                if(!x->x_check_pending){
                    x->x_check_pending = 1;
                    clock_delay(x->x_dspclock, 0);
                }
            }
        }
    }
    if(csin == NULL || csout == NULL){
        for(n = 0; n < nout; n++)
            for(i = 0; i < size; i++)
                x->x_outs[n][i] = 0.f;
        return(t_int *)(w + 2);
    }
    for(i = 0; i < size; i++){
        if(run && end == 0){
            if(pos == pksmps){
                if((end = csoundPerformKsmps(x->x_csound)) != 0)
                    clock_delay(x->x_bangclock, 0);
                pos = 0;
            }
            for(n = 0; n < cin; n++) // missing inputs are silent
                csin[pos * cin + n] = n < nin && x->x_ins[n] ?
                    (MYFLT) x->x_ins[n][i] * scal : 0;
            for(n = 0; n < nout; n++)
                x->x_outs[n][i] = (t_sample) (n < cout ? csout[pos * cout + n] / scal : 0.0);
            pos++;
        }
        else
            for(n = 0; n < nout; n++)
                x->x_outs[n][i] = 0.f;
    }
    x->x_end = end;
    x->x_pos = pos;
    return(t_int *)(w + 2);
}

static void csound_dsp(t_csound *x, t_signal **sp){
    int i, n = sp[0]->s_n;
    x->x_vsize = n;
    x->x_dsp_in = x->x_num_in;
    x->x_dsp_out = x->x_num_out;
    if(x->x_mc){
        signal_setmultiout(&sp[1], x->x_num_out);
        int nchans = sp[0]->s_nchans; // extra channels are ignored
        for(i = 0; i < x->x_num_in; i++)
            x->x_ins[i] = i < nchans ? sp[0]->s_vec + i*n : NULL;
        for(i = 0; i < x->x_num_out; i++)
            x->x_outs[i] = sp[1]->s_vec + i*n;
    }
    else{
        for(i = 0; i < x->x_num_in; i++)
            x->x_ins[i] = sp[i]->s_vec;
        for(i = 0; i < x->x_num_out; i++){
            signal_setmultiout(&sp[x->x_num_in + i], 1);
            x->x_outs[i] = sp[x->x_num_in + i]->s_vec;
        }
    }
    dsp_add((t_perfroutine)csound_perform, 1, x);
    if(x->x_result && x->x_cmdl != NULL && x->x_csound != NULL)
        post("[csound~] warning: orchestra not compiled");
}

static void csound_event(t_csound *x, t_symbol *s, int ac, t_atom *av){
    char *evt, tmp[MAXPDSTRING];
    int i, siz = 0, len = 0;
    if(x->x_result || x->x_csound == NULL)
        return;
    for(i = 0; i < ac; i++){
        atom_string(&av[i], tmp, sizeof(tmp));
        siz += strlen(tmp) + 1;
    }
    evt = (char *) calloc(siz + 1, 1);
    if(evt == NULL)
        return;
    for(i = 0; i < ac; i++){
        atom_string(&av[i], tmp, sizeof(tmp));
        len += sprintf(evt + len, "%s ", tmp);
    }
    csoundEventString(x->x_csound, evt, 1);
    free(evt);
}

static void csound_rewind(t_csound *x){
    if(!csound_require(x))
        return;
    if(!x->x_result){
        csoundSetScoreOffsetSeconds(x->x_csound, (MYFLT) 0);
        csoundRewindScore(x->x_csound);
        csoundSetScorePending(x->x_csound, 1);
        x->x_end = 0;
        x->x_pos = 0;
    }
    else
        post("[csound~] warning: not compiled");
}

static void csound_run(t_csound *x){
    if(x->x_csound != NULL)
        csound_rewind(x);
    x->x_run = 1;
}

static void csound_stop(t_csound *x){
    x->x_run = 0;
}

static void csound_tabset(t_csound *x, t_symbol *tab, t_float f){
    t_garray *pdarray;
    MYFLT    *cstable;
    t_word *pdarray_vec;
    int   cstabsize, i, size;
    int   pdarraysize;
    if(!csound_require(x))
        return;
    cstabsize = csoundGetTable(x->x_csound, &cstable, (int) f);
    if(cstabsize != -1){
        pdarray = (t_garray *) pd_findbyclass(tab, garray_class);
        if(pdarray != NULL){
            garray_getfloatwords(pdarray, &pdarraysize, &pdarray_vec);
            size = cstabsize <= pdarraysize ? cstabsize : pdarraysize;
            for(i = 0; i < size; i++)
                cstable[i] = (MYFLT) pdarray_vec[i].w_float;
        }
        else{
            post("[csound~]: could not find array\n");
            return;
        }
    }
    else
        post("[csound~]: csound table %d not found \n", (int) f);
}

static void csound_tabget(t_csound *x,  t_symbol *tab, t_float f){
    t_garray *pdarray;
    MYFLT    *cstable;
    t_word *pdarray_vec;
    int   cstabsize, i, size;
    int   pdarraysize;
    if(!csound_require(x))
        return;
    cstabsize = csoundGetTable(x->x_csound, &cstable, (int) f);
    if(cstabsize != -1){
        pdarray = (t_garray *) pd_findbyclass(tab, garray_class);
        if(pdarray != NULL){
            garray_getfloatwords(pdarray, &pdarraysize, &pdarray_vec);
            size = cstabsize <= pdarraysize ? cstabsize : pdarraysize;
            for(i = 0; i < size; i++)
                pdarray_vec[i].w_float = (t_float) cstable[i];
            garray_redraw(pdarray);
        }
        else{
            post("[csound~]: could not find array\n");
            return;
        }
    }
    else
        post("[csound~]: csound table %d not found \n", (int) f);
}

static int csound_clip_chans(int n){
    return(n < 1 ? 1 : n > CS_MAX_CHANS ? CS_MAX_CHANS : n);
}

// 'update' takes the channel counts from the orchestra, otherwise only warn
static void csound_check_layout(t_csound *x, int update){
    if(x->x_csound == NULL)
        return;
    int nin = csoundGetChannels(x->x_csound, 1);
    int nout = csoundGetChannels(x->x_csound, 0);
    if(update){
        int newin = csound_clip_chans(nin), newout = csound_clip_chans(nout);
        if(newin != x->x_num_in || newout != x->x_num_out){
            csound_ensure_cap(x, newin > newout ? newin : newout);
            x->x_num_in = newin, x->x_num_out = newout;
            clock_delay(x->x_dspclock, 0); // rebuild DSP chain
        }
        if(nin > CS_MAX_CHANS || nout > CS_MAX_CHANS)
            pd_error(x, "[csound~]: maximum of %d channels", CS_MAX_CHANS);
    }
    else if(nin != x->x_num_in || nout != x->x_num_out)
        pd_error(x, "[csound~]: orchestra has %d in, %d out, object has %d in, "
            "%d out: extra channels are ignored, missing ones are silent",
            nin, nout, x->x_num_in, x->x_num_out);
}

static void csound_compile(t_csound *pp,  t_symbol *orc){
    int size = 0;
    char c;
    char fullpath[MAXPDSTRING];
    char *orcfile;
    FILE *fp;
    if(!csound_require(pp))
        return;
    if(is_csd_file(orc->s_name)){
        pd_error(pp, "[csound~]: compile expects an orchestra file, not a CSD; "
            "use the open message for CSD files");
        return;
    }
    if(pp->x_orc != NULL)
        free(pp->x_orc);
    pp->x_orc = strdup(orc->s_name);
    orcfile = pp->x_orc;
    if(csound_resolve_path(pp, pp->x_orc, fullpath, sizeof(fullpath)))
        orcfile = fullpath;

    fp = fopen(orcfile, "rb");
    if(fp != NULL){
        csound_set_source(pp, orcfile);
        while(!feof(fp))
            size += fread(&c,1,1,fp);
        if(size == 0){
            fclose(fp);
            return;
        }
        char *orctex = (char *) malloc(size+1);
        fseek(fp, 0, SEEK_SET);
        if(orctex != NULL){
            if(fread(orctex, 1, size, fp) > 0){
                orctex[size] = '\0';
                if(csoundCompileOrc(pp->x_csound, orctex, 1) == 0){
                    // asynchronous: the new orchestra is applied at the top of
                    // the next csoundPerformKsmps. Layout change is detected
                    // in csound_perform once it has actually taken effect.
                    pp->x_layout_warned = 0;
                }
            }
            free(orctex);
        }
        fclose(fp);
    }
    else
        pd_error(pp, "[csound~]: could not open %s", pp->x_orc);
}

static void csound_editor_text(t_pd *master, const char *text){
    (void)master;
    (void)text;
}

static void csound_show_editor(t_csound *x){
    if(x->x_file == NULL){
        pd_error(x, "[csound~]: no source file loaded");
        return;
    }
    FILE *fp = fopen(x->x_file, "rb");
    if(fp == NULL){
        pd_error(x, "[csound~]: could not open %s", x->x_file);
        return;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    if(size < 0)
        size = 0;
    fseek(fp, 0, SEEK_SET);
    size_t cap = (size_t)size + 1;
    char *text = getbytes(cap);
    size_t n = fread(text, 1, (size_t)size, fp);
    text[n] = '\0';
    fclose(fp);
    const char *title = strrchr(x->x_file, '/');
    title = title ? title + 1 : x->x_file;
    elsefile_editor_open(x->x_editor, (char *)title, "csound~");
    else_editor_settext(x->x_editor, text);
    else_editor_setdirty(x->x_editor, 0);
    freebytes(text, cap);
}

static void csound_click(t_csound *x, t_floatarg xpos, t_floatarg ypos,
t_floatarg shift, t_floatarg ctrl, t_floatarg alt){
    (void)xpos, (void)ypos, (void)shift, (void)ctrl, (void)alt;
    csound_show_editor(x);
}

static void csound_offset(t_csound *x, t_floatarg f){
    if(!csound_require(x))
        return;
    csoundSetScoreOffsetSeconds(x->x_csound, (MYFLT) f);
}

static int set_channel_value(t_csound *x, t_symbol *channel, MYFLT value){
    channelname *ch = x->x_iochannels;
    if(ch != NULL)
        while(strcmp(ch->name->s_name, channel->s_name)){
            ch = ch->next;
            if(ch == NULL)
                return(0);
        }
    else
        return(0);
    ch->value = value;
    return(1);
}

static MYFLT get_channel_value(t_csound *x, char *channel){
    channelname *ch;
    ch = x->x_iochannels;
    if(ch != NULL)
        while(strcmp(ch->name->s_name, channel)){
            ch = ch->next;
            if(ch == NULL)
                return((MYFLT) 0);
        }
    else
        return((MYFLT) 0);
    return ch->value;
}

static channelname *create_channel(channelname *ch, char *channel){
    channelname *tmp = ch, *newch = (channelname *) malloc(sizeof(channelname));
    newch->name = gensym(channel);
    newch->value = 0.f;
    newch->next = tmp;
    ch = newch;
    return ch;
}

static void destroy_channels(channelname *ch){
    channelname *tmp = ch;
    while(ch != NULL){
        tmp = ch->next;
        free(ch);
        ch = tmp;
    }
}

static void csound_channel(t_csound *x, t_symbol *s, int ac, t_atom *av){
    int     i;
    char    chs[MAXPDSTRING];
    for(i = 0; i < ac; i++){
        atom_string(&av[i], chs, MAXPDSTRING);
        x->x_iochannels = create_channel(x->x_iochannels, chs);
    }
}

static void csound_control(t_csound *x, t_symbol *s, t_float f){
    if(!set_channel_value(x, s, f))
        post("[csound~]: channel not found");
}

static void in_channel_value_callback(CSOUND *csound, const char *name, void *valp, const void *channelType){
    t_csound *x = (t_csound *) csoundGetHostData(csound);
    MYFLT *vp = (MYFLT *) valp;
    *vp = get_channel_value(x, (char *) name);
}

static void out_channel_value_callback(CSOUND *csound, const char *name, void *valp, const void *channelType){
    t_atom  at[2];
    t_csound *x = (t_csound *) csoundGetHostData(csound);
    MYFLT val = *((MYFLT *) valp);
    SETFLOAT(&at[1], (t_float) val);
    SETSYMBOL(&at[0], gensym((char *) name));
    if(x->x_ctlout != NULL)
        outlet_list(x->x_ctlout, gensym("list"), 2, at);
}

static void csound_set_channel(t_csound *x, t_symbol *s, int ac, t_atom *av){
    if(!csound_require(x))
        return;
    CSOUND *csound = x->x_csound;
    char chn[MAXPDSTRING];
    for(int i = 0; i < ac; i+=2){
        atom_string(&av[i], chn, MAXPDSTRING);
        if(i+1 < ac){
            if(av[i+1].a_type == A_SYMBOL){
                t_symbol *mess = atom_getsymbol(&av[i+1]);
                csoundSetStringChannel(csound, chn, (char*)mess->s_name);
            }
            else if(av[i+1].a_type == A_FLOAT)
                csoundSetControlChannel(csound, chn, atom_getfloat(&av[i+1]));
        }
    }
}

static void csound_verbose(t_csound *x, t_floatarg f){
    x->x_verbose = (int) f;
}

static int open_midi_callback(CSOUND *cs, void **userData, const char *dev){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    midi_queue *mq = (midi_queue *) malloc(sizeof(midi_queue));
    if(mq == NULL){
        pd_error(x, "[csound~]: unable to allocate memory for MIDI queue");
        return(-1);
    }
    mq->writep = mq->readp = 0;
    x->x_mq = mq;
    if(x->x_verbose)
        post("[csound~]: MIDI in opened");
    return(0);
}

static int close_midi_callback(CSOUND *cs, void *userData){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    if(x->x_mq != NULL){
        free(x->x_mq);
        x->x_mq = NULL;
        if(x->x_verbose)
            post("[csound~]: MIDI in closed");
    }
    return(0);
}

static int read_midi_callback(CSOUND *cs, void *userData, unsigned char *mbuf, int nbytes){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    midi_queue *mq = x->x_mq;
    if(mq == NULL)
        return(-1);
    int wp = mq->writep;
    int rp = mq->readp;
    int nread = 0;
    unsigned char *val = mq->values;
    while((rp != wp) && (nread < nbytes)){
        *mbuf++ = val[rp++];
        rp &= MIDI_QUEUE_MASK;
        nread++;
    }
    mq->readp = rp;
    return(nread);
}

static void csound_set_callbacks(t_csound *x){
    if(x->x_csound == NULL)
        return;
    csoundSetHostAudioIO(x->x_csound);
    csoundSetInputChannelCallback(x->x_csound, in_channel_value_callback);
    csoundSetOutputChannelCallback(x->x_csound, out_channel_value_callback);
    csoundSetHostMIDIIO(x->x_csound);
    csoundSetExternalMidiInOpenCallback(x->x_csound, open_midi_callback);
    csoundSetExternalMidiReadCallback(x->x_csound, read_midi_callback);
    csoundSetExternalMidiInCloseCallback(x->x_csound, close_midi_callback);
    csoundSetMessageCallback(x->x_csound, message_callback);
}

static void csound_set_cmdl(t_csound *x, int ac, t_atom *av){
    int i;
    free_cmdl(x->x_cmdl, x->x_argnum);
    char **cmdl = (char **) malloc(sizeof(char *) * (ac + 3));
    cmdl[0] = "csound";
    for(i = 1; i < ac + 1; i++){
        char tmp[MAXPDSTRING];
        atom_string(&av[i - 1], tmp, MAXPDSTRING);
        cmdl[i] = strdup(tmp);
        if(*cmdl[i] != '-' && isCsoundFile(cmdl[i])){
            char fullpath[MAXPDSTRING];
            if(csound_resolve_path(x, cmdl[i], fullpath, sizeof(fullpath))){
                free(cmdl[i]);
                cmdl[i] = strdup(fullpath);
            }
            else
                pd_error(x, "[csound~]: could not find %s", cmdl[i]);
        }
    }
    cmdl[i] = strdup("-d");
    cmdl[i + 1] = NULL;
    x->x_argnum = ac + 2;
    x->x_cmdl = cmdl;
    // source file shown in the editor: prefer CSD, then ORC, then any
    char *src = NULL;
    int rank = 0;
    for(i = 1; i < ac + 1; i++){
        if(*cmdl[i] == '-' || !isCsoundFile(cmdl[i]))
            continue;
        int r = 1;
        if(is_csd_file(cmdl[i]))
            r = 3;
        else{
            const char *ext = strrchr(cmdl[i], '.');
            if(ext != NULL && (!strcmp(ext, ".orc") || !strcmp(ext, ".ORC")))
                r = 2;
        }
        if(r > rank){
            rank = r;
            src = cmdl[i];
        }
    }
    csound_set_source(x, src);
}

static int csound_start(t_csound *x){
    x->x_result = csoundCompile(x->x_csound, x->x_argnum, (const char **)x->x_cmdl);
    if(!x->x_result)
        x->x_result = csoundStart(x->x_csound);
    if(!x->x_result){
        x->x_end = 0;
        x->x_pos = 0;
        x->x_pksmps = csoundGetKsmps(x->x_csound);
    }
    else
        pd_error(x, "[csound~]: could not compile");
    return(!x->x_result);
}

static void csound_reset(t_csound *x){
    if(x->x_cmdl != NULL){
        if(!csound_require(x))
            return;
        x->x_result = 1;
        csoundReset(x->x_csound);
        csound_set_callbacks(x);
        if(csound_start(x))
            csound_check_layout(x, x->x_mc && !x->x_fixed);
    }
}

static void csound_open(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    if(!csound_require(x)){
        x->x_result = 1;
        return;
    }
    x->x_result = 1;
    csoundReset(x->x_csound);
    csound_set_callbacks(x);
    csound_set_cmdl(x, ac, av);
    if(csound_start(x))
        csound_check_layout(x, x->x_mc && !x->x_fixed);
}

static void csound_float(t_csound *x, t_floatarg f){
    MIDI_COMMON;
    MIDI_DATA(f, 0xff, "value");
    MIDI_FINISH;
}

static void csound_noteon(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int note = atom_getintarg(0, ac, av);
    int vel = atom_getintarg(1, ac, av);
    int ch = ac > 2 ? atom_getintarg(2, ac, av) : 1;
    MIDI_COMMAND(ch, vel == 0 ? 0x80 : 0x90);
    MIDI_DATA(note, 0x7f, "note");
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_noteoff(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int note = atom_getintarg(0, ac, av);
    int vel = atom_getintarg(1, ac, av);
    int ch = ac > 2 ? atom_getintarg(2, ac, av) : 1;
    MIDI_COMMAND(ch, 0x80);
    MIDI_DATA(note, 0x7f, "note");
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_ctl(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int value = atom_getintarg(0, ac, av);
    int ctrl = atom_getintarg(1, ac, av);
    int ch = ac > 2 ? atom_getintarg(2, ac, av) : 1;
    MIDI_COMMAND(ch, 0xb0);
    MIDI_DATA(ctrl, 0x7f, "controller");
    MIDI_DATA(value, 0x7f, "value");
    MIDI_FINISH;
}

static void csound_pgm(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int pgm = atom_getintarg(0, ac, av);
    int ch = ac > 1 ? atom_getintarg(1, ac, av) : 1;
    MIDI_COMMAND(ch, 0xc0);
    MIDI_DATA(pgm, 0x7f, "program");
    MIDI_FINISH;
}

static void csound_polytouch(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int v = atom_getintarg(0, ac, av);
    int key = atom_getintarg(1, ac, av);
    int ch = ac > 2 ? atom_getintarg(2, ac, av) : 1;
    MIDI_COMMAND(ch, 0xa0);
    MIDI_DATA(key, 0x7f, "note");
    MIDI_DATA(v, 0x7f, "value");
    MIDI_FINISH;
}

static void csound_touch(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int v = atom_getintarg(0, ac, av);
    int ch = ac > 1 ? atom_getintarg(1, ac, av) : 1;
    MIDI_COMMAND(ch, 0xd0);
    MIDI_DATA(v, 0x7f, "value");
    MIDI_FINISH;
}

static void csound_bend(t_csound *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    MIDI_COMMON;
    int b = atom_getintarg(0, ac, av);
    int ch = ac > 1 ? atom_getintarg(1, ac, av) : 1;
    MIDI_COMMAND(ch, 0xe0);
    MIDI_DATA(b & 0x7f, 0x7f, "pitch bend lsb");
    MIDI_DATA(b >> 7, 0x7f, "pitch bend msb");
    MIDI_FINISH;
}

static void csound_dsp_tick(t_csound *x){
    x->x_check_pending = 0;
    if(!x->x_result && x->x_csound != NULL){
        int nin = csoundGetChannels(x->x_csound, 1);
        int nout = csoundGetChannels(x->x_csound, 0);
        if(nin != x->x_num_in || nout != x->x_num_out){
            if(x->x_mc && !x->x_fixed){
                int newin = csound_clip_chans(nin);
                int newout = csound_clip_chans(nout);
                csound_ensure_cap(x, newin > newout ? newin : newout);
                x->x_num_in = newin;
                x->x_num_out = newout;
                canvas_update_dsp();
                return;
            }
            if(!x->x_layout_warned){
                pd_error(x, "[csound~]: orchestra has %d in, %d out; object has "
                    "%d in, %d out. Rebuild the object to update.",
                    nin, nout, x->x_num_in, x->x_num_out);
                x->x_layout_warned = 1;
            }
        }
    }
    canvas_update_dsp();
}

static void csound_bang_tick(t_csound *x){
    outlet_bang(x->x_bangout);
}

static void csound_free(t_csound *x){
    clock_free(x->x_dspclock);
    clock_free(x->x_bangclock);
    free_cmdl(x->x_cmdl, x->x_argnum);
    if(x->x_iochannels != NULL)
        destroy_channels(x->x_iochannels);
    if(x->x_orc != NULL)
        free(x->x_orc);
    if(x->x_file != NULL)
        free(x->x_file);
    if(x->x_editor != NULL)
        elsefile_free(x->x_editor);
    free_midi_queue(x);
    if(x->x_ins != NULL)
        free(x->x_ins);
    if(x->x_outs != NULL)
        free(x->x_outs);
    if(x->x_csound != NULL)
        csoundDestroy(x->x_csound);
    free(x->x_csmess);
}

static void *csound_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    int i;
    t_csound *x = (t_csound *) pd_new(csound_class);
    x->x_csound = NULL;
    if(csound_api_loaded){
        csoundInitialize(CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT);
        x->x_csound = (CSOUND *) csoundCreate(x, NULL);
    }
    x->x_orc = NULL;
    x->x_file = NULL;
    x->x_num_in = x->x_num_out = 1;
    x->x_cap = CS_INIT_CHANS;
    x->x_ins = calloc(x->x_cap, sizeof(*x->x_ins));
    x->x_outs = calloc(x->x_cap, sizeof(*x->x_outs));
    x->x_mc = x->x_fixed = 0;
    x->x_check_pending = 0;
    x->x_layout_warned = 0;
    x->x_result = 1;
    x->x_run = 0;
    x->x_cmdl = NULL;
    x->x_argnum = 0;
    x->x_iochannels = NULL;
    x->x_ctlout = NULL;
    x->x_mq = NULL;
    x->x_csmess = malloc(MAXMESSTRING);
    x->x_verbose = 0;
    x->x_canvas = canvas_getcurrent();
    x->x_editor = elsefile_new_raw((t_pd *)x, NULL, NULL, NULL, NULL, csound_editor_text);
    x->x_dspclock = clock_new(x, (t_method)csound_dsp_tick);
    x->x_bangclock = clock_new(x, (t_method)csound_bang_tick);
    csound_set_callbacks(x);
    while(ac && av->a_type == A_SYMBOL){ // flags
        t_symbol *sym = atom_getsymbol(av);
        if(sym == gensym("-mc")){
            x->x_mc = 1;
            ac--, av++;
        }
        else if(sym == gensym("-v")){
            x->x_verbose = 1;
            ac--, av++;
        }
        else if(sym == gensym("-run")){
            x->x_run = 1;
            ac--, av++;
        }
        else if(sym == gensym("-chin")){
            if(ac > 1 && av[1].a_type == A_FLOAT){
                x->x_fixed = 1;
                x->x_num_in = csound_clip_chans(atom_getint(&av[1]));
                ac-=2, av+=2;
            } else break;
        }
        else if(sym == gensym("-chout")){
            if(ac > 1 && av[1].a_type == A_FLOAT){
                x->x_fixed = 1;
                x->x_num_out = csound_clip_chans(atom_getint(&av[1]));
                ac-=2, av+=2;
            } else break;
        }
        else if(sym == gensym("-ch")){
            if(ac > 1 && av[1].a_type == A_FLOAT){
                x->x_fixed = 1;
                int ch = csound_clip_chans(atom_getint(&av[1]));
                x->x_num_in = x->x_num_out = ch;
                ac-=2, av+=2;
            } else break;
        }
        else
            break;
    }
    if(ac){
        csound_set_cmdl(x, ac, av);
        if(x->x_csound == NULL)
            csound_require(x);
        else if(csound_start(x)){
            if(x->x_fixed)
                csound_check_layout(x, 0);
            else{
                int nin = csoundGetChannels(x->x_csound, 1);
                int nout = csoundGetChannels(x->x_csound, 0);
                csound_ensure_cap(x, nin > nout ? nin : nout);
                x->x_num_in = csound_clip_chans(nin);
                x->x_num_out = csound_clip_chans(nout);
            }
        }
    }
    if(!x->x_mc){
        for(i = 1; i < x->x_num_in; i++)
            inlet_new(&x->x_obj, &x->x_obj.ob_pd, gensym("signal"), gensym("signal"));
    }
    for(i = 0; i < (x->x_mc ? 1 : x->x_num_out); i++)
        outlet_new(&x->x_obj, gensym("signal"));
    x->x_ctlout = outlet_new(&x->x_obj, gensym("list"));
    x->x_bangout = outlet_new(&x->x_obj, gensym("bang"));
    return(void *)x;
}

static void csound_version(t_csound *x){
    if(!csound_require(x))
        return;
    int v1 = csoundGetVersion();
    int v2 = (v1 / 10) % 100;
    int v3 = v1 % 10;
    post("[csound~] is using the Csound %d.%02d.%d API\n", v1 / 1000, v2, v3);
}

PUBLIC void csound_tilde_setup(void){
    csound_load_library();
    csound_class = class_new(gensym("csound~"), (t_newmethod) csound_new,
        (t_method) csound_free, sizeof(t_csound), CLASS_MULTICHANNEL, A_GIMME, 0);
    CLASS_MAINSIGNALIN(csound_class, t_csound, x_f);
    class_addmethod(csound_class, (t_method) csound_dsp, gensym("dsp"), A_CANT, 0);
    class_addbang(csound_class, csound_run);
    class_addmethod(csound_class, (t_method) csound_run, gensym("run"), 0);
    class_addmethod(csound_class, (t_method) csound_stop, gensym("stop"), 0);
    class_addmethod(csound_class, (t_method) csound_event, gensym("event"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_reset, gensym("reset"), 0);
    class_addmethod(csound_class, (t_method) csound_rewind, gensym("rewind"), 0);
    class_addmethod(csound_class, (t_method) csound_open, gensym("open"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_offset, gensym("offset"), A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_channel, gensym("set"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_control, gensym("control"), A_DEFSYMBOL, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_set_channel, gensym("chnset"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_verbose, gensym("verbose"), A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_tabset, gensym("tabset"), A_DEFSYMBOL, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_tabget, gensym("tabget"),  A_DEFSYMBOL, A_DEFFLOAT, 0);
// MIDI
    class_addfloat(csound_class, csound_float);
    class_addlist(csound_class, csound_noteon);
    class_addmethod(csound_class, (t_method) csound_noteon, gensym("note"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_noteon, gensym("noteon"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_noteoff, gensym("noteoff"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_ctl, gensym("ctl"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_pgm, gensym("pgm"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_polytouch, gensym("polytouch"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_touch, gensym("touch"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_bend, gensym("bend"), A_GIMME, 0);
//
    class_addmethod(csound_class, (t_method) csound_compile, gensym("compile"), A_DEFSYMBOL, 0);
    class_addmethod(csound_class, (t_method) csound_version, gensym("version"), 0);
    class_addmethod(csound_class, (t_method) csound_click, gensym("click"),
        A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, 0);
    elsefile_setup(csound_class, 0);
}
