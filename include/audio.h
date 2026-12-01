#ifndef AUDIO_H
#define AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct AudioContext AudioContext;

#ifdef __cplusplus
extern "C" {
#endif

AudioContext* audio_init(void);
void audio_play_hit(AudioContext* ctx, float power);
void audio_play_bounce(AudioContext* ctx, float speed);
void audio_play_net(AudioContext* ctx);
void audio_play_score(AudioContext* ctx, bool player1_scored);
void audio_set_capture_mode(AudioContext* ctx, bool enable_live_capture, bool offline_deterministic);
size_t audio_pull_captured_frames(AudioContext* ctx, int16_t* out_interleaved_stereo, size_t max_frames);
void audio_mix_offline_frames(AudioContext* ctx, int16_t* out_interleaved_stereo, size_t num_frames);
void audio_cleanup(AudioContext* ctx);

#ifdef __cplusplus
}
#endif

#endif
