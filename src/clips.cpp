// SPDX-License-Identifier: GPL-3.0-or-later
#include "clips.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
static_assert(kClipMost[0] <= 35 * kVoiceSamples && kClipMost[1] <= 60 * kVoiceSamples && kClipMost[2] <= 100 * kVoiceSamples);
constexpr size_t kWindow = kVoiceRate / 100, kHop = kWindow / 2;   // 10 ms, every 5 ms
constexpr double kLoud = 5000, kPeak = 30000, kMostGain = 16;      // about as loud as the game's own voices
constexpr size_t kFrameBytes = 3 + kVoiceSamples / 2;

void put(std::vector<uint8_t>& out, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
uint32_t get(const uint8_t* p, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(p[i]) << (8 * i);
    return v;
}
}  // namespace

ClipSamples finishClip(const ClipSamples& recorded, size_t most) {
    if (recorded.size() < kWindow) return {};
    double mean = 0;
    for (int16_t s : recorded) mean += s;
    mean /= recorded.size();
    std::vector<double> loud;
    for (size_t at = 0; at + kWindow <= recorded.size(); at += kHop) {
        double sum = 0;
        for (size_t i = at; i < at + kWindow; ++i) sum += (recorded[i] - mean) * (recorded[i] - mean);
        loud.push_back(std::sqrt(sum / kWindow));
    }
    std::vector<double> sorted = loud;
    std::sort(sorted.begin(), sorted.end());
    const double loudest = sorted.back();
    if (loudest < 500) return {};
    const double threshold = std::min(loudest * 0.5, std::max({250.0, loudest * 0.12, sorted[sorted.size() / 10] * 3}));
    size_t first = 0, last = loud.size() - 1;
    while (loud[first] <= threshold) ++first;
    while (loud[last] <= threshold) --last;
    const size_t from = first * kHop, to = std::min({recorded.size(), last * kHop + kWindow, from + most});
    double sum = 0, peak = 1;
    size_t counted = 0;
    for (size_t i = from; i < to; ++i) peak = std::max(peak, std::abs(recorded[i] - mean));
    for (size_t i = first; i <= last && i * kHop < to; ++i)
        if (loud[i] > threshold) sum += loud[i] * loud[i], ++counted;
    const double gain = std::min({kMostGain, kLoud / std::sqrt(sum / std::max<size_t>(1, counted)), kPeak / peak});
    ClipSamples out(to - from);
    const size_t in = kVoiceRate / 250, fade = kVoiceRate * 15 / 1000;   // 4 ms, 15 ms
    for (size_t i = 0; i < out.size(); ++i) {
        const double edge = std::min({1.0, static_cast<double>(i) / in, static_cast<double>(out.size() - 1 - i) / fade});
        out[i] = static_cast<int16_t>(std::lround((recorded[from + i] - mean) * gain * edge));
    }
    return out;
}

std::vector<uint8_t> wavFile(const ClipSamples& clip) {
    const uint32_t bytes = static_cast<uint32_t>(clip.size() * 2);
    std::vector<uint8_t> out;
    const auto name = [&](const char* s) { out.insert(out.end(), s, s + 4); };
    name("RIFF"); put(out, 36 + bytes, 4); name("WAVE");
    name("fmt "); put(out, 16, 4); put(out, 1, 2); put(out, 1, 2); put(out, kVoiceRate, 4); put(out, kVoiceRate * 2, 4); put(out, 2, 2); put(out, 16, 2);
    name("data"); put(out, bytes, 4);
    for (int16_t s : clip) put(out, static_cast<uint16_t>(s), 2);
    return out;
}

std::vector<uint8_t> packClips(const ClipSet& clips) {
    std::vector<uint8_t> out{0};
    for (int k = 0; k < kClips; ++k) {
        const size_t n = std::min(clips[k].size(), clipMost(k));
        if (!n) continue;
        ++out[0];
        out.push_back(static_cast<uint8_t>(k));
        put(out, static_cast<uint32_t>(n), 4);
        VoiceEncoder encoder;
        for (size_t at = 0; at < n; at += kVoiceSamples) {
            VoiceSamples piece{};
            std::copy(clips[k].begin() + at, clips[k].begin() + std::min(n, at + kVoiceSamples), piece.begin());
            const VoiceFrame f = encoder.encode(piece);
            put(out, static_cast<uint16_t>(f.start), 2);
            out.push_back(f.step);
            out.insert(out.end(), f.data.begin(), f.data.end());
        }
    }
    return out[0] ? out : std::vector<uint8_t>{};
}

bool unpackClips(const std::vector<uint8_t>& block, ClipSet& clips) {
    ClipSet out;
    if (block.empty() || block.size() > kMostClipBlock || block[0] < 1 || block[0] > kClips) return false;
    size_t at = 1;
    int before = -1;
    for (int c = 0; c < block[0]; ++c) {
        if (block.size() - at < 5) return false;
        const int k = block[at];
        const size_t n = get(&block[at + 1], 4);
        at += 5;
        if (k <= before || k >= kClips || n < 1 || n > clipMost(k)) return false;   // each at most once
        before = k;
        const size_t frames = (n + kVoiceSamples - 1) / kVoiceSamples;
        if (block.size() - at < frames * kFrameBytes) return false;
        for (size_t i = 0; i < frames; ++i, at += kFrameBytes) {
            VoiceFrame f;
            f.start = static_cast<int16_t>(get(&block[at], 2));
            f.step = block[at + 2];
            std::memcpy(f.data.data(), &block[at + 3], f.data.size());
            const VoiceSamples s = decodeVoice(f);
            out[k].insert(out[k].end(), s.begin(), s.begin() + std::min<size_t>(kVoiceSamples, n - i * kVoiceSamples));
        }
    }
    if (at != block.size()) return false;
    clips = std::move(out);
    return true;
}

uint16_t clipPieces(size_t block) { return static_cast<uint16_t>((block + kClipPiece - 1) / kClipPiece); }

std::vector<uint8_t> clipPiece(const std::vector<uint8_t>& block, uint16_t number) {
    std::vector<uint8_t> out;
    put(out, static_cast<uint32_t>(block.size()), 4);
    put(out, number, 2);
    const size_t from = number * kClipPiece;
    out.insert(out.end(), block.begin() + from, block.begin() + std::min(block.size(), from + kClipPiece));
    return out;
}

bool ClipReceiver::put(const uint8_t* data, size_t size) {
    if (broken_ || complete_ || size < 7 || size > 6 + kClipPiece) return false;
    const size_t total = get(data, 4), number = get(data + 4, 2), n = size - 6;
    if (total < 1 || total > kMostClipBlock || (got_ && total != size_) || number != got_) return false;
    if (n != std::min(kClipPiece, total - block_.size())) return false;
    size_ = total;
    block_.insert(block_.end(), data + 6, data + size);
    ++got_;
    if (block_.size() == size_) {
        complete_ = unpackClips(block_, clips_);
        broken_ = !complete_;
        block_ = {};
    }
    return true;
}
