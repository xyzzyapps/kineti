#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "audio.h"
#include "soloud.h"
#include "soloud_wav.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

struct AudioContext {
    SoLoud::Soloud soloud;
    SoLoud::Wav sfx_bounce;
    SoLoud::Wav sfx_hit;
    SoLoud::Wav sfx_net;
    SoLoud::Wav sfx_score_win;
    SoLoud::Wav sfx_score_lose;
    bool initialized;
};

static constexpr float kSampleRate = 44100.0f;
static constexpr float kTwoPi = 6.28318530718f;

static void synth_ping_pong_impact(SoLoud::Wav& out, float duration_sec, float f1, float decay1,
                                   float f2, float decay2, float click_amp) {
    unsigned int count = (unsigned int)(duration_sec * kSampleRate);
    std::vector<short> pcm(count, 0);
    for (unsigned int i = 0; i < count; i++) {
        float t = (float)i / kSampleRate;
        float env1 = expf(-t * decay1);
        float env2 = expf(-t * decay2);
        float tone = 0.65f * env1 * sinf(kTwoPi * f1 * t) + 0.35f * env2 * sinf(kTwoPi * f2 * t);
        float click = (t < 0.0025f) ? click_amp * (1.0f - t / 0.0025f) * sinf(kTwoPi * 3800.0f * t) : 0.0f;
        float fade_out = (i > count - 64) ? (float)(count - i) / 64.0f : 1.0f;
        float sample = std::clamp((tone + click) * fade_out * 0.75f, -0.95f, 0.95f);
        pcm[i] = (short)(sample * 32767.0f);
    }
    out.loadRawWave16(pcm.data(), count, kSampleRate, 1);
}

static void synth_chime(SoLoud::Wav& out, float f_first, float f_second) {
    float duration_sec = 0.19f;
    unsigned int count = (unsigned int)(duration_sec * kSampleRate);
    unsigned int split = count / 2;
    std::vector<short> pcm(count, 0);
    for (unsigned int i = 0; i < count; i++) {
        bool second = (i >= split);
        float local_t = (float)(second ? (i - split) : i) / kSampleRate;
        float freq = second ? f_second : f_first;
        float attack = std::min(1.0f, local_t / 0.008f);
        float env = attack * expf(-local_t * 20.0f);
        float sample = std::clamp(env * sinf(kTwoPi * freq * local_t) * 0.45f, -0.95f, 0.95f);
        pcm[i] = (short)(sample * 32767.0f);
    }
    out.loadRawWave16(pcm.data(), count, kSampleRate, 1);
}

AudioContext* audio_init(void) {
    AudioContext* ctx = new AudioContext();
    ctx->initialized = false;

    SoLoud::result res = ctx->soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::AUTO, 44100, 1024, 2);
    if (res != SoLoud::SO_NO_ERROR) {
        spdlog::error("audio_init: SoLoud init failed (code={})", res);
        return ctx;
    }

    ctx->soloud.setGlobalVolume(0.55f);
    ctx->soloud.setMaxActiveVoiceCount(8);

    // Crisp hollow table bounce ("tok")
    synth_ping_pong_impact(ctx->sfx_bounce, 0.045f, 1450.0f, 130.0f, 2900.0f, 180.0f, 0.35f);
    // Warm wood + rubber paddle strike ("pock")
    synth_ping_pong_impact(ctx->sfx_hit, 0.055f, 680.0f, 110.0f, 1380.0f, 160.0f, 0.30f);
    // Soft muffled net tap
    synth_ping_pong_impact(ctx->sfx_net, 0.035f, 300.0f, 150.0f, 520.0f, 210.0f, 0.12f);
    // Score chimes
    synth_chime(ctx->sfx_score_win, 523.25f, 659.25f);
    synth_chime(ctx->sfx_score_lose, 440.00f, 349.23f);

    ctx->initialized = true;
    spdlog::info("audio_init: SoLoud synthesized ping-pong audio ready (backend={})",
                 ctx->soloud.getBackendString() ? ctx->soloud.getBackendString() : "unknown");
    return ctx;
}

void audio_play_hit(AudioContext* ctx, float power) {
    if (!ctx || !ctx->initialized) return;
    float clamped = std::clamp(power, 0.0f, 1.0f);
    float vol = 0.55f + clamped * 0.45f;
    SoLoud::handle h = ctx->soloud.play(ctx->sfx_hit, vol);
    ctx->soloud.setRelativePlaySpeed(h, 0.95f + clamped * 0.17f);
}

void audio_play_bounce(AudioContext* ctx, float speed) {
    if (!ctx || !ctx->initialized) return;
    float norm = std::clamp(speed / 5.0f, 0.20f, 1.0f);
    SoLoud::handle h = ctx->soloud.play(ctx->sfx_bounce, 0.40f + norm * 0.55f);
    ctx->soloud.setRelativePlaySpeed(h, 0.96f + norm * 0.08f);
}

void audio_play_net(AudioContext* ctx) {
    if (!ctx || !ctx->initialized) return;
    ctx->soloud.play(ctx->sfx_net, 0.65f);
}

void audio_play_score(AudioContext* ctx, bool player1_scored) {
    if (!ctx || !ctx->initialized) return;
    ctx->soloud.play(player1_scored ? ctx->sfx_score_win : ctx->sfx_score_lose, 0.60f);
}

void audio_cleanup(AudioContext* ctx) {
    if (!ctx) return;
    if (ctx->initialized) {
        ctx->soloud.deinit();
    }
    delete ctx;
}
