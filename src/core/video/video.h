#ifndef VIDEO_H
#define VIDEO_H

#include <stddef.h>
#include <stdint.h>

typedef struct VideoContext VideoContext;

#ifdef __cplusplus
extern "C" {
#endif

VideoContext* video_init(const char* filename, int width, int height);
void video_add_frame(VideoContext* ctx);
void video_add_audio(VideoContext* ctx, const int16_t* interleaved_stereo, size_t num_frames);
void video_cleanup(VideoContext* ctx);

#ifdef __cplusplus
}
#endif

#endif
