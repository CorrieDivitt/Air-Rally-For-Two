// SPDX-License-Identifier: GPL-3.0-or-later
// Finding each other over the internet without a service of our own: a code that holds the host's address, the question
// "which address do you see me at?" (STUN), and asking the home router to let the other player in (UPnP).
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct Place {
    uint32_t ip = 0;       // network byte order, as in in_addr
    uint16_t port = 0;
    bool operator==(const Place&) const = default;
};
bool privateAddress(uint32_t ip);   // of a home or provider's inner network: cannot be reached from outside

// Twelve letters and digits (no I, L, O or U). The address in it is stirred, not secret: whoever has the code and this
// program can work it out. The token keeps strangers who find the open port by chance out of the game.
struct Code { Place place; uint8_t token = 0; };                 // token: 0 to 127
std::string encodeCode(const Code& c);                           // XXXX-XXXX-XXXX
std::optional<Code> decodeCode(const std::string& typed);        // nothing: it was typed wrong
std::string tidyCode(const std::string& typed);                  // only the letters and digits that count, at most twelve

std::vector<uint8_t> stunRequest(const uint8_t id[12]);
std::optional<Place> stunAnswer(const std::vector<uint8_t>& data, const uint8_t id[12]);

std::optional<Place> parsePlace(const std::string& s);           // 1.2.3.4:567

// Looks up the servers and talks to the router on a thread of its own. The router's port is closed again at the end.
class Internet {
public:
    enum class Router { Busy, Open, Closed };
    struct Test { std::vector<Place> servers; std::optional<Place> router; bool noRouter = false; };   // instead of the real ones

    Internet(uint16_t port, bool openRouter, Test test);
    ~Internet();
    void stop();                       // does not wait
    bool done() const { return done_; }
    Router router() const { return router_; }
    std::vector<Place> servers();      // to ask for our address; empty until they are looked up
    Place outside();                   // the router's own address and the port it opened

private:
    struct Service { Place at; std::string path, type; uint32_t self = 0; };
    void run();
    std::optional<Service> findRouter();
    std::optional<std::string> call(const Service& s, const char* action, const std::string& arguments, int* status = nullptr);
    bool openPort(const Service& s);
    bool wait(int ms);                 // true: time to stop

    uint16_t port_;
    bool wanted_;
    Test test_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false, ours_ = false;
    std::atomic<bool> done_{false};
    std::atomic<Router> router_{Router::Busy};
    std::vector<Place> servers_;
    Place outside_;
    std::thread thread_;
};
