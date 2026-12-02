#include "video.h"

#if defined(__EMSCRIPTEN__) || defined(KINETI_HEADLESS) || !defined(KINETI_ENABLE_FFMPEG)

VideoContext* video_init(const char* filename, int width, int height) {
    (void)filename; (void)width; (void)height;
    return NULL;
}
void video_add_frame(VideoContext* ctx) { (void)ctx; }
void video_add_audio(VideoContext* ctx, const int16_t* interleaved_stereo, size_t num_frames) {
    (void)ctx; (void)interleaved_stereo; (void)num_frames;
}
void video_cleanup(VideoContext* ctx) { (void)ctx; }

#else

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>
}

#include "render/gl_compat.h"
#include <SDL.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

struct VideoContext {
    AVFormatContext* format_ctx;
    AVStream* video_stream;
    AVCodecContext* video_codec_ctx;
    AVFrame* video_frame;
    struct SwsContext* sws_ctx;
    int64_t video_pts;

    AVStream* audio_stream;
    AVCodecContext* audio_codec_ctx;
    AVFrame* audio_frame;
    int64_t audio_pts;
    std::vector<int16_t> audio_fifo;
};

static void log_ffmpeg_err(const char* step, int err) {
    char errbuf[256] = {0};
    av_strerror(err, errbuf, sizeof(errbuf));
    spdlog::error("video: {} failed (err={}): {}", step, err, errbuf);
}

static void drain_stream_packets(VideoContext* ctx, AVCodecContext* codec_ctx, AVStream* stream) {
    if (!ctx || !codec_ctx || !stream) return;
    AVPacket* pkt = av_packet_alloc();
    if (!pkt) return;
    while (avcodec_receive_packet(codec_ctx, pkt) == 0) {
        av_packet_rescale_ts(pkt, codec_ctx->time_base, stream->time_base);
        pkt->stream_index = stream->index;
        int ret = av_interleaved_write_frame(ctx->format_ctx, pkt);
        if (ret < 0) log_ffmpeg_err("av_interleaved_write_frame", ret);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

static void encode_audio_frame_from_fifo(VideoContext* ctx, bool pad_partial) {
    if (!ctx || !ctx->audio_codec_ctx || !ctx->audio_stream || !ctx->audio_frame) return;
    int frame_size = ctx->audio_codec_ctx->frame_size > 0 ? ctx->audio_codec_ctx->frame_size : 1024;
    size_t needed_samples = (size_t)frame_size * 2;

    if (ctx->audio_fifo.empty()) return;
    if (!pad_partial && ctx->audio_fifo.size() < needed_samples) return;

    if (pad_partial && ctx->audio_fifo.size() < needed_samples) {
        ctx->audio_fifo.resize(needed_samples, 0);
    }

    if (av_frame_make_writable(ctx->audio_frame) < 0) {
        spdlog::error("video: av_frame_make_writable(audio) failed");
        return;
    }

    float* left = (float*)ctx->audio_frame->data[0];
    float* right = (float*)ctx->audio_frame->data[1];
    for (int i = 0; i < frame_size; i++) {
        left[i] = (float)ctx->audio_fifo[(size_t)i * 2] / 32768.0f;
        right[i] = (float)ctx->audio_fifo[(size_t)i * 2 + 1] / 32768.0f;
    }
    ctx->audio_fifo.erase(ctx->audio_fifo.begin(), ctx->audio_fifo.begin() + (ptrdiff_t)needed_samples);

    ctx->audio_frame->nb_samples = frame_size;
    ctx->audio_frame->pts = ctx->audio_pts;
    ctx->audio_pts += frame_size;

    int ret = avcodec_send_frame(ctx->audio_codec_ctx, ctx->audio_frame);
    if (ret >= 0) {
        drain_stream_packets(ctx, ctx->audio_codec_ctx, ctx->audio_stream);
    } else {
        log_ffmpeg_err("avcodec_send_frame(audio)", ret);
    }
}

VideoContext* video_init(const char* filename, int width, int height) {
    spdlog::info("video_init: file='{}' {}x{} (H.264 + AAC 44.1kHz stereo)", filename, width, height);
    VideoContext* ctx = new VideoContext();
    ctx->format_ctx = NULL;
    ctx->video_stream = NULL;
    ctx->video_codec_ctx = NULL;
    ctx->video_frame = NULL;
    ctx->sws_ctx = NULL;
    ctx->video_pts = 0;
    ctx->audio_stream = NULL;
    ctx->audio_codec_ctx = NULL;
    ctx->audio_frame = NULL;
    ctx->audio_pts = 0;

    int ret = avformat_alloc_output_context2(&ctx->format_ctx, NULL, NULL, filename);
    if (ret < 0 || !ctx->format_ctx) {
        log_ffmpeg_err("avformat_alloc_output_context2", ret);
        delete ctx;
        return NULL;
    }

    // 1. Video stream (H.264 YUV420P @ 60fps)
    const AVCodec* vcodec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!vcodec) {
        spdlog::error("video_init: H.264 encoder not found (AV_CODEC_ID_H264)");
        avformat_free_context(ctx->format_ctx);
        delete ctx;
        return NULL;
    }
    spdlog::debug("video_init: using video encoder '{}'", vcodec->name);

    ctx->video_stream = avformat_new_stream(ctx->format_ctx, vcodec);
    ctx->video_codec_ctx = avcodec_alloc_context3(vcodec);
    if (!ctx->video_stream || !ctx->video_codec_ctx) {
        spdlog::error("video_init: failed to allocate video stream or codec context");
        video_cleanup(ctx);
        return NULL;
    }

    ctx->video_codec_ctx->width = width;
    ctx->video_codec_ctx->height = height;
    ctx->video_codec_ctx->time_base = AVRational{1, 60};
    ctx->video_codec_ctx->framerate = AVRational{60, 1};
    ctx->video_codec_ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    if (ctx->format_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        ctx->video_codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    ret = avcodec_open2(ctx->video_codec_ctx, vcodec, NULL);
    if (ret < 0) {
        log_ffmpeg_err("avcodec_open2(video)", ret);
        video_cleanup(ctx);
        return NULL;
    }

    ctx->video_stream->time_base = ctx->video_codec_ctx->time_base;
    ret = avcodec_parameters_from_context(ctx->video_stream->codecpar, ctx->video_codec_ctx);
    if (ret < 0) {
        log_ffmpeg_err("avcodec_parameters_from_context(video)", ret);
        video_cleanup(ctx);
        return NULL;
    }

    // 2. Audio stream (AAC FLTP @ 44.1 kHz stereo)
    const AVCodec* acodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (acodec) {
        ctx->audio_stream = avformat_new_stream(ctx->format_ctx, acodec);
        ctx->audio_codec_ctx = avcodec_alloc_context3(acodec);
        if (ctx->audio_stream && ctx->audio_codec_ctx) {
            ctx->audio_codec_ctx->sample_rate = 44100;
            ctx->audio_codec_ctx->bit_rate = 128000;
            ctx->audio_codec_ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
            av_channel_layout_default(&ctx->audio_codec_ctx->ch_layout, 2);
            ctx->audio_codec_ctx->time_base = AVRational{1, 44100};
            if (ctx->format_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
                ctx->audio_codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            }

            ret = avcodec_open2(ctx->audio_codec_ctx, acodec, NULL);
            if (ret < 0) {
                log_ffmpeg_err("avcodec_open2(audio)", ret);
                avcodec_free_context(&ctx->audio_codec_ctx);
                ctx->audio_stream = NULL;
            } else {
                ctx->audio_stream->time_base = ctx->audio_codec_ctx->time_base;
                ret = avcodec_parameters_from_context(ctx->audio_stream->codecpar, ctx->audio_codec_ctx);
                if (ret < 0) {
                    log_ffmpeg_err("avcodec_parameters_from_context(audio)", ret);
                    avcodec_free_context(&ctx->audio_codec_ctx);
                    ctx->audio_stream = NULL;
                } else {
                    ctx->audio_frame = av_frame_alloc();
                    int fsize = ctx->audio_codec_ctx->frame_size > 0 ? ctx->audio_codec_ctx->frame_size : 1024;
                    if (ctx->audio_frame) {
                        ctx->audio_frame->nb_samples = fsize;
                        ctx->audio_frame->format = AV_SAMPLE_FMT_FLTP;
                        ctx->audio_frame->sample_rate = 44100;
                        av_channel_layout_copy(&ctx->audio_frame->ch_layout, &ctx->audio_codec_ctx->ch_layout);
                        if (av_frame_get_buffer(ctx->audio_frame, 0) < 0) {
                            av_frame_free(&ctx->audio_frame);
                        }
                    }
                    spdlog::debug("video_init: using audio encoder '{}' (frame_size={})", acodec->name, fsize);
                }
            }
        }
    } else {
        spdlog::warn("video_init: AAC encoder not found; recording video-only MP4");
    }

    if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE)) {
        ret = avio_open(&ctx->format_ctx->pb, filename, AVIO_FLAG_WRITE);
        if (ret < 0) {
            log_ffmpeg_err("avio_open", ret);
            video_cleanup(ctx);
            return NULL;
        }
    }

    ret = avformat_write_header(ctx->format_ctx, NULL);
    if (ret < 0) {
        log_ffmpeg_err("avformat_write_header", ret);
        if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE) && ctx->format_ctx->pb) {
            avio_closep(&ctx->format_ctx->pb);
        }
        video_cleanup(ctx);
        return NULL;
    }

    ctx->video_frame = av_frame_alloc();
    if (!ctx->video_frame) {
        spdlog::error("video_init: av_frame_alloc(video) failed");
        video_cleanup(ctx);
        return NULL;
    }
    ctx->video_frame->format = ctx->video_codec_ctx->pix_fmt;
    ctx->video_frame->width = width;
    ctx->video_frame->height = height;
    ret = av_frame_get_buffer(ctx->video_frame, 32);
    if (ret < 0) {
        log_ffmpeg_err("av_frame_get_buffer(video)", ret);
        video_cleanup(ctx);
        return NULL;
    }

    ctx->sws_ctx = sws_getContext(width, height, AV_PIX_FMT_RGBA,
                                  width, height, AV_PIX_FMT_YUV420P,
                                  SWS_BICUBIC, NULL, NULL, NULL);
    if (!ctx->sws_ctx) {
        spdlog::error("video_init: sws_getContext failed");
        video_cleanup(ctx);
        return NULL;
    }

    spdlog::info("video_init: ready");
    return ctx;
}

void video_add_frame(VideoContext* ctx) {
    if (!ctx || !ctx->video_frame || !ctx->sws_ctx) return;
    bool trace_first = (ctx->video_pts == 0);

    int width = ctx->video_codec_ctx->width;
    int height = ctx->video_codec_ctx->height;
    unsigned char* pixels = (unsigned char*)malloc((size_t)width * height * 4);
    if (!pixels) {
        spdlog::error("video_add_frame: malloc failed");
        return;
    }

    if (trace_first) spdlog::trace("video_add_frame: glReadPixels");
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    av_frame_make_writable(ctx->video_frame);

    const uint8_t* in_data[1] = { pixels + (size_t)(height - 1) * width * 4 };
    int in_linesize[1] = { -width * 4 };
    if (trace_first) spdlog::trace("video_add_frame: sws_scale");
    sws_scale(ctx->sws_ctx, in_data, in_linesize, 0, height,
              ctx->video_frame->data, ctx->video_frame->linesize);

    ctx->video_frame->pts = ctx->video_pts++;
    int ret = avcodec_send_frame(ctx->video_codec_ctx, ctx->video_frame);
    if (ret >= 0) {
        drain_stream_packets(ctx, ctx->video_codec_ctx, ctx->video_stream);
    } else {
        log_ffmpeg_err("avcodec_send_frame(video)", ret);
    }

    free(pixels);
    if (trace_first) spdlog::trace("video_add_frame: first frame encoded");
}

void video_add_audio(VideoContext* ctx, const int16_t* interleaved_stereo, size_t num_frames) {
    if (!ctx || !ctx->audio_codec_ctx || !ctx->audio_frame || !interleaved_stereo || num_frames == 0) return;
    ctx->audio_fifo.insert(ctx->audio_fifo.end(), interleaved_stereo, interleaved_stereo + num_frames * 2);

    int frame_size = ctx->audio_codec_ctx->frame_size > 0 ? ctx->audio_codec_ctx->frame_size : 1024;
    while (ctx->audio_fifo.size() >= (size_t)frame_size * 2) {
        encode_audio_frame_from_fifo(ctx, false);
    }
}

void video_cleanup(VideoContext* ctx) {
    if (!ctx) return;
    spdlog::info("video_cleanup: flushing and closing MP4 (video_frames={}, audio_samples={})",
                 ctx->video_pts, ctx->audio_pts);

    if (ctx->format_ctx && ctx->format_ctx->pb) {
        if (ctx->audio_codec_ctx && ctx->audio_stream) {
            encode_audio_frame_from_fifo(ctx, true);
            avcodec_send_frame(ctx->audio_codec_ctx, NULL);
            drain_stream_packets(ctx, ctx->audio_codec_ctx, ctx->audio_stream);
        }
        if (ctx->video_codec_ctx && ctx->video_stream) {
            avcodec_send_frame(ctx->video_codec_ctx, NULL);
            drain_stream_packets(ctx, ctx->video_codec_ctx, ctx->video_stream);
        }
        av_write_trailer(ctx->format_ctx);
    }

    if (ctx->format_ctx) {
        if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE) && ctx->format_ctx->pb) {
            avio_closep(&ctx->format_ctx->pb);
        }
        avformat_free_context(ctx->format_ctx);
    }
    if (ctx->video_codec_ctx) avcodec_free_context(&ctx->video_codec_ctx);
    if (ctx->video_frame) av_frame_free(&ctx->video_frame);
    if (ctx->audio_codec_ctx) avcodec_free_context(&ctx->audio_codec_ctx);
    if (ctx->audio_frame) av_frame_free(&ctx->audio_frame);
    if (ctx->sws_ctx) sws_freeContext(ctx->sws_ctx);
    delete ctx;
}

#endif
