#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace kineti {

class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool init(bool headless = false);
    void shutdown();

    // Quake FPS SFX
    void playHitscan();
    void playProjectile();
    void playHit(bool headshot);
    void playRagdollImpact();
    void playJump();
    void playPlayerHurt();

    // Hades Isometric Action SFX
    void playSlash(int comboStep);
    void playDash();
    void playNova();

    // Cowboy Duel Western SFX
    void playDrawBell();
    void playRevolver();
    void playRicochet();
    void playReload();

    void setCaptureMode(bool liveCapture, bool offlineDeterministic);
    size_t pullCapturedFrames(int16_t* outInterleavedStereo, size_t maxFrames);
    void mixOfflineFrames(int16_t* outInterleavedStereo, size_t numFrames);

    struct Impl;

private:
    static void sdlCallback(void* userdata, uint8_t* stream, int len);
    std::unique_ptr<Impl> mImpl;
};

}  // namespace kineti
