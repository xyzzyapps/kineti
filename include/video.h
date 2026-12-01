#ifndef VIDEO_H
#define VIDEO_H

#ifdef __EMSCRIPTEN__

typedef struct VideoContext VideoContext;

#ifdef __cplusplus
extern "C" {
#endif

VideoContext* video_init(const char* filename, int width, int height);
void video_add_frame(VideoContext* ctx);
void video_cleanup(VideoContext* ctx);

#ifdef __cplusplus
}
#endif

#else

#ifdef __cplusplus
extern "C" {
#endif
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#ifdef __cplusplus
}
#endif

typedef struct {
    AVFormatContext* format_ctx;
    AVStream* stream;
    AVCodecContext* codec_ctx;
    AVFrame* frame;
    struct SwsContext* sws_ctx;
    int frame_index;
} VideoContext;

#ifdef __cplusplus
extern "C" {
#endif

VideoContext* video_init(const char* filename, int width, int height);
void video_add_frame(VideoContext* ctx);
void video_cleanup(VideoContext* ctx);

#ifdef __cplusplus
}
#endif

#endif

#endif
