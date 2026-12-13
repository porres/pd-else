// Porres 2026

#include <m_pd.h>
#include "nlist.h"

typedef struct _nl_dive{
    t_object    x_obj;
    t_symbol   *x_sym;
}t_nl_dive;

static t_class *nl_dive_class;

static void nl_dive_name(t_nl_dive *x, t_symbol *name){
    x->x_sym = (name == &s_) ? NULL : name;
}

static void nl_dive_click(t_nl_dive *x, t_floatarg xpos, t_floatarg ypos,
t_floatarg shift, t_floatarg ctrl, t_floatarg alt){
    (void)xpos, (void)ypos, (void)shift, (void)ctrl, (void)alt;
    t_nlist *nlist = nlist_get(x->x_sym, gensym("dive"));
    if(nlist)
        nlist_open(nlist);
}

/* Recursive pre-order descent over the node tree.
   'node' is the first sibling to visit, 'path'/'depth' describe the
   parent's path (index atoms), which we extend as we go down. */
static void nl_dive_walk(t_binbuf *b, t_nlist_node *node, t_atom *path, int depth){
    int i = 0;
    for(; node; node = node->next, i++){
        // extend path with this node's index among siblings
        SETFLOAT(&path[depth], (t_float)i);
        int d = depth + 1;
        // pre-order: collect this node's path
        binbuf_add(b, d, path);
        binbuf_addsemi(b);
        // dive into children before moving to the next sibling
        if(node->child)
            nl_dive_walk(b, node->child, path, d);
    }
}

static void nl_dive_bang(t_nl_dive *x){
    t_symbol *sym = x->x_sym;
    t_nlist *nlist = nlist_find(sym);
    if(!nlist || !nlist->x_root)
        return;
    // collect all paths before output, which may change or free the list
    int cap = nlist_get_depth(nlist->x_root) + 1;
    t_atom *path = (t_atom *)getbytes(cap * sizeof(t_atom));
    t_binbuf *b = binbuf_new();
    nl_dive_walk(b, nlist->x_root, path, 0);
    freebytes(path, cap * sizeof(t_atom));
    int ac = binbuf_getnatom(b), start = 0;
    t_atom *av = binbuf_getvec(b);
    for(int i = 0; i < ac; i++){
        if(av[i].a_type == A_SEMI){
            outlet_list(x->x_obj.ob_outlet, &s_list, i - start, av + start);
            start = i + 1;
        }
    }
    binbuf_free(b);
}

static void *nl_dive_new(t_symbol *s, int ac, t_atom *av){
    (void)s;
    t_nl_dive *x = (t_nl_dive *)pd_new(nl_dive_class);
    x->x_sym = NULL;
    if(ac && av->a_type == A_SYMBOL)
        x->x_sym = atom_getsymbol(av);
    inlet_new(&x->x_obj, &x->x_obj.ob_pd, gensym("symbol"), gensym("name"));
    outlet_new(&x->x_obj, &s_list);
    return(x);
}

void setup_nlist0x2edive(void){
    nl_dive_class = class_new(gensym("nlist.dive"),
        (t_newmethod)(void *)nl_dive_new, 0, sizeof(t_nl_dive), 0, A_GIMME, 0);
    class_addbang(nl_dive_class, nl_dive_bang);
    class_addmethod(nl_dive_class, (t_method)nl_dive_name, gensym("name"), A_SYMBOL, 0);
    class_addmethod(nl_dive_class, (t_method)nl_dive_click, gensym("click"),
        A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, A_FLOAT, 0);
}
