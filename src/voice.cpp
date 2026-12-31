// SPDX-License-Identifier: GPL-3.0-or-later
#include "voice.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kSteps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
    1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289,
    16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int kTurn[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

void follow(int code, int& value, int& step) {   // both sides do exactly this
    const int size = kSteps[step];
    const int d = (size >> 3) + (code & 4 ? size : 0) + (code & 2 ? size >> 1 : 0) + (code & 1 ? size >> 2 : 0);
    value = std::clamp(code & 8 ? value - d : value + d, -32768, 32767);
    step = std::clamp(step + kTurn[code & 7], 0, 88);
}
}  // namespace

VoiceFrame VoiceEncoder::encode(const VoiceSamples& in) {
    VoiceFrame f;
    f.number = ++number_;
    f.start = static_cast<int16_t>(value_);
    f.step = static_cast<uint8_t>(step_);
    for (int i = 0; i < kVoiceSamples; ++i) {
        int off = in[i] - value_, code = 0, size = kSteps[step_];
        if (off < 0) { code = 8; off = -off; }
        if (off >= size) { code |= 4; off -= size; }
        if (off >= size >> 1) { code |= 2; off -= size >> 1; }
        if (off >= size >> 2) code |= 1;
        follow(code, value_, step_);
        f.data[i / 2] |= static_cast<uint8_t>(i % 2 ? code << 4 : code);
    }
    return f;
}

VoiceSamples decodeVoice(const VoiceFrame& f) {
    VoiceSamples out;
    int value = f.start, step = std::min<int>(f.step, 88);
    for (int i = 0; i < kVoiceSamples; ++i) {
        follow(i % 2 ? f.data[i / 2] >> 4 : f.data[i / 2] & 15, value, step);
        out[i] = static_cast<int16_t>(value);
    }
    return out;
}

bool VoiceGate::speaking(const VoiceSamples& in) {
    double sum = 0, mean = 0;
    for (int16_t s : in) mean += s;
    mean /= kVoiceSamples;
    for (int16_t s : in) sum += (s - mean) * (s - mean);
    const double loud = std::sqrt(sum / kVoiceSamples);
    noise_ = loud < noise_ ? noise_ * 0.8 + loud * 0.2 : std::min(noise_ * 1.002 + 0.01, 1500.0);
    if (loud > std::max(200.0, noise_ * 3)) open_ = 20;   // 0.4 s
    else if (open_) --open_;
    return open_ > 0;
}

void VoiceBuffer::put(const VoiceFrame& f) {
    if (running_ && f.number < next_) {
        if (next_ - f.number < 100) return;   // too late
        running_ = false;
        pieces_.clear();
    }
    if (!pieces_.empty() && f.number > pieces_.rbegin()->first + 500) pieces_.clear();
    pieces_[f.number] = decodeVoice(f);
    while (pieces_.size() > 12) pieces_.erase(pieces_.begin());
}

bool VoiceBuffer::pull(VoiceSamples& out) {
    if (!running_) {
        if (pieces_.empty() || (pieces_.size() < 3 && ++waited_ < 4)) return false;
        running_ = true;
        waited_ = missing_ = 0;
        next_ = pieces_.begin()->first;
    }
    if (pieces_.size() > 6) {   // more delay than needed: leave one out
        pieces_.erase(pieces_.begin());
        next_ = pieces_.begin()->first;
    }
    const auto i = pieces_.find(next_);
    if (i != pieces_.end()) {
        out = last_ = i->second;
        pieces_.erase(i);
        ++next_;
        missing_ = 0;
        return true;
    }
    if (++missing_ > 3) {
        missing_ = 0;
        running_ = false;       // the end of what was said, or a long gap
        return false;
    }
    if (!pieces_.empty()) ++next_, ++hidden_;   // lost for good; otherwise it may only be late
    for (int16_t& s : last_) s = static_cast<int16_t>(s / 2);
    out = last_;
    return true;
}
