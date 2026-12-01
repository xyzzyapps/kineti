#ifndef AUDIO_H
#define AUDIO_H

#include <stdbool.h>

typedef struct AudioContext AudioContext;

#ifdef __cplusplus
extern "C" {
#endif

AudioContext* audio_init(void);
void audio_play_hit(AudioContext* ctx, float power);
void audio_play_bounce(AudioContext* ctx, float speed);
void audio_play_net(AudioContext* ctx);
void audio_play_score(AudioContext* ctx, bool player1_scored);
void audio_cleanup(AudioContext* ctx);

#ifdef __cplusplus
}
#endif

#endif
