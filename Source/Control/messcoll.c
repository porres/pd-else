// based on cyclone/coll Copyright (c) 2002-2005 krzYszcz and others.
#include <stdio.h>
#include <string.h>
#include "m_pd.h"
#include "g_canvas.h"
#include "elsefile.h"

#include <pthread.h>
#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

// LATER make sure that ``reentrancy protection hack'' is really working...
enum{COLL_HEADRESET, COLL_HEADNEXT, COLL_HEADPREV, COLL_HEADDELETED};

typedef struct _collelem{
    int                e_hasnumkey;
    int                e_numkey;
    t_symbol          *e_symkey;
    struct _collelem  *e_prev;
    struct _collelem  *e_next;
    int                e_size;
    t_atom            *e_data;
}t_messcollelem;

typedef struct _collcommon{
    t_pd            c_pd;
    struct _coll   *c_refs;         // used in read-banging and dirty flag handling
    int             c_increation;
    unsigned int    c_relinks;      // bumped when elements are added, removed or moved
    int             c_busy;         // outputs in progress
    int             c_fileoninit;   // file loaded on initialization
    int             c_keepflag;     // common field (CHECKED in 'TEXT' files)
    t_symbol       *c_filename;     // CHECKED common for all, read and write
    t_canvas       *c_lastcanvas;
    t_elsefile     *c_filehandle;
    t_messcollelem *c_first;
    t_messcollelem *c_last;
    t_messcollelem *c_head;
    int             c_headstate;
}t_messcollcommon;

typedef struct _colljob{ // a threaded 'read' or 'write' request
    struct _colljob *j_next;
    t_symbol        *j_fn;
    t_binbuf        *j_bb;      // the data to write, 0 for a read
    char            *j_text;    // what a read loaded
    int              j_size;
    int              j_done;
    int              j_fail;
    char             j_path[MAXPDSTRING];
}t_colljob;

typedef struct _collwatch{ // owner is cleared if a notification to another [messcoll] frees it
    struct _coll *owner;
    struct _collwatch *previous;
}t_collwatch;

typedef struct _coll{
    t_object            x_obj;
#ifdef PDINSTANCE
    t_pdinstance       *x_pdinstance;
#endif
    t_canvas           *x_canvas;
    t_symbol           *x_name;
    t_messcollcommon   *x_common;
    t_elsefile         *x_filehandle;
    t_outlet           *x_keyout;
    t_outlet           *x_info_out;
    t_symbol           *x_bindsym;
    t_collwatch        *x_watch;
    int                 x_filearg;
    int                 x_is_opened;
    int                 x_threaded;
    int                 x_initread; // if we're reading a file for the first time
    int                 x_filebang; // if we're expecting to bang out 3rd outlet
    struct _coll       *x_next;
// for thread-unsafe file i/o operations added by Ivica Ico Bukvic
    t_clock            *x_clock;
    pthread_t           unsafe_t;
    pthread_mutex_t     unsafe_mutex;
    pthread_cond_t      unsafe_cond;
    t_int               x_keep;
    t_int               threaded;   // used to decide whether this should be a threaded instance
    t_colljob          *x_jobs;     // requests in order, guarded by unsafe_mutex
    int                 x_quit;
}t_messcoll;

static t_class *messcoll_class;
static t_class *messcollcommon_class;
static void collcommon_notify(t_messcollcommon *cc, t_symbol *s);

static void coll_watch(t_messcoll *x, t_collwatch *watch){
    watch->owner = x;
    watch->previous = x->x_watch;
    x->x_watch = watch;
}

static int coll_unwatch(t_collwatch *watch){
    if(!watch->owner)
        return 0;
    watch->owner->x_watch = watch->previous;
    return 1;
}

static int coll_inrange(t_float f){ // (int)f is undefined outside int, and for NaN
    return(f >= -2147483648. && f < 2147483648.);
}

static int coll_checkint(t_pd *x, t_float f, int *valuep, t_symbol *mess){
    if((*valuep = coll_inrange(f) ? (int)f : 0) == f)
        return(1);
    else{
        if(mess == &s_float)
            pd_error(x, "[messcoll]: \"noninteger float\" is not a valid address");
        else if(mess)
            pd_error(x, "[messcoll]: \"%s\" has an invalid \"noninteger float\" address", mess->s_name);
        return(0);
    }
}

static void coll_tick(t_messcoll *x){
    if(x->x_filebang && x->x_initread){
        x->x_initread = 0;
        outlet_anything(x->x_info_out, gensym("doneread"), 0, NULL);
        x->x_filebang = 0;
    };
}

static t_messcollelem *collelem_new(int ac, t_atom *av, int *np, t_symbol *s){
    t_messcollelem *ep = (t_messcollelem *)getbytes(sizeof(*ep));
    if((ep->e_hasnumkey = (np != 0)))
        ep->e_numkey = *np;
    ep->e_symkey = s;
    ep->e_prev = ep->e_next = 0;
    if((ep->e_size = ac)){
        t_atom *ap = getbytes(ac * sizeof(*ap));
        ep->e_data = ap;
        if(av) while(ac--)
            *ap++ = *av++;
        else while(ac--){
            SETFLOAT(ap, 0);
            ap++;
        }
    }
    else
        ep->e_data = 0;
    return(ep);
}

static void collelem_free(t_messcollelem *ep){
    if(ep->e_data)
        freebytes(ep->e_data, ep->e_size * sizeof(*ep->e_data));
    freebytes(ep, sizeof(*ep));
}

static t_messcollelem *collcommon_numkey(t_messcollcommon *cc, int numkey){
    t_messcollelem *ep;
    for(ep = cc->c_first; ep; ep = ep->e_next)
    if(ep->e_hasnumkey && ep->e_numkey == numkey)
        return(ep);
    return(0);
}

static t_messcollelem *collcommon_symkey(t_messcollcommon *cc, t_symbol *symkey){
    t_messcollelem *ep;
    for(ep = cc->c_first; ep; ep = ep->e_next)
    if(ep->e_symkey == symkey)
        return(ep);
    return(0);
}

static void collcommon_dirty(t_messcollcommon *cc){
    if(cc->c_keepflag){
        t_messcoll *x;
        for(x = cc->c_refs; x; x = x->x_next)
            if(x->x_canvas)
                canvas_dirty(x->x_canvas, 1);
    }
}

static void collcommon_modified(t_messcollcommon *cc, int relinked){
    if(relinked) // also while c_increation: then a 'read' frees the elements
        cc->c_relinks++;
    if(cc->c_increation)
        return;
    collcommon_dirty(cc);
}

// atomic collcommon modifiers: clearall, delete, replace, putafter
static void collcommon_clearall(t_messcollcommon *cc){
    if(cc->c_first){
        t_messcollelem *ep1 = cc->c_first, *ep2;
        do{
            ep2 = ep1->e_next;
            collelem_free(ep1);
        }
        while((ep1 = ep2));
            cc->c_first = cc->c_last = 0;
        cc->c_head = 0;
        cc->c_headstate = COLL_HEADRESET;
        collcommon_modified(cc, 1);
    }
}

static void collcommon_delete(t_messcollcommon *cc, t_messcollelem *ep){
    if(ep->e_prev)
        ep->e_prev->e_next = ep->e_next;
    else
        cc->c_first = ep->e_next;
    if(ep->e_next)
        ep->e_next->e_prev = ep->e_prev;
    else
        cc->c_last = ep->e_prev;
    if(cc->c_head == ep){
        cc->c_head = ep->e_next;  // asymmetric, LATER rethink
        cc->c_headstate = COLL_HEADDELETED;
    }
    collelem_free(ep);
    collcommon_modified(cc, 1);
}

static void collcommon_replace(t_messcollcommon *cc, t_messcollelem *ep, int ac, t_atom *av, int *np, t_symbol *s){
    if((ep->e_hasnumkey = (np != 0)))
    ep->e_numkey = *np;
    ep->e_symkey = s;
    if(ac){
        int i = ac;
        t_atom *ap;
        if(ep->e_data){
            if(ep->e_size != ac)
                ap = resizebytes(ep->e_data, ep->e_size * sizeof(*ap), ac * sizeof(*ap));
            else ap = ep->e_data;
        }
        else
            ap = getbytes(ac * sizeof(*ap));
        ep->e_data = ap;
        if(av) while(i --)
            *ap++ = *av++;
        else while(i --){
            SETFLOAT(ap, 0);
            ap++;
        }
    }
    else{
        if(ep->e_data)
            freebytes(ep->e_data, ep->e_size * sizeof(*ep->e_data));
        ep->e_data = 0;
    }
    ep->e_size = ac;
    collcommon_modified(cc, 0);
}

static void collcommon_putafter(t_messcollcommon *cc, t_messcollelem *ep, t_messcollelem *prev){
    if(prev){
        ep->e_prev = prev;
        if((ep->e_next = prev->e_next))
            ep->e_next->e_prev = ep;
        else
            cc->c_last = ep;
        prev->e_next = ep;
    }
    else if(cc->c_first || cc->c_last)
        bug("collcommon_putafter");
    else
        cc->c_first = cc->c_last = ep;
    collcommon_modified(cc, 1);
}

static t_messcollelem *collcommon_tonumkey(t_messcollcommon *cc, int numkey, int ac, t_atom *av, int replace){
    // collcommon_numkey checks existence of key
    t_messcollelem *old = collcommon_numkey(cc, numkey), *new;
    if(old && replace)
        collcommon_replace(cc, new = old, ac, av, &numkey, 0);
    else{
        new = collelem_new(ac, av, &numkey, 0);
        if(old){
            do
                if(old->e_hasnumkey)
                    //CHECKED incremented up to the last one; incompatible:
                    //  elements with numkey == 0 not incremented (a bug?)
                    old->e_numkey++;
                while((old = old->e_next));
        };
        // CHECKED negative numkey always put before the last element,
        // zero numkey always becomes the new head
        t_messcollelem *closest = 0, *ep;
        for(ep = cc->c_first; ep; ep = ep->e_next)
            closest = ep;
        collcommon_putafter(cc, new, closest);
    }
    return(new);
}

static t_messcollelem *collcommon_tosymkey(t_messcollcommon *cc, t_symbol *symkey, int ac, t_atom *av, int replace){
    t_messcollelem *old = collcommon_symkey(cc, symkey), *new;
    if(old && replace)
        collcommon_replace(cc, new = old, ac, av, 0, symkey);
    else
        collcommon_putafter(cc, new = collelem_new(ac, av, 0, symkey), cc->c_last);
    return(new);
}

// get data from editor window or file
static int collcommon_fromatoms(t_messcollcommon *cc, int ac, t_atom *av){
    int hasnumkey = 0, numkey;
    t_symbol *symkey = 0;
    int size = 0;
    t_atom *data = 0;
    int nlines = 0;
    cc->c_increation = 1;
    collcommon_clearall(cc);
    while(ac--){
        if(data){
            if(av->a_type == A_SEMI){
                t_messcollelem *ep = collelem_new(size, data, hasnumkey ? &numkey : 0, symkey);
                collcommon_putafter(cc, ep, cc->c_last);
                hasnumkey = 0;
                symkey = 0;
                data = 0;
                nlines++;
            } // let's try to ignore this and see what happens ????
/*            if(av->a_type == A_COMMA){ // CHECKED rejecting a comma
                collcommon_clearall(cc);  // LATER rethink
                cc->c_increation = 0;
                return (-nlines);
            }*/
            else
                size++;
        }
        else if(av->a_type == A_COMMA){
            size = 0;
            data = av + 1;
        }
        else if(av->a_type == A_SYMBOL)
            symkey = av->a_w.w_symbol;
        else if(av->a_type == A_FLOAT &&
            coll_checkint(0, av->a_w.w_float, &numkey, 0))
        hasnumkey = 1;
        else{
            post("[messcoll]: bad atom");
            collcommon_clearall(cc);  // LATER rethink
            cc->c_increation = 0;
            return (-nlines);
        }
        av++;
    }
    if(data){
        post("[messcoll]: incomplete");
        collcommon_clearall(cc);  // LATER rethink
        cc->c_increation = 0;
        return (-nlines);
    }
    cc->c_increation = 0;
    return(nlines);
}

static int collcommon_findfile(t_canvas *cv, t_symbol *fn, char *buf){ // puts fn's full path in buf
    char *bufptr;
    int fd = canvas_open(cv, fn->s_name, "", buf, &bufptr, MAXPDSTRING, 1);
    if(fd > 0){
        buf[strlen(buf)]='/';
        sys_close(fd);
        return(1);
    }
    post("[messcoll] file '%s' not found", fn->s_name);
    return(0);
}

static int collcommon_frombinbuf(t_messcollcommon *cc, t_binbuf *bb, t_symbol *fn, t_canvas *cv){
    int nlines = collcommon_fromatoms(cc, binbuf_getnatom(bb), binbuf_getvec(bb));
    if(nlines > 0){
        cc->c_lastcanvas = cv;
        cc->c_filename = fn;
    }
    else if(nlines < 0)
        post("[messcoll]: error in line %d of text file '%s'", 1 - nlines, fn->s_name);
    else
        post("[messcoll]: can't find file '%s'", fn->s_name);
    if(cc->c_refs)
        collcommon_modified(cc, 1);
    if(nlines > 0) // last: a receiver can rename or delete users, or free cc
        collcommon_notify(cc, gensym("doneread"));
    return(nlines);
}

static int collcommon_doread(t_messcollcommon *cc, t_symbol *fn, t_canvas *cv){
    t_binbuf *bb;
    int nlines = 0;
    if(!fn && !(fn = cc->c_filename))  // !fn: 'readagain'
        return(0);
    char buf[MAXPDSTRING];
    if(!collcommon_findfile(cv, fn, buf))
        return(0);
    if(!cc->c_refs){
        // loading during object creation --
        //  avoid binbuf_read()'s complaints, LATER rethink */
        FILE *fp;
        char fname[MAXPDSTRING];
        sys_bashfilename(buf, fname);
        if(!(fp = fopen(fname, "r")))
            return(0);
        fclose(fp);
    }
    bb = binbuf_new();
    if(binbuf_read(bb, buf, "", 0))
        post("[messcoll]: can't find file '%s'", fn->s_name);
    else if(!binbuf_read(bb, buf, "", 0))
        nlines = collcommon_frombinbuf(cc, bb, fn, cv);
    binbuf_free(bb);
    return(nlines);
}

static void collcommon_readhook(t_pd *z, t_symbol *fn, int ac, t_atom *av){
    (void)ac;
    (void)av;
    t_messcollcommon *cc = (t_messcollcommon *)z;
    collcommon_doread(cc, fn, cc->c_refs ? cc->c_refs->x_canvas : 0);
}

static void collcommon_tobinbuf(t_messcollcommon *cc, t_binbuf *bb){
    t_messcollelem *ep;
    t_atom at[3];
    for(ep = cc->c_first; ep; ep = ep->e_next){
        t_atom *ap = at;
        int cnt = 1;
        if(ep->e_hasnumkey){
            SETFLOAT(ap, ep->e_numkey);
            ap++; cnt++;
        }
        if(ep->e_symkey){
            SETSYMBOL(ap, ep->e_symkey);
            ap++; cnt++;
        }
        SETCOMMA(ap);
        binbuf_add(bb, cnt, at);
        binbuf_add(bb, ep->e_size, ep->e_data);
        binbuf_addsemi(bb);
    }
}

static void collcommon_dowrite(t_messcollcommon *cc, t_symbol *fn, t_canvas *cv){
    t_binbuf *bb;
    if(!fn && !(fn = cc->c_filename)) //!fn: 'writeagain'
        return;
    char buf[MAXPDSTRING];
    if(cv || (cv = cc->c_lastcanvas))  // !cv: 'write' w/o arg, 'writeagain'
        canvas_makefilename(cv, fn->s_name, buf, MAXPDSTRING);
    else{
        strncpy(buf, fn->s_name, MAXPDSTRING);
        buf[MAXPDSTRING-1] = 0;
    }
    bb = binbuf_new();
    collcommon_tobinbuf(cc, bb);
    if(binbuf_write(bb, buf, "", 0))
        post("[messcoll]: error writing text file '%s'", fn->s_name);
    else if(!binbuf_write(bb, buf, "", 0)){
        cc->c_lastcanvas = cv;
        cc->c_filename = fn;
    }
    binbuf_free(bb);
}

static void collcommon_writehook(t_pd *z, t_symbol *fn, int ac, t_atom *av){
    (void)ac;
    (void)av;
    collcommon_dowrite((t_messcollcommon *)z, fn, 0);
}

static void coll_keephook(t_pd *z, t_binbuf *bb, t_symbol *bindsym){
    t_messcoll *x = (t_messcoll *)z;
    t_messcollcommon *cc = x->x_common;
    cc->c_keepflag = x->x_keep;
    if(cc->c_keepflag){
        t_messcollelem *ep;
        t_atom at[6];
        SETSYMBOL(at, bindsym);
        for(ep = cc->c_first; ep; ep = ep->e_next){
            t_atom *ap = at + 1;
            int cnt = 3;
            SETSYMBOL(ap, gensym("store"));
            ap++;
            if(ep->e_symkey)
                SETSYMBOL(ap, ep->e_symkey);
            else
                SETFLOAT(ap, ep->e_numkey);
            ap++;
            SETSYMBOL(ap, gensym(",")); // address , data (a symbol: a bare comma would split the saved line)
            cnt = 4;
            binbuf_add(bb, cnt, at);
            for(int i = 0; i < ep->e_size; i++){
                if(ep->e_data[i].a_type == A_COMMA){
                    t_atom a;
                    SETSYMBOL(&a, gensym(","));
                    binbuf_add(bb, 1, &a);
                }
                else
                    binbuf_add(bb, 1, &ep->e_data[i]);
            }
            binbuf_addsemi(bb);
        }
        binbuf_addv(bb, "ssi;", bindsym, gensym("keep"), 1);
    }
    obj_saveformat((t_object *)x, bb);
}

static void collcommon_editorhook(t_pd *z, t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_messcollcommon *cc = (t_messcollcommon *)z;
    int nlines = collcommon_fromatoms(cc, ac, av);
    if(nlines < 0){
        post("[messcoll]: editing error in line %d", 1 - nlines);
        return;
    }
    collcommon_dirty(cc);
    collcommon_notify(cc, gensym("updated"));
}

static void collcommon_free(t_messcollcommon *cc){
    t_messcollelem *ep1, *ep2 = cc->c_first;
    while((ep1 = ep2)){
        ep2 = ep1->e_next;
        collelem_free(ep1);
    }
}

static void collcommon_destroy(t_messcollcommon *cc){
    elsefile_free(cc->c_filehandle);
    collcommon_free(cc);
    pd_free(&cc->c_pd);
}

static void collcommon_release(t_messcollcommon *cc){ // ends an output's hold: frees cc if its last user left meanwhile
    if(!--cc->c_busy && !cc->c_refs)
        collcommon_destroy(cc);
}

static void collcommon_notify(t_messcollcommon *cc, t_symbol *s){ // to the users cc had
    int n = 0, i;
    t_messcoll *x, **users;
    for(x = cc->c_refs; x; x = x->x_next)
        n++;
    if(!n)
        return;
    users = (t_messcoll **)getbytes(n * sizeof(*users));
    for(i = 0, x = cc->c_refs; x; x = x->x_next)
        users[i++] = x;
    cc->c_busy++;
    for(i = 0; i < n; i++){
        for(x = cc->c_refs; x && x != users[i]; x = x->x_next);
        if(x) // still a user
            outlet_anything(x->x_info_out, s, 0, NULL);
    }
    collcommon_release(cc);
    freebytes(users, n * sizeof(*users));
}

static void coll_unbind(t_messcoll *x, int flag){
    t_messcollcommon *cc = x->x_common;
    t_messcoll *prev, *next;
    if((prev = cc->c_refs) == x){
        if(!(cc->c_refs = x->x_next)){
            if(x->x_name){
                pd_unbind(&cc->c_pd, x->x_name);
                if(flag)
                    post("[messcoll]: last \"%s\" named object deleted - data lost", x->x_name->s_name);
            }
            if(!cc->c_busy)
                collcommon_destroy(cc);
            cc = 0;
        }
    }
    else if(prev){
        while((next = prev->x_next)){
            if(next == x){
                prev->x_next = next->x_next;
                break;
            }
        prev = next;
        }
    }
    if(cc && cc->c_refs){ // x's canvas may be going away
        if(cc->c_lastcanvas == x->x_canvas)
            cc->c_lastcanvas = cc->c_refs->x_canvas;
        elsefile_setcanvas(cc->c_filehandle, cc->c_refs->x_canvas);
    }
    x->x_common = 0;
    x->x_name = 0;
    x->x_next = 0;
}

static void coll_dooutput(t_messcoll *x, int ac, t_atom *av){
    if(!ac)
        return;
    else if(ac == 1){
        if(av->a_type == A_FLOAT)
            outlet_float(((t_object *)x)->ob_outlet, av->a_w.w_float);
        else if(av->a_type == A_SYMBOL)
            outlet_anything(((t_object *)x)->ob_outlet, av->a_w.w_symbol, 0, NULL);
    }
    else{
        int i = 0, start = 0;
        av = memcpy(getbytes(ac * sizeof(*av)), av, ac * sizeof(*av)); // a receiver can store to this element and free its data
        while(i <= ac){
            if(i == ac || av[i].a_type == A_COMMA){
                int n = i - start;
                if(n > 0){
                    t_atom *chunk = av + start;
                    if(n == 1){
                        if(chunk->a_type == A_FLOAT)
                            outlet_float(((t_object *)x)->ob_outlet, chunk->a_w.w_float);
                        else if(chunk->a_type == A_SYMBOL)
                            outlet_anything(((t_object *)x)->ob_outlet, chunk->a_w.w_symbol, 0, NULL);
                    }
                    else{
                        if(chunk->a_type == A_FLOAT)
                            outlet_list(((t_object *)x)->ob_outlet, &s_list, n, chunk);
                        else if(chunk->a_type == A_SYMBOL)
                            outlet_anything(((t_object *)x)->ob_outlet, chunk->a_w.w_symbol, n-1, chunk+1);
                    }
                }
                start = i + 1;
            }
            i++;
        }
        freebytes(av, ac * sizeof(*av));
    }
}

static void coll_keyoutput(t_messcoll *x, t_messcollelem *ep){
    if(ep->e_hasnumkey)
        outlet_float(x->x_keyout, ep->e_numkey);
    else if(ep->e_symkey)
        outlet_symbol(x->x_keyout, ep->e_symkey);
    else
        outlet_float(x->x_keyout, 0);
}

static t_messcollelem *coll_findkey(t_messcoll *x, t_atom *key, t_symbol *mess){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep = 0;
    if(key->a_type == A_FLOAT){
        int numkey;
        if(coll_checkint((t_pd *)x, key->a_w.w_float, &numkey, mess))
            ep = collcommon_numkey(cc, numkey);
        else
            mess = 0;
    }
    else if(key->a_type == A_SYMBOL)
        ep = collcommon_symkey(cc, key->a_w.w_symbol);
    else if(mess)
        return(ep);
    if(!ep && mess){
        outlet_anything(x->x_info_out, gensym("noaddress"), 0, NULL);
        post("[messcoll]: address not found to %s", mess->s_name);
    }
    return(ep);
}

static t_messcollelem *coll_tokey(t_messcoll *x, t_atom *key, int ac, t_atom *av, int replace, t_symbol *mess){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep = 0;
    for(int i = 0; i < ac; i++){
        if(av[i].a_type == A_SYMBOL){
            if(av[i].a_w.w_symbol == gensym(","))
                av[i].a_type = A_COMMA;
        }
    }
    if(key->a_type == A_FLOAT){
        int numkey;
        if(coll_checkint((t_pd *)x, key->a_w.w_float, &numkey, mess))
            ep = collcommon_tonumkey(cc, numkey, ac, av, replace);
    }
    else if(key->a_type == A_SYMBOL)
        ep = collcommon_tosymkey(cc, key->a_w.w_symbol, ac, av, replace);
    return(ep);
}

static void coll_delete_window_contents(unsigned long handle){
    char buf[256];
    snprintf(buf, sizeof(buf),
        "if {[winfo exists .%lx]} { .%lx.text delete 1.0 end }",
        handle, handle);
    pdgui_vmess(buf, NULL);
}

static void coll_do_update(t_messcoll *x){
    if(x->x_is_opened){
        t_messcollcommon *cc = x->x_common;
        t_binbuf *bb = binbuf_new();
        int natoms, newline;
        t_atom *ap;
        char buf[MAXPDSTRING + 2]; // a space before the atom, and atom_string() can write one past its size
        collcommon_tobinbuf(cc, bb);
        natoms = binbuf_getnatom(bb);
        ap = binbuf_getvec(bb);
        newline = 1;
        coll_delete_window_contents((unsigned long)cc->c_filehandle);
        while(natoms--){
            char *ptr = buf;
            if(ap->a_type != A_SEMI && ap->a_type != A_COMMA && !newline)
                *ptr++ = ' ';
            atom_string(ap, ptr, MAXPDSTRING);
            if(ap->a_type == A_SEMI){
                strcat(buf, "\n");
                newline = 1;
            }
            else
                newline = 0;
            else_editor_append(cc->c_filehandle, buf);
            ap++;
        }
        else_editor_setdirty(cc->c_filehandle, 0);
        binbuf_free(bb);
    }
}

static void coll_show_window(unsigned long handle){
    char buf[256];
    snprintf(buf, sizeof(buf),
        "wm deiconify .%lx; raise .%lx; focus .%lx.text",
        handle, handle, handle);
    pdgui_vmess(buf, NULL);
}

// open editor window and display items
static void coll_do_open(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    if(x->x_is_opened)
        coll_show_window((unsigned long)cc->c_filehandle);
    else{
        char buf[MAXPDSTRING + 2]; // a space before the atom, and atom_string() can write one past its size
        char *name = (char *)(x->x_name ? x->x_name->s_name : "Untitled");
        elsefile_editor_open(cc->c_filehandle, name, "messcoll");
        t_binbuf *bb = binbuf_new();
        collcommon_tobinbuf(cc, bb);
        int natoms = binbuf_getnatom(bb);
        t_atom *ap = binbuf_getvec(bb);
        int newline = 1;
        while(natoms--){
            char *ptr = buf;
            if(ap->a_type != A_SEMI && ap->a_type != A_COMMA && !newline)
                *ptr++ = ' ';
            atom_string(ap, ptr, MAXPDSTRING);
            if(ap->a_type == A_SEMI){
                strcat(buf, "\n");
                newline = 1;
            }
            else
                newline = 0;
            else_editor_append(cc->c_filehandle, buf);
            ap++;
        }
        else_editor_setdirty(cc->c_filehandle, 0);
        binbuf_free(bb);
        x->x_is_opened = 1;
    }
}

static void coll_is_opened(t_messcoll *x, t_floatarg f, t_floatarg open){
    x->x_is_opened = (f != 0);
    open ? coll_do_open(x) : coll_do_update(x);
}

static void check_open(t_messcoll *x, int open){
    char buf[512];
    snprintf(buf, sizeof(buf),
        "if {[winfo exists .%lx]} {"
        "pdsend \"%s _is_opened 1 %d\""
        "} else {"
        "pdsend \"%s _is_opened 0 %d\""
        "}",
        (unsigned long)x->x_common->c_filehandle,
        x->x_bindsym->s_name, open,
        x->x_bindsym->s_name, open);
    pdgui_vmess(buf, NULL);
}

static void coll_update(t_messcoll *x){
    check_open(x, 0); // ??????
}

// methods -------------------------------------------------------------------------------------
static void coll_hide(t_messcoll *x){
    else_editor_close(x->x_common->c_filehandle, 1); // ask to save contents if edited
}

static void coll_show(t_messcoll *x){
    check_open(x, 1);
}

static void coll_click(t_messcoll *x, t_floatarg xpos, t_floatarg ypos,
t_floatarg shift, t_floatarg ctrl, t_floatarg alt){
    (void)xpos, (void)ypos, (void)ctrl;
    if(shift)
        elsefile_panel_click_open(x->x_common->c_filehandle);
    else if(alt)
        elsefile_panel_save(x->x_common->c_filehandle, 0, 0);
    else
        check_open(x, 1);
}

static void coll_delete(t_messcoll *x, t_symbol *s, int ac, t_atom *av){
    if(ac != 1)
        pd_error(x, "[messcoll]: 'delete' needs to have a single argument");
    else{
        t_messcollelem *ep;
        if((ep = coll_findkey(x, av, s))){
            collcommon_delete(x->x_common, ep);
            coll_update(x);
        }
    }
}

static void coll_clear(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    collcommon_clearall(cc);
    coll_delete_window_contents((unsigned long)cc->c_filehandle);
}

static void coll_next(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    if(cc->c_headstate != COLL_HEADRESET && cc->c_headstate != COLL_HEADDELETED){// asymmetric, LATER rethink
        if(cc->c_head)
            cc->c_head = cc->c_head->e_next;
        if(!cc->c_head && !(cc->c_head = cc->c_first))  /* CHECKED wrapping */
            return;
    }
    else if(!cc->c_head && !(cc->c_head = cc->c_first))
        return;
    cc->c_headstate = COLL_HEADNEXT;
    cc->c_busy++;
    coll_keyoutput(x, cc->c_head);
    if(cc->c_head)
        coll_dooutput(x, cc->c_head->e_size, cc->c_head->e_data);
    collcommon_release(cc);
}

static void coll_float(t_messcoll *x, t_float f){
    int numkey;
    if(coll_checkint((t_pd *)x, f, &numkey, &s_float)){
        t_messcollcommon *cc = x->x_common;
        t_messcollelem *ep = collcommon_numkey(cc, numkey);
        if(ep){
            unsigned int relinks = cc->c_relinks;
            cc->c_busy++;
            coll_keyoutput(x, ep);
            if(cc->c_relinks == relinks || (ep = collcommon_numkey(cc, numkey)))
                coll_dooutput(x, ep->e_size, ep->e_data);
            collcommon_release(cc);
        }
        else{
            outlet_anything(x->x_info_out, gensym("noaddress"), 0, NULL);
            post("[messcoll]: address \"%i\" not found", (int)f);
        }
    }
}

static void coll_symbol(t_messcoll *x, t_symbol *s){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep = collcommon_symkey(cc, s);
    if(ep){
        unsigned int relinks = cc->c_relinks;
        cc->c_busy++;
        coll_keyoutput(x, ep);
        if(cc->c_relinks == relinks || (ep = collcommon_symkey(cc, s)))
            coll_dooutput(x, ep->e_size, ep->e_data);
        collcommon_release(cc);
    }
    else{
        outlet_anything(x->x_info_out, gensym("noaddress"), 0, NULL);
        post("[messcoll]: address \"%s\" not found", s->s_name);
    }
}

// the address/data separator: a comma that arrived as a symbol (from a message
// box, a saved patch or a text file) or as a real comma atom
static int coll_iscomma(t_atom *a){
    return(a->a_type == A_COMMA ||
        (a->a_type == A_SYMBOL && a->a_w.w_symbol == gensym(",")));
}

// store <address> , <data...>   (the address is a float or a symbol)
static void coll_store(t_messcoll *x, t_symbol *s, int ac, t_atom *av){
    if(!ac)
        return;
    // A 'store' arriving while x's canvas is loading is a restore from the
    // saved patch (the '#C store ...' lines), not an edit: it must not
    // dirty any canvas, even if the common's keep flag is already set by
    // another instance that shares it.
    int restoring = (x->x_canvas && x->x_canvas->gl_loading);
    t_atom *data = av + 2;
    int ndata = ac - 2;
    if(ac < 3 || coll_iscomma(av) || !coll_iscomma(av + 1)){
        // patches saved before the comma was required have no separator;
        // keep restoring those (only while loading, never for a live message)
        if(restoring && ac >= 2 && !coll_iscomma(av) && !coll_iscomma(av + 1)){
            data = av + 1;
            ndata = ac - 1;
        }
        else{
            pd_error(x, "[messcoll]: the address must be followed by a comma (<address> , <data>)");
            return;
        }
    }
    t_messcollcommon *cc = x->x_common;
    int saved = cc->c_increation;
    if(restoring)
        cc->c_increation = 1;
    coll_tokey(x, av, ndata, data, 1, s);
    cc->c_increation = saved;
    coll_update(x);
}

static void coll_import(t_messcoll *x, t_symbol *s, int ac, t_atom *av){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep = 0;
    coll_clear(x);
    int lastsemi = 0, semi = 0, size = 0, address = 0;
    for(int i = 0; i < ac; i++){
        if(address == 0){
            if((av+i)->a_type == A_FLOAT)
                address = 1;
            else if ((av+i)->a_type == A_SYMBOL){
                if(av[i].a_w.w_symbol == gensym(",") || av[i].a_w.w_symbol == gensym(";")){
                    pd_error(x, "[messcoll]: corrupted message when importing");
                    return;
                }
                else
                    address = 1;
            }
        }
        else if(address == 1){
            if(av[i].a_w.w_symbol != gensym(",")){
                pd_error(x, "[messcoll]: no address/message given when importing, skipping");
                return;
            }
            else
                address = 2;
        }
        else if(av[i].a_w.w_symbol == gensym(";")){
            semi = i;
            size = semi - lastsemi - 1;
            if(size == 1){
                lastsemi = semi + 1;
                pd_error(x, "[messcoll]: no message given when importing, skipping");
                continue;
            }
            coll_tokey(x, av+lastsemi, size-1, av+lastsemi+2, 1, s);
            lastsemi = semi + 1;
        }
    }
    coll_update(x);
}

static void coll_export(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    t_binbuf *bb = binbuf_new();
    collcommon_tobinbuf(cc, bb);
    int ac = binbuf_getnatom(bb);
    t_atom *av = binbuf_getvec(bb);
    for(int i = 0; i < ac; i++){
        if(av[i].a_type == A_COMMA)
            SETSYMBOL(&av[i], gensym(","));
        else if(av[i].a_type == A_SEMI)
            SETSYMBOL(&av[i], gensym(";"));
    }
    outlet_anything(x->x_info_out, gensym("export"), ac, av);
    binbuf_free(bb);
}

static void coll_list(t_messcoll *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    if(!ac)
        coll_next(x);
    if(ac == 1){
        if(av->a_type == A_FLOAT)
            coll_float(x, atom_getfloat(av));
        else if(av->a_type == A_SYMBOL)
            coll_symbol(x, atom_getsymbol(av));
    }
    else
        coll_store(x, gensym("store"), ac, av);
}

static void coll_prev(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    if(cc->c_headstate != COLL_HEADRESET){
        if(cc->c_head)
            cc->c_head = cc->c_head->e_prev;
        if(!cc->c_head && !(cc->c_head = cc->c_last))  // CHECKED wrapping
            return;
    }
    else if(!cc->c_head && !(cc->c_head = cc->c_first))
        return;
    cc->c_headstate = COLL_HEADPREV;
    cc->c_busy++;
    coll_keyoutput(x, cc->c_head);
    if(cc->c_head)
        coll_dooutput(x, cc->c_head->e_size, cc->c_head->e_data);
    collcommon_release(cc);
}

static void coll_start(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    cc->c_head = cc->c_first;
    cc->c_headstate = COLL_HEADRESET;
}

static void coll_end(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    cc->c_head = cc->c_last;
    cc->c_headstate = COLL_HEADRESET;
}

static void coll_goto(t_messcoll *x, t_symbol *s, int ac, t_atom *av){
    if(ac != 1)
        pd_error(x, "[messcoll]: 'goto' needs to have a single argument");
    else{
        t_messcollelem *ep = coll_findkey(x, av, s);
        if(ep){
            t_messcollcommon *cc = x->x_common;
            cc->c_head = ep;
            cc->c_headstate = COLL_HEADRESET;
        }
    }
}

static void coll_size(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep = cc->c_first;
    int result = 0;
    while(ep){
        result++;
        ep = ep->e_next;
    }
    t_atom at[1];
    SETFLOAT(at, result);
    outlet_anything(x->x_info_out, gensym("size"), 1, at);
}

static void coll_name(t_messcoll *x, t_symbol *name){
    if(name == &s_)
        post("[messcoll]: empty name to set to");
    t_messcollcommon *cc = (t_messcollcommon *)pd_findbyclass(name, messcollcommon_class);
    if(cc == x->x_common) // unbinding could free it
        return;
    if(cc){
        coll_unbind(x, 1);
        x->x_common = cc;
        x->x_name = name;
        x->x_next = cc->c_refs;
        cc->c_refs = x;
    }
    else
        post("[messcoll]: no object named \"%s\" found to set to", name->s_name);
}

static void coll_keep(t_messcoll *x, t_float f){
    if(x->x_filearg){
        post("[messcoll]: file arg is given, so keep message is ignored");
        return;
    }
    x->x_keep = (f != 0);
    x->x_common->c_keepflag = x->x_keep;
}

static int coll_doread(t_messcoll *x, t_symbol *s, t_binbuf *bb){ // reads s, or applies a threaded read's bb; 0 if x was freed
    t_collwatch watch;
    coll_watch(x, &watch);
    int nlines = bb ? collcommon_frombinbuf(x->x_common, bb, s, x->x_canvas) :
        collcommon_doread(x->x_common, s, x->x_canvas);
    if(!coll_unwatch(&watch))
        return(0);
    if(nlines){
        x->x_filebang = 1;
        clock_delay(x->x_clock, 0);
    }
    coll_update(x);
    return(1);
}

static void coll_enqueue(t_messcoll *x, t_symbol *fn, const char *path, t_binbuf *bb){
    t_colljob *j = (t_colljob *)getbytes(sizeof(*j)), **p;
    j->j_fn = fn;
    j->j_bb = bb;
    strcpy(j->j_path, path);
    pthread_mutex_lock(&x->unsafe_mutex);
    for(p = &x->x_jobs; *p; p = &(*p)->j_next);
    *p = j;
    pthread_cond_signal(&x->unsafe_cond);
    pthread_mutex_unlock(&x->unsafe_mutex);
}

static void coll_read(t_messcoll *x, t_symbol *s){
    char path[MAXPDSTRING];
    if(s == &s_)
        elsefile_panel_click_open(x->x_common->c_filehandle);
    else if(!x->x_threaded)
        coll_doread(x, s, 0);
    else if(collcommon_findfile(x->x_canvas, s, path))
        coll_enqueue(x, s, path, 0);
}

static void coll_write(t_messcoll *x, t_symbol *s){
    t_messcollcommon *cc = x->x_common;
    const char *ext = strrchr(s->s_name, '.'); // binbuf_write() gensyms Max patches, so write those here
    if(s == &s_)
        elsefile_panel_save(cc->c_filehandle, 0, 0);  /* CHECKED no default name */
    else if(!x->x_threaded || (ext && (!strcmp(ext, ".pat") || !strcmp(ext, ".mxt"))))
        collcommon_dowrite(cc, s, x->x_canvas);
    else{ // the worker can't touch cc, so it writes a copy
        char path[MAXPDSTRING];
        t_binbuf *bb = binbuf_new();
        canvas_makefilename(x->x_canvas, s->s_name, path, MAXPDSTRING);
        collcommon_tobinbuf(cc, bb);
        coll_enqueue(x, s, path, bb);
    }
}

static void coll_dump(t_messcoll *x){
    t_messcollcommon *cc = x->x_common;
    t_messcollelem *ep;
    cc->c_busy++;
    for(ep = cc->c_first; ep; ep = ep->e_next){
        unsigned int relinks = cc->c_relinks;
        coll_keyoutput(x, ep);
        if(cc->c_relinks != relinks)
            break;
        coll_dooutput(x, ep->e_size, ep->e_data);
        if(cc->c_relinks != relinks){ // go on only while ep is listed: else it may be freed
            t_messcollelem *p = cc->c_first;
            while(p && p != ep)
                p = p->e_next;
            if(!p)
                break;
        }
    }
    collcommon_release(cc);
}

static void coll_freejob(t_colljob *j){
    if(j->j_bb)
        binbuf_free(j->j_bb);
    freebytes(j->j_text, j->j_size);
    freebytes(j, sizeof(*j));
}

static void coll_threaded_done(t_pd *obj, void *dummy){ // applies finished jobs in request order
    (void)dummy;
    t_messcoll *x = (t_messcoll *)obj;
    t_colljob *j;
    while(x){
        pthread_mutex_lock(&x->unsafe_mutex);
        if((j = x->x_jobs) && j->j_done)
            x->x_jobs = j->j_next;
        else
            j = 0;
        pthread_mutex_unlock(&x->unsafe_mutex);
        if(!j)
            return;
        if(j->j_fail)
            post("[messcoll]: %s '%s'", j->j_bb ? "error writing text file" : "can't find file", j->j_fn->s_name);
        else if(j->j_bb){
            x->x_common->c_lastcanvas = x->x_canvas;
            x->x_common->c_filename = j->j_fn;
        }
        else{
            t_binbuf *bb = binbuf_new();
            int bom = j->j_size >= 3 && !memcmp(j->j_text, "\xEF\xBB\xBF", 3) ? 3 : 0; // skip a UTF-8 BOM like binbuf_read() does
            binbuf_text(bb, j->j_text + bom, j->j_size - bom);
            if(!coll_doread(x, j->j_fn, bb))
                x = 0;
            binbuf_free(bb);
        }
        coll_freejob(j);
    }
}

static void coll_fileio(t_colljob *j){ // worker thread: touches only j, reads stay raw text since parsing calls gensym()
    FILE *f;
    long n;
    if(j->j_bb)
        j->j_fail = binbuf_write(j->j_bb, j->j_path, "", 0);
    else if(!(f = sys_fopen(j->j_path, "rb")))
        j->j_fail = 1;
    else{
        if(fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
            j->j_fail = 1;
        else{
            j->j_text = getbytes(j->j_size = (int)n);
            j->j_fail = fread(j->j_text, 1, n, f) != (size_t)n;
        }
        sys_fclose(f);
    }
}

static void *coll_threaded_fileio(void *ptr){
    t_messcoll *x = (t_messcoll *)ptr;
    t_colljob *j;
#ifdef PDINSTANCE
    pd_setinstance(x->x_pdinstance);
#endif
    pthread_mutex_lock(&x->unsafe_mutex);
    while(1){
        for(j = x->x_jobs; j && j->j_done; j = j->j_next);
        if(j){
            pthread_mutex_unlock(&x->unsafe_mutex);
            coll_fileio(j);
            pthread_mutex_lock(&x->unsafe_mutex);
            j->j_done = 1;
#ifdef PDINSTANCE
            pd_queue_mess(x->x_pdinstance, &x->x_obj.ob_pd, NULL, coll_threaded_done);
#else
            pd_queue_mess(pd_this, &x->x_obj.ob_pd, NULL, coll_threaded_done);
#endif
        }
        else if(x->x_quit)
            break;
        else
            pthread_cond_wait(&x->unsafe_cond, &x->unsafe_mutex);
    }
    pthread_mutex_unlock(&x->unsafe_mutex);
    return(0);
}

static void coll_dothread(t_messcoll *x, int create){
    if(create){
        x->x_quit = 0;
        pthread_create(&x->unsafe_t, NULL, coll_threaded_fileio, x);
    }
    else{ // the worker quits once it has done all queued requests
        pthread_mutex_lock(&x->unsafe_mutex);
        x->x_quit = 1;
        pthread_cond_signal(&x->unsafe_cond);
        pthread_mutex_unlock(&x->unsafe_mutex);
        pthread_join(x->unsafe_t, NULL);
    }
}

static void coll_threaded(t_messcoll *x, t_float f){
    int th = f == 0 ? 0 : 1;
    if(th == x->x_threaded)
        return;
    coll_dothread(x, x->x_threaded = th);
    if(!th) // apply finished requests before later ones run synchronously
        coll_threaded_done(&x->x_obj.ob_pd, NULL);
}

static void coll_free(t_messcoll *x){
    t_colljob *j;
    for(t_collwatch *w = x->x_watch; w; w = w->previous)
        w->owner = NULL;
    coll_hide(x);
    if(x->x_threaded == 1)
        coll_dothread(x, 0);
    pd_queue_cancel(&x->x_obj.ob_pd);
    while((j = x->x_jobs)){
        x->x_jobs = j->j_next;
        coll_freejob(j);
    }
    pthread_mutex_destroy(&x->unsafe_mutex);
    pthread_cond_destroy(&x->unsafe_cond);
    pd_unbind(&x->x_obj.ob_pd, x->x_bindsym);
    clock_free(x->x_clock);
    elsefile_free(x->x_filehandle);
    coll_unbind(x, 0);
}

static void *collcommon_init(void){
    t_messcollcommon *cc = (t_messcollcommon *)pd_new(messcollcommon_class);
    cc->c_keepflag = 0;
    cc->c_first = 0;
    cc->c_last = 0;
    cc->c_head = 0;
    cc->c_refs = 0;
    cc->c_increation = 0;
    cc->c_fileoninit = 0;
    cc->c_headstate = COLL_HEADRESET;
    return(cc);
}

static void coll_init(t_messcoll *x, t_symbol *name){
    t_messcollcommon *cc = 0;
    if(name == NULL)
        name = 0;
    else // named object, look for existing instances
        cc = (t_messcollcommon *)pd_findbyclass(name, messcollcommon_class);
    if(!cc){ // not named or non existing named object found, initialize
        cc = (t_messcollcommon *)collcommon_init();
        if(!name){ // not named
            cc->c_filename = 0;
            cc->c_lastcanvas = 0;
        }
        else // named, so bind to it
            pd_bind(&cc->c_pd, name);
        cc->c_filehandle = elsefile_new((t_pd *)cc, 0, collcommon_readhook,
            collcommon_writehook, collcommon_editorhook);
    };
    x->x_common = cc;
    x->x_name = name;
    x->x_next = cc->c_refs;
    cc->c_refs = x;
}

static void *coll_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_symbol *name = NULL, *file = NULL;
    int keep = 0, threaded = 0, arg = 0, filearg = 0;
    if(av->a_type == A_SYMBOL){
        while(ac){
            t_symbol * cursym = atom_getsymbol(av);
            if(cursym == gensym("-k") && arg == 0)
                keep = 1;
            else if(cursym == gensym("-t") && arg == 0)
                threaded = 1;
            else if(name == NULL && arg == 0){
                name = cursym;
                arg = 1;
            }
            else if(file == NULL && arg == 1){
                file = cursym;
                filearg = 1;
                if(keep){
                    keep = 0;
                    post("[messcoll]: file arg is given, so keep flag is ignored");
                }
            }
            else
                goto errstate;
            ac--, av++;
        }
    }
    t_messcoll *x = (t_messcoll *)pd_new(messcoll_class);
    x->x_canvas = canvas_getcurrent();
    char buf[MAXPDSTRING];
    buf[MAXPDSTRING-1] = 0;
    x->x_filearg = filearg;
    sprintf(buf, "#%lx", (long)x);
    pd_bind(&x->x_obj.ob_pd, x->x_bindsym = gensym(buf));
    outlet_new((t_object *)x, &s_);
    x->x_keyout = outlet_new((t_object *)x, &s_);
    x->x_info_out = outlet_new((t_object *)x, &s_bang);
    x->x_filehandle = elsefile_new((t_pd *)x, coll_keephook, 0, 0, 0);
    x->x_is_opened = 0;
    x->x_filebang = 0;
#ifdef PDINSTANCE
    x->x_pdinstance = pd_this;
#endif
    x->x_clock = clock_new(x, (t_method)coll_tick);
    pthread_mutex_init(&x->unsafe_mutex, NULL);
    pthread_cond_init(&x->unsafe_cond, NULL);
    coll_threaded(x, threaded);
    coll_init(x, name);
    if(file != NULL){ // look for text file
        if(collcommon_doread(x->x_common, file, x->x_canvas)){
            x->x_common->c_fileoninit = 1;
            x->x_filebang = 1;
            x->x_initread = 1;
            clock_delay(x->x_clock, 0);
        };
    };
    x->x_keep = keep;
    inlet_new(&x->x_obj, &x->x_obj.ob_pd, gensym("symbol"), gensym("name"));
    return(x);
    errstate:
        pd_error(NULL, "[messcoll]: improper args");
        return(NULL);
}

void messcoll_setup(void){
    messcoll_class = class_new(gensym("messcoll"), (t_newmethod)(void*)coll_new,
        (t_method)coll_free, sizeof(t_messcoll), 0, A_GIMME, 0);
    class_addlist(messcoll_class, coll_list);
    class_addmethod(messcoll_class, (t_method)coll_import, gensym("import"), A_GIMME, 0);
    class_addmethod(messcoll_class, (t_method)coll_export, gensym("export"), 0);
    class_addmethod(messcoll_class, (t_method)coll_store, gensym("store"), A_GIMME, 0);
    class_addmethod(messcoll_class, (t_method)coll_delete, gensym("delete"), A_GIMME, 0);
    class_addmethod(messcoll_class, (t_method)coll_clear, gensym("clear"), 0);
    class_addmethod(messcoll_class, (t_method)coll_next, gensym("next"), 0);
    class_addmethod(messcoll_class, (t_method)coll_prev, gensym("prev"), 0);
    class_addmethod(messcoll_class, (t_method)coll_start, gensym("start"), 0);
    class_addmethod(messcoll_class, (t_method)coll_end, gensym("end"), 0);
    class_addmethod(messcoll_class, (t_method)coll_goto, gensym("goto"), A_GIMME, 0);
    class_addmethod(messcoll_class, (t_method)coll_size, gensym("size"), 0);
    class_addmethod(messcoll_class, (t_method)coll_name, gensym("name"), A_SYMBOL, 0);
    class_addmethod(messcoll_class, (t_method)coll_keep, gensym("keep"), A_FLOAT,0);
    class_addmethod(messcoll_class, (t_method)coll_threaded, gensym("threaded"), A_FLOAT,0);
    class_addmethod(messcoll_class, (t_method)coll_read, gensym("read"), A_DEFSYM, 0);
    class_addmethod(messcoll_class, (t_method)coll_write, gensym("write"), A_DEFSYM, 0);
    class_addmethod(messcoll_class, (t_method)coll_dump, gensym("dump"), 0);
    class_addmethod(messcoll_class, (t_method)coll_show, gensym("show"), 0);
    class_addmethod(messcoll_class, (t_method)coll_hide, gensym("hide"), 0);
    class_addmethod(messcoll_class, (t_method)coll_click, gensym("click"),
        A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, 0);
    class_addmethod(messcoll_class, (t_method)coll_is_opened, gensym("_is_opened"), A_FLOAT , A_FLOAT, 0);
    elsefile_setup(messcoll_class, 1);
    messcollcommon_class = class_new(gensym("messcoll"), 0, 0, sizeof(t_messcollcommon), CLASS_PD, 0);
// nop (collcommon doesn't keep, file is already set), but it's good to have it just in case?
    elsefile_setup(messcollcommon_class, 0);
    post("[messcoll] is still quite experimental and might change");
}
