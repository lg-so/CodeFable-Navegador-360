#ifndef CF_MEDIA_H
#define CF_MEDIA_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MEDIA_MAX_PLAYERS 2
#define CF_MEDIA_MAX_BYTES (12u * 1024u * 1024u)
#define CF_MEDIA_TARGET_RATE 48000u

typedef enum {
    CF_MEDIA_FMT_UNKNOWN = 0,
    CF_MEDIA_FMT_WAV = 1,
    CF_MEDIA_FMT_MP3 = 2,
    CF_MEDIA_FMT_MPEG1 = 3,
    CF_MEDIA_FMT_FFMPEG = 4 /* MP4/H.264/AAC, WebM/VP8/Opus/Vorbis, OGG, etc. via FFmpeg LGPL */
} CfMediaFormat;

typedef struct {
    bool in_use;
    bool is_video;
    bool playing;
    bool muted;
    bool loop;
    bool supported;
    bool fullscreen;
    float volume; /* 0.0f .. 1.0f */
    CfMediaFormat format;

    char url[512];
    char codec_info[64];
    char status_text[128];

    uint8_t *raw_data;
    size_t raw_size;

    uint32_t sample_rate;
    uint32_t channels;
    double duration_sec;
    double current_sec;
    uint32_t decoded_frames;
    uint32_t dropped_frames;
    bool adaptive_fast_mode;

    /* Quadro de video atual (RGBA8888) */
    int32_t video_w;
    int32_t video_h;
    int32_t src_video_w;
    int32_t src_video_h;
    uint8_t *video_rgba;
    uint64_t last_tick_ms;

    /* Handles opacos de decodificacao (drwav*, drmp3*, plm_t*, CfFfmpegState*) */
    void *decoder;
    float *pcm_ring;
    size_t pcm_count;
    size_t pcm_read;
    size_t pcm_cap;
} CfMediaPlayer;

typedef struct {
    CfMediaPlayer slots[CF_MEDIA_MAX_PLAYERS];
    size_t count;
    size_t total_bytes;
    pthread_mutex_t lock;
    bool lock_init;
    bool hw_audio_active;
} CfMediaPool;

void cf_media_pool_init(CfMediaPool *pool);
void cf_media_pool_clear(CfMediaPool *pool);
void cf_media_pool_destroy(CfMediaPool *pool);

CfMediaFormat cf_media_sniff_format(const uint8_t *data, size_t len, const char *url);

/* Carrega midia HTML5 em buffer limitado por RAM e inicializa FFmpeg (H.264/AAC/MP4/WebM/VP8/Opus/MP3/WAV)
 * ou decodificadores nativos. */
int32_t cf_media_pool_load(CfMediaPool *pool, const char *url, bool is_video,
                           const uint8_t *data, size_t len, bool autoplay, bool loop, bool muted);

void cf_media_toggle_play(CfMediaPool *pool, int32_t index);
void cf_media_toggle_mute(CfMediaPool *pool, int32_t index);
void cf_media_set_playing(CfMediaPool *pool, int32_t index, bool play);
void cf_media_set_volume(CfMediaPool *pool, int32_t index, float volume);
void cf_media_adjust_volume(CfMediaPool *pool, int32_t index, float delta);
void cf_media_toggle_fullscreen(CfMediaPool *pool, int32_t index);
bool cf_media_seek(CfMediaPool *pool, int32_t index, double target_sec);

/* Avanca decodificacao de quadros de video com sincronizacao PTS e qualidade adaptavel. */
bool cf_media_pool_tick(CfMediaPool *pool, uint64_t now_ms);

/* Mixa audio PCM stereo 48 kHz (float intercalado L,R) para a thread XAudio do Xbox 360. */
size_t cf_media_pool_mix_audio_48k(CfMediaPool *pool, float *out_stereo_lr, size_t num_frames);

const CfMediaPlayer *cf_media_pool_get(const CfMediaPool *pool, int32_t index);
int32_t cf_media_pool_fullscreen_index(const CfMediaPool *pool);
void cf_media_pool_move(CfMediaPool *dst, CfMediaPool *src);

#ifdef __cplusplus
}
#endif

#endif /* CF_MEDIA_H */
