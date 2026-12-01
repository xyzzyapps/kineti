#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "audio.h"
#include "soloud.h"
#include "soloud_wav.h"
#include <SDL.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

struct AudioContext {
    SoLoud::Soloud soloud;
    SoLoud::Wav sfx_bounce;
    SoLoud::Wav sfx_hit;
    SoLoud::Wav sfx_net;
    SoLoud::Wav sfx_score_win;
    SoLoud::Wav sfx_score_lose;
    SDL_AudioDeviceID dev_id;
    std::mutex mix_mutex;
    std::vector<int16_t> capture_pcm;
    bool live_capture;
    bool offline_mode;
    bool initialized;
};

static constexpr float kSampleRate = 44100.0f;
static constexpr float kTwoPi = 6.28318530718f;
static constexpr size_t kMaxCaptureSamples = 44100 * 2 * 2; // 2 seconds stereo max

static void kineti_sdl_audio_callback(void* userdata, Uint8* stream, int len) {
    if (!stream || len <= 0) return;
    AudioContext* ctx = (AudioContext*)userdata;
    if (!ctx || !ctx->initialized || ctx->offline_mode) {
        std::memset(stream, 0, (size_t)len);
        return;
    }

    // Allowed changes is 0 (fixed S16 stereo 44100 Hz), so frame stride is always 4 bytes.
    unsigned int frames = (unsigned int)len / (unsigned int)(2 * sizeof(int16_t));
    if (frames == 0) {
        std::memset(stream, 0, (size_t)len);
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    int16_t* pcm = (int16_t*)stream;
    unsigned int offset_frames = 0;
    while (offset_frames < frames) {
        unsigned int chunk = std::min(frames - offset_frames, 1024u);
        ctx->soloud.mixSigned16(pcm + offset_frames * 2, chunk);
        offset_frames += chunk;
    }

    if (ctx->live_capture) {
        size_t sample_count = (size_t)frames * 2;
        if (ctx->capture_pcm.size() + sample_count > kMaxCaptureSamples) {
            ctx->capture_pcm.clear();
        }
        ctx->capture_pcm.insert(ctx->capture_pcm.end(), pcm, pcm + sample_count);
    }
}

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
    ctx->dev_id = 0;
    ctx->live_capture = false;
    ctx->offline_mode = false;
    ctx->initialized = false;

    SoLoud::result res = ctx->soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER, 44100, 1024, 2);
    if (res != SoLoud::SO_NO_ERROR) {
        spdlog::error("audio_init: SoLoud NULLDRIVER init failed (code={})", res);
        return ctx;
    }

    ctx->soloud.setGlobalVolume(0.65f);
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

    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        SDL_InitSubSystem(SDL_INIT_AUDIO);
    }

    SDL_AudioSpec want = {};
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = kineti_sdl_audio_callback;
    want.userdata = ctx;

    SDL_AudioSpec have = {};
    ctx->dev_id = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    ctx->initialized = true;

    if (ctx->dev_id == 0) {
        spdlog::warn("audio_init: SDL_OpenAudioDevice failed ({}); mixing offline/capture only", SDL_GetError());
    } else {
        SDL_PauseAudioDevice(ctx->dev_id, 0);
        spdlog::info("audio_init: SoLoud + SDL2 stereo audio ready ({} Hz, {} ch, samples={})",
                     have.freq, have.channels, have.samples);
    }
    return ctx;
}

void audio_play_hit(AudioContext* ctx, float power) {
    if (!ctx || !ctx->initialized) return;
    float clamped = std::clamp(power, 0.0f, 1.0f);
    float vol = 0.55f + clamped * 0.45f;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    SoLoud::handle h = ctx->soloud.play(ctx->sfx_hit, vol);
    ctx->soloud.setRelativePlaySpeed(h, 0.95f + clamped * 0.17f);
}

void audio_play_bounce(AudioContext* ctx, float speed) {
    if (!ctx || !ctx->initialized) return;
    float norm = std::clamp(speed / 5.0f, 0.20f, 1.0f);
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    SoLoud::handle h = ctx->soloud.play(ctx->sfx_bounce, 0.40f + norm * 0.55f);
    ctx->soloud.setRelativePlaySpeed(h, 0.96f + norm * 0.08f);
}

void audio_play_net(AudioContext* ctx) {
    if (!ctx || !ctx->initialized) return;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    ctx->soloud.play(ctx->sfx_net, 0.65f);
}

void audio_play_score(AudioContext* ctx, bool player1_scored) {
    if (!ctx || !ctx->initialized) return;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    ctx->soloud.play(player1_scored ? ctx->sfx_score_win : ctx->sfx_score_lose, 0.60f);
}

void audio_set_capture_mode(AudioContext* ctx, bool enable_live_capture, bool offline_deterministic) {
    if (!ctx) return;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    ctx->live_capture = enable_live_capture;
    ctx->offline_mode = offline_deterministic;
    ctx->capture_pcm.clear();
}

size_t audio_pull_captured_frames(AudioContext* ctx, int16_t* out_interleaved_stereo, size_t max_frames) {
    if (!ctx || !out_interleaved_stereo || max_frames == 0) return 0;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    size_t avail_frames = ctx->capture_pcm.size() / 2;
    size_t take_frames = std::min(avail_frames, max_frames);
    if (take_frames == 0) return 0;
    size_t take_samples = take_frames * 2;
    std::memcpy(out_interleaved_stereo, ctx->capture_pcm.data(), take_samples * sizeof(int16_t));
    ctx->capture_pcm.erase(ctx->capture_pcm.begin(), ctx->capture_pcm.begin() + (ptrdiff_t)take_samples);
    return take_frames;
}

void audio_mix_offline_frames(AudioContext* ctx, int16_t* out_interleaved_stereo, size_t num_frames) {
    if (!ctx || !ctx->initialized || !out_interleaved_stereo || num_frames == 0) return;
    std::lock_guard<std::mutex> lock(ctx->mix_mutex);
    size_t offset_frames = 0;
    while (offset_frames < num_frames) {
        size_t chunk = std::min(num_frames - offset_frames, (size_t)1024);
        ctx->soloud.mixSigned16(out_interleaved_stereo + offset_frames * 2, (unsigned int)chunk);
        offset_frames += chunk;
    }
}

void audio_cleanup(AudioContext* ctx) {
    if (!ctx) return;
    if (ctx->dev_id != 0) {
        SDL_PauseAudioDevice(ctx->dev_id, 1);
        SDL_CloseAudioDevice(ctx->dev_id);
        ctx->dev_id = 0;
    }
    if (ctx->initialized) {
        std::lock_guard<std::mutex> lock(ctx->mix_mutex);
        ctx->initialized = false;
        ctx->soloud.deinit();
    }
    delete ctx;
}
