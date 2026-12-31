// SPDX-License-Identifier: GPL-3.0-or-later
// A player's own voices, for both planes: tidying a recording, the WAV file, and packing the clips for the other PC. No device, no SDL.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "voice.h"

enum ClipKind { kFastClip, kSlowClip, kMissClip, kClipKinds };
using ClipSamples = std::vector<int16_t>;                    // 16 kHz mono; empty: the original sound
constexpr int kClips = 2 * kClipKinds;                       // Baxter's three, then Forthington's
constexpr int clipOf(int plane, int kind) { return plane * kClipKinds + kind; }
using ClipSet = std::array<ClipSamples, kClips>;
constexpr const char* kClipFiles[kClips] = {"fast.wav", "slow.wav", "miss.wav", "forthington_fast.wav", "forthington_slow.wav", "forthington_miss.wav"};
constexpr size_t kClipMost[kClipKinds] = {kVoiceRate * 7 / 10, kVoiceRate * 12 / 10, kVoiceRate * 2};   // samples
constexpr size_t clipMost(int clip) { return kClipMost[clip % kClipKinds]; }

// Silence at both ends off (the voice begins on the hit), cut to the limit, short fades, even loudness without clipping.
// Empty when nothing was heard.
ClipSamples finishClip(const ClipSamples& recorded, size_t most);
std::vector<uint8_t> wavFile(const ClipSamples& clip);

// The clips as one block of bytes, squeezed like the voice chat. Empty when there is no clip.
std::vector<uint8_t> packClips(const ClipSet& clips);
bool unpackClips(const std::vector<uint8_t>& block, ClipSet& clips);   // false: not a right block

// That block travels in pieces: size of the block (4 bytes), number of the piece (2), and its bytes.
constexpr size_t kClipPiece = 800;
constexpr size_t kMostClipBlock = 1 + 2 * (3 * 5 + (35 + 60 + 100) * (3 + kVoiceSamples / 2));   // all six at full length
uint16_t clipPieces(size_t block);
std::vector<uint8_t> clipPiece(const std::vector<uint8_t>& block, uint16_t number);

// What came from the other PC, which is not trusted. Kept in memory only.
class ClipReceiver {
public:
    bool put(const uint8_t* data, size_t size);   // false: not the next piece, or not a right one
    uint16_t got() const { return got_; }          // pieces in order so far
    const ClipSet* clips() const { return complete_ ? &clips_ : nullptr; }

private:
    std::vector<uint8_t> block_;
    size_t size_ = 0;
    uint16_t got_ = 0;
    bool complete_ = false, broken_ = false;
    ClipSet clips_;
};
