#include "cf_media.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_DR_LIBS
#define DR_WAV_NO_STDIO
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define DR_MP3_NO_STDIO
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#endif

#ifdef CF_ENABLE_PL_MPEG
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"
#endif

#ifdef CF_ENABLE_FFMPEG
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

typedef struct {
    const uint8_t *buf;
    size_t size;
    size_t pos;

    AVIOContext *avio;
    uint8_t *avio_buf;
    AVFormatContext *fmt;

    int vstream;
    int astream;
    AVCodecContext *vctx;
    AVCodecContext *actx;
    struct SwsContext *sws;
    SwrContext *swr;
    AVPacket *pkt;
    AVFrame *vframe;
    AVFrame *aframe;
    double v_tb;
    double a_tb;
    double last_video_pts;
} CfFfmpegState;

static int ff_read_packet(void *opaque, uint8_t *buf, int buf_size)
{
    CfFfmpegState *st = (CfFfmpegState *)opaque;
    if (!st || st->pos >= st->size) return AVERROR_EOF;
    size_t rem = st->size - st->pos;
    size_t take = (size_t)buf_size < rem ? (size_t)buf_size : rem;
    memcpy(buf, st->buf + st->pos, take);
    st->pos += take;
    return (int)take;
}

static int64_t ff_seek_packet(void *opaque, int64_t offset, int whence)
{
    CfFfmpegState *st = (CfFfmpegState *)opaque;
    if (!st) return -1;
    if (whence == AVSEEK_SIZE) return (int64_t)st->size;
    int64_t np = 0;
    if (whence == SEEK_SET) np = offset;
    else if (whence == SEEK_CUR) np = (int64_t)st->pos + offset;
    else if (whence == SEEK_END) np = (int64_t)st->size + offset;
    else return -1;
    if (np < 0 || (size_t)np > st->size) return -1;
    st->pos = (size_t)np;
    return np;
}

static void ff_destroy(CfFfmpegState *st)
{
    if (!st) return;
    if (st->sws) sws_freeContext(st->sws);
    if (st->swr) swr_free(&st->swr);
    if (st->vframe) av_frame_free(&st->vframe);
    if (st->aframe) av_frame_free(&st->aframe);
    if (st->pkt) av_packet_free(&st->pkt);
    if (st->vctx) avcodec_free_context(&st->vctx);
    if (st->actx) avcodec_free_context(&st->actx);
    if (st->fmt) avformat_close_input(&st->fmt);
    if (st->avio) {
        av_freep(&st->avio->buffer);
        avio_context_free(&st->avio);
    }
    free(st);
}

static void ff_push_pcm(CfMediaPlayer *p, const float *samples_lr, size_t stereo_frames)
{
    if (!p || !p->pcm_ring || stereo_frames == 0) return;
    size_t add = stereo_frames * 2u;
    if (p->pcm_read > 0 && p->pcm_read < p->pcm_count) {
        size_t rem = p->pcm_count - p->pcm_read;
        memmove(p->pcm_ring, p->pcm_ring + p->pcm_read, rem * sizeof(float));
        p->pcm_count = rem;
        p->pcm_read = 0;
    } else if (p->pcm_read >= p->pcm_count) {
        p->pcm_count = 0;
        p->pcm_read = 0;
    }
    if (p->pcm_count + add > p->pcm_cap) {
        add = p->pcm_cap - p->pcm_count;
    }
    if (add > 0) {
        memcpy(p->pcm_ring + p->pcm_count, samples_lr, add * sizeof(float));
        p->pcm_count += add;
    }
}

/* Decodifica pacotes ate produzir um quadro de video (se houver) ou encher buffer de audio. */
static bool ff_step_decode(CfMediaPlayer *p, CfFfmpegState *st, bool want_video_frame, double target_pts)
{
    bool got_video = false;
    int max_pkts = want_video_frame ? 28 : 8;
    for (int iter = 0; iter < max_pkts; ++iter) {
        int rc = av_read_frame(st->fmt, st->pkt);
        if (rc < 0) {
            if (p->loop) {
                av_seek_frame(st->fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
                if (st->vctx) avcodec_flush_buffers(st->vctx);
                if (st->actx) avcodec_flush_buffers(st->actx);
                st->last_video_pts = 0.0;
                p->current_sec = 0.0;
                continue;
            }
            p->playing = false;
            break;
        }

        if (st->pkt->stream_index == st->vstream && st->vctx) {
            /* Qualidade adaptavel: sob atraso, pula loop filter em quadros nao-referencia */
            if (p->adaptive_fast_mode) {
                st->vctx->skip_loop_filter = AVDISCARD_NONREF;
            } else {
                st->vctx->skip_loop_filter = AVDISCARD_DEFAULT;
            }
            if (avcodec_send_packet(st->vctx, st->pkt) >= 0) {
                while (avcodec_receive_frame(st->vctx, st->vframe) == 0) {
                    int64_t pts = st->vframe->best_effort_timestamp;
                    double fsec = (pts != AV_NOPTS_VALUE) ? ((double)pts * st->v_tb) : st->last_video_pts;
                    st->last_video_pts = fsec;
                    p->decoded_frames++;

                    if (target_pts > 0.0 && fsec + 0.08 < target_pts) {
                        p->dropped_frames++;
                        p->adaptive_fast_mode = true;
                        continue; /* alcanca o relogio sem renderizar quadro atrasado */
                    }
                    if (st->sws && p->video_rgba) {
                        uint8_t *dst_data[4] = { p->video_rgba, NULL, NULL, NULL };
                        int dst_linesize[4] = { p->video_w * 4, 0, 0, 0 };
                        sws_scale(st->sws,
                                  (const uint8_t *const *)st->vframe->data, st->vframe->linesize,
                                  0, st->vctx->height, dst_data, dst_linesize);
                    }
                    got_video = true;
                }
            }
        } else if (st->pkt->stream_index == st->astream && st->actx && st->swr) {
            if (avcodec_send_packet(st->actx, st->pkt) >= 0) {
                while (avcodec_receive_frame(st->actx, st->aframe) == 0) {
                    int max_out = av_rescale_rnd(swr_get_delay(st->swr, st->actx->sample_rate) + st->aframe->nb_samples,
                                                 CF_MEDIA_TARGET_RATE, st->actx->sample_rate, AV_ROUND_UP);
                    if (max_out > 0 && max_out <= 8192) {
                        float *conv = (float *)malloc((size_t)max_out * 2u * sizeof(float));
                        if (conv) {
                            uint8_t *out_planes[1] = { (uint8_t *)conv };
                            int got_s = swr_convert(st->swr, out_planes, max_out,
                                                    (const uint8_t **)st->aframe->extended_data,
                                                    st->aframe->nb_samples);
                            if (got_s > 0) ff_push_pcm(p, conv, (size_t)got_s);
                            free(conv);
                        }
                    }
                }
            }
        }
        av_packet_unref(st->pkt);
        if (want_video_frame && got_video) break;
        if (!want_video_frame && p->pcm_count - p->pcm_read >= 8192u) break;
    }
    return got_video;
}

static bool ff_open_memory(CfMediaPlayer *p, CfMediaPool *pool, bool autoplay)
{
    CfFfmpegState *st = (CfFfmpegState *)calloc(1, sizeof(*st));
    if (!st) return false;
    st->buf = p->raw_data;
    st->size = p->raw_size;
    st->vstream = -1;
    st->astream = -1;

    st->avio_buf = (uint8_t *)av_malloc(32768);
    if (!st->avio_buf) { ff_destroy(st); return false; }
    st->avio = avio_alloc_context(st->avio_buf, 32768, 0, st, ff_read_packet, NULL, ff_seek_packet);
    if (!st->avio) { av_free(st->avio_buf); st->avio_buf = NULL; ff_destroy(st); return false; }

    st->fmt = avformat_alloc_context();
    if (!st->fmt) { ff_destroy(st); return false; }
    st->fmt->pb = st->avio;
    st->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

    if (avformat_open_input(&st->fmt, NULL, NULL, NULL) < 0) {
        ff_destroy(st);
        return false;
    }
    if (avformat_find_stream_info(st->fmt, NULL) < 0) {
        ff_destroy(st);
        return false;
    }

    for (unsigned i = 0; i < st->fmt->nb_streams; ++i) {
        enum AVMediaType mt = st->fmt->streams[i]->codecpar->codec_type;
        if (mt == AVMEDIA_TYPE_VIDEO && st->vstream < 0) st->vstream = (int)i;
        else if (mt == AVMEDIA_TYPE_AUDIO && st->astream < 0) st->astream = (int)i;
    }
    if (st->vstream < 0 && st->astream < 0) { ff_destroy(st); return false; }

    char vname[24] = "", aname[24] = "";

    if (st->vstream >= 0) {
        AVCodecParameters *par = st->fmt->streams[st->vstream]->codecpar;
        const AVCodec *dec = avcodec_find_decoder(par->codec_id);
        if (dec) {
            st->vctx = avcodec_alloc_context3(dec);
            if (st->vctx && avcodec_parameters_to_context(st->vctx, par) >= 0) {
                /* Distribuicao multithread nos nucleos do Xenon PowerPC */
                st->vctx->thread_count = 3;
                st->vctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
                if (avcodec_open2(st->vctx, dec, NULL) == 0 && st->vctx->width > 0 && st->vctx->height > 0) {
                    p->src_video_w = st->vctx->width;
                    p->src_video_h = st->vctx->height;
                    /* Limite seguro de saida para os 512 MiB do Xbox 360 (<= 640x360 inline / 854x480 max) */
                    int32_t out_w = st->vctx->width;
                    int32_t out_h = st->vctx->height;
                    if (out_w > 640) {
                        out_h = (int32_t)(((int64_t)out_h * 640) / out_w);
                        out_w = 640;
                    }
                    if (out_h > 480) {
                        out_w = (int32_t)(((int64_t)out_w * 480) / out_h);
                        out_h = 480;
                    }
                    out_w &= ~1;
                    out_h &= ~1;
                    if (out_w < 16) out_w = 16;
                    if (out_h < 16) out_h = 16;
                    p->video_w = out_w;
                    p->video_h = out_h;
                    p->video_rgba = (uint8_t *)calloc(1, (size_t)out_w * (size_t)out_h * 4u);
                    st->sws = sws_getContext(st->vctx->width, st->vctx->height, st->vctx->pix_fmt,
                                             out_w, out_h, AV_PIX_FMT_RGBA,
                                             SWS_FAST_BILINEAR, NULL, NULL, NULL);
                    st->v_tb = av_q2d(st->fmt->streams[st->vstream]->time_base);
                    snprintf(vname, sizeof(vname), "%s", dec->name ? dec->name : "video");
                    pool->total_bytes += (size_t)out_w * (size_t)out_h * 4u;
                } else {
                    avcodec_free_context(&st->vctx);
                }
            }
        }
    }

    if (st->astream >= 0) {
        AVCodecParameters *par = st->fmt->streams[st->astream]->codecpar;
        const AVCodec *dec = avcodec_find_decoder(par->codec_id);
        if (dec) {
            st->actx = avcodec_alloc_context3(dec);
            if (st->actx && avcodec_parameters_to_context(st->actx, par) >= 0 &&
                avcodec_open2(st->actx, dec, NULL) == 0) {
                AVChannelLayout out_ch = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&st->swr, &out_ch, AV_SAMPLE_FMT_FLT, CF_MEDIA_TARGET_RATE,
                                        &st->actx->ch_layout, st->actx->sample_fmt, st->actx->sample_rate,
                                        0, NULL) == 0 && swr_init(st->swr) == 0) {
                    p->sample_rate = CF_MEDIA_TARGET_RATE;
                    p->channels = 2;
                    p->pcm_cap = CF_MEDIA_TARGET_RATE * 2u * 2u; /* buffer circular 2s stereo */
                    p->pcm_ring = (float *)calloc(p->pcm_cap, sizeof(float));
                    st->a_tb = av_q2d(st->fmt->streams[st->astream]->time_base);
                    snprintf(aname, sizeof(aname), "%s", dec->name ? dec->name : "audio");
                    pool->total_bytes += p->pcm_cap * sizeof(float);
                } else {
                    if (st->swr) swr_free(&st->swr);
                    avcodec_free_context(&st->actx);
                }
            } else {
                if (st->actx) avcodec_free_context(&st->actx);
            }
        }
    }

    if (!st->vctx && !st->actx) {
        ff_destroy(st);
        return false;
    }

    st->pkt = av_packet_alloc();
    st->vframe = av_frame_alloc();
    st->aframe = av_frame_alloc();
    if (!st->pkt || !st->vframe || !st->aframe) {
        ff_destroy(st);
        return false;
    }

    if (st->fmt->duration != AV_NOPTS_VALUE && st->fmt->duration > 0) {
        p->duration_sec = (double)st->fmt->duration / (double)AV_TIME_BASE;
    }
    p->format = CF_MEDIA_FMT_FFMPEG;
    p->decoder = st;
    p->supported = true;
    p->playing = autoplay;

    /* Pre-decodifica primeiro quadro (thumbnail) e pre-enche audio inicial */
    ff_step_decode(p, st, st->vctx != NULL, 0.0);

    if (vname[0] && aname[0]) {
        snprintf(p->codec_info, sizeof(p->codec_info), "%s + %s", vname, aname);
        snprintf(p->status_text, sizeof(p->status_text), "%s/%s %dx%d", vname, aname, p->src_video_w, p->src_video_h);
    } else if (vname[0]) {
        snprintf(p->codec_info, sizeof(p->codec_info), "%s", vname);
        snprintf(p->status_text, sizeof(p->status_text), "Vídeo %s %dx%d", vname, p->src_video_w, p->src_video_h);
    } else {
        snprintf(p->codec_info, sizeof(p->codec_info), "%s", aname);
        snprintf(p->status_text, sizeof(p->status_text), "Áudio %s 48 kHz", aname);
    }
    return true;
}
#endif

static void free_player_locked(CfMediaPlayer *p)
{
    if (!p) return;
#ifdef CF_ENABLE_FFMPEG
    if (p->format == CF_MEDIA_FMT_FFMPEG && p->decoder) {
        ff_destroy((CfFfmpegState *)p->decoder);
    }
#endif
#ifdef CF_ENABLE_DR_LIBS
    if (p->format == CF_MEDIA_FMT_WAV && p->decoder) {
        drwav_uninit((drwav *)p->decoder);
        free(p->decoder);
    } else if (p->format == CF_MEDIA_FMT_MP3 && p->decoder) {
        drmp3_uninit((drmp3 *)p->decoder);
        free(p->decoder);
    }
#endif
#ifdef CF_ENABLE_PL_MPEG
    if (p->format == CF_MEDIA_FMT_MPEG1 && p->decoder) {
        plm_destroy((plm_t *)p->decoder);
    }
#endif
    free(p->raw_data);
    free(p->video_rgba);
    free(p->pcm_ring);
    memset(p, 0, sizeof(*p));
}

void cf_media_pool_init(CfMediaPool *pool)
{
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
    if (pthread_mutex_init(&pool->lock, NULL) == 0) {
        pool->lock_init = true;
    }
}

void cf_media_pool_clear(CfMediaPool *pool)
{
    if (!pool) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    for (size_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        free_player_locked(&pool->slots[i]);
    }
    pool->count = 0;
    pool->total_bytes = 0;
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_pool_destroy(CfMediaPool *pool)
{
    if (!pool) return;
    cf_media_pool_clear(pool);
    if (pool->lock_init) {
        pthread_mutex_destroy(&pool->lock);
        pool->lock_init = false;
    }
}

CfMediaFormat cf_media_sniff_format(const uint8_t *data, size_t len, const char *url)
{
    if (data && len >= 12) {
        if (memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WAVE", 4) == 0) return CF_MEDIA_FMT_WAV;
        /* MP4 / M4A / MOV (ftyp box) */
        if (memcmp(data + 4, "ftyp", 4) == 0) return CF_MEDIA_FMT_FFMPEG;
        /* WebM / Matroska EBML header 1A 45 DF A3 */
        if (data[0] == 0x1Au && data[1] == 0x45u && data[2] == 0xDFu && data[3] == 0xA3u) return CF_MEDIA_FMT_FFMPEG;
        /* OGG (Opus / Vorbis) */
        if (memcmp(data, "OggS", 4) == 0) return CF_MEDIA_FMT_FFMPEG;
        /* MPEG-1 Program Stream */
        if (data[0] == 0x00u && data[1] == 0x00u && data[2] == 0x01u && (data[3] == 0xBAu || data[3] == 0xB3u)) {
            return CF_MEDIA_FMT_MPEG1;
        }
        /* MP3 */
        if ((data[0] == 'I' && data[1] == 'D' && data[2] == '3') ||
            (data[0] == 0xFFu && (data[1] & 0xE0u) == 0xE0u)) {
            return CF_MEDIA_FMT_MP3;
        }
    }
    if (url) {
        if (strstr(url, ".mp4") || strstr(url, ".m4a") || strstr(url, ".webm") ||
            strstr(url, ".ogg") || strstr(url, ".opus") || strstr(url, ".aac")) return CF_MEDIA_FMT_FFMPEG;
        if (strstr(url, ".wav") || strstr(url, ".WAV")) return CF_MEDIA_FMT_WAV;
        if (strstr(url, ".mp3") || strstr(url, ".MP3")) return CF_MEDIA_FMT_MP3;
        if (strstr(url, ".mpg") || strstr(url, ".mpeg")) return CF_MEDIA_FMT_MPEG1;
    }
    return CF_MEDIA_FMT_UNKNOWN;
}

#ifdef CF_ENABLE_PL_MPEG
static void plm_video_cb(plm_t *plm, plm_frame_t *frame, void *user)
{
    (void)plm;
    CfMediaPlayer *p = (CfMediaPlayer *)user;
    if (!p || !frame || !p->video_rgba) return;
    plm_frame_to_rgba(frame, p->video_rgba, p->video_w * 4);
}

static void plm_audio_cb(plm_t *plm, plm_samples_t *samples, void *user)
{
    (void)plm;
    CfMediaPlayer *p = (CfMediaPlayer *)user;
    if (!p || !samples || !p->pcm_ring) return;
    size_t add = (size_t)samples->count * 2u;
    if (p->pcm_read > 0 && p->pcm_read < p->pcm_count) {
        size_t rem = p->pcm_count - p->pcm_read;
        memmove(p->pcm_ring, p->pcm_ring + p->pcm_read, rem * sizeof(float));
        p->pcm_count = rem;
        p->pcm_read = 0;
    } else if (p->pcm_read >= p->pcm_count) {
        p->pcm_count = 0;
        p->pcm_read = 0;
    }
    if (p->pcm_count + add > p->pcm_cap) add = p->pcm_cap - p->pcm_count;
    if (add > 0) {
        memcpy(p->pcm_ring + p->pcm_count, samples->interleaved, add * sizeof(float));
        p->pcm_count += add;
    }
}
#endif

int32_t cf_media_pool_load(CfMediaPool *pool, const char *url, bool is_video,
                           const uint8_t *data, size_t len, bool autoplay, bool loop, bool muted)
{
    if (!pool) return -1;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);

    int32_t slot = -1;
    for (size_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        if (!pool->slots[i].in_use) { slot = (int32_t)i; break; }
    }
    if (slot < 0) {
        if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
        return -1;
    }

    CfMediaPlayer *p = &pool->slots[slot];
    memset(p, 0, sizeof(*p));
    p->in_use = true;
    p->is_video = is_video;
    p->loop = loop;
    p->muted = muted;
    p->volume = 0.85f;
    snprintf(p->url, sizeof(p->url), "%s", url ? url : "");

    if (!data || len == 0 || len > CF_MEDIA_MAX_BYTES) {
        p->supported = false;
        snprintf(p->status_text, sizeof(p->status_text),
                 len > CF_MEDIA_MAX_BYTES ? "Mídia excede limite seguro de 12 MiB" : "Mídia não carregada");
        pool->count++;
        if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
        return slot;
    }

    p->raw_data = (uint8_t *)malloc(len);
    if (!p->raw_data) {
        p->in_use = false;
        if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
        return -1;
    }
    memcpy(p->raw_data, data, len);
    p->raw_size = len;
    pool->total_bytes += len;

    CfMediaFormat fmt = cf_media_sniff_format(data, len, url);
    p->format = fmt;

#ifdef CF_ENABLE_FFMPEG
    if (fmt == CF_MEDIA_FMT_FFMPEG || fmt == CF_MEDIA_FMT_UNKNOWN) {
        if (ff_open_memory(p, pool, autoplay)) {
            pool->count++;
            if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
            return slot;
        }
    }
#endif

#ifdef CF_ENABLE_DR_LIBS
    if (fmt == CF_MEDIA_FMT_WAV) {
        drwav *w = (drwav *)calloc(1, sizeof(drwav));
        if (w && drwav_init_memory(w, p->raw_data, p->raw_size, NULL)) {
            p->decoder = w;
            p->sample_rate = w->sampleRate;
            p->channels = w->channels;
            p->duration_sec = w->sampleRate > 0 ? (double)w->totalPCMFrameCount / (double)w->sampleRate : 0.0;
            p->supported = true;
            p->playing = autoplay;
            snprintf(p->codec_info, sizeof(p->codec_info), "WAV");
            snprintf(p->status_text, sizeof(p->status_text), "Áudio WAV %u Hz (%uch)",
                     (unsigned)w->sampleRate, (unsigned)w->channels);
        } else {
            free(w);
            snprintf(p->status_text, sizeof(p->status_text), "Falha ao decodificar WAV");
        }
    } else if (fmt == CF_MEDIA_FMT_MP3) {
        drmp3 *m = (drmp3 *)calloc(1, sizeof(drmp3));
        if (m && drmp3_init_memory(m, p->raw_data, p->raw_size, NULL)) {
            p->decoder = m;
            p->sample_rate = m->sampleRate;
            p->channels = m->channels;
            drmp3_uint64 total_f = drmp3_get_pcm_frame_count(m);
            p->duration_sec = m->sampleRate > 0 ? (double)total_f / (double)m->sampleRate : 0.0;
            p->supported = true;
            p->playing = autoplay;
            snprintf(p->codec_info, sizeof(p->codec_info), "MP3");
            snprintf(p->status_text, sizeof(p->status_text), "Áudio MP3 %u Hz (%uch)",
                     (unsigned)m->sampleRate, (unsigned)m->channels);
        } else {
            free(m);
            snprintf(p->status_text, sizeof(p->status_text), "Falha ao decodificar MP3");
        }
    }
#endif

#ifdef CF_ENABLE_PL_MPEG
    if (fmt == CF_MEDIA_FMT_MPEG1 && !p->supported) {
        plm_t *plm = plm_create_with_memory(p->raw_data, p->raw_size, 0);
        if (plm && plm_has_headers(plm)) {
            int vw = plm_get_width(plm);
            int vh = plm_get_height(plm);
            if (vw > 0 && vh > 0 && vw <= 640 && vh <= 480) {
                p->video_w = p->src_video_w = vw;
                p->video_h = p->src_video_h = vh;
                p->video_rgba = (uint8_t *)calloc(1, (size_t)vw * (size_t)vh * 4u);
                p->pcm_cap = 48000u * 2u;
                p->pcm_ring = (float *)calloc(p->pcm_cap, sizeof(float));
                p->decoder = plm;
                p->sample_rate = (uint32_t)plm_get_samplerate(plm);
                p->channels = 2;
                p->duration_sec = plm_get_duration(plm);
                plm_set_loop(plm, loop ? 1 : 0);
                plm_set_video_decode_callback(plm, plm_video_cb, p);
                plm_set_audio_decode_callback(plm, plm_audio_cb, p);
                plm_frame_t *first = plm_decode_video(plm);
                if (first && p->video_rgba) plm_frame_to_rgba(first, p->video_rgba, vw * 4);
                p->supported = true;
                p->playing = autoplay;
                pool->total_bytes += (size_t)vw * (size_t)vh * 4u;
                snprintf(p->codec_info, sizeof(p->codec_info), "MPEG-1");
                snprintf(p->status_text, sizeof(p->status_text), "Vídeo MPEG-1 %dx%d", vw, vh);
            } else {
                plm_destroy(plm);
                snprintf(p->status_text, sizeof(p->status_text), "Resolução acima do limite seguro");
            }
        } else {
            if (plm) plm_destroy(plm);
        }
    }
#endif

    if (!p->supported && !p->status_text[0]) {
        snprintf(p->status_text, sizeof(p->status_text), "Formato de mídia não suportado");
    }

    pool->count++;
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
    return slot;
}

void cf_media_toggle_play(CfMediaPool *pool, int32_t index)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    CfMediaPlayer *p = &pool->slots[index];
    if (p->in_use && p->supported) {
        p->playing = !p->playing;
        p->last_tick_ms = 0;
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_toggle_mute(CfMediaPool *pool, int32_t index)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    CfMediaPlayer *p = &pool->slots[index];
    if (p->in_use) p->muted = !p->muted;
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_set_playing(CfMediaPool *pool, int32_t index, bool play)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    CfMediaPlayer *p = &pool->slots[index];
    if (p->in_use && p->supported) {
        p->playing = play;
        p->last_tick_ms = 0;
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_set_volume(CfMediaPool *pool, int32_t index, float volume)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    if (pool->slots[index].in_use) {
        pool->slots[index].volume = volume;
        if (volume > 0.01f) pool->slots[index].muted = false;
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_adjust_volume(CfMediaPool *pool, int32_t index, float delta)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    if (pool->slots[index].in_use) {
        float v = pool->slots[index].volume + delta;
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        pool->slots[index].volume = v;
        pool->slots[index].muted = (v <= 0.01f);
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

void cf_media_toggle_fullscreen(CfMediaPool *pool, int32_t index)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    if (pool->slots[index].in_use && pool->slots[index].is_video && pool->slots[index].supported) {
        pool->slots[index].fullscreen = !pool->slots[index].fullscreen;
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
}

bool cf_media_seek(CfMediaPool *pool, int32_t index, double target_sec)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return false;
    if (target_sec < 0.0) target_sec = 0.0;
    bool ok = false;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    CfMediaPlayer *p = &pool->slots[index];
    if (p->in_use && p->supported) {
#ifdef CF_ENABLE_FFMPEG
        if (p->format == CF_MEDIA_FMT_FFMPEG && p->decoder) {
            CfFfmpegState *st = (CfFfmpegState *)p->decoder;
            int64_t ts = (int64_t)(target_sec * (double)AV_TIME_BASE);
            if (av_seek_frame(st->fmt, -1, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
                if (st->vctx) avcodec_flush_buffers(st->vctx);
                if (st->actx) avcodec_flush_buffers(st->actx);
                p->pcm_read = p->pcm_count = 0;
                p->current_sec = target_sec;
                st->last_video_pts = target_sec;
                ff_step_decode(p, st, st->vctx != NULL, target_sec);
                ok = true;
            }
        }
#endif
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
    return ok;
}

bool cf_media_pool_tick(CfMediaPool *pool, uint64_t now_ms)
{
    if (!pool) return false;
    bool redraw = false;
    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    for (size_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        CfMediaPlayer *p = &pool->slots[i];
        if (!p->in_use || !p->supported || !p->playing) continue;
        if (p->last_tick_ms == 0) {
            p->last_tick_ms = now_ms;
            continue;
        }
        double dt = (double)(now_ms - p->last_tick_ms) / 1000.0;
        if (dt <= 0.0) continue;
        if (dt > 0.1) dt = 0.1;
        p->last_tick_ms = now_ms;

#ifdef CF_ENABLE_FFMPEG
        if (p->format == CF_MEDIA_FMT_FFMPEG && p->decoder) {
            CfFfmpegState *st = (CfFfmpegState *)p->decoder;
            p->current_sec += dt;
            if (st->vctx) {
                if (st->last_video_pts <= p->current_sec) {
                    if (ff_step_decode(p, st, true, p->current_sec)) redraw = true;
                }
            } else {
                ff_step_decode(p, st, false, p->current_sec);
                redraw = true;
            }
            continue;
        }
#endif

#ifdef CF_ENABLE_PL_MPEG
        if (p->format == CF_MEDIA_FMT_MPEG1 && p->decoder) {
            plm_decode((plm_t *)p->decoder, dt);
            p->current_sec = plm_get_time((plm_t *)p->decoder);
            if (plm_has_ended((plm_t *)p->decoder) && !p->loop) p->playing = false;
            redraw = true;
            continue;
        }
#endif
        int prev_sec = (int)p->current_sec;
        if (!pool->hw_audio_active) {
            p->current_sec += dt;
            if (p->duration_sec > 0.0 && p->current_sec >= p->duration_sec) {
                p->current_sec = p->loop ? 0.0 : p->duration_sec;
                if (!p->loop) p->playing = false;
            }
        }
        if ((int)p->current_sec != prev_sec) redraw = true;
    }
    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
    return redraw;
}

size_t cf_media_pool_mix_audio_48k(CfMediaPool *pool, float *out_stereo_lr, size_t num_frames)
{
    if (!out_stereo_lr || num_frames == 0) return 0;
    memset(out_stereo_lr, 0, num_frames * 2u * sizeof(float));
    if (!pool) return 0;

    if (pool->lock_init) pthread_mutex_lock(&pool->lock);
    size_t mixed_any = 0;

    for (size_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        CfMediaPlayer *p = &pool->slots[i];
        if (!p->in_use || !p->supported || !p->playing || !p->decoder) continue;

        uint32_t sr = p->sample_rate > 0 ? p->sample_rate : CF_MEDIA_TARGET_RATE;
        size_t need_src = (size_t)(((uint64_t)num_frames * sr + CF_MEDIA_TARGET_RATE - 1u) / CF_MEDIA_TARGET_RATE);
        if (need_src == 0) need_src = 1;
        if (need_src > 1024) need_src = 1024;
        float tmp[2048];
        size_t got = 0;

#ifdef CF_ENABLE_FFMPEG
        if (p->format == CF_MEDIA_FMT_FFMPEG && p->pcm_ring) {
            CfFfmpegState *st = (CfFfmpegState *)p->decoder;
            if ((p->pcm_count - p->pcm_read) / 2u < need_src && st->actx) {
                ff_step_decode(p, st, false, p->current_sec);
            }
            size_t avail = (p->pcm_count - p->pcm_read) / 2u;
            got = avail < need_src ? avail : need_src;
            if (got > 0) {
                memcpy(tmp, p->pcm_ring + p->pcm_read, got * 2u * sizeof(float));
                p->pcm_read += got * 2u;
            }
        }
#endif

#ifdef CF_ENABLE_DR_LIBS
        if (p->format == CF_MEDIA_FMT_WAV) {
            drwav *w = (drwav *)p->decoder;
            if (p->channels == 1) {
                float mono[1024];
                got = (size_t)drwav_read_pcm_frames_f32(w, need_src, mono);
                if (got == 0 && p->loop) { drwav_seek_to_pcm_frame(w, 0); got = (size_t)drwav_read_pcm_frames_f32(w, need_src, mono); }
                for (size_t k = 0; k < got; ++k) { tmp[k * 2] = mono[k]; tmp[k * 2 + 1] = mono[k]; }
            } else {
                got = (size_t)drwav_read_pcm_frames_f32(w, need_src, tmp);
                if (got == 0 && p->loop) { drwav_seek_to_pcm_frame(w, 0); got = (size_t)drwav_read_pcm_frames_f32(w, need_src, tmp); }
            }
            if (got == 0 && !p->loop) p->playing = false;
            p->current_sec += (double)got / (double)sr;
        } else if (p->format == CF_MEDIA_FMT_MP3) {
            drmp3 *m = (drmp3 *)p->decoder;
            if (p->channels == 1) {
                float mono[1024];
                got = (size_t)drmp3_read_pcm_frames_f32(m, need_src, mono);
                if (got == 0 && p->loop) { drmp3_seek_to_pcm_frame(m, 0); got = (size_t)drmp3_read_pcm_frames_f32(m, need_src, mono); }
                for (size_t k = 0; k < got; ++k) { tmp[k * 2] = mono[k]; tmp[k * 2 + 1] = mono[k]; }
            } else {
                got = (size_t)drmp3_read_pcm_frames_f32(m, need_src, tmp);
                if (got == 0 && p->loop) { drmp3_seek_to_pcm_frame(m, 0); got = (size_t)drmp3_read_pcm_frames_f32(m, need_src, tmp); }
            }
            if (got == 0 && !p->loop) p->playing = false;
            p->current_sec += (double)got / (double)sr;
        }
#endif
        if (p->format == CF_MEDIA_FMT_MPEG1 && p->pcm_ring) {
            size_t avail = (p->pcm_count - p->pcm_read) / 2u;
            got = avail < need_src ? avail : need_src;
            if (got > 0) {
                memcpy(tmp, p->pcm_ring + p->pcm_read, got * 2u * sizeof(float));
                p->pcm_read += got * 2u;
            }
        }

        if (got > 0 && !p->muted && p->volume > 0.005f) {
            float gain = p->volume;
            for (size_t f = 0; f < num_frames; ++f) {
                size_t si = (f * got) / num_frames;
                if (si >= got) si = got - 1;
                out_stereo_lr[f * 2] += tmp[si * 2] * gain;
                out_stereo_lr[f * 2 + 1] += tmp[si * 2 + 1] * gain;
            }
            mixed_any = num_frames;
        }
    }

    if (pool->lock_init) pthread_mutex_unlock(&pool->lock);
    return mixed_any;
}

const CfMediaPlayer *cf_media_pool_get(const CfMediaPool *pool, int32_t index)
{
    if (!pool || index < 0 || index >= CF_MEDIA_MAX_PLAYERS) return NULL;
    if (!pool->slots[index].in_use) return NULL;
    return &pool->slots[index];
}

int32_t cf_media_pool_fullscreen_index(const CfMediaPool *pool)
{
    if (!pool) return -1;
    for (int32_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        if (pool->slots[i].in_use && pool->slots[i].fullscreen && pool->slots[i].video_rgba) return i;
    }
    return -1;
}

void cf_media_pool_move(CfMediaPool *dst, CfMediaPool *src)
{
    if (!dst || !src || dst == src) return;
    cf_media_pool_clear(dst);
    if (dst->lock_init) pthread_mutex_lock(&dst->lock);
    if (src->lock_init) pthread_mutex_lock(&src->lock);
    for (size_t i = 0; i < CF_MEDIA_MAX_PLAYERS; ++i) {
        dst->slots[i] = src->slots[i];
        memset(&src->slots[i], 0, sizeof(CfMediaPlayer));
#ifdef CF_ENABLE_PL_MPEG
        if (dst->slots[i].in_use && dst->slots[i].format == CF_MEDIA_FMT_MPEG1 && dst->slots[i].decoder) {
            plm_set_video_decode_callback((plm_t *)dst->slots[i].decoder, plm_video_cb, &dst->slots[i]);
            plm_set_audio_decode_callback((plm_t *)dst->slots[i].decoder, plm_audio_cb, &dst->slots[i]);
        }
#endif
    }
    dst->count = src->count;
    dst->total_bytes = src->total_bytes;
    src->count = 0;
    src->total_bytes = 0;
    if (src->lock_init) pthread_mutex_unlock(&src->lock);
    if (dst->lock_init) pthread_mutex_unlock(&dst->lock);
}
