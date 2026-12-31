// SPDX-License-Identifier: GPL-3.0-or-later
// The connection between two PCs. Each judges its own player against its own copy of the song and tells the
// other what happened; a shared clock lets both start the song at the same moment. UDP: every packet repeats
// what the other side has not confirmed yet, so a lost packet costs a few milliseconds, not a hold-up.
// The caller passes in the time (nanoseconds, any steady clock), so this can be tested without the game.
#pragma once
#include <cstdint>
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "clips.h"
#include "game.h"
#include "internet.h"
#include "secret.h"
#include "voice.h"

class Link {
public:
    static constexpr uint16_t kPort = 47810;

    struct Setup { Mode mode = Mode::Versus; bool easy = false; int missLimit = 0; bool rising = false; int hostSide = 0; bool punishing = false; bool sabotage = false; bool twin = false; bool operator==(const Setup&) const = default; };   // hostSide: 0 = the host plays on the left
    struct Round { uint32_t number = 0; uint64_t startAt = 0; Setup setup; int firstServer = 1; };  // startAt: this PC's clock
    struct PeerTick { double tick; uint64_t at; };

    // clock: when given, packets are received on a thread of their own and stamped with it the moment they come,
    // so drawing a picture does not hold up the timing. Without it, update() receives.
    // peers: addresses to try besides the whole local network.
    Link(bool host, Setup setup, uint32_t dataHash, std::vector<std::string> peers, uint64_t now, uint16_t port = kPort, uint16_t peerPort = kPort,
         std::function<uint64_t()> clock = {});
    ~Link();
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    // Over the internet. token: both must have the same (0 on a LAN). The servers tell us the address others see us at.
    void setToken(uint8_t token) { token_ = token; }
    void askServers(const std::vector<Place>& servers);
    std::optional<Place> outside() const { return servers_.empty() || !servers_[0].seen.port ? servers_.size() < 2 || !servers_[1].seen.port ? std::nullopt : std::optional(servers_[1].seen) : std::optional(servers_[0].seen); }
    bool strictRouter() const { return servers_.size() > 1 && servers_[0].seen.port && servers_[1].seen.port && !(servers_[0].seen == servers_[1].seen); }   // another port for everyone we talk to
    void addTarget(const Place& p) { targets_.push_back({p.ip, p.port}); }
    void onlyTargets() { targets_.clear(); }              // tests: do not look on the local network
    bool nearby() const { return connected_ && privateAddress(peer_.ip); }

    void update(uint64_t now);               // call very often
    bool host() const { return host_; }
    const Setup& setup() const { return setup_; }        // the host's choices; the guest has them once synced() is true
    int side() const { return host_ ? setup_.hostSide : 1 - setup_.hostSide; }   // our player
    bool connected() const { return connected_; }
    bool expecting(uint64_t now) const { return greeted_ && now - greeted_ < 2000000000; }  // host: someone has just knocked
    bool ended() const { return !error_.empty(); }
    const std::string& error() const { return error_; }
    bool synced() const { return samples_.size() >= 15; }

    // Host, between rounds: another mode or option. Whoever was ready has to say so again, knowing the new choice.
    void setSetup(const Setup& s);
    bool takeChanged() { return std::exchange(changed_, false); }   // guest: the host chose something else
    // Stops the current round for both without ending the connection.
    void leaveRound() { left_ = round_.number; }
    bool peerLeftRound() const { return round_.number && peerLeft_ == round_.number; }

    void setReady() { ready_ = round_.number + 1; }
    void notReady() { ready_ = 0; }
    bool ready() const { return ready_ == round_.number + 1; }
    bool peerReady() const { return peerReady_ == round_.number + 1 && peerRevision_ == revision_; }
    void startRound(uint64_t startAt, int firstServer);   // host only
    std::optional<Round> takeRound();
    uint64_t startAt() const { return toLocal(roundStartHost_); }  // of the current round, by the newest clock reading

    // Text for the other player, at any time while connected; arrives once and in order.
    static constexpr size_t kLongestText = 240;           // bytes
    void say(const std::string& text) { if (!text.empty() && text.size() <= kLongestText && said_.size() - heardByThem_ < 50) said_.push_back(text); }
    std::vector<std::string> takeTexts() { return std::exchange(texts_, {}); }
    bool allHeard() const { return heardByThem_ == said_.size(); }

    // Own voices: a block from packClips, sent piece by piece until the other side has all of it. Theirs stay in memory.
    // Another block, also an empty one, takes the place of the one before.
    void offerClips(std::vector<uint8_t> block);
    void holdClips(bool hold) { holdClips_ = hold; }      // not during a match
    const ClipSet* theirClips() const { return theirs_.clips(); }   // only once all of them are here
    bool clipsDelivered() const { return clipAcked_ >= clipPieces(clips_.size()); }

    // Voice goes in packets of its own, and a lost one is not sent again: it would come too late.
    void sendVoice(const VoiceFrame& f);
    std::vector<VoiceFrame> takeVoice() { return std::exchange(voice_, {}); }

    void send(const Outcome& o, uint64_t now);
    std::vector<Outcome> takeOutcomes() { return std::exchange(in_, {}); }
    void setTick(double tick) { tick_ = tick; }           // our song position, for checking that the songs agree
    std::optional<PeerTick> takePeerTick() { return std::exchange(peerTick_, std::nullopt); }

    double roundTripMs() const { return rtt_ / 1e6; }
    void pretendDelay(int ms) { ownDelay_ = ms; }         // each way; the larger setting of the two PCs counts
    int delayMs() const { return ownDelay_ > peerDelay_ ? ownDelay_ : peerDelay_; }
    double longestSilenceMs() const { return silence_ / 1e6; }   // since the round began
    int dropOneIn = 0;                                    // tests: lose every n-th packet

private:
    struct Address { uint32_t ip = 0; uint16_t port = 0; bool operator==(const Address&) const = default; };
    struct Held { uint64_t came; Address from; std::vector<uint8_t> data; };
    struct Sample { uint64_t at; double rtt, offset; };

    bool collect(uint64_t now);
    void receive(const Address& from, const std::vector<uint8_t>& data, uint64_t now);
    void transmit(const Address& to, const std::vector<uint8_t>& data);
    void transmitSealed(uint8_t type, const std::vector<uint8_t>& plain);
    std::vector<uint8_t> greeting(uint8_t type) const;
    void sendSession(uint64_t now);
    void findBroadcasts(uint16_t port);
    uint64_t toLocal(uint64_t hostTime) const { return host_ ? hostTime : static_cast<uint64_t>(static_cast<double>(static_cast<int64_t>(hostTime)) - offset_); }

    struct Server { Address at; uint8_t id[12]; Place seen; uint64_t asked = 0; };

    struct Guest { PublicKey key; Cipher cipher; };       // who has knocked

    KeyPair keys_;
    Cipher cipher_;
    std::deque<Guest> guests_;
    uint64_t sealed_ = 0;                                 // counts every packet, so that no two are sealed alike
    std::vector<std::string> said_, texts_;
    std::vector<VoiceFrame> voice_;
    std::vector<uint8_t> clips_;
    ClipReceiver theirs_;
    uint16_t clipAcked_ = 0, clipNext_ = 0;
    uint8_t clipSet_ = 0, theirClipSet_ = 0;              // counts the blocks offered, so that pieces of an old one are known
    uint64_t clipSent_ = 0;
    bool holdClips_ = false;
    uint32_t heardByThem_ = 0, heard_ = 0;

    bool host_;
    uint8_t token_ = 0;
    std::vector<Server> servers_;
    Setup setup_;
    uint32_t hash_;
    uintptr_t socket_ = ~uintptr_t(0);
    std::vector<Address> targets_;
    Address peer_;
    uint32_t session_ = 0;
    bool connected_ = false;
    std::string error_;
    uint64_t lastSent_ = 0, lastHeard_ = 0, silence_ = 0, greeted_ = 0;
    std::deque<Held> held_;
    std::mutex mutex_;                                    // guards held_
    std::function<uint64_t()> clock_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    unsigned dropCount_ = 0;

    uint64_t peerSent_ = 0, peerSentAt_ = 0;              // newest packet of theirs, and when it came
    std::deque<Sample> samples_;
    double rtt_ = 0, offset_ = 0;                         // offset: their clock minus ours
    int ownDelay_ = 0, peerDelay_ = 0, lastDelay_ = 0;
    uint64_t ignoreUntil_ = 0;

    Round round_;
    uint64_t roundStartHost_ = 0;
    bool newRound_ = false;
    uint32_t ready_ = 0, peerReady_ = 0, revision_ = 0, peerRevision_ = 0;   // revision: counts the host's choices
    uint32_t left_ = 0, peerLeft_ = 0;                    // the round given up
    bool changed_ = false;
    std::vector<Outcome> out_, in_;
    uint32_t confirmed_ = 0, received_ = 0;               // of ours by them; of theirs by us
    double tick_ = -1e9;
    std::optional<PeerTick> peerTick_;
};
