// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <vector>

namespace {
struct Chosen {   // the dialog answers from a thread of its own
    std::mutex lock;
    std::string path, error;
    bool open = false;
};
Chosen chosen;

void SDLCALL onChosen(void*, const char* const* files, int) {
    std::lock_guard<std::mutex> hold(chosen.lock);
    chosen.open = false;
    if (!files) chosen.error = "The window for choosing a file could not be opened. Drop the disc image onto this window instead.";
    else if (*files) chosen.path = *files;
}

std::vector<std::string> wrap(const std::string& s, size_t width) {
    std::vector<std::string> lines(1);
    size_t at = 0;
    while (at < s.size()) {
        const size_t end = std::min(s.find_first_of(" \n", at), s.size());
        const std::string word = s.substr(at, end - at);
        if (!lines.back().empty() && lines.back().size() + 1 + word.size() > width) lines.emplace_back();
        lines.back() += (lines.back().empty() ? "" : " ") + word;
        if (end < s.size() && s[end] == '\n') lines.emplace_back();
        at = end + 1;
    }
    return lines;
}

class Importer {
public:
    ~Importer() { stop(); }
    bool start(const std::string& folder, const std::string& disc) {
        error_.clear();
        step_ = 0;
        done_ = false;
        text_.clear();
        const std::string python = folder + "tools\\python\\python.exe", script = folder + "tools\\setup.py", out = folder + "import";
        const char* args[] = {python.c_str(), "-u", script.c_str(), disc.c_str(), out.c_str(), nullptr};
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
        SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
        SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);   // no console windows; but then there is no exit code
        process_ = SDL_CreateProcessWithProperties(p);
        SDL_DestroyProperties(p);
        if (!process_) error_ = "The import could not be started. Unzip the whole folder first, then start the game from inside it.";
        return process_ != nullptr;
    }
    // True when it has ended; error() is then empty if all went well.
    bool finished() {
        const bool ended = SDL_WaitProcess(process_, false, nullptr);   // asked first, so that its last lines are read below
        char b[512];
        SDL_IOStream* io = SDL_GetProcessOutput(process_);
        for (size_t n; io && (n = SDL_ReadIO(io, b, sizeof b)) > 0;) text_.append(b, n);
        for (size_t end; (end = text_.find('\n')) != std::string::npos; text_.erase(0, end + 1)) {
            std::string line = text_.substr(0, end);
            while (!line.empty() && line.back() == '\r') line.pop_back();
            std::printf("setup: %s\n", line.c_str());
            std::fflush(stdout);
            if (line.rfind("STEP ", 0) == 0) {
                step_ = std::atoi(line.c_str() + 5);
                const size_t space = line.find(' ', 5);
                if (space != std::string::npos) what_ = line.substr(space + 1);
            } else if (line == "Done.") {
                done_ = true;
            } else if (line.rfind("ERROR ", 0) == 0) {
                error_ += (error_.empty() ? "" : "\n") + line.substr(6);
            }
        }
        if (!ended) return false;
        SDL_DestroyProcess(process_);
        process_ = nullptr;
        if (!done_ && error_.empty()) error_ = "The import stopped without saying why. Details may be in setup-log.txt next to the game.";
        return true;
    }
    void stop() {
        if (!process_) return;
        SDL_KillProcess(process_, true);
        SDL_WaitProcess(process_, true, nullptr);
        SDL_DestroyProcess(process_);
        process_ = nullptr;
    }
    bool running() const { return process_ != nullptr; }
    const std::string& error() const { return error_; }
    const std::string& what() const { return what_; }
    int step() const { return step_; }
    void fail(const std::string& e) { error_ = e; }

private:
    SDL_Process* process_ = nullptr;
    std::string text_, error_, what_ = "Starting...";
    int step_ = 0;
    bool done_ = false;
};
}  // namespace

bool runSetup(SDL_Window* window, SDL_Renderer* r, const std::string& folder, const std::string& disc) {
    constexpr int kSteps = 6;   // as in packaging/setup.py
    constexpr float kW = 1248, kH = 684;
    static const SDL_DialogFileFilter filters[] = {{"Wii disc images", "iso;rvz;wbfs;wia;gcz;ciso;nfs;tgc;gcm"}, {"All files", "*"}};
    SDL_SetRenderLogicalPresentation(r, static_cast<int>(kW), static_cast<int>(kH), SDL_LOGICAL_PRESENTATION_LETTERBOX);
    Importer importer;
    if (!disc.empty()) importer.start(folder, disc);
    const auto line = [&](float y, float size, const std::string& s, SDL_Color c) {
        SDL_SetRenderScale(r, size, size);
        for (const float off : {0.7f, 0.0f}) {
            if (off > 0) SDL_SetRenderDrawColor(r, 0, 0, 0, 190);
            else SDL_SetRenderDrawColor(r, c.r, c.g, c.b, 255);
            SDL_RenderDebugText(r, (kW / size - 8.0f * s.size()) / 2 + off, y / size + off, s.c_str());
        }
        SDL_SetRenderScale(r, 1, 1);
    };
    const SDL_FRect button{374, 430, 500, 64};
    const auto ask = [&] {
        std::lock_guard<std::mutex> hold(chosen.lock);
        if (chosen.open || importer.running()) return;
        chosen.open = true;
        SDL_ShowOpenFileDialog(onChosen, nullptr, window, filters, 2, nullptr, false);
    };
    bool done = false, quit = false;
    Uint64 leaveAt = 0;
    while (!done && !quit) {
        if (leaveAt && SDL_GetTicks() > leaveAt) quit = true;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            SDL_ConvertEventToRenderCoordinates(r, &e);
            if (e.type == SDL_EVENT_QUIT) quit = true;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) quit = true;
                if (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_SPACE) ask();
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const SDL_FPoint p{e.button.x, e.button.y};
                if (SDL_PointInRectFloat(&p, &button)) ask();
            }
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
                std::lock_guard<std::mutex> hold(chosen.lock);
                chosen.path = e.drop.data;
            }
        }
        {
            std::lock_guard<std::mutex> hold(chosen.lock);
            if (!chosen.error.empty()) importer.fail(chosen.error);
            if (!chosen.path.empty() && !importer.running()) importer.start(folder, chosen.path);
            chosen.path.clear();
            chosen.error.clear();
        }
        if (importer.running() && importer.finished()) {
            done = importer.error().empty();
            if (!done && !disc.empty()) leaveAt = SDL_GetTicks() + 4000;   // a test: nobody is there to try again
        }

        SDL_SetRenderDrawColor(r, 34, 74, 96, 255);
        SDL_RenderClear(r);
        const SDL_Color white{255, 255, 255, 255}, yellow{255, 224, 70, 255}, grey{190, 200, 210, 255}, red{255, 150, 130, 255};
        line(70, 6, "AIR RALLY FOR TWO", yellow);
        if (importer.running()) {
            line(220, 2.5f, "Reading your disc...", white);
            line(290, 2, importer.what(), grey);
            const SDL_FRect back{324, 350, 600, 26}, bar{328, 354, 592.0f * std::clamp(importer.step(), 0, kSteps) / (kSteps + 1), 18};
            SDL_SetRenderDrawColor(r, 10, 26, 40, 255);
            SDL_RenderFillRect(r, &back);
            SDL_SetRenderDrawColor(r, 255, 224, 70, 255);
            SDL_RenderFillRect(r, &bar);
            line(440, 2, "This takes a minute or two and happens only once.", grey);
        } else {
            float y = 190;
            for (const char* s : {"The game needs your own disc image of", "Rhythm Heaven Fever (USA)."}) { line(y, 2.5f, s, white); y += 32; }
            y += 14;
            const bool failed = !importer.error().empty();
            for (const std::string& s : wrap(failed ? importer.error() : "The pictures, music and sounds are read from it once and stay on this PC. Your disc image is not changed.", 70)) {
                line(y, 2, s, failed ? red : grey);
                y += 24;
            }
            SDL_SetRenderDrawColor(r, 240, 210, 66, 255);
            SDL_RenderFillRect(r, &button);
            line(450, 3, "CHOOSE DISC IMAGE", white);
            line(530, 2, "Or drop the file onto this window. ISO, RVZ and WBFS all work.", grey);
        }
        line(640, 1.5f, "ESC: close", grey);
        SDL_RenderPresent(r);
        SDL_Delay(16);
    }
    importer.stop();
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    return done;
}
