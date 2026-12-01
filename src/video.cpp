#include "video.h"
#include <stddef.h>

#ifdef __EMSCRIPTEN__

VideoContext* video_init(const char* filename, int width, int height) {
    (void)filename; (void)width; (void)height;
    return NULL;
}
void video_add_frame(VideoContext* ctx) { (void)ctx; }
void video_cleanup(VideoContext* ctx) { (void)ctx; }

#else

#include "gl_compat.h"
#include <SDL.h>
#include <spdlog/spdlog.h>
#include <stdio.h>
#include <stdlib.h>

static void log_ffmpeg_err(const char* step, int err) {
    char errbuf[256] = {0};
    av_strerror(err, errbuf, sizeof(errbuf));
    spdlog::error("video: {} failed (err={}): {}", step, err, errbuf);
}

VideoContext* video_init(const char* filename, int width, int height) {
    spdlog::info("video_init: file='{}' {}x{}", filename, width, height);
    VideoContext* ctx = (VideoContext*)calloc(1, sizeof(VideoContext));
    if (!ctx) return NULL;
    ctx->frame_index = 0;

    int ret = avformat_alloc_output_context2(&ctx->format_ctx, NULL, NULL, filename);
    if (ret < 0 || !ctx->format_ctx) {
        log_ffmpeg_err("avformat_alloc_output_context2", ret);
        free(ctx);
        return NULL;
    }

    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!codec) {
        spdlog::error("video_init: H.264 encoder not found (AV_CODEC_ID_H264)");
        avformat_free_context(ctx->format_ctx);
        free(ctx);
        return NULL;
    }
    spdlog::debug("video_init: using encoder '{}'", codec->name);

    ctx->stream = avformat_new_stream(ctx->format_ctx, codec);
    ctx->codec_ctx = avcodec_alloc_context3(codec);
    if (!ctx->stream || !ctx->codec_ctx) {
        spdlog::error("video_init: failed to allocate stream or codec context");
        if (ctx->codec_ctx) avcodec_free_context(&ctx->codec_ctx);
        avformat_free_context(ctx->format_ctx);
        free(ctx);
        return NULL;
    }

    ctx->codec_ctx->width = width;
    ctx->codec_ctx->height = height;
    ctx->codec_ctx->time_base.num = 1;
    ctx->codec_ctx->time_base.den = 60;
    ctx->codec_ctx->framerate.num = 60;
    ctx->codec_ctx->framerate.den = 1;
    ctx->codec_ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    if (ctx->format_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        ctx->codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    ret = avcodec_open2(ctx->codec_ctx, codec, NULL);
    if (ret < 0) {
        log_ffmpeg_err("avcodec_open2", ret);
        avcodec_free_context(&ctx->codec_ctx);
        avformat_free_context(ctx->format_ctx);
        free(ctx);
        return NULL;
    }

    ctx->stream->time_base = ctx->codec_ctx->time_base;
    ret = avcodec_parameters_from_context(ctx->stream->codecpar, ctx->codec_ctx);
    if (ret < 0) {
        log_ffmpeg_err("avcodec_parameters_from_context", ret);
        avcodec_free_context(&ctx->codec_ctx);
        avformat_free_context(ctx->format_ctx);
        free(ctx);
        return NULL;
    }

    if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE)) {
        ret = avio_open(&ctx->format_ctx->pb, filename, AVIO_FLAG_WRITE);
        if (ret < 0) {
            log_ffmpeg_err("avio_open", ret);
            avcodec_free_context(&ctx->codec_ctx);
            avformat_free_context(ctx->format_ctx);
            free(ctx);
            return NULL;
        }
    }

    ret = avformat_write_header(ctx->format_ctx, NULL);
    if (ret < 0) {
        log_ffmpeg_err("avformat_write_header", ret);
        if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE) && ctx->format_ctx->pb) {
            avio_closep(&ctx->format_ctx->pb);
        }
        avcodec_free_context(&ctx->codec_ctx);
        avformat_free_context(ctx->format_ctx);
        free(ctx);
        return NULL;
    }

    ctx->frame = av_frame_alloc();
    if (!ctx->frame) {
        spdlog::error("video_init: av_frame_alloc failed");
        video_cleanup(ctx);
        return NULL;
    }
    ctx->frame->format = ctx->codec_ctx->pix_fmt;
    ctx->frame->width = width;
    ctx->frame->height = height;
    ret = av_frame_get_buffer(ctx->frame, 32);
    if (ret < 0) {
        log_ffmpeg_err("av_frame_get_buffer", ret);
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

static void drain_encoded_packets(VideoContext* ctx) {
    AVPacket* pkt = av_packet_alloc();
    if (!pkt) return;
    while (avcodec_receive_packet(ctx->codec_ctx, pkt) == 0) {
        av_packet_rescale_ts(pkt, ctx->codec_ctx->time_base, ctx->stream->time_base);
        pkt->stream_index = ctx->stream->index;
        int ret = av_interleaved_write_frame(ctx->format_ctx, pkt);
        if (ret < 0) log_ffmpeg_err("av_interleaved_write_frame", ret);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void video_add_frame(VideoContext* ctx) {
    if (!ctx || !ctx->frame || !ctx->sws_ctx) return;
    bool trace_first = (ctx->frame_index == 0);

    int width = ctx->codec_ctx->width;
    int height = ctx->codec_ctx->height;
    unsigned char* pixels = (unsigned char*)malloc((size_t)width * height * 4);
    if (!pixels) {
        spdlog::error("video_add_frame: malloc failed");
        return;
    }

    if (trace_first) spdlog::trace("video_add_frame: glReadPixels");
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    av_frame_make_writable(ctx->frame);

    // Flip bottom-up OpenGL framebuffer rows to top-down video frame
    const uint8_t* in_data[1] = { pixels + (size_t)(height - 1) * width * 4 };
    int in_linesize[1] = { -width * 4 };
    if (trace_first) spdlog::trace("video_add_frame: sws_scale");
    sws_scale(ctx->sws_ctx, in_data, in_linesize, 0, height, 
              ctx->frame->data, ctx->frame->linesize);

    ctx->frame->pts = ctx->frame_index++;
    int ret = avcodec_send_frame(ctx->codec_ctx, ctx->frame);
    if (ret >= 0) {
        drain_encoded_packets(ctx);
    } else {
        log_ffmpeg_err("avcodec_send_frame", ret);
    }

    free(pixels);
    if (trace_first) spdlog::trace("video_add_frame: first frame encoded");
}

void video_cleanup(VideoContext* ctx) {
    if (!ctx) return;
    spdlog::info("video_cleanup: flushing and closing MP4 ({} frames)", ctx->frame_index);
    if (ctx->codec_ctx && ctx->format_ctx) {
        avcodec_send_frame(ctx->codec_ctx, NULL);
        drain_encoded_packets(ctx);
        av_write_trailer(ctx->format_ctx);
    }
    if (ctx->format_ctx) {
        if (!(ctx->format_ctx->oformat->flags & AVFMT_NOFILE) && ctx->format_ctx->pb) {
            avio_closep(&ctx->format_ctx->pb);
        }
        avformat_free_context(ctx->format_ctx);
    }
    if (ctx->codec_ctx) avcodec_free_context(&ctx->codec_ctx);
    if (ctx->frame) av_frame_free(&ctx->frame);
    if (ctx->sws_ctx) sws_freeContext(ctx->sws_ctx);
    free(ctx);
}

#endif
