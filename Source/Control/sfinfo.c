// porres 2025

#include <m_pd.h>
#include <sndfile.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <math.h>

static t_class *sfinfo_class;

typedef struct _aiff_marker{
    uint16_t id;           // Marker ID
    uint32_t position;     // Position in sample frames
    char     name[256];    // Marker name (Pascal string)
}t_aiff_marker;

typedef struct _aiff_loops{
    uint16_t playMode;     // 0=no loop, 1=forward, 2=forward/backward
    uint16_t beginLoop;    // Marker ID for loop start
    uint16_t endLoop;      // Marker ID for loop end
}t_aiff_loops;

typedef struct _aiff_INST{
    int8_t   baseNote;     // MIDI note number 0-127
    int8_t   detune;       // Detune in cents (-50 to +50)
    int8_t   lowNote;      // MIDI note number 0-127
    int8_t   highNote;     // MIDI note number 0-127
    int8_t   lowVelocity;  // MIDI velocity 1-127
    int8_t   highVelocity; // MIDI velocity 1-127
    int16_t  gain;         // Gain in dB
    t_aiff_loops sustainLoop;
    t_aiff_loops releaseLoop;
}t_aiff_INST;

typedef struct _sfinfo{
    t_object        x_obj;
    t_outlet       *x_info_outlet;
    AVFormatContext *x_ic;
    t_canvas       *x_canvas;
    char            x_path[MAXPDSTRING];
    t_symbol       *x_ext;
    t_atom          x_info[1];
    int             x_opened;
// AIFF Metadata
    t_aiff_marker  *x_markers;
    uint16_t        x_nummarkers;
    t_aiff_INST     x_instrument;
/*    int             x_nchans;
    int             x_nsamps;
    int             x_bitsize;
    t_float         x_sample_rate;*/
}t_sfinfo;


// Old hand-rolled AIFF MARK/INST parser, kept for reference (superseded by libsndfile).
#if 0
static uint16_t swap16(uint16_t x){
    return ((x & 0xff) << 8) | ((x & 0xff00) >> 8);
}

static uint32_t swap32(uint32_t x){
    return ((x & 0xff) << 24) | ((x & 0xff00) << 8) |
           ((x & 0xff0000) >> 8) | ((x & 0xff000000) >> 24);
}

static int read_markers(t_sfinfo *x, FILE *fp, uint32_t chunk_size){
    uint16_t num_markers;
    if(fread(&num_markers, 2, 1, fp) != 1){
        pd_error(x, "[sfinfo]: error reading number of markers");
        return(0);
    }
    num_markers = swap16(num_markers);
//    post("chunk_size = %u", chunk_size);
//    post("file contains %d markers", num_markers);
    size_t expected_size = 2 + (num_markers * (2 + 4 + 1)); // Base size without names
    if (chunk_size < expected_size) {
        pd_error(x, "[sfinfo]: invalid MARK chunk size (%u)", chunk_size);
        return(0);
    }
    x->x_markers = getbytes(num_markers * sizeof(t_aiff_marker));
    x->x_nummarkers = num_markers;
    for(size_t i = 0; i < num_markers; i++){
        t_aiff_marker *m = &x->x_markers[i];
        unsigned char id_bytes[2];
        unsigned char pos_bytes[4];
        // Read marker ID (2 bytes)
        if(fread(id_bytes, 2, 1, fp) != 1){
            pd_error(x, "[sfinfo]: error reading marker id");
            return(0);
        }
//        post("marker %d - ID: %02x %02x", i, id_bytes[0], id_bytes[1]);
        // Read position (4 bytes)
        if(fread(pos_bytes, 4, 1, fp) != 1){
            pd_error(x, "[sfinfo]: error reading marker position");
            return(0);
        }
//        post("marker %d - position bytes: %02x %02x %02x %02x",
//             i, pos_bytes[0], pos_bytes[1], pos_bytes[2], pos_bytes[3]);
        // Set marker ID (1-based index as per AIFF spec)
//        m->id = i + 1;
        m->id = swap16(*(uint16_t *)id_bytes);
        // Calculate position using standard big-endian 32-bit format
        // This is the same for ALL markers - no special cases
        m->position = swap32(*(uint32_t *)pos_bytes);
        // Read Pascal string (pstring):
        // First byte is the length count
        uint8_t namelen;
        if(fread(&namelen, 1, 1, fp) != 1){
            pd_error(x, "[sfinfo]: error reading marker name length");
            return(0);
        }
        // Safety check on name length
        if(namelen > 100)
            namelen = 100;
        // Read the text bytes
        if(fread(m->name, namelen, 1, fp) != 1){
            pd_error(x, "[sfinfo]: error reading marker name");
            return(0);
        }
        m->name[namelen] = '\0';  // Null-terminate the string
        // Handle padding according to AIFF-1.3 spec:
        // - A pstring consists of: [1 byte count][N bytes text][optional pad byte]
        // - Total length (count byte + text bytes + optional pad) must be even
        // - Therefore: if text length is even, we need a pad byte
        //             if text length is odd, we don't need a pad byte
        if((namelen % 2) == 0){
//            post("marker %d - skipping padding byte (text length %d is even)", i, namelen);
            fseek(fp, 1, SEEK_CUR);
        }
//        post("marker: id = %d / name = '%s' / pos = %d", m->id, m->name, m->position);
    }
    return(1);
}

// Helper function to convert loop mode to a human-readable string
const char *loop_mode_to_string(int mode){
    switch (mode){
        case 0: return "No Loop";
        case 1: return "Forward Loop";
        case 2: return "Alternating Loop";
        default: return "Invalid Mode";
    }
}

// Function to find the index of a marker by its ID
int find_index(t_sfinfo *x, int marker){
    for(uint16_t i = 0; i < x->x_nummarkers; i++){
        if(marker == x->x_markers[i].id)
            return(i); // Return the index if the ID matches
    }
    return(-1); // no match is found
}

static void read_output(t_sfinfo *x){
    int susloop = x->x_instrument.sustainLoop.playMode > 0;
    int idx1 = 0, idx2 = 0, idx3 = 0, idx4 = 0;
    if(susloop){
        idx1 = find_index(x, x->x_instrument.sustainLoop.beginLoop);
        idx2 = find_index(x, x->x_instrument.sustainLoop.endLoop);
    }
    int relloop = x->x_instrument.releaseLoop.playMode > 0;
    if(relloop){
        idx3 = x->x_instrument.sustainLoop.beginLoop;
        idx4 = x->x_instrument.sustainLoop.endLoop;
    }
/*    post("----------------------------------");
    post("Sample Size: %d", x->x_nsamps);
    post("Sample Rate: %.1f", x->x_sample_rate);
    post("Channels: %d", x->x_nchans);
    post("Bits: %d", x->x_bitsize);
    post("INST DATA -------------------------");
    post("Base Note: %d", x->x_instrument.baseNote);
    post("Detune: %d cents", x->x_instrument.detune);
    post("MIDI Note Range: %d - %d", x->x_instrument.lowNote, x->x_instrument.highNote);
    post("Velocity Range: %d - %d", x->x_instrument.lowVelocity, x->x_instrument.highVelocity);
    post("Gain: %d dB", x->x_instrument.gain);
    post("Sustain Loop: Mode = %s, Begin marker = %d, End marker = %d",
         loop_mode_to_string(x->x_instrument.sustainLoop.playMode),
         x->x_instrument.sustainLoop.beginLoop,
         x->x_instrument.sustainLoop.endLoop);
    if(x->x_instrument.sustainLoop.playMode > 0){
        post("name: %s | pos: %d", x->x_markers[idx1].name, x->x_markers[idx1].position);
        post("name: %s | pos: %d", x->x_markers[idx2].name, x->x_markers[idx2].position);
    }
    post("Release Loop: Mode = %s, Begin marker = %d, End marker = %d",
         loop_mode_to_string(x->x_instrument.releaseLoop.playMode),
         x->x_instrument.releaseLoop.beginLoop,
         x->x_instrument.releaseLoop.endLoop);
    if(x->x_instrument.releaseLoop.playMode > 0){
        post("name: %s | pos: %d", x->x_markers[idx3].name, x->x_markers[idx3].position);
        post("name: %s | pos: %d", x->x_markers[idx4].name, x->x_markers[idx4].position);
    }
    post("----------------------------------");*/
//
/*    t_atom header[4];
    SETFLOAT(header+0, x->x_nsamps);
    SETFLOAT(header+1, x->x_sample_rate);
    SETFLOAT(header+2, x->x_nchans);
    SETFLOAT(header+3, x->x_bitsize);
    outlet_anything(x->x_obj.ob_outlet, gensym("header"), 4, header);*/
//
    t_atom inst[13];
    SETFLOAT(inst+0, x->x_instrument.baseNote);
    SETFLOAT(inst+1, x->x_instrument.detune);
    SETFLOAT(inst+2, x->x_instrument.lowNote);
    SETFLOAT(inst+3, x->x_instrument.highNote);
    SETFLOAT(inst+4, x->x_instrument.lowVelocity);
    SETFLOAT(inst+5, x->x_instrument.highVelocity);
    SETFLOAT(inst+6, x->x_instrument.gain);
    SETFLOAT(inst+7, susloop);
    SETFLOAT(inst+8, susloop ? x->x_markers[idx1].position : 0);
    SETFLOAT(inst+9, susloop ? x->x_markers[idx2].position : 0);
    SETFLOAT(inst+10, relloop);
    SETFLOAT(inst+11, relloop ? x->x_markers[idx3].position : 0);
    SETFLOAT(inst+12, relloop ? x->x_markers[idx4].position : 0);
    outlet_anything(x->x_obj.ob_outlet, gensym("inst"), 13, inst);
}

static int read_instrument(t_sfinfo *x, FILE *fp){
    t_aiff_INST *inst = &x->x_instrument;
    // Parse basic parameters
    if(fread(&inst->baseNote, 1, 1, fp) != 1 ||
        fread(&inst->detune, 1, 1, fp) != 1 ||
        fread(&inst->lowNote, 1, 1, fp) != 1 ||
        fread(&inst->highNote, 1, 1, fp) != 1 ||
        fread(&inst->lowVelocity, 1, 1, fp) != 1 ||
        fread(&inst->highVelocity, 1, 1, fp) != 1 ||
        fread(&inst->gain, 2, 1, fp) != 1) {
        pd_error(x, "[sfinfo]: error reading INST chunk basic parameters");
        return(0);
    }
    unsigned char raw_data[12]; // Adjusted to 12 bytes
    if (fread(raw_data, 12, 1, fp) != 1) { // Read 12 bytes
        pd_error(x, "[sfinfo]: error reading sustain loop data");
        return(0);
    }
    // Sustain Loop
    inst->sustainLoop.playMode = (raw_data[0] << 8) | raw_data[1];
    inst->sustainLoop.beginLoop = (raw_data[2] << 8) | raw_data[3];
    inst->sustainLoop.endLoop = (raw_data[4] << 8) | raw_data[5];
    // Release Loop
    inst->releaseLoop.playMode = (raw_data[6] << 8) | raw_data[7];
    inst->releaseLoop.beginLoop = (raw_data[8] << 8) | raw_data[9];
    inst->releaseLoop.endLoop = (raw_data[10] << 8) | raw_data[11];
    return(1);
}

// Helper function to convert 80-bit extended float to double
/*static double extended_to_double(const uint8_t *bytes) {
    // Log raw bytes of the 80-bit extended float
    // Extract exponent (first 2 bytes, big-endian)
    uint16_t exponent = (bytes[0] << 8) | bytes[1];
//    post("Exponent (raw): %u", exponent);
    // Extract mantissa (next 8 bytes, big-endian)
    uint64_t mantissa = 0;
    for (int i = 0; i < 8; i++) {
        mantissa |= ((uint64_t)bytes[i + 2]) << ((7 - i) * 8);
    }
//    post("Mantissa (raw): %llu", mantissa);
    // Handle special case: exponent == 0 && mantissa == 0
    if(exponent == 0 && mantissa == 0){
//        post("Exponent and mantissa are both zero");
        return 0.0;
    }
    // Bias for 80-bit extended float
    int bias = 16383;
    int actual_exponent = exponent - bias;
//    post("Actual exponent: %d", actual_exponent);
    // Compute the value: mantissa * 2^(actual_exponent - 63)
    double value = (double)mantissa * pow(2.0, actual_exponent - 63);
//    post("Computed sample rate: %f", value);
    return(value);
}

// Function to parse the COMM chunk
static void read_comm_chunk(t_sfinfo *x, FILE *fp, uint32_t chunk_size){
    // Validate the chunk size
    size_t expected_data_size = 18; // Fixed size of the COMM data portion
    if (chunk_size != expected_data_size) {
        pd_error(x, "[sfinfo]: invalid COMM chunk size (%u)", chunk_size);
        return;
    }
    uint16_t num_channels;
    uint32_t num_sample_frames;
    uint16_t sample_size;
    uint8_t sample_rate_bytes[10];
    // Read Num Channels (2 bytes)
    if (fread(&num_channels, 2, 1, fp) != 1) {
        pd_error(x, "[sfinfo]: error reading COMM chunk (num channels)");
        return;
    }
    num_channels = swap16(num_channels);
//    post("Num channels: %u", num_channels);
    // Read Num Sample Frames (4 bytes)
    if (fread(&num_sample_frames, 4, 1, fp) != 1) {
        pd_error(x, "[sfinfo]: error reading COMM chunk (num sample frames)");
        return;
    }
    num_sample_frames = swap32(num_sample_frames);
//    post("Num sample frames: %u", num_sample_frames);
    // Read Sample Size (2 bytes)
    if (fread(&sample_size, 2, 1, fp) != 1) {
        pd_error(x, "[sfinfo]: error reading COMM chunk (sample size)");
        return;
    }
    sample_size = swap16(sample_size);
//    post("Sample size (bits): %u", sample_size);
    // Read Sample Rate (10 bytes)
    if (fread(sample_rate_bytes, 10, 1, fp) != 1) {
        pd_error(x, "[sfinfo]: error reading COMM chunk (sample rate)");
        return;
    }
    // Convert sample rate from 80-bit extended float to double
    double sample_rate = extended_to_double(sample_rate_bytes);
    // Output the metadata to Pd outlets
//    post("COMM chunk:  nsamples = %u / sample rate = %.1f / channels = %d / bits = %d",
//         num_sample_frames, sample_rate, num_channels, sample_size);
    x->x_nchans = num_channels;
    x->x_nsamps = num_sample_frames;
    x->x_bitsize = sample_size;
    x->x_sample_rate = sample_rate;
}*/
#endif // old AIFF parser

// FFmpeg helpers
static AVStream *sfinfo_ffmpeg_stream(t_sfinfo *x){
    x->x_ic = avformat_alloc_context();
    if(avformat_open_input(&x->x_ic, x->x_path, NULL, NULL) != 0){
        pd_error(x, "[sfinfo]: Could not open file '%s'", x->x_path);
        return(NULL);
    }
    if(avformat_find_stream_info(x->x_ic, NULL) < 0){
        pd_error(x, "[sfinfo]: Could not find stream information");
        avformat_close_input(&x->x_ic);
        return(NULL);
    }
    for(unsigned int i = 0; i < x->x_ic->nb_streams; i++){
        if(x->x_ic->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            return(x->x_ic->streams[i]);
    }
    pd_error(x, "[sfinfo]: Could not find any audio stream in the file");
    avformat_close_input(&x->x_ic);
    return(NULL);
}

static unsigned int sfinfo_ffmpeg_channels(AVStream *stream){
    AVChannelLayout layout = {0};
    if(stream->codecpar->ch_layout.u.mask)
        av_channel_layout_from_mask(&layout, stream->codecpar->ch_layout.u.mask);
    else
        av_channel_layout_default(&layout, stream->codecpar->ch_layout.nb_channels);
    unsigned int n = layout.nb_channels;
    av_channel_layout_uninit(&layout);
    return(n);
}

// FFmpeg fallback for formats libsndfile cannot open.
void* sfinfo_nchs(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return(NULL);
    }
    AVStream *stream = sfinfo_ffmpeg_stream(x);
    if(!stream)
        return(NULL);
    unsigned int num_channels = sfinfo_ffmpeg_channels(stream);
    avformat_close_input(&x->x_ic);
    SETFLOAT(x->x_info + 0, (t_float)num_channels);
    outlet_anything(x->x_info_outlet, gensym("channels"), 1, x->x_info);
    return(NULL);
}

#if 0 // old hand-rolled AIFF INST chunk reader
static void sfinfo_inst(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    FILE *fp = fopen(x->x_path, "rb");
    if(!fp){
        pd_error(x, "[sfinfo]: error opening '%s'", x->x_path);
        return;
    }
    char id[4];
    uint32_t size;
    char formtype[4];
    // Read FORM chunk
    if(fread(id, 4, 1, fp) != 1 || strncmp(id, "FORM", 4)){
        pd_error(x, "[sfinfo]: %s: not an AIFF file (no FORM chunk)", x->x_path);
        fclose(fp);
        return;
    }
    if(fread(&size, 4, 1, fp) != 1){
        pd_error(x, "[sfinfo]: %s: corrupt AIFF file (no chunk size)", x->x_path);
        fclose(fp);
        return;
    }
    size = swap32(size);
    if(fread(formtype, 4, 1, fp) != 1 || (strncmp(formtype, "AIFF", 4)
    && strncmp(formtype, "AIFC", 4))){
        pd_error(x, "[sfinfo]: %s: not an AIFF/AIFC file", x->x_path);
        fclose(fp);
        return;
    }
    // Iterate through chunks
    while(!feof(fp)){
        char chunk_id[4];
        uint32_t chunk_size;
        // Read chunk ID and size
        if(fread(chunk_id, 4, 1, fp) != 1)
            break;
        if(fread(&chunk_size, 4, 1, fp) != 1)
            break;
        chunk_size = swap32(chunk_size);
        // Handle known chunks
//        if(!strncmp(chunk_id, "COMM", 4))
//            read_comm_chunk(x, fp, chunk_size);
//        else if(!strncmp(chunk_id, "MARK", 4)){
        if(!strncmp(chunk_id, "MARK", 4)){
            if(x->x_markers){
                freebytes(x->x_markers, x->x_nummarkers * sizeof(t_aiff_marker));
                x->x_markers = NULL;
                x->x_nummarkers = 0;
            }
            if(!read_markers(x, fp, chunk_size))
                break;
        }
        else if(!strncmp(chunk_id, "INST", 4)){
            if(!read_instrument(x, fp)){
                pd_error(x, "[sfinfo]: error reading instrument chunk");
                break;
            }
        }
        else // Skip unknown chunks
            fseek(fp, chunk_size + (chunk_size & 1), SEEK_CUR);
    }
    read_output(x);
    fclose(fp);
}
#endif // old AIFF INST chunk reader

static int sfinfo_loop_mode(int mode){
    if(mode == SF_LOOP_NONE || mode == 0)
        return(0);
    if(mode == SF_LOOP_FORWARD)
        return(1);
    return(2);
}

static void sfinfo_channels(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SF_INFO info;
    memset(&info, 0, sizeof(info));
    SNDFILE *sf = sf_open(x->x_path, SFM_READ, &info);
    if(!sf){
        sfinfo_nchs(x); // FFmpeg fallback
        return;
    }
    int nchs = info.channels;
    sf_close(sf);
    SETFLOAT(x->x_info + 0, (t_float)nchs);
    outlet_anything(x->x_info_outlet, gensym("channels"), 1, x->x_info);
}

static void sfinfo_ext(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SETSYMBOL(x->x_info + 0, x->x_ext);
    outlet_anything(x->x_obj.ob_outlet, gensym("ext"), 1, x->x_info);
}

static void sfinfo_info(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SF_INFO info;
    memset(&info, 0, sizeof(info));
    SNDFILE *sf = sf_open(x->x_path, SFM_READ, &info);
    if(sf){
        t_float duration_ms = (t_float)((double)info.frames / (double)info.samplerate * 1000.0);
        t_atom out[4];
        SETFLOAT(out+0, (t_float)info.samplerate);
        SETFLOAT(out+1, (t_float)info.frames);
        SETFLOAT(out+2, duration_ms);
        SETFLOAT(out+3, (t_float)info.channels);
        outlet_list(x->x_obj.ob_outlet, &s_list, 4, out);
        sf_close(sf);
        return;
    }
    // FFmpeg fallback (e.g. some MP3s libsndfile can't decode)
    AVStream *stream = sfinfo_ffmpeg_stream(x);
    if(!stream)
        return;
    unsigned int nchs = sfinfo_ffmpeg_channels(stream);
    int sr = stream->codecpar->sample_rate;
    double dur = 0.0;
    if(stream->duration != AV_NOPTS_VALUE)
        dur = (double)stream->duration * av_q2d(stream->time_base);
    else if(x->x_ic->duration != AV_NOPTS_VALUE)
        dur = (double)x->x_ic->duration / AV_TIME_BASE;
    double frames = dur * sr;
    avformat_close_input(&x->x_ic);
    t_atom out[4];
    SETFLOAT(out+0, (t_float)sr);
    SETFLOAT(out+1, (t_float)frames);
    SETFLOAT(out+2, (t_float)(dur * 1000.0));
    SETFLOAT(out+3, (t_float)nchs);
    outlet_list(x->x_obj.ob_outlet, &s_list, 4, out);
}

static void sfinfo_peak(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SF_INFO info;
    memset(&info, 0, sizeof(info));
    SNDFILE *sf = sf_open(x->x_path, SFM_READ, &info);
    if(!sf){
        pd_error(x, "[sfinfo]: %s: %s", x->x_path, sf_strerror(NULL));
        return;
    }
    const int blocksize = 4096;
    double *buf = getbytes(blocksize * info.channels * sizeof(double));
    sf_count_t nread;
    double peak = 0.0;
    while((nread = sf_readf_double(sf, buf, blocksize)) > 0){
        sf_count_t total = nread * info.channels;
        for(sf_count_t i = 0; i < total; i++){
            double v = buf[i] < 0 ? -buf[i] : buf[i];
            if(v > peak) peak = v;
        }
    }
    freebytes(buf, blocksize * info.channels * sizeof(double));
    sf_close(sf);
    double db = peak > 0.0 ? 20.0 * log10(peak) : -999.0;
    t_atom out[2];
    SETFLOAT(out+0, (t_float)peak);
    SETFLOAT(out+1, (t_float)db);
    outlet_anything(x->x_obj.ob_outlet, gensym("peak"), 2, out);
}

static int sfinfo_bitdepth(int format){
    switch(format & SF_FORMAT_SUBMASK){
        case SF_FORMAT_PCM_S8:
        case SF_FORMAT_PCM_U8:
        case SF_FORMAT_DPCM_8:
            return(8);
        case SF_FORMAT_PCM_16:
        case SF_FORMAT_DPCM_16:
            return(16);
        case SF_FORMAT_PCM_24:
            return(24);
        case SF_FORMAT_PCM_32:
        case SF_FORMAT_FLOAT:
            return(32);
        case SF_FORMAT_DOUBLE:
            return(64);
        default:
            return(0);
    }
}

// 'inst' (AIFF only): baseNote detune lowNote highNote lowVelocity highVelocity
// gain sustainLoopMode sustainStart sustainEnd releaseLoopMode releaseStart releaseEnd
static void sfinfo_inst(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SF_INFO info;
    memset(&info, 0, sizeof(info));
    SNDFILE *sf = sf_open(x->x_path, SFM_READ, &info);
    if(!sf){
        pd_error(x, "[sfinfo]: %s: %s", x->x_path, sf_strerror(NULL));
        return;
    }
    if((info.format & SF_FORMAT_TYPEMASK) != SF_FORMAT_AIFF){
        pd_error(x, "[sfinfo]: %s: no AIFF instrument info (try 'smpl')", x->x_path);
        sf_close(sf);
        return;
    }
    SF_INSTRUMENT inst;
    memset(&inst, 0, sizeof(inst));
    if(sf_command(sf, SFC_GET_INSTRUMENT, &inst, sizeof(inst)) != SF_TRUE){
        pd_error(x, "[sfinfo]: %s: no instrument metadata", x->x_path);
        sf_close(sf);
        return;
    }
    int susloop = sfinfo_loop_mode(inst.loops[0].mode);
    int relloop = sfinfo_loop_mode(inst.loops[1].mode);
    t_atom out[13];
    SETFLOAT(out+0, (t_float)inst.basenote);
    SETFLOAT(out+1, (t_float)inst.detune);
    SETFLOAT(out+2, (t_float)inst.key_lo);
    SETFLOAT(out+3, (t_float)inst.key_hi);
    SETFLOAT(out+4, (t_float)inst.velocity_lo);
    SETFLOAT(out+5, (t_float)inst.velocity_hi);
    SETFLOAT(out+6, (t_float)inst.gain);
    SETFLOAT(out+7, (t_float)susloop);
    SETFLOAT(out+8, (t_float)(susloop ? inst.loops[0].start : 0));
    SETFLOAT(out+9, (t_float)(susloop ? inst.loops[0].end : 0));
    SETFLOAT(out+10, (t_float)relloop);
    SETFLOAT(out+11, (t_float)(relloop ? inst.loops[1].start : 0));
    SETFLOAT(out+12, (t_float)(relloop ? inst.loops[1].end : 0));
    outlet_anything(x->x_obj.ob_outlet, gensym("inst"), 13, out);
    sf_close(sf);
}

// 'smpl' (WAV/WAVEX only): baseNote detune loopCount then start end count per loop
static void sfinfo_smpl(t_sfinfo *x){
    if(!x->x_opened){
        pd_error(x, "[sfinfo]: No file loaded");
        return;
    }
    SF_INFO info;
    memset(&info, 0, sizeof(info));
    SNDFILE *sf = sf_open(x->x_path, SFM_READ, &info);
    if(!sf){
        pd_error(x, "[sfinfo]: %s: %s", x->x_path, sf_strerror(NULL));
        return;
    }
    int type = info.format & SF_FORMAT_TYPEMASK;
    if(type != SF_FORMAT_WAV && type != SF_FORMAT_WAVEX){
        pd_error(x, "[sfinfo]: %s: no WAV smpl info (try 'inst')", x->x_path);
        sf_close(sf);
        return;
    }
    SF_INSTRUMENT inst;
    memset(&inst, 0, sizeof(inst));
    if(sf_command(sf, SFC_GET_INSTRUMENT, &inst, sizeof(inst)) != SF_TRUE){
        pd_error(x, "[sfinfo]: %s: no smpl chunk", x->x_path);
        sf_close(sf);
        return;
    }
    int count = inst.loop_count > 16 ? 16 : inst.loop_count;
    t_atom out[3 + 16 * 3];
    SETFLOAT(out+0, (t_float)inst.basenote);
    SETFLOAT(out+1, (t_float)inst.detune);
    SETFLOAT(out+2, (t_float)count);
    for(int i = 0; i < count; i++){
        SETFLOAT(out+3 + i*3 + 0, (t_float)inst.loops[i].start);
        SETFLOAT(out+3 + i*3 + 1, (t_float)inst.loops[i].end);
        SETFLOAT(out+3 + i*3 + 2, (t_float)inst.loops[i].count);
    }
    outlet_anything(x->x_obj.ob_outlet, gensym("smpl"), 3 + count*3, out);
    sf_close(sf);
}

static int sfinfo_find_file(t_sfinfo *x, t_symbol *file, char *dir_out){
    static char fname[MAXPDSTRING];
    char *bufptr;
    int fd = canvas_open(x->x_canvas, file->s_name, "", fname, &bufptr, MAXPDSTRING, 1);
    if(fd < 0){
        pd_error(x, "[sfinfo] file '%s' not found", file->s_name);
        return(0);
    }
    else if(bufptr > fname){
        bufptr[-1] = '/';
        strcpy(dir_out, fname);
    }
    sys_close(fd);
    return(1);
}

void sfinfo_read(t_sfinfo* x, t_symbol* file){
    x->x_opened = sfinfo_find_file(x, file, x->x_path);
    x->x_ext = gensym("");
    if(x->x_opened){
        const char *base = strrchr(x->x_path, '/');
        base = base ? base + 1 : x->x_path;
        const char *dot = strrchr(base, '.');
        if(dot && dot[1]){
            char ext[MAXPDSTRING];
            strncpy(ext, dot + 1, sizeof(ext) - 1);
            ext[sizeof(ext) - 1] = '\0';
            x->x_ext = gensym(ext);
        }
    }
}

static void sfinfo_free(t_sfinfo *x){
    if(x->x_ic)
        avformat_close_input(&x->x_ic);
}

static void *sfinfo_new(t_symbol *s, int ac, t_atom *av){
    t_sfinfo *x = (t_sfinfo *)pd_new(sfinfo_class);
    x->x_ic = NULL;
    x->x_canvas = canvas_getcurrent();
    x->x_ext = gensym("");
    x->x_info_outlet = outlet_new(&x->x_obj, &s_list);
    return(x);
}

void sfinfo_setup(void) {
    sfinfo_class = class_new(gensym("sfinfo"), (t_newmethod)sfinfo_new,
        (t_method)sfinfo_free, sizeof(t_sfinfo), 0, A_GIMME, 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_read, gensym("read"), A_SYMBOL, 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_channels, gensym("channels"), 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_ext, gensym("ext"), 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_info, gensym("info"), 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_peak, gensym("peak"), 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_inst, gensym("inst"), 0);
    class_addmethod(sfinfo_class, (t_method)sfinfo_smpl, gensym("smpl"), 0);
}
