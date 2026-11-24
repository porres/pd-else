// Least common multiple of the integer parts of Pd floats.

#include <m_pd.h>
#include <math.h>

static t_class *lcm_class;

typedef struct{
    t_object x_obj;
    t_float x_left;
    double x_right;
}t_lcm;

static double lcm_include(double n, t_float f){ // exact while the result stays below 2^53
    double value = trunc(fabs(f));
    if(value <= 1 || isinf(n))
        return(n);
    double a = n, b = value;
    while(b > 0){
        double r = fmod(a, b);
        a = b, b = r;
    }
    return(n / a * value);
}

static void lcm_right(t_lcm *x, t_floatarg f){
    if(!isfinite(f)){
        pd_error(x, "[lcm]: expected a finite number");
        return;
    }
    x->x_right = lcm_include(1, f);
}

static void lcm_list(t_lcm *x, t_symbol *s, int ac, t_atom *av){
    (void)s;
    for(int i = 0; i < ac; i++){
        if(av[i].a_type != A_FLOAT || !isfinite(atom_getfloat(av+i))){
            pd_error(x, "[lcm]: expected finite numbers");
            return;
        }
    }
    if(ac == 2)
        lcm_right(x, atom_getfloat(av+1));
    double result = ac > 2 ? 1 : x->x_right;
    if(ac){
        int count = ac == 2 ? 1 : ac;
        for(int i = 0; i < count; i++){
            x->x_left = atom_getfloat(av+i);
            if(x->x_left == 0)
                x->x_left = 1;
            result = lcm_include(result, x->x_left);
        }
        if(ac > 2)
            x->x_right = result;
    }
    else if(x->x_left != 0)
        result = lcm_include(result, x->x_left);
    outlet_float(x->x_obj.ob_outlet, x->x_left == 0 ? 0 : result);
}

static void *lcm_new(t_floatarg f){
    t_lcm *x = (t_lcm *)pd_new(lcm_class);
    x->x_right = 1;
    lcm_right(x, f);
    inlet_new(&x->x_obj, &x->x_obj.ob_pd, &s_float, gensym("right"));
    outlet_new(&x->x_obj, &s_float);
    return(x);
}

void lcm_setup(void){
    lcm_class = class_new(gensym("lcm"), (t_newmethod)lcm_new, 0,
        sizeof(t_lcm), 0, A_DEFFLOAT, 0);
    class_addlist(lcm_class, lcm_list);
    class_addmethod(lcm_class, (t_method)lcm_right, gensym("right"), A_FLOAT, 0);
}
