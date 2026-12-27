/*
  Copyright (C) 2005-2024 Victor Lazzarini
  MIDI functionality (c) 2008 Peter Brinkmann

  [csound~]: a PD object that embeds CSound into Pure Data. There's
  no need to install CSound, it is statically linked!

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
#include <m_pd.h>
#include <csound.h>

#define CS_MAX_CHANS 64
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
    t_float   f;
    t_sample *outs[CS_MAX_CHANS];
    t_sample *ins[CS_MAX_CHANS];
    int     vsize;
    int     chans;
    int     pksmps;
    int     pos;
    int     end;
    int     numlets;
    int     result;
    int     run;
    int     ver;
    int     argnum;
    int     messon;
    char    **cmdl;
    channelname *iochannels;
    t_outlet *ctlout;
    t_outlet *bangout;
    CSOUND   *csound;
    char     *csmess;
    t_symbol *curdir;
    midi_queue *mq;
    char *orc;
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
  midi_queue *mq = x->mq;                                               \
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

static int set_channel_value(t_csound *x, t_symbol *channel, MYFLT value);
static MYFLT get_channel_value(t_csound *x, char *channel);
static channelname *create_channel(channelname *ch, char *channel);
static void destroy_channels(channelname *ch);
static void in_channel_value_callback(CSOUND *csound, const char *name, void *val, const void *channelType);
static void out_channel_value_callback(CSOUND *csound, const char *name, void *val, const void *channelType);
static void csound_event(t_csound *x, t_symbol *s, int ac, t_atom *av);
static void csound_run(t_csound *x, t_floatarg f);
static void csound_offset(t_csound *x, t_floatarg f);
static void csound_reset(t_csound *x);
static void csound_rewind(t_csound *x);
static void csound_open(t_csound *x, t_symbol *s, int ac, t_atom *av);
static void *csound_new(t_symbol *s, int ac, t_atom *av);
static void csound_free(t_csound *x);
static void csound_dsp(t_csound *x, t_signal **sp);
static t_int *csound_perform(t_int *w);
static void csound_channel(t_csound *x, t_symbol *s, int ac, t_atom *av);
static void csound_control(t_csound *x, t_symbol *s,t_float f);
static void csound_set_channel(t_csound *x, t_symbol *s, int ac, t_atom *av);
static void message_callback(CSOUND *,int attr, const char *format,va_list valist);
static void csound_mess(t_csound *x, t_floatarg f);
static void csound_midi(t_csound *, t_symbol *, int, t_atom *);
static void csound_noteon(t_csound *, t_floatarg, t_floatarg, t_floatarg);
static void csound_noteoff(t_csound *, t_floatarg, t_floatarg, t_floatarg);
static void csound_cc(t_csound *, t_floatarg, t_floatarg, t_floatarg);
static void csound_pgm(t_csound *, t_floatarg, t_floatarg);
static void csound_polytouch(t_csound *, t_floatarg, t_floatarg, t_floatarg);
static void csound_touch(t_csound *, t_floatarg, t_floatarg);
static void csound_bend(t_csound *, t_floatarg, t_floatarg);
static int open_midi_callback(CSOUND *cs, void **userData, const char *dev);
static int read_midi_callback(CSOUND *cs, void *userData, unsigned char *mbuf, int nbytes);
static int close_midi_callback(CSOUND *cs, void *userData);
static void csound_tabset(t_csound *x, t_symbol *tab, t_float f);
static void csound_tabget(t_csound *x, t_symbol *tab, t_float f);
static void csound_compile(t_csound *x,  t_symbol *orc);

int isCsoundFile(char *in){
    const char *extensions[6] = {".csd", ".orc", ".sco",".CSD",".ORC",".SCO"};
    int len = strlen(in), i;
    for(i = 0; i < len; i++, in++){
        if(*in == '.')
            break;
    }
    if(*in == '.'){
        for(i = 0; i < 6; i++)
            if(!strcmp(in, extensions[i]))
                return(1);
    }
    return(0);
}

static void free_cmdl(char **cmdl, int argnum){
    if(cmdl == NULL)
        return;
    for(int i = 1; i < argnum; i++)
        free(cmdl[i]);
    free(cmdl);
}

static t_int *csound_perform(t_int *w){
    t_csound *x = (t_csound *) w[1];
    int   size = x->vsize;
    int   pos = x->pos;
    int   posn = pos;
    t_float scal = csoundGet0dBFS(x->csound);
    int   pksmps = x->pksmps;
    int   numlets = x->numlets;
    int   chans = x->chans, samps;
    t_sample *out[CS_MAX_CHANS], *in[CS_MAX_CHANS];
    int   i, n, end = x->end, run = x->run;
    const MYFLT *csout;
    MYFLT *csin;
    csout = csoundGetSpout(x->csound);
    csin = csoundGetSpin(x->csound);
    if(csin == NULL || csout == NULL){
        for(i = 0; i < numlets; i++)
            for(n = 0; n < size; n++)
                x->outs[i][n] = 0.f;
        return(t_int *)(w + 2);
    }
    for(i = 0; i < numlets; i++){
        in[i] = x->ins[i];
        out[i] = x->outs[i];
    }
    samps = pksmps * chans;
    for(i = 0; i < size; i++){
        if(run && end == 0){
            if(pos == samps){
                if((end = csoundPerformKsmps(x->csound)) != 0)
                    outlet_bang(x->bangout);
                pos = 0;
                posn = 0;
            }
            for(n = 0; n < numlets; n++){
                if(n < chans)
                    csin[posn] = (MYFLT) in[n][i] * scal;
                posn++;
            }
            for(n = 0; n < numlets; n++){
                out[n][i] = (t_sample) (n < chans ? csout[pos] / scal : 0.0);
                pos++;
            }
        }
        else
            for(n = 0; n < numlets; n++)
                out[n][i] = 0.f;
    }
    x->end = end;
    x->pos = pos;
    return(t_int *)(w + 2);
}

static void csound_dsp(t_csound *x, t_signal **sp){
    int i, numlets = x->numlets;
    x->vsize = sp[0]->s_n;
    for(i = 0; i < numlets; i++){
        x->ins[i] = (t_sample *) sp[i]->s_vec;
        x->outs[i] = (t_sample *) sp[i + numlets]->s_vec;
    }
    if(!x->result)
        dsp_add((t_perfroutine)csound_perform, 1, x);
    else
        post("[csound~] warning: orchestra not compiled");
}

static void csound_event(t_csound *x, t_symbol *s, int ac, t_atom *av){
    char *evt, tmp[MAXPDSTRING];
    int i, siz = 0, len = 0;
    if(x->result)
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
    csoundEventString(x->csound, evt, 1);
    free(evt);
}

static void csound_reset(t_csound *x){
    if(x->cmdl != NULL){
        csoundReset(x->csound);
        csoundSetHostAudioIO(x->csound);
        csoundSetMessageCallback(x->csound, message_callback);
        csoundSetExternalMidiInOpenCallback(x->csound, open_midi_callback);
        csoundSetExternalMidiReadCallback(x->csound, read_midi_callback);
        csoundSetExternalMidiInCloseCallback(x->csound, close_midi_callback);
        x->result = csoundCompile(x->csound, x->argnum, (const char **)x->cmdl);
        if(!x->result)
            x->result = csoundStart(x->csound);
        if(!x->result){
            x->end = 0;
            x->pos = 0;
            x->chans = csoundGetChannels(x->csound, 0);
            x->pksmps = csoundGetKsmps(x->csound);
        }
    }
}

static void csound_rewind(t_csound *x){
    if(!x->result){
        csoundSetScoreOffsetSeconds(x->csound, (MYFLT) 0);
        csoundRewindScore(x->csound);
        csoundSetScorePending(x->csound, 1);
        x->end = 0;
        x->pos = 0;
    }
    else
        post("[csound~] warning: not compiled");
}

static void csound_open(t_csound *x, t_symbol *s, int ac, t_atom *av){
    char  **cmdl;
    int     i;
    free_cmdl(x->cmdl, x->argnum);
    csoundReset(x->csound);
    csoundSetMessageCallback(x->csound, message_callback);
    x->result = 1;
    cmdl = (char **) malloc(sizeof(char *) * (ac + 3));
    cmdl[0] = "csound";
    for(i = 1; i < ac + 1; i++){
        cmdl[i] = strdup(atom_getsymbol(&av[i - 1])->s_name);
        if(*cmdl[i] != '-' && isCsoundFile(cmdl[i])){
#ifndef WIN32
            if(*cmdl[i] != '/')
#else
            if(cmdl[i][1] != ':')
#endif
            {
                char *tmp = cmdl[i];
                cmdl[i] = (char *)malloc(strlen(tmp) + strlen(x->curdir->s_name) + 2);
                strcpy(cmdl[i], x->curdir->s_name);
                strcat(cmdl[i],"/");
                strcat(cmdl[i],tmp);
                post("%s", cmdl[i]);
                free(tmp);
            }
        }
        post("%s", cmdl[i]);
    }
    cmdl[i] = "-d";
    x->argnum = ac + 2;
    x->cmdl = cmdl;
    csoundSetHostAudioIO(x->csound);
    csoundSetExternalMidiInOpenCallback(x->csound, open_midi_callback);
    csoundSetExternalMidiReadCallback(x->csound, read_midi_callback);
    csoundSetExternalMidiInCloseCallback(x->csound, close_midi_callback);
    x->run = 0;
    x->result = csoundCompile(x->csound, x->argnum, (const char **)cmdl);
    if(!x->result)
        x->result = csoundStart(x->csound);
    if(!x->result){
        x->end = 0;
        x->chans = csoundGetChannels(x->csound, 0);
        x->pksmps = csoundGetKsmps(x->csound);
        x->pos = 0;
        csoundSetHostData(x->csound, x);
        if(x->chans != x->numlets)
            post("[csound~] warning: number of orchestra channels (%d)\n"
                 "does not match number of PD in/outlets (%d)\n"
                 "some channels will be muted", x->chans, x->numlets);
        x->run = 1;
    }
    else
        post("[csound~] warning: could not compile");
}

static void csound_run(t_csound *x, t_floatarg f){
    x->run = (int)f;
    post("[csound~] run: %d", x->run);
}

static void csound_tabset(t_csound *x, t_symbol *tab, t_float f){
    t_garray *pdarray;
    MYFLT    *cstable;
    t_word *pdarray_vec;
    int   cstabsize, i, size;
    int   pdarraysize;
    cstabsize = csoundGetTable(x->csound, &cstable, (int) f);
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
    cstabsize = csoundGetTable(x->csound, &cstable, (int) f);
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

static void csound_compile(t_csound *pp,  t_symbol *orc){
    int size = 0;
    char c;
    char *orcfile;
    FILE *fp;
    if(pp->orc != NULL)
        free(pp->orc);
    pp->orc = strdup(orc->s_name);
#ifndef WIN32
    if(*(pp->orc) != '/')
#else
    if(*(pp->orc) != ':')
#endif
    {
        orcfile = (char *) malloc(strlen(pp->orc) + strlen(pp->curdir->s_name) + 2);
        strcpy(orcfile, pp->curdir->s_name);
        strcat(orcfile,"/");
        strcat(orcfile,pp->orc);
    }
    else
        orcfile = pp->orc;
    post("%s", orcfile);

    fp = fopen(orcfile, "rb");
    if(orcfile != pp->orc)
        free(orcfile);
    if(fp != NULL){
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
                csoundCompileOrc(pp->csound, orctex, 1); // asynchronous
            }
            free(orctex);
        }
        fclose(fp);
    }
    else
        post("[csound~]: could not open %s \n", pp->orc);
}

static void csound_offset(t_csound *x, t_floatarg f){
    csoundSetScoreOffsetSeconds(x->csound, (MYFLT) f);
}

static int set_channel_value(t_csound *x, t_symbol *channel, MYFLT value){
    channelname *ch = x->iochannels;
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
    ch = x->iochannels;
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
    char    chs[64];
    for(i = 0; i < ac; i++){
        atom_string(&av[i], chs, 64);
        x->iochannels = create_channel(x->iochannels, chs);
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
    outlet_list(x->ctlout, gensym("list"), 2, at);
}

static void csound_set_channel(t_csound *x, t_symbol *s, int ac, t_atom *av){
    CSOUND *csound = x->csound;
    char chn[64];
    for(int i = 0; i < ac; i+=2){
        atom_string(&av[i], chn, 64);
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

static void csound_mess(t_csound *x, t_floatarg f){
    x->messon = (int) f;
}

static void message_callback(CSOUND *csound, int attr, const char *format,va_list valist){
    int i;
    t_csound *x = (t_csound *) csoundGetHostData(csound);
    if(x->csmess != NULL){
        vsnprintf(x->csmess, MAXMESSTRING, format, valist);
        for(i = 0; i < MAXMESSTRING; i++)
            if(x->csmess[i] == '\0'){
                if(i > 0)
                    x->csmess[i-1] = ' ';
                break;
            }
        if(x->messon)
            post("%s", x->csmess);
    }
}

static int open_midi_callback(CSOUND *cs, void **userData, const char *dev){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    midi_queue *mq = (midi_queue *) malloc(sizeof(midi_queue));
    if(mq == NULL){
        pd_error(x, "[csound~]: unable to allocate memory for MIDI queue");
        return(-1);
    }
    mq->writep = mq->readp = 0;
    x->mq = mq;
    post("[csound~]: MIDI in opened");
    return(0);
}

static int close_midi_callback(CSOUND *cs, void *userData){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    free(x->mq);
    x->mq = NULL;
    post("[csound~]: MIDI in closed");
    return(0);
}

static int read_midi_callback(CSOUND *cs, void *userData, unsigned char *mbuf, int nbytes){
    t_csound *x = (t_csound *) csoundGetHostData(cs);
    midi_queue *mq = x->mq;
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

static void csound_midi(t_csound *x, t_symbol *s, int ac, t_atom *av){
    MIDI_COMMON;
    for(int i = 0; i < ac; i++){
        if(av[i].a_type != A_FLOAT){
            pd_error(x, "[csound~]: MIDI parameter of wrong type");
            return;
        }
        MIDI_DATA(atom_getfloat(&av[i]), 0xff, "value");
    }
    MIDI_FINISH;
}

static void csound_noteon(t_csound *x, t_floatarg note, t_floatarg vel, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0x90);
    MIDI_DATA(note, 0x7f, "note");
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_noteoff(t_csound *x, t_floatarg note, t_floatarg vel, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0x80);
    MIDI_DATA(note, 0x7f, "note");
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_cc(t_csound *x, t_floatarg value, t_floatarg ctrl, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0xb0);
    MIDI_DATA(ctrl, 0x7f, "controller");
    MIDI_DATA(value, 0x7f, "value");
    MIDI_FINISH;
}

static void csound_pgm(t_csound *x, t_floatarg pgm, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0xc0);
    MIDI_DATA(pgm, 0x7f, "program");
    MIDI_FINISH;
}

static void csound_polytouch(t_csound *x, t_floatarg note, t_floatarg vel, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0xa0);
    MIDI_DATA(note, 0x7f, "note");
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_touch(t_csound *x, t_floatarg vel, t_floatarg ch){
    MIDI_COMMON;
    MIDI_COMMAND(ch, 0xd0);
    MIDI_DATA(vel, 0x7f, "velocity");
    MIDI_FINISH;
}

static void csound_bend(t_csound *x, t_floatarg bend, t_floatarg ch){
    MIDI_COMMON;
    int b = (int) bend;
    MIDI_COMMAND(ch, 0xe0);
    MIDI_DATA(b & 0x7f, 0x7f, "pitch bend lsb");
    MIDI_DATA(b >> 7, 0x7f, "pitch bend msb");
    MIDI_FINISH;
}

static void csound_free(t_csound *x){
    free_cmdl(x->cmdl, x->argnum);
    if(x->iochannels != NULL)
        destroy_channels(x->iochannels);
    if(x->orc != NULL)
        free(x->orc);
    if(x->csound != NULL)
        csoundDestroy(x->csound);
    free(x->csmess);
}

static void *csound_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    char  **cmdl;
    int     i;
    t_csound *x = (t_csound *) pd_new(csound_class);
    csoundInitialize(CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT);
    x->csound = (CSOUND *) csoundCreate(x, NULL);
    outlet_new(&x->x_obj, gensym("signal"));
    x->orc = NULL;
    x->numlets = 1;
    x->result = 1;
    x->run = 1;
    x->chans = 1;
    x->cmdl = NULL;
    x->argnum = 0;
    x->iochannels = NULL;
    x->csmess = malloc(MAXMESSTRING);
    x->messon = 1;
    x->curdir = canvas_getcurrentdir();
    if(ac == 1 && av[0].a_type == A_FLOAT){
        x->numlets = atom_getint(&av[0]);
        if(x->numlets > CS_MAX_CHANS)
            x->numlets = CS_MAX_CHANS;
        for(i = 1; i < x->numlets && i < CS_MAX_CHANS; i++){
            inlet_new(&x->x_obj, &x->x_obj.ob_pd, gensym("signal"), gensym("signal"));
            outlet_new(&x->x_obj, gensym("signal"));
        }
    }
    else if(ac > 0){
        cmdl = (char **) malloc(sizeof(char *) * (ac + 3));
        cmdl[0] = "csound";
        for(i = 1; i < ac + 1; i++){
            char tmp[MAXPDSTRING];
            atom_string(&av[i - 1], tmp, MAXPDSTRING);
            cmdl[i] = strdup(tmp);
            if(*cmdl[i] != '-' && isCsoundFile(cmdl[i])){
#ifndef WIN32
                if(*cmdl[i] != '/')
#else
                if(cmdl[i][1] != ':')
#endif
                {
                    char *tmp = cmdl[i];
                    cmdl[i] = (char *) malloc(strlen(tmp) + strlen(x->curdir->s_name) + 2);
                    strcpy(cmdl[i], x->curdir->s_name);
                    strcat(cmdl[i],"/");
                    strcat(cmdl[i],tmp);
                    post("%s", cmdl[i]);
                    free(tmp);
                }
            }
            post("%s", cmdl[i]);
        }
        cmdl[i] = strdup("-d");
        x->argnum = ac + 2;
        x->cmdl = cmdl;
        csoundSetHostAudioIO(x->csound);
        csoundSetInputChannelCallback(x->csound, in_channel_value_callback);
        csoundSetOutputChannelCallback(x->csound, out_channel_value_callback);
        csoundSetHostMIDIIO(x->csound);
        csoundSetExternalMidiInOpenCallback(x->csound, open_midi_callback);
        csoundSetExternalMidiReadCallback(x->csound, read_midi_callback);
        csoundSetExternalMidiInCloseCallback(x->csound, close_midi_callback);
        csoundSetMessageCallback(x->csound, message_callback);
        x->result = csoundCompile(x->csound, x->argnum, (const char **)cmdl);
        if(!x->result)
            x->result = csoundStart(x->csound);
        if(!x->result){
            x->end = 0;
            x->chans = csoundGetChannels(x->csound, 0);
            x->pksmps = csoundGetKsmps(x->csound);
            x->numlets = x->chans;
            if(x->numlets > CS_MAX_CHANS)
                x->numlets = CS_MAX_CHANS;
            for(i = 1; i < x->numlets && i < CS_MAX_CHANS; i++)
                inlet_new(&x->x_obj, &x->x_obj.ob_pd, gensym("signal"), gensym("signal"));
            for(i = 1; i < x->numlets && i < CS_MAX_CHANS; i++)
                outlet_new(&x->x_obj, gensym("signal"));
            x->pos = 0;
        }
        else
            post("[csound~] warning: could not compile");
    }
    x->ctlout = outlet_new(&x->x_obj, gensym("list"));
    x->bangout = outlet_new(&x->x_obj, gensym("bang"));
    return(void *)x;
}

PUBLIC void csound_tilde_setup(void){
    csound_class = class_new(gensym("csound~"), (t_newmethod) csound_new,
        (t_method) csound_free, sizeof(t_csound), CLASS_DEFAULT, A_GIMME, 0);
    CLASS_MAINSIGNALIN(csound_class, t_csound, f);
    class_addmethod(csound_class, (t_method) csound_dsp, gensym("dsp"), A_CANT, 0);
    class_addmethod(csound_class, (t_method) csound_event, gensym("event"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_reset, gensym("reset"), 0);
    class_addmethod(csound_class, (t_method) csound_rewind, gensym("rewind"), 0);
    class_addmethod(csound_class, (t_method) csound_open, gensym("open"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_run, gensym("run"), A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_offset, gensym("offset"), A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_channel, gensym("set"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_control, gensym("control"), A_DEFSYMBOL, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_set_channel, gensym("chnset"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_mess, gensym("messages"), A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_tabset, gensym("tabset"), A_DEFSYMBOL, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_tabget, gensym("tabget"),  A_DEFSYMBOL, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_midi, gensym("midi"), A_GIMME, 0);
    class_addmethod(csound_class, (t_method) csound_noteon, gensym("noteon"), A_DEFFLOAT,
        A_DEFFLOAT, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_noteoff, gensym("noteoff"), A_DEFFLOAT, A_DEFFLOAT,
        A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_cc, gensym("ctlchg"), A_DEFFLOAT, A_DEFFLOAT,
        A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_pgm, gensym("pgmchg"), A_DEFFLOAT, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_polytouch, gensym("polytouch"), A_DEFFLOAT, A_DEFFLOAT,
        A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_touch, gensym("touch"), A_DEFFLOAT, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_bend, gensym("bend"), A_DEFFLOAT, A_DEFFLOAT, 0);
    class_addmethod(csound_class, (t_method) csound_compile, gensym("compile"), A_DEFSYMBOL, 0);
    {
        int v1 = csoundGetVersion();
        int v2 = (v1 / 10) % 100;
        int v3 = v1 % 10;
        post("[csound~] is using the Csound %d.%02d.%d API\n", v1 / 1000, v2, v3);
    }
}
