#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "audio/audio.h"

#ifndef KINETI_HEADLESS
#include <SDL.h>
#endif
#include <soloud.h>
#include <soloud_wav.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace kineti {

namespace {
constexpr float kSampleRate = 44100.0f;
constexpr float kTwoPi = 6.28318530718f;
constexpr size_t kMaxCaptureSamples = 44100 * 2 * 2;

void synthNoiseBurst(SoLoud::Wav& out, float durationSec, float baseFreq, float pitchDrop, float noiseMix, float gain) {
    unsigned int count = (unsigned int)(durationSec * kSampleRate);
    std::vector<short> pcm(count, 0);
    uint32_t rng = 0x12345678u;
    float phase = 0.0f;
    for (unsigned int i = 0; i < count; ++i) {
        float t = (float)i / kSampleRate;
        float freq = std::max(40.0f, baseFreq * std::exp(-t * pitchDrop));
        phase += kTwoPi * freq / kSampleRate;
        rng = rng * 1664525u + 1013904223u;
        float white = ((float)(rng >> 16) / 32768.0f) - 1.0f;
        float env = std::exp(-t * (6.0f / std::max(0.05f, durationSec)));
        float s = ((1.0f - noiseMix) * std::sin(phase) + noiseMix * white) * env * gain;
        pcm[i] = (short)(std::clamp(s, -0.95f, 0.95f) * 32767.0f);
    }
    out.loadRawWave16(pcm.data(), count, kSampleRate, 1);
}

void synthTwoTone(SoLoud::Wav& out, float f1, float f2, float durSec, float gain) {
    unsigned int count = (unsigned int)(durSec * kSampleRate);
    std::vector<short> pcm(count, 0);
    for (unsigned int i = 0; i < count; ++i) {
        float t = (float)i / kSampleRate;
        float freq = (i < count / 3) ? f1 : f2;
        float env = std::exp(-t * (5.0f / durSec));
        float s = std::sin(kTwoPi * freq * t) * env * gain;
        pcm[i] = (short)(std::clamp(s, -0.95f, 0.95f) * 32767.0f);
    }
    out.loadRawWave16(pcm.data(), count, kSampleRate, 1);
}

void synthBell(SoLoud::Wav& out, float baseFreq, float durSec, float gain) {
    unsigned int count = (unsigned int)(durSec * kSampleRate);
    std::vector<short> pcm(count, 0);
    for (unsigned int i = 0; i < count; ++i) {
        float t = (float)i / kSampleRate;
        float env = std::exp(-t * 4.5f);
        float s = (0.6f * std::sin(kTwoPi * baseFreq * t) +
                   0.3f * std::sin(kTwoPi * baseFreq * 2.01f * t) +
                   0.1f * std::sin(kTwoPi * baseFreq * 3.03f * t)) * env * gain;
        pcm[i] = (short)(std::clamp(s, -0.95f, 0.95f) * 32767.0f);
    }
    out.loadRawWave16(pcm.data(), count, kSampleRate, 1);
}
}  // namespace

struct AudioSystem::Impl {
    SoLoud::Soloud soloud;
    SoLoud::Wav sfxHitscan;
    SoLoud::Wav sfxProjectile;
    SoLoud::Wav sfxBodyHit;
    SoLoud::Wav sfxHeadshot;
    SoLoud::Wav sfxRagdoll;
    SoLoud::Wav sfxJump;
    SoLoud::Wav sfxHurt;

    SoLoud::Wav sfxSlash1;
    SoLoud::Wav sfxSlash2;
    SoLoud::Wav sfxSlash3;
    SoLoud::Wav sfxDash;
    SoLoud::Wav sfxNova;

    SoLoud::Wav sfxDrawBell;
    SoLoud::Wav sfxRevolver;
    SoLoud::Wav sfxRicochet;
    SoLoud::Wav sfxReload;

    uint32_t devId = 0;
    std::mutex mixMutex;
    std::vector<int16_t> capturePcm;
    bool liveCapture = false;
    bool offlineMode = false;
    bool initialized = false;
};

void AudioSystem::sdlCallback(void* userdata, uint8_t* stream, int len) {
    if (!stream || len <= 0) return;
    auto* impl = reinterpret_cast<AudioSystem::Impl*>(userdata);
    if (!impl || !impl->initialized || impl->offlineMode) {
        std::memset(stream, 0, (size_t)len);
        return;
    }
    unsigned int frames = (unsigned int)len / (unsigned int)(2 * sizeof(int16_t));
    if (frames == 0) {
        std::memset(stream, 0, (size_t)len);
        return;
    }

    std::lock_guard<std::mutex> lock(impl->mixMutex);
    int16_t* pcm = reinterpret_cast<int16_t*>(stream);
    unsigned int off = 0;
    while (off < frames) {
        unsigned int chunk = std::min(frames - off, 1024u);
        impl->soloud.mixSigned16(pcm + off * 2, chunk);
        off += chunk;
    }
    if (impl->liveCapture) {
        size_t sc = (size_t)frames * 2;
        if (impl->capturePcm.size() + sc > kMaxCaptureSamples) impl->capturePcm.clear();
        impl->capturePcm.insert(impl->capturePcm.end(), pcm, pcm + sc);
    }
}

AudioSystem::AudioSystem() : mImpl(std::make_unique<Impl>()) {}
AudioSystem::~AudioSystem() { shutdown(); }

bool AudioSystem::init(bool headless) {
    if (mImpl->initialized) return true;
    auto res = mImpl->soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER,
                                  (unsigned int)kSampleRate, 1024, 2);
    if (res != 0) {
        spdlog::warn("AudioSystem SoLoud init failed ({})", res);
        return false;
    }

    synthNoiseBurst(mImpl->sfxHitscan, 0.14f, 680.0f, 18.0f, 0.55f, 0.70f);
    synthNoiseBurst(mImpl->sfxProjectile, 0.22f, 260.0f, 9.0f, 0.35f, 0.75f);
    synthNoiseBurst(mImpl->sfxBodyHit, 0.09f, 220.0f, 15.0f, 0.45f, 0.65f);
    synthTwoTone(mImpl->sfxHeadshot, 1046.5f, 1568.0f, 0.16f, 0.72f);
    synthNoiseBurst(mImpl->sfxRagdoll, 0.18f, 130.0f, 11.0f, 0.40f, 0.65f);
    synthTwoTone(mImpl->sfxJump, 210.0f, 320.0f, 0.08f, 0.45f);
    synthNoiseBurst(mImpl->sfxHurt, 0.18f, 160.0f, 6.0f, 0.60f, 0.65f);

    synthNoiseBurst(mImpl->sfxSlash1, 0.11f, 520.0f, 14.0f, 0.65f, 0.65f);
    synthNoiseBurst(mImpl->sfxSlash2, 0.12f, 680.0f, 14.0f, 0.60f, 0.70f);
    synthNoiseBurst(mImpl->sfxSlash3, 0.18f, 420.0f, 10.0f, 0.50f, 0.85f);
    synthNoiseBurst(mImpl->sfxDash, 0.10f, 920.0f, 20.0f, 0.70f, 0.50f);
    synthNoiseBurst(mImpl->sfxNova, 0.32f, 180.0f, 6.5f, 0.45f, 0.85f);

    synthBell(mImpl->sfxDrawBell, 880.0f, 0.42f, 0.75f);
    synthNoiseBurst(mImpl->sfxRevolver, 0.18f, 440.0f, 22.0f, 0.72f, 0.85f);
    synthNoiseBurst(mImpl->sfxRicochet, 0.22f, 2400.0f, 9.0f, 0.15f, 0.65f);
    synthTwoTone(mImpl->sfxReload, 780.0f, 1120.0f, 0.09f, 0.50f);

#ifndef KINETI_HEADLESS
    if (!headless) {
        if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
            SDL_InitSubSystem(SDL_INIT_AUDIO);
        }
        SDL_AudioSpec want{}, have{};
        want.freq = (int)kSampleRate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = AudioSystem::sdlCallback;
        want.userdata = mImpl.get();
        mImpl->devId = (uint32_t)SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (mImpl->devId != 0) SDL_PauseAudioDevice((SDL_AudioDeviceID)mImpl->devId, 0);
    }
#else
    (void)headless;
#endif

    mImpl->initialized = true;
    return true;
}

void AudioSystem::shutdown() {
    if (!mImpl || !mImpl->initialized) return;
#ifndef KINETI_HEADLESS
    if (mImpl->devId != 0) {
        SDL_LockAudioDevice((SDL_AudioDeviceID)mImpl->devId);
        mImpl->initialized = false;
        SDL_UnlockAudioDevice((SDL_AudioDeviceID)mImpl->devId);
        SDL_CloseAudioDevice((SDL_AudioDeviceID)mImpl->devId);
        mImpl->devId = 0;
    } else
#endif
    {
        mImpl->initialized = false;
    }
    mImpl->soloud.deinit();
}

void AudioSystem::playHitscan() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxHitscan, 0.75f);
}

void AudioSystem::playProjectile() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxProjectile, 0.80f);
}

void AudioSystem::playHit(bool headshot) {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(headshot ? mImpl->sfxHeadshot : mImpl->sfxBodyHit, 0.85f);
}

void AudioSystem::playRagdollImpact() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxRagdoll, 0.70f);
}

void AudioSystem::playJump() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxJump, 0.55f);
}

void AudioSystem::playPlayerHurt() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxHurt, 0.75f);
}

void AudioSystem::playSlash(int comboStep) {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    SoLoud::Wav& w = (comboStep <= 1) ? mImpl->sfxSlash1 : (comboStep == 2 ? mImpl->sfxSlash2 : mImpl->sfxSlash3);
    mImpl->soloud.play(w, 0.80f);
}

void AudioSystem::playDash() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxDash, 0.65f);
}

void AudioSystem::playNova() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxNova, 0.85f);
}

void AudioSystem::playDrawBell() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxDrawBell, 0.85f);
}

void AudioSystem::playRevolver() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxRevolver, 0.85f);
}

void AudioSystem::playRicochet() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxRicochet, 0.70f);
}

void AudioSystem::playReload() {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->soloud.play(mImpl->sfxReload, 0.65f);
}

void AudioSystem::setCaptureMode(bool liveCapture, bool offlineDeterministic) {
    if (!mImpl->initialized) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    mImpl->liveCapture = liveCapture;
    mImpl->offlineMode = offlineDeterministic;
    mImpl->capturePcm.clear();
}

size_t AudioSystem::pullCapturedFrames(int16_t* outInterleavedStereo, size_t maxFrames) {
    if (!mImpl->initialized || !outInterleavedStereo || maxFrames == 0) return 0;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    size_t availFrames = mImpl->capturePcm.size() / 2;
    size_t n = std::min(availFrames, maxFrames);
    if (n > 0) {
        std::memcpy(outInterleavedStereo, mImpl->capturePcm.data(), n * 2 * sizeof(int16_t));
        mImpl->capturePcm.erase(mImpl->capturePcm.begin(), mImpl->capturePcm.begin() + (ptrdiff_t)(n * 2));
    }
    return n;
}

void AudioSystem::mixOfflineFrames(int16_t* outInterleavedStereo, size_t numFrames) {
    if (!mImpl->initialized || !outInterleavedStereo || numFrames == 0) return;
    std::lock_guard<std::mutex> lk(mImpl->mixMutex);
    size_t off = 0;
    while (off < numFrames) {
        unsigned int chunk = (unsigned int)std::min<size_t>(numFrames - off, 1024);
        mImpl->soloud.mixSigned16(outInterleavedStereo + off * 2, chunk);
        off += chunk;
    }
}

}  // namespace kineti
