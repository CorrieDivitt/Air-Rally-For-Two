// SPDX-License-Identifier: GPL-3.0-or-later
// Mixes the song and every effect, and is the game's clock: song time is what the speakers have played.
#pragma once
#include <SDL3/SDL.h>

#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "game.h"

class Sound {
public:
    static constexpr int kRate = 48000;
    static constexpr int kTickHigh = -1, kTickLow = -2;   // sound numbers of the metronome

    ~Sound() { close(); }
    void load(const std::string& dir, const Song& song);   // throws with a readable message
    // A player's own voice (16 kHz mono) under a sound number below zero; empty takes it away.
    void own(int id, const std::vector<int16_t>& samples);
    bool open(bool muted);                                 // false: no usable sound device
    void close();

    // One speed all through (1: as on the disc). path: the song stretched to it; without that file it changes pitch.
    void setSpeed(double speed, const std::string& path = {});
    void start(double tick, bool endless = false, bool rising = false);   // begin a song at this position
    void startAt(double tick, Uint64 ns, bool endless = false, bool rising = false);   // the same, so that this position is heard at that moment
    void playMenu();                        // only the music, a little softer, round and round; carries on if it already is
    void record(const std::string& path);   // tests: keep everything mixed from now on, written by close()
    void nudge(double seconds);             // jump ahead (+) or back (-); only while nothing sounds
    void stop();
    void pause(bool on);
    void play(const SoundRequest& r);
    void fadeMusic(double seconds);
    void musicLevel(float level);           // 0 to 1, of the music alone; the song runs on underneath. start() puts it back to 1
    double tickAt(Uint64 ns) const;         // the position being heard at that moment (SDL_GetTicksNS time)

    int bufferFrames() const { return bufferFrames_; }
    double latencyMs() const { return latency_ * 1000; }
    double jitterMs() const { return jitter_ * 1000; }
    int underruns() const { return late_; }
    const std::string& driver() const { return driver_; }

private:
    using Clip = std::vector<float>;        // stereo, interleaved
    struct Voice {
        const Clip* clip = nullptr;
        Sint64 at = 0;
        float gain = 1;
        bool loop = false;
        bool music = false, endless = false;
        size_t pos = 0, from = 0, to = 0;   // from, to: the loop, in frames
    };
    static void SDLCALL feed(void* self, SDL_AudioStream* stream, int need, int total);
    void mix(float* out, int frames);
    static Clip loadClip(const std::string& path);
    Clip loadRising(const std::string& path, double endTick) const;

    std::map<int, Clip> clips_;
    Clip music_, rising_;                   // rising_: the song as it speeds up, then laps at full speed
    Clip risingOnce_;                       // the same, to the end of the song
    Clip fixed_;                            // the song at another single speed
    Tempo tempo_;
    size_t risingFrom_ = 0, risingTo_ = 0;
    double musicGain_ = 1, effectGain_ = 1, musicStart_ = 0;
    size_t loopFrom_ = 0, loopTo_ = 0;      // frames of the music file
    bool menu_ = false;
    std::string recordPath_;
    std::vector<float> recorded_;
    SDL_AudioStream* stream_ = nullptr;
    std::vector<Voice> voices_;
    std::vector<float> buffer_;
    bool running_ = false, muted_ = false, appointed_ = false;
    Uint64 appointment_ = 0;
    double startTick_ = 0;
    Sint64 frame_ = 0;
    float musicFade_ = 1, musicFadeStep_ = 0;
    float level_ = 1, levelWanted_ = 1;
    double offset_ = 0, latency_ = 0, jitter_ = 0;
    bool synced_ = false;
    std::vector<std::pair<Uint64, double>> recent_;
    int bufferFrames_ = 0, late_ = 0;
    std::string driver_;
};
