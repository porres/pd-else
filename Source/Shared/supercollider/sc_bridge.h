/*
  Minimal C bridge to the embedded SuperCollider server engine (scsynth core +
  built-in UGens, built as a static archive). The engine runs synchronously:
  the host calls sc_host_block() from its audio callback with fixed-size blocks
  and pumps OSC messages in with sc_host_osc(). No CoreAudio device, no network
  sockets, no sclang, no plugin loading from disk.
*/
#ifndef SC_BRIDGE_H
#define SC_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

#define SC_HOST_BLOCK_SIZE 64
#define SC_HOST_VERSION "3.14.1"

typedef struct sc_host sc_host;

/* Raw OSC reply bytes (from /done, /fail, /n_set, ...). Called on the audio thread. */
typedef void (*sc_host_reply_fn)(void* ctx, const char* osc, int size);
/* Engine log/error text (scprintf). May be called from the audio thread. */
typedef void (*sc_host_log_fn)(void* ctx, const char* text);

sc_host* sc_host_new(int in_channels, int out_channels, double sample_rate, sc_host_reply_fn reply_fn,
                     sc_host_log_fn log_fn, void* ctx);
void sc_host_free(sc_host* h);
int sc_host_valid(const sc_host* h);

/* Run one SC block (SC_HOST_BLOCK_SIZE frames). in[]/out[] hold one pointer per
   channel; in may be NULL, out entries may be NULL to discard. */
void sc_host_block(sc_host* h, const float* const* in, float* const* out);

/* Run one completed OSC message immediately (audio thread only). Returns the
   SC error code (0 = ok). */
int sc_host_osc(sc_host* h, const char* data, int size);

/* Tear down and recreate the world (audio thread only). */
int sc_host_reset(sc_host* h);

/* Engine sample rate of the live world. */
double sc_host_sample_rate(const sc_host* h);

#ifdef __cplusplus
}
#endif

#endif
