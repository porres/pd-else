// Elliptic BLEP, ported from signalsmith-audio: https://github.com/Signalsmith-Audio/elliptic-blep
// An 11th-order 20kHz elliptic lowpass expressed as a sum of 1-pole filters (2 real, 6 complex)

#include <math.h>
#include <stddef.h>
#include <string.h>

#define BLEP_POLES 8
#define BLEP_STEPS 127  // fractional-sample resolution of the pole lookup table
#define BLEP_ORDERS 4   // 0 = impulse, 1 = step, 2 = slope change, 3 = curvature change

typedef struct _elliptic_blep{
    float re[BLEP_POLES], im[BLEP_POLES];
    float coeff_re[BLEP_ORDERS][BLEP_POLES], coeff_im[BLEP_ORDERS][BLEP_POLES];
    float pole_re[BLEP_STEPS+1][BLEP_POLES], pole_im[BLEP_STEPS+1][BLEP_POLES]; // pole^(s/BLEP_STEPS)
}t_elliptic_blep;

// Sets up the filter for all n channels in b, keeping their state
static void elliptic_blep_create(t_elliptic_blep *b, int n, double sr){
    static const double poles[BLEP_POLES][2] = {
        {-19.99999999999999, 0}, {-6297.997056605768, 0},
        {-10.000000000000018, 17.32050807568877}, {-5561.9825585455355, 7721.564144482811},
        {-3936.722737570645, 13650.19780181135}, {-2348.139919172614, 17360.27161948123},
        {-1177.5927594532213, 19350.80475283612}, {-351.8363400542262, 20192.23851486371}};
    static const double blep[BLEP_POLES][2] = {
        {-0.13806045240640685, 0}, {10325.399897117604, 0},
        {-0.13756831963707938, 0.07999191657476068}, {-16453.622887215584, -7298.69713359616},
        {7771.017375184153, 9555.136477869532}, {-825.4284981496819, -6790.77302673455},
        {-1529.6256419632844, 2560.172369638269}, {755.24579892029, -310.3432567202606}};
    static const double impulse[BLEP_POLES][2] = {
        {0, 0}, {10260.028875848622, 0},
        {0, 0}, {-16437.986654210414, -7224.765894589258},
        {7790.757942542475, 9526.642450546504}, {-840.5346697230617, -6786.810488746716},
        {-1524.1587677330679, 2562.995919504876}, {754.6036883967192, -311.8275441795608}};
    if(n < 1)
        return;
    // Keep the cutoff below Nyquist at low sample rates
    double w = 6.283185307179586 / (sr > 44100 ? sr : 44100);
    for(int i = 0; i < BLEP_POLES; i++){
        double pr = poles[i][0] * w, pi = poles[i][1] * w;
        for(int s = 0; s <= BLEP_STEPS; s++){
            double t = (double)s / BLEP_STEPS, mag = exp(pr * t);
            b->pole_re[s][i] = mag * cos(pi * t);
            b->pole_im[s][i] = mag * sin(pi * t);
        }
        b->coeff_re[0][i] = impulse[i][0] * w;
        b->coeff_im[0][i] = impulse[i][1] * w;
        // Each integration divides by the pole
        double cr = blep[i][0] * w, ci = blep[i][1] * w, d = pr * pr + pi * pi;
        for(int o = 1; o < BLEP_ORDERS; o++){
            double r = (cr * pr + ci * pi) / d;
            ci = (ci * pr - cr * pi) / d, cr = r;
            b->coeff_re[o][i] = cr, b->coeff_im[o][i] = ci;
        }
    }
    size_t offset = offsetof(t_elliptic_blep, coeff_re);
    for(int c = 1; c < n; c++)
        memcpy((char *)&b[c] + offset, (char *)b + offset, sizeof(t_elliptic_blep) - offset);
}

static inline float elliptic_blep_get(t_elliptic_blep *b){
    float sum = 0;
    for(int i = 0; i < BLEP_POLES; i++)
        sum += b->re[i];
    return(sum);
}

// Advance one sample
static inline void elliptic_blep_step(t_elliptic_blep *b){
    const float *pr = b->pole_re[BLEP_STEPS], *pi = b->pole_im[BLEP_STEPS];
    for(int i = 0; i < BLEP_POLES; i++){
        float re = b->re[i] * pr[i] - b->im[i] * pi[i];
        b->im[i] = b->re[i] * pi[i] + b->im[i] * pr[i];
        b->re[i] = re;
    }
}

// Add a discontinuity of the given order that happened samples_in_past (0-1) ago. For order 1
// 'amount' is the jump in value, for order 2 the change in slope per sample
static void elliptic_blep_add(t_elliptic_blep *b, float amount, int order, float samples_in_past){
    if(!(fabsf(amount) < 1e30f)) // keep NaN and inf out of the filter state
        return;
    const float *cr = b->coeff_re[order], *ci = b->coeff_im[order];
    if(!(samples_in_past > 0)){
        for(int i = 0; i < BLEP_POLES; i++)
            b->re[i] += cr[i] * amount, b->im[i] += ci[i] * amount;
        return;
    }
    float index = (samples_in_past < 0.999999f ? samples_in_past : 0.999999f) * BLEP_STEPS;
    int lo = (int)index;
    float frac = index - lo;
    const float *lr = b->pole_re[lo], *li = b->pole_im[lo], *hr = b->pole_re[lo+1], *hi = b->pole_im[lo+1];
    for(int i = 0; i < BLEP_POLES; i++){
        float pr = (lr[i] + (hr[i] - lr[i]) * frac) * amount, pi = (li[i] + (hi[i] - li[i]) * frac) * amount;
        b->re[i] += cr[i] * pr - ci[i] * pi;
        b->im[i] += cr[i] * pi + ci[i] * pr;
    }
}

// If moving the phase by delta from phase crosses edge, returns how many samples ago that happened, else -1
static float elliptic_blep_crossing(double phase, double delta, double edge){
    double a = floor(phase - edge), b = phase + delta - edge, d = fabs(delta); // b rounds like the caller's phase + delta
    if(delta > 0 && floor(b) > a)
        return((b - floor(b)) / d);
    if(delta < 0 && floor(b) < a)
        return((a - b) / d);
    return(-1);
}
