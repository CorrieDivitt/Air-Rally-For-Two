// SPDX-License-Identifier: GPL-3.0-or-later
// A player's own voices: the files, the recording and its page.
#include "app.h"

void Game::setVoices() {
    for (int who = 0; who < 2; ++who)
        for (int k = 0; k < kClips; ++k) {
            const ClipSamples* c = hearsTheirs(who) ? &theirs_[k] : useVoices_ ? &own_[k] : nullptr;
            has_[who][k] = c && !c->empty();
            voiceLength_[who][k] = has_[who][k] ? c->size() : 0;
            sound_.own(voiceId(who, k), has_[who][k] ? *c : ClipSamples{});
        }
}

void Game::sayOwn(int who, int clip, double tick) const {
    if (!options_.sounds) return;
    std::printf("own voice: player %d %s, %zu samples, for beat %.2f\n", who + 1, kClipFiles[clip], voiceLength_[who][clip], tick / 48);
    std::fflush(stdout);
}

std::string Game::voicesDir() const {
    const char* base = SDL_GetBasePath();
    return options_.voices.empty() ? std::string(base ? base : "") + "voices" : options_.voices;
}

void Game::loadVoices() {
    for (int k = 0; k < kClips; ++k) {
        SDL_AudioSpec from{}, to{SDL_AUDIO_S16, 1, kVoiceRate};
        Uint8 *raw = nullptr, *out = nullptr;
        Uint32 bytes = 0;
        int size = 0;
        own_[k].clear();
        if (!SDL_LoadWAV(voiceFile(k).c_str(), &from, &raw, &bytes)) continue;
        if (SDL_ConvertAudioSamples(&from, raw, static_cast<int>(bytes), &to, &out, &size)) {
            const auto* p = reinterpret_cast<const int16_t*>(out);
            own_[k].assign(p, p + std::min(clipMost(k), static_cast<size_t>(size / 2)));
            SDL_free(out);
        }
        SDL_free(raw);
    }
}

void Game::playClip(int clip) {
    if (own_[clip].empty()) { notice_ = "NOTHING IS RECORDED YET: THE ORIGINAL SOUND IS USED."; return; }
    sound_.own(kPreview, own_[clip]);
    sound_.play({kPreview, -1e7, 1});
}

void Game::deleteClip(int clip) {
    SDL_RemovePath(voiceFile(clip).c_str());
    own_[clip].clear();
    notice_ = "DELETED. THE ORIGINAL SOUND IS USED AGAIN.";
}

void Game::startRecording(int clip) {
    notice_.clear();
    if (realMicForbidden() || !recorder_.openMic()) { notice_ = "NO MICROPHONE WAS FOUND."; return; }
    rec_ = {};
    rec_.clip = clip;
    rec_.began = SDL_GetTicksNS();
    sound_.musicLevel(0);   // the microphone must not record it
}

void Game::stopRecording() {
    recorder_.closeMic();
    rec_.clip = -1;
    sound_.musicLevel(1);
}

void Game::runRecording(Uint64 now) {
    if (!recording()) return;
    const double at = (now - rec_.began) / 1e9, step = recStep(), start = recSteps() * step;
    const int beat = static_cast<int>(at / step);
    if (beat >= rec_.ticked && beat < recSteps()) {
        rec_.ticked = beat + 1;
        if (!(recordingSlow() && beat == 3)) sound_.play({recordingSlow() && beat < 3 ? Sound::kTickHigh : Sound::kTickLow, -1e7, 1});
    }
    const ClipSamples heard = recorder_.read();
    double sum = 0;
    for (int16_t s : heard) sum += static_cast<double>(s) * s;
    if (!heard.empty()) rec_.level = static_cast<float>(std::min(1.0, std::sqrt(sum / heard.size()) / 8000));
    if (at < start - 0.15) return;   // a little early, for somebody quick; the last tick is over by then
    rec_.raw.insert(rec_.raw.end(), heard.begin(), heard.end());
    const double window = static_cast<double>(clipMost(rec_.clip)) / kVoiceRate + 0.9;   // and time to react
    if (at < start + window) return;
    const int which = rec_.clip;
    const ClipSamples clip = finishClip(rec_.raw, clipMost(which));
    stopRecording();
    if (clip.empty()) { notice_ = "NOTHING WAS HEARD. WINDOWS' SOUND SETTINGS CHOOSE THE MICROPHONE."; return; }
    const std::vector<uint8_t> file = wavFile(clip);
    SDL_CreateDirectory(voicesDir().c_str());
    if (!SDL_SaveFile(voiceFile(which).c_str(), file.data(), file.size())) { notice_ = "THE RECORDING COULD NOT BE SAVED."; return; }
    own_[which] = clip;
    notice_ = "RECORDED.";
    playClip(which);
}

void Game::recordingBox() {
    const double at = (SDL_GetTicksNS() - rec_.began) / 1e9, step = recStep(), start = recSteps() * step;
    const int beat = static_cast<int>(at / step);
    const bool slow = recordingSlow(), go = at >= start;
    static const char* asks[] = {"FAST SHOT: one short shout", "SLOW SHOT: three syllables, in time", "MISS: scream!"};
    box(0, -130, 640, 270, {10, 24, 48, 250});
    label(0, -105, 1.5f, text("%s, %s", kNames[rec_.clip / kClipKinds], asks[rec_.clip % kClipKinds]), kWhite);
    if (go) label(0, -50, 4, "NOW!", kRed);
    else if (slow && beat < 3) label(0, -50, 2.6f, "LISTEN TO THE BEAT", kYellow);
    else if (slow && beat == 3) label(0, -50, 2.6f, "THEN YOU", kYellow);
    else label(0, -50, 5, text("%d", recSteps() - beat), kYellow);
    if (slow) {   // one dot for each syllable, on beats 0, 1 and 2
        const int lit = go ? static_cast<int>((at - start) / step) : beat < 3 ? beat : -1;
        for (int i = 0; i < 3; ++i) disc(-60.0f + 60 * i, 8, i == lit ? 18.0f : 12.0f, i == lit ? 18.0f : 12.0f, i <= lit ? kYellow : SDL_Color{90, 105, 130, 255});
    }
    box(0, 45, 400, 18, {0, 0, 0, 255});
    if (rec_.level > 0.01f) box(-200 + 200 * rec_.level, 48, 400 * rec_.level, 12, go ? kRed : kGreen);
    label(0, 80, 1.1f, "MICROPHONE LEVEL", kGrey);
    label(0, 115, 1.2f, "ESC: cancel", kGrey);
}

// RECORD, PLAY and DELETE side by side for each clip, then the two switches and BACK.
void Game::voicesMenu(const std::vector<Item>& items, int chosen) {
    static const char* rows[] = {"FAST", "SLOW", "MISS"};
    const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const bool on = i == chosen, grid = i < 3 * kClips, last = i + 1 == static_cast<int>(items.size());
        const float y = grid ? -144.0f + 29 * (i / 3) + (i / 3 >= kClipKinds ? 6 : 0) : last ? 100.0f : 42.0f + 24 * (i - 3 * kClips);
        const float x = grid ? -40.0f + 130 * (i % 3) : 0.0f;
        if (grid && i % 3 == 0) {
            label(-305, y - 6, 1.3f, text("%s: %s", kNames[i / 3 / kClipKinds], rows[i / 3 % kClipKinds]), kWhite, -1);
            const ClipSamples& c = own_[i / 3];
            label(-305, y + 7, 1.0f, c.empty() ? "original sound" : text("your voice, %.1f s", static_cast<double>(c.size()) / kVoiceRate), c.empty() ? kGrey : kGreen, -1);
        }
        if (on) box(x, y - 12, grid ? 120.0f : last ? 200.0f : 640.0f, 23, bar);
        if (!grid && !last) {
            label(-305, y, 1.4f, items[i].label, on ? dark : kWhite, -1, !on);
            label(190, y, 1.4f, on ? "< " + items[i].value + " >" : items[i].value, on ? dark : kYellow, 0, !on);
        } else {
            label(x, y, 1.5f, items[i].label, on ? dark : kWhite, 0, !on);
        }
    }
    label(0, 172, 1.1f, notice_.empty() ? items[chosen].help : notice_, notice_.empty() ? kWhite : kYellow);
    label(0, 193, 1.0f, "Your clips are kept in the folder \"voices\" beside the game.", kGrey);
    label(0, 212, 1.0f, "ARROWS: choose     ENTER: select     ESC: back", kGrey);
    if (recording()) recordingBox();
}
