#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace quake {

class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool init(bool headless = false);
    void shutdown();

    void playHitscan();
    void playProjectile();
    void playHit(bool headshot);
    void playRagdollImpact();
    void playJump();
    void playPlayerHurt();

    void setCaptureMode(bool liveCapture, bool offlineDeterministic);
    size_t pullCapturedFrames(int16_t* outInterleavedStereo, size_t maxFrames);
    void mixOfflineFrames(int16_t* outInterleavedStereo, size_t numFrames);

    struct Impl;

private:
    static void sdlCallback(void* userdata, uint8_t* stream, int len);
    std::unique_ptr<Impl> mImpl;
};

}  // namespace quake
