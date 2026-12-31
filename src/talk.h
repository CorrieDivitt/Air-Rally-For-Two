// SPDX-License-Identifier: GPL-3.0-or-later
// The microphone and the other player's voice. The microphone is open only between openMic and closeMic.
#pragma once
#include <SDL3/SDL.h>

#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "voice.h"

class Talk {
public:
    enum class Send { No, Always, Speaking };
    ~Talk() { close(); }
    void close() { closeMic(); closeSpeaker(); }

    bool openMic(int id = 0);                   // see microphoneId()
    void closeMic();
    bool micOpen() const { return mic_; }
    std::string micName() const;
    std::vector<VoiceFrame> listen(Send how);   // what is to be sent now
    std::vector<int16_t> read();                 // everything heard since the last time, for recording a clip
    bool sending() const { return SDL_GetTicksNS() < sentAt_ + 200000000 && sentAt_; }

    bool openSpeaker();
    void closeSpeaker();
    bool speakerOpen() const { return speaker_; }
    void hear(const VoiceFrame& f);
    void setVolume(float v) { if (speaker_ && v != volume_) SDL_SetAudioStreamGain(speaker_, volume_ = v); }
    int hidden();

private:
    static void SDLCALL feed(void* self, SDL_AudioStream* s, int more, int total);

    SDL_AudioStream *mic_ = nullptr, *speaker_ = nullptr;
    VoiceEncoder encoder_;
    VoiceGate gate_;
    std::deque<VoiceSamples> before_;           // just before a word begins, so that its start is not cut off
    Uint64 sentAt_ = 0;
    float volume_ = 1;
    std::mutex mutex_;                          // guards buffer_
    VoiceBuffer buffer_;
};
