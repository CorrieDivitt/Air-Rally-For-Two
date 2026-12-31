// SPDX-License-Identifier: GPL-3.0-or-later
// Voice, without any device: 20 ms pieces, squeezed to a quarter (IMA ADPCM), and put back in order on the other side.
#pragma once
#include <array>
#include <cstdint>
#include <map>

constexpr int kVoiceRate = 16000, kVoiceSamples = 320;
using VoiceSamples = std::array<int16_t, kVoiceSamples>;

struct VoiceFrame {
    uint32_t number = 0;
    int16_t start = 0;      // where the decoder begins, so that a lost piece does not spoil the next
    uint8_t step = 0;
    std::array<uint8_t, kVoiceSamples / 2> data{};
};

class VoiceEncoder {
public:
    VoiceFrame encode(const VoiceSamples& in);
private:
    uint32_t number_ = 0;
    int value_ = 0, step_ = 0;
};
VoiceSamples decodeVoice(const VoiceFrame& f);

// Is somebody speaking? Follows the noise in the room, and stays open a little after the last word.
class VoiceGate {
public:
    bool speaking(const VoiceSamples& in);
private:
    double noise_ = 100;
    int open_ = 0;
};

// Waits for three pieces before it begins, hides a short gap, and catches up when too much has piled up.
class VoiceBuffer {
public:
    void put(const VoiceFrame& f);
    bool pull(VoiceSamples& out);   // false: silence
    int hidden() const { return hidden_; }

private:
    std::map<uint32_t, VoiceSamples> pieces_;
    VoiceSamples last_{};
    uint32_t next_ = 0;
    bool running_ = false;
    int waited_ = 0, missing_ = 0, hidden_ = 0;
};
