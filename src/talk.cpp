// SPDX-License-Identifier: GPL-3.0-or-later
#include "talk.h"
#include "devices.h"

#include <algorithm>

static const SDL_AudioSpec kVoiceSpec{SDL_AUDIO_S16, 1, kVoiceRate};

bool Talk::openMic(int id) {
    if (mic_) return true;
    mic_ = SDL_OpenAudioDeviceStream(findMicrophone(id), &kVoiceSpec, nullptr, nullptr);
    if (mic_) SDL_ResumeAudioStreamDevice(mic_);
    gate_ = {};
    before_.clear();
    return mic_;
}

void Talk::closeMic() {
    if (mic_) SDL_DestroyAudioStream(mic_);
    mic_ = nullptr;
    sentAt_ = 0;
}

std::string Talk::micName() const {
    const char* n = mic_ ? SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(mic_)) : nullptr;
    return n ? n : "";
}

std::vector<VoiceFrame> Talk::listen(Send how) {
    std::vector<VoiceFrame> out;
    if (!mic_) return out;
    VoiceSamples in;
    if (SDL_GetAudioStreamAvailable(mic_) > 25 * static_cast<int>(sizeof in)) SDL_ClearAudioStream(mic_);   // half a second behind: start afresh
    while (SDL_GetAudioStreamAvailable(mic_) >= static_cast<int>(sizeof in)) {
        if (SDL_GetAudioStreamData(mic_, in.data(), sizeof in) != sizeof in) break;
        const bool speaking = gate_.speaking(in);
        if (how == Send::Always || (how == Send::Speaking && speaking)) {
            if (how == Send::Speaking)
                for (const VoiceSamples& b : before_) out.push_back(encoder_.encode(b));
            before_.clear();
            out.push_back(encoder_.encode(in));
            sentAt_ = SDL_GetTicksNS();
        } else {
            before_.push_back(in);
            if (before_.size() > 2) before_.pop_front();
        }
    }
    return out;
}

std::vector<int16_t> Talk::read() {
    std::vector<int16_t> out;
    const int bytes = mic_ ? SDL_GetAudioStreamAvailable(mic_) : 0;
    if (bytes <= 0) return out;
    out.resize(bytes / 2);
    const int got = SDL_GetAudioStreamData(mic_, out.data(), static_cast<int>(out.size() * 2));
    out.resize(got > 0 ? got / 2 : 0);
    return out;
}

bool Talk::openSpeaker() {
    if (speaker_) return true;
    speaker_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &kVoiceSpec, feed, this);
    if (!speaker_) return false;
    SDL_SetAudioStreamGain(speaker_, volume_);
    SDL_ResumeAudioStreamDevice(speaker_);
    return true;
}

void Talk::closeSpeaker() {
    if (speaker_) SDL_DestroyAudioStream(speaker_);
    speaker_ = nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    buffer_ = {};
}

void Talk::hear(const VoiceFrame& f) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (speaker_) buffer_.put(f);
}

int Talk::hidden() {
    std::lock_guard<std::mutex> lock(mutex_);
    return buffer_.hidden();
}

void SDLCALL Talk::feed(void* self, SDL_AudioStream* s, int more, int) {
    Talk& t = *static_cast<Talk*>(self);
    for (; more > 0; more -= static_cast<int>(sizeof(VoiceSamples))) {
        VoiceSamples out;
        bool some;
        {
            std::lock_guard<std::mutex> lock(t.mutex_);
            some = t.buffer_.pull(out);
        }
        if (!some) out.fill(0);
        SDL_PutAudioStreamData(s, out.data(), sizeof out);
    }
}
