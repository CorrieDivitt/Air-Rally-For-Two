// SPDX-License-Identifier: GPL-3.0-or-later
#include "sound.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
constexpr int kAmbience = 755;          // the engines: an endless sound, imported as a 10 second piece
constexpr double kMaster = 0.42;        // leaves room for stacked effects
constexpr size_t kCrossfade = Sound::kRate / 2;
constexpr size_t kJoin = Sound::kRate / 50;   // the two ends of the song's loop are blended over 20 ms
constexpr double kMenuVolume = 0.6;

// The metronome is our own: a short, dry tick.
std::vector<float> tick(double pitch, double loudness) {
    std::vector<float> clip(static_cast<size_t>(Sound::kRate * 0.06) * 2);
    for (size_t i = 0; i < clip.size() / 2; ++i) {
        const double t = static_cast<double>(i) / Sound::kRate;
        const double v = loudness * std::exp(-t * 90) * std::min(1.0, t * 4000) * (std::sin(6.283185 * pitch * t) + 0.35 * std::sin(6.283185 * pitch * 2.76 * t));
        clip[i * 2] = clip[i * 2 + 1] = static_cast<float>(v);
    }
    return clip;
}
struct Lock {
    SDL_AudioStream* s;
    explicit Lock(SDL_AudioStream* stream) : s(stream) { if (s) SDL_LockAudioStream(s); }
    ~Lock() { if (s) SDL_UnlockAudioStream(s); }
};
}

Sound::Clip Sound::loadClip(const std::string& path) {
    SDL_AudioSpec from{}, to{SDL_AUDIO_F32, 2, kRate};
    Uint8 *raw = nullptr, *out = nullptr;
    Uint32 bytes = 0;
    int outBytes = 0;
    if (!SDL_LoadWAV(path.c_str(), &from, &raw, &bytes)) throw std::runtime_error("cannot read " + path);
    const bool ok = SDL_ConvertAudioSamples(&from, raw, static_cast<int>(bytes), &to, &out, &outBytes);
    SDL_free(raw);
    if (!ok) throw std::runtime_error("cannot convert " + path);
    Clip clip(reinterpret_cast<float*>(out), reinterpret_cast<float*>(out + outBytes));
    SDL_free(out);
    return clip;
}

void Sound::load(const std::string& dir, const Song& song) {
    const Json list = Json::load(dir + "/sounds.json");
    for (const Json& f : list["files"].items) {
        const int id = f["sound"].i();
        if (!clips_.count(id)) clips_[id] = loadClip(dir + "/" + f["file"].text);  // the first variant
    }
    music_ = loadClip(dir + "/music.wav");
    // The same balance as the listening test: effects undo the gain of their files.
    musicGain_ = kMaster * song.musicVolume;
    effectGain_ = kMaster / list["gain"].num();
    tempo_ = song.tempo(false);
    musicStart_ = song.musicStart;
    loopFrom_ = static_cast<size_t>(std::llround((Song::kLoopStart - musicStart_) * song.secondsPerTick * kRate));
    loopTo_ = loopFrom_ + static_cast<size_t>(std::llround(Song::kLoop * song.secondsPerTick * kRate));
    Tempo t = tempo_;
    t.rising = true;
    const double begin = t.seconds(musicStart_);
    risingFrom_ = static_cast<size_t>(std::llround((t.seconds(Tempo::kTop) - begin) * kRate));
    risingTo_ = static_cast<size_t>(std::llround((t.seconds(Tempo::kTop + Song::kLoop) - begin) * kRate));
    rising_ = loadRising(dir + "/music_speedup_loop.wav", Tempo::kTop + Song::kLoop);
    risingOnce_ = loadRising(dir + "/music_speedup.wav", musicStart_ + music_.size() / 2 / (song.secondsPerTick * kRate));
    clips_[kTickHigh] = tick(2100, 0.55);
    clips_[kTickLow] = tick(1400, 0.4);
}

void Sound::own(int id, const std::vector<int16_t>& samples) {
    Clip clip;
    if (!samples.empty()) {
        const SDL_AudioSpec from{SDL_AUDIO_S16, 1, 16000}, to{SDL_AUDIO_F32, 2, kRate};
        Uint8* out = nullptr;
        int bytes = 0;
        if (!SDL_ConvertAudioSamples(&from, reinterpret_cast<const Uint8*>(samples.data()), static_cast<int>(samples.size() * 2), &to, &out, &bytes)) return;
        clip.assign(reinterpret_cast<float*>(out), reinterpret_cast<float*>(out + bytes));
        SDL_free(out);
    }
    Lock lock(stream_);
    const Clip* old = &clips_[id];
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [old](const Voice& v) { return v.clip == old; }), voices_.end());
    clips_[id] = std::move(clip);
}

// The speeding-up song as far as this tick, and a moment more. Without a stretched version from the importer it is
// played like a record: faster is higher.
Sound::Clip Sound::loadRising(const std::string& path, double endTick) const {
    Tempo t = tempo_;
    t.rising = true;
    const bool endless = endTick > Song::kLoopEnd + 24 * 48;
    const double begin = t.seconds(musicStart_);
    const size_t length = static_cast<size_t>(std::llround((t.seconds(endTick) - begin) * kRate)) + kRate / 10;
    Clip clip;
    if (SDL_GetPathInfo(path.c_str(), nullptr)) clip = loadClip(path);
    const size_t have = clip.size() / 2;
    if (have + 1000 > length && have < length + 1000) return clip;
    std::printf("no stretched music (%s): it will change pitch with its speed\n", path.c_str());
    clip.assign(length * 2, 0.0f);
    for (size_t i = 0; i < length; ++i) {
        const double tick = t.tick(begin + static_cast<double>(i) / kRate);
        const double at = ((endless ? Song::looped(tick) : tick) - musicStart_) * t.secondsPerTick * kRate;
        const size_t k = static_cast<size_t>(std::max(0.0, at));
        if (k * 2 + 3 >= music_.size()) continue;
        const float f = static_cast<float>(at - k);
        for (int c = 0; c < 2; ++c) clip[i * 2 + c] = music_[k * 2 + c] * (1 - f) + music_[k * 2 + 2 + c] * f;
    }
    return clip;
}

bool Sound::open(bool muted) {
    muted_ = muted;
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256");
    const SDL_AudioSpec want{SDL_AUDIO_F32, 2, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, feed, this);
    if (!stream_) return false;
    SDL_AudioSpec got{};
    SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream_), &got, &bufferFrames_);
    // What we hand over is heard after the device has played the buffer before it.
    latency_ = got.freq ? 2.0 * bufferFrames_ / got.freq : 0.02;
    driver_ = SDL_GetCurrentAudioDriver();
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

void Sound::close() {
    if (stream_) SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    if (recordPath_.empty()) return;
    if (SDL_IOStream* io = SDL_IOFromFile(recordPath_.c_str(), "wb")) {   // raw 32-bit floats, stereo
        SDL_WriteIO(io, recorded_.data(), recorded_.size() * sizeof(float));
        SDL_CloseIO(io);
    }
    recordPath_.clear();
}

void Sound::record(const std::string& path) {
    Lock lock(stream_);
    recordPath_ = path;
}

void Sound::playMenu() {
    Lock lock(stream_);
    if (menu_) return;
    start(musicStart_ - 24, true);
    voices_.front().gain *= static_cast<float>(kMenuVolume);
    menu_ = true;
}

void Sound::setSpeed(double speed, const std::string& path) {
    if (speed == 1 && tempo_.fixed == 1) return;   // nothing to undo: what is playing carries on
    Clip clip;
    if (speed != 1) {
        if (SDL_GetPathInfo(path.c_str(), nullptr)) clip = loadClip(path);
        else {
            std::printf("no stretched music (%s): it will change pitch with its speed\n", path.c_str());
            const size_t have = music_.size() / 2, length = static_cast<size_t>(have / speed);
            clip.assign(length * 2, 0.0f);
            for (size_t i = 0; i < length; ++i) {
                const double at = i * speed;
                const size_t k = static_cast<size_t>(at);
                if (k + 1 >= have) continue;
                const float f = static_cast<float>(at - k);
                for (int c = 0; c < 2; ++c) clip[i * 2 + c] = music_[k * 2 + c] * (1 - f) + music_[k * 2 + 2 + c] * f;
            }
        }
    }
    Lock lock(stream_);
    voices_.clear();
    menu_ = false;
    fixed_ = std::move(clip);
    tempo_.fixed = speed;
}

void Sound::start(double tick, bool endless, bool rising) {
    Lock lock(stream_);
    voices_.clear();
    startTick_ = tick;
    frame_ = 0;
    synced_ = false;
    musicFade_ = 1;
    musicFadeStep_ = 0;
    level_ = levelWanted_ = 1;
    late_ = 0;
    Voice m;
    tempo_.rising = rising;
    m.clip = !rising ? (tempo_.fixed != 1 ? &fixed_ : &music_) : endless ? &rising_ : &risingOnce_;
    m.from = rising ? risingFrom_ : loopFrom_;
    m.to = rising ? risingTo_ : loopTo_;
    m.at = std::llround((tempo_.seconds(musicStart_) - tempo_.seconds(tick)) * kRate);
    m.gain = static_cast<float>(musicGain_);
    m.music = true;
    m.endless = endless && m.to + 1 < m.clip->size() / 2;
    menu_ = false;
    voices_.push_back(m);
    offset_ = -static_cast<double>(SDL_GetTicksNS()) / 1e9;
    appointed_ = false;
    running_ = true;
}

void Sound::startAt(double tick, Uint64 ns, bool endless, bool rising) {
    Lock lock(stream_);
    start(tick, endless, rising);
    appointed_ = true;
    appointment_ = ns;
    offset_ = latency_ - static_cast<double>(ns) / 1e9;
}

void Sound::nudge(double seconds) {
    Lock lock(stream_);
    const Sint64 frames = std::llround(seconds * kRate);
    frame_ += frames;
    offset_ += static_cast<double>(frames) / kRate;
    for (auto& r : recent_) r.second += static_cast<double>(frames) / kRate;
}

void Sound::stop() {
    Lock lock(stream_);
    running_ = false;
    menu_ = false;
    voices_.clear();
}

void Sound::pause(bool on) {
    Lock lock(stream_);
    if (running_ == !on) return;
    running_ = !on;
    synced_ = false;
    if (!on) offset_ = static_cast<double>(frame_) / kRate - SDL_GetTicksNS() / 1e9;
}

void Sound::play(const SoundRequest& r) {
    auto it = clips_.find(r.sound);
    if (tempo_.speed(r.tick) != 1 && r.sound > 0) {   // the numbers are also spoken faster or slower, if the importer could stretch them
        const auto fitting = clips_.find(r.sound + 100000 * static_cast<int>(std::lround(tempo_.speed(r.tick) * 10)));
        if (fitting != clips_.end()) it = fitting;
    }
    if (it == clips_.end() || it->second.empty()) return;
    Lock lock(stream_);
    if (!running_) return;
    Voice v;
    v.clip = &it->second;
    v.at = std::llround((tempo_.seconds(r.tick) - tempo_.seconds(startTick_)) * kRate);
    v.gain = static_cast<float>(effectGain_ * r.volume);
    v.loop = r.sound == kAmbience;
    voices_.push_back(v);
}

void Sound::fadeMusic(double seconds) {
    Lock lock(stream_);
    musicFadeStep_ = static_cast<float>(1.0 / (seconds * kRate));
}

void Sound::musicLevel(float level) {
    Lock lock(stream_);
    levelWanted_ = level;
}

double Sound::tickAt(Uint64 ns) const {
    Lock lock(stream_);
    const double played = ns / 1e9 + offset_ - latency_;
    return tempo_.tick(tempo_.seconds(startTick_) + played);
}

void SDLCALL Sound::feed(void* userdata, SDL_AudioStream* stream, int need, int) {
    Sound& self = *static_cast<Sound*>(userdata);
    const int frames = need / static_cast<int>(2 * sizeof(float));
    if (frames <= 0) return;
    self.buffer_.assign(static_cast<size_t>(frames) * 2, 0.0f);
    if (self.running_) {
        const Uint64 now = SDL_GetTicksNS();
        if (self.appointed_) {   // what is handed over now is heard one delay later
            self.frame_ = std::llround((static_cast<double>(static_cast<Sint64>(now - self.appointment_)) / 1e9 + self.latency_) * kRate);
            self.appointed_ = false;
        }
        // Follow the sound card's own clock. On a busy PC a request can come late, never early, so the
        // most punctual of the last half second counts and a late one does not disturb the timing.
        const double raw = static_cast<double>(self.frame_) / kRate - now / 1e9;
        if (!self.synced_) self.recent_.clear();
        self.recent_.push_back({now, raw});
        while (now - self.recent_.front().first > 500000000ull) self.recent_.erase(self.recent_.begin());
        double best = raw;
        for (const auto& p : self.recent_) best = std::max(best, p.second);
        if (!self.synced_ || std::abs(best - self.offset_) > 0.03) {
            if (self.synced_) ++self.late_;
            self.offset_ = best;
            self.synced_ = true;
        } else {
            self.jitter_ = std::max(self.jitter_ * 0.999, best - raw);
            self.offset_ += 0.05 * (best - self.offset_);
        }
        self.mix(self.buffer_.data(), frames);
        self.frame_ += frames;
        if (!self.recordPath_.empty()) self.recorded_.insert(self.recorded_.end(), self.buffer_.begin(), self.buffer_.end());
        if (self.muted_) std::fill(self.buffer_.begin(), self.buffer_.end(), 0.0f);
    }
    SDL_PutAudioStreamData(stream, self.buffer_.data(), frames * static_cast<int>(2 * sizeof(float)));
}

void Sound::mix(float* out, int frames) {
    for (Voice& v : voices_) {
        const Clip& c = *v.clip;
        const size_t length = c.size() / 2;
        int i = 0;
        if (v.pos == 0 && v.at > frame_) {  // still to come: start on the exact sample
            if (v.at >= frame_ + frames) continue;
            i = static_cast<int>(v.at - frame_);
        }
        float fade = musicFade_, level = level_;
        for (; i < frames && v.pos < length; ++i) {
            float g = v.gain;
            if (v.music) {
                level += std::clamp(levelWanted_ - level, -20.0f / kRate, 20.0f / kRate);   // no click
                g *= fade * level;
                fade = std::max(0.0f, fade - musicFadeStep_);
            }
            float l = c[v.pos * 2], r = c[v.pos * 2 + 1];
            if (v.loop && length > 2 * kCrossfade && v.pos >= length - kCrossfade) {
                const size_t head = v.pos - (length - kCrossfade);
                const float t = static_cast<float>(head) / kCrossfade;
                l = l * (1 - t) + c[head * 2] * t;
                r = r * (1 - t) + c[head * 2 + 1] * t;
            }
            if (v.endless && v.pos + kJoin >= v.to) {
                const size_t early = v.pos - (v.to - v.from);
                const float t = static_cast<float>(v.pos + kJoin - v.to) / kJoin;
                l = l * (1 - t) + c[early * 2] * t;
                r = r * (1 - t) + c[early * 2 + 1] * t;
            }
            out[i * 2] += l * g;
            out[i * 2 + 1] += r * g;
            ++v.pos;
            if (v.endless && v.pos >= v.to) v.pos = v.from;
            if (v.loop && v.pos >= length) v.pos = length > 2 * kCrossfade ? kCrossfade : 0;
        }
        if (v.music) musicFade_ = fade, level_ = level;
    }
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                                 [](const Voice& v) { return v.pos * 2 >= v.clip->size(); }), voices_.end());
    for (int i = 0; i < frames * 2; ++i) {  // round off peaks instead of clipping them
        const float x = out[i], a = std::abs(x);
        if (a > 0.8f) out[i] = std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
    }
}
