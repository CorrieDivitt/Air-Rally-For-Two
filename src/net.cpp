// SPDX-License-Identifier: GPL-3.0-or-later
#include "net.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <type_traits>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace {
constexpr uint32_t kMagic = 0x50325241;   // "AR2P"
constexpr uint8_t kVersion = 22;
enum Type : uint8_t { Hello, Offer, Session, Bye, Voice, Clip, ClipAck };
constexpr uint64_t kGreetEvery = 250000000, kSendEvery = 20000000, kTimeout = 10000000000;
constexpr size_t kMostOutcomes = 16, kMostHeld = 4096;
constexpr uint64_t kClipEvery = 10000000;
constexpr int kClipWindow = 8, kClipBurst = 3;

struct Writer {
    std::vector<uint8_t> data;
    template <class T> void put(T v) {
        static_assert(std::is_arithmetic_v<T>);
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        data.insert(data.end(), p, p + sizeof v);
    }
};
struct Reader {
    const std::vector<uint8_t>& data;
    size_t at = 0;
    bool ok = true;
    template <class T> T get() {
        T v{};
        if (at + sizeof v > data.size()) { ok = false; return v; }
        std::memcpy(&v, data.data() + at, sizeof v);
        at += sizeof v;
        return v;
    }
};
sockaddr_in raw(uint32_t ip, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = htons(port);
    return a;
}
}  // namespace

Link::Link(bool host, Setup setup, uint32_t dataHash, std::vector<std::string> peers, uint64_t now, uint16_t port, uint16_t peerPort,
           std::function<uint64_t()> clock)
    : host_(host), setup_(setup), hash_(dataHash), lastHeard_(now), clock_(std::move(clock)) {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) { error_ = "WINDOWS NETWORKING DID NOT START"; return; }
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    socket_ = s;
    if (s == INVALID_SOCKET) { error_ = "NO NETWORK"; return; }
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
    const BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof yes);
    BOOL no = FALSE;
    DWORD got = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &no, sizeof no, nullptr, 0, &got, nullptr, nullptr);
    sockaddr_in a = raw(INADDR_ANY, port);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a)) { error_ = "THE GAME IS ALREADY USING THE NETWORK ON THIS PC"; return; }
    session_ = std::random_device{}() | 1;
    for (const std::string& p : peers) {
        in_addr ip{};
        if (inet_pton(AF_INET, p.c_str(), &ip) == 1) targets_.push_back({ip.s_addr, peerPort});
    }
    if (!host_) findBroadcasts(peerPort);
    if (clock_) {
        thread_ = std::thread([this] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            while (!stop_) {
                WSAPOLLFD p{socket_, POLLRDNORM, 0};
                if (WSAPoll(&p, 1, 20) > 0 && !collect(clock_())) Sleep(1);
            }
        });
    }
}

Link::~Link() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (socket_ != INVALID_SOCKET) {
        if (connected_) {
            for (int i = 0; i < 3; ++i) transmitSealed(Bye, {0});
        }
        closesocket(socket_);
    }
    WSACleanup();
}

// Every network this PC is on, not only the one Windows prefers.
void Link::findBroadcasts(uint16_t port) {
    targets_.push_back({INADDR_BROADCAST, port});
    ULONG size = 32768;
    std::vector<uint8_t> memory(size);
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    ULONG r = GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size);
    if (r == ERROR_BUFFER_OVERFLOW) {
        memory.resize(size);
        list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        r = GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size);
    }
    if (r != NO_ERROR) return;
    for (; list; list = list->Next) {
        if (list->OperStatus != IfOperStatusUp) continue;
        for (auto* u = list->FirstUnicastAddress; u; u = u->Next) {
            const uint32_t ip = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr;
            if (u->OnLinkPrefixLength < 8 || u->OnLinkPrefixLength > 30) continue;
            targets_.push_back({ip | htonl(0xffffffffu >> u->OnLinkPrefixLength), port});
        }
    }
}

void Link::transmit(const Address& to, const std::vector<uint8_t>& data) {
    if (dropOneIn && ++dropCount_ % dropOneIn == 0) return;
    const sockaddr_in a = raw(to.ip, to.port);
    sendto(socket_, reinterpret_cast<const char*>(data.data()), static_cast<int>(data.size()), 0, reinterpret_cast<const sockaddr*>(&a), sizeof a);
}

std::vector<uint8_t> Link::greeting(uint8_t type) const {
    Writer w;
    w.put(kMagic); w.put(kVersion); w.put(type); w.put(session_); w.put(hash_); w.put(token_);
    w.data.insert(w.data.end(), keys_.open().begin(), keys_.open().end());
    return w.data;
}

// To the other player: only the first line of it can be read on the way.
void Link::transmitSealed(uint8_t type, const std::vector<uint8_t>& plain) {
    Writer w;
    w.put(kMagic); w.put(kVersion); w.put(type); w.put(session_); w.put(++sealed_);
    const Bytes sealed = cipher_.seal(host_, sealed_, w.data, plain);
    w.data.insert(w.data.end(), sealed.begin(), sealed.end());
    transmit(peer_, w.data);
}

void Link::sendSession(uint64_t now) {
    lastSent_ = now;
    if (!host_ && !peerSent_) transmit(peer_, greeting(Hello));   // a host that knocked first does not have our key yet
    Writer w;
    w.put(now); w.put(peerSent_); w.put(peerSent_ ? now - peerSentAt_ : uint64_t(0));
    w.put(static_cast<uint16_t>(ownDelay_)); w.put(static_cast<uint16_t>(lastDelay_));
    w.put(tick_);
    w.put(ready_); w.put(revision_); w.put(left_); w.put(clipSet_);
    w.put(round_.number); w.put(roundStartHost_);
    w.put(static_cast<uint8_t>(setup_.mode)); w.put(static_cast<uint8_t>(setup_.easy)); w.put(static_cast<uint8_t>(round_.firstServer)); w.put(static_cast<uint8_t>(setup_.missLimit)); w.put(static_cast<uint8_t>(setup_.rising)); w.put(static_cast<uint8_t>(setup_.hostSide)); w.put(static_cast<uint8_t>(setup_.punishing)); w.put(static_cast<uint8_t>(setup_.sabotage)); w.put(static_cast<uint8_t>(setup_.twin));
    w.put(received_);
    const size_t n = std::min(kMostOutcomes, out_.size() - confirmed_);
    w.put(confirmed_); w.put(static_cast<uint8_t>(n));
    for (size_t i = 0; i < n; ++i) {
        const Outcome& o = out_[confirmed_ + i];
        w.put(static_cast<uint8_t>(o.button)); w.put(static_cast<uint8_t>(o.judge)); w.put(o.tick); w.put(o.due); w.put(static_cast<uint8_t>(o.balls));
    }
    w.put(heard_); w.put(heardByThem_);
    const std::string text = heardByThem_ < said_.size() ? said_[heardByThem_] : "";   // the oldest one they do not have yet
    w.put(static_cast<uint8_t>(text.size()));
    w.data.insert(w.data.end(), text.begin(), text.end());
    transmitSealed(Session, w.data);
}

void Link::sendVoice(const VoiceFrame& f) {
    if (!connected_ || ended()) return;
    Writer w;
    w.put(f.number); w.put(f.start); w.put(f.step);
    w.data.insert(w.data.end(), f.data.begin(), f.data.end());
    transmitSealed(Voice, w.data);
}

void Link::send(const Outcome& o, uint64_t now) {
    out_.push_back(o);
    if (connected_) sendSession(now);
}

void Link::offerClips(std::vector<uint8_t> block) {
    if (block.size() > kMostClipBlock || block == clips_) return;
    clips_ = std::move(block);
    ++clipSet_;
    clipAcked_ = clipNext_ = 0;
}

void Link::setSetup(const Setup& s) {
    if (!host_ || s == setup_) return;
    setup_ = s;
    ++revision_;
    ready_ = 0;
}

void Link::startRound(uint64_t startAt, int firstServer) {
    round_ = {round_.number + 1, startAt, setup_, firstServer};
    roundStartHost_ = startAt;
    newRound_ = true;
    silence_ = 0;
    out_.clear(); in_.clear();
    confirmed_ = received_ = 0;
    tick_ = -1e9;
}

std::optional<Link::Round> Link::takeRound() {
    if (!newRound_) return std::nullopt;
    newRound_ = false;
    round_.startAt = startAt();
    return round_;
}

void Link::askServers(const std::vector<Place>& servers) {
    std::random_device random;
    for (const Place& p : servers) {
        Server s{{p.ip, p.port}, {}, {}, 0};
        for (uint8_t& b : s.id) b = static_cast<uint8_t>(random());
        servers_.push_back(s);
    }
}

void Link::receive(const Address& from, const std::vector<uint8_t>& packet, uint64_t now) {
    for (Server& s : servers_)
        if (from == s.at) {
            if (const auto p = stunAnswer(packet, s.id)) s.seen = *p;
            return;
        }
    Reader h{packet};
    const uint32_t magic = h.get<uint32_t>();
    const uint8_t version = h.get<uint8_t>(), type = h.get<uint8_t>();
    const uint32_t session = h.get<uint32_t>();
    if (!h.ok || magic != kMagic) return;
    if (type == Hello || type == Offer) {
        if (connected_ || (type == Hello) != host_) return;
        if (version != kVersion) {
            if (!host_) error_ = "THE OTHER PC HAS A DIFFERENT VERSION OF THE GAME";
            else transmit(from, greeting(Offer));   // so that they find out
            return;
        }
        const uint32_t hash = h.get<uint32_t>();
        const uint8_t token = h.get<uint8_t>();
        const PublicKey key = h.get<PublicKey>();
        if (!h.ok || token != token_) return;
        if (host_) {
            greeted_ = now;
            if (std::none_of(guests_.begin(), guests_.end(), [&](const Guest& g) { return g.key == key; })) {
                Cipher c = keys_.agree(key, true, session_);
                if (!c) return;
                if (guests_.size() >= 8) guests_.pop_front();
                guests_.push_back({key, std::move(c)});
            }
        }
        if (host_) return transmit(from, greeting(Offer));   // the other side decides whether the song data agrees
        if (hash != hash_) { error_ = "THE TWO PCS HAVE DIFFERENT SONG DATA"; return; }
        cipher_ = keys_.agree(key, false, session);
        if (!cipher_) return;
        peer_ = from;
        session_ = session;
        connected_ = true;
        lastHeard_ = now;
        sendSession(now);
        return;
    }
    if (version != kVersion || session != session_) return;
    const uint64_t count = h.get<uint64_t>();
    if (!h.ok) return;
    const Bytes head(packet.begin(), packet.begin() + h.at);
    const auto open = [&](const Cipher& c) { return c.open(!host_, count, head, packet.data() + h.at, packet.size() - h.at); };
    std::optional<Bytes> plain;
    if (connected_) {
        plain = open(cipher_);
    } else if (host_ && type == Session) {
        for (Guest& g : guests_)
            if ((plain = open(g.cipher))) {
                cipher_ = std::move(g.cipher);
                guests_.clear();
                peer_ = from;
                connected_ = true;
                break;
            }
    }
    if (!plain) return;   // not from the one we have agreed on the key with
    Reader r{*plain};
    const bool moved = !(from == peer_);   // phone networks and some routers change the address in the middle
    if (moved && type != Session) return;
    if (type == Bye) { error_ = "THE OTHER PLAYER LEFT"; return; }
    if (type == Voice) {
        VoiceFrame f;
        f.number = r.get<uint32_t>(); f.start = r.get<int16_t>(); f.step = r.get<uint8_t>(); f.data = r.get<decltype(f.data)>();
        if (r.ok && voice_.size() < 50) voice_.push_back(f);
        return;
    }
    if (type == Clip) {
        if (plain->empty() || plain->front() != theirClipSet_) return;   // an old one, or one that is not announced yet
        theirs_.put(plain->data() + 1, plain->size() - 1);
        Writer w;
        w.put(theirClipSet_);
        w.put(theirs_.got());
        transmitSealed(ClipAck, w.data);   // also for a repeated piece: the last answer may have been lost
        return;
    }
    if (type == ClipAck) {
        const uint8_t set = r.get<uint8_t>();
        const uint16_t got = r.get<uint16_t>();
        if (r.ok && set == clipSet_ && got > clipAcked_ && got <= clipPieces(clips_.size())) {
            clipAcked_ = got;
            clipNext_ = std::max(clipNext_, got);
        }
        return;
    }
    if (type != Session) return;

    const uint64_t sent = r.get<uint64_t>(), echo = r.get<uint64_t>(), hold = r.get<uint64_t>();
    const int delay = r.get<uint16_t>(), delayInUse = r.get<uint16_t>();
    const double tick = r.get<double>();
    const uint32_t ready = r.get<uint32_t>(), revision = r.get<uint32_t>(), left = r.get<uint32_t>();
    const uint8_t clipSet = r.get<uint8_t>();
    Round round;
    round.number = r.get<uint32_t>();
    const uint64_t startHost = r.get<uint64_t>();
    const uint8_t mode = r.get<uint8_t>(), easy = r.get<uint8_t>(), server = r.get<uint8_t>(), limit = r.get<uint8_t>(), rising = r.get<uint8_t>(), hostSide = r.get<uint8_t>(), punishing = r.get<uint8_t>(), sabotage = r.get<uint8_t>(), twin = r.get<uint8_t>();
    const uint32_t confirmed = r.get<uint32_t>(), first = r.get<uint32_t>();
    const uint8_t n = r.get<uint8_t>();
    std::vector<Outcome> list;
    for (int i = 0; i < n && r.ok; ++i) {
        Outcome o;
        const uint8_t button = r.get<uint8_t>(), judge = r.get<uint8_t>();
        o.tick = r.get<double>();
        o.due = r.get<double>();
        o.balls = r.get<uint8_t>();
        if (button > 1 || o.balls > 15 || judge > static_cast<uint8_t>(Judge::Void) || !(std::abs(o.tick) < 1e8) || !(std::abs(o.due) < 1e8)) return;
        o.button = static_cast<Button>(button);
        o.judge = static_cast<Judge>(judge);
        list.push_back(o);
    }
    const uint32_t theyHeard = r.get<uint32_t>(), textNumber = r.get<uint32_t>();
    std::string text(r.get<uint8_t>(), ' ');
    for (char& c : text) c = r.get<char>();
    if (!r.ok || mode > static_cast<uint8_t>(Mode::Copycat) || server > 1 || hostSide > 1) return;
    if (moved) {
        if (sent <= peerSent_) return;
        peer_ = from;
    }
    if (!host_ && sent > peerSent_) {
        if (revision != revision_) {
            revision_ = revision;
            ready_ = 0;
            changed_ = true;
        }
        setup_ = {static_cast<Mode>(mode), easy != 0, limit, rising != 0, hostSide, punishing != 0, sabotage != 0, twin != 0};
    }
    for (Outcome& o : list) o.who = 1 - side();

    if (theyHeard <= said_.size()) heardByThem_ = std::max(heardByThem_, theyHeard);
    if (!text.empty() && text.size() <= kLongestText && textNumber == heard_) {
        ++heard_;
        texts_.push_back(text);
    }
    if (now > lastHeard_) silence_ = std::max(silence_, now - lastHeard_);
    lastHeard_ = now;
    peerDelay_ = std::min(delay, 1000);
    if (sent > peerSent_) {
        peerSent_ = sent;
        peerSentAt_ = now;
        peerReady_ = ready;
        peerRevision_ = revision;
        peerLeft_ = left;
        if (clipSet != theirClipSet_) { theirClipSet_ = clipSet; theirs_ = {}; }
    }
    if (delayInUse != lastDelay_) {   // only one side holds things up yet: the clock would be read wrong
        samples_.clear();
        ignoreUntil_ = now + 1000000000;
    }
    if (echo && now >= ignoreUntil_) {
        const double rtt = std::max(0.0, static_cast<double>(static_cast<int64_t>(now - echo - hold)));
        if (rtt < 5e9) {
            samples_.push_back({now, rtt, static_cast<double>(static_cast<int64_t>(sent - now)) + rtt / 2});
            while (now - samples_.front().at > 5000000000ull) samples_.pop_front();
            // The quickest exchange was held up least, so it tells the time best.
            const auto best = std::min_element(samples_.begin(), samples_.end(), [](auto& a, auto& b) { return a.rtt < b.rtt; });
            rtt_ = best->rtt;
            offset_ = best->offset;
        }
    }
    if (!host_ && round.number > round_.number) {
        round.setup = setup_;
        round.firstServer = server;
        round_ = round;
        roundStartHost_ = startHost;
        newRound_ = true;
        silence_ = 0;
        out_.clear(); in_.clear();
        confirmed_ = received_ = 0;
        tick_ = -1e9;
    }
    if (round.number != round_.number) return;
    if (confirmed <= out_.size()) confirmed_ = std::max(confirmed_, confirmed);
    for (size_t i = 0; i < list.size(); ++i) {
        if (first + i != received_) continue;   // seen before
        ++received_;
        in_.push_back(list[i]);
    }
    if (tick > -1e8 && tick < 1e8 && synced()) peerTick_ = PeerTick{tick, static_cast<uint64_t>(static_cast<double>(static_cast<int64_t>(sent)) - offset_)};
}

// Takes one packet from the system; false when there is none.
bool Link::collect(uint64_t now) {
    std::vector<uint8_t> data(1500);
    sockaddr_in a{};
    int size = sizeof a;
    const int n = recvfrom(socket_, reinterpret_cast<char*>(data.data()), static_cast<int>(data.size()), 0, reinterpret_cast<sockaddr*>(&a), &size);
    if (n < 0) return WSAGetLastError() == WSAEMSGSIZE;   // an oversized packet is not ours: skip it
    data.resize(n);
    std::lock_guard<std::mutex> lock(mutex_);
    if (held_.size() < kMostHeld) held_.push_back({now, {a.sin_addr.s_addr, ntohs(a.sin_port)}, std::move(data)});
    return true;
}

void Link::update(uint64_t now) {
    if (ended()) return;
    if (delayMs() != lastDelay_) {   // both PCs must have changed over before the clock is read again
        lastDelay_ = delayMs();
        samples_.clear();
        ignoreUntil_ = now + 1000000000;
    }
    if (!thread_.joinable())
        while (collect(now)) {}
    for (int i = 0; i < 256 && !ended(); ++i) {
        Held h;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const uint64_t delay = static_cast<uint64_t>(delayMs()) * 1000000;
            if (held_.empty() || held_.front().came + delay > now) break;
            h = std::move(held_.front());
            held_.pop_front();
            h.came += delay;
        }
        receive(h.from, h.data, h.came);
    }
    if (ended()) return;
    if (!connected_) {
        for (Server& s : servers_)   // again now and then: that also keeps the way through our router open
            if (!s.asked || now - s.asked > (s.seen.port ? 10000000000ull : 500000000ull)) {
                s.asked = now;
                transmit(s.at, stunRequest(s.id));
            }
        if (now - lastSent_ >= kGreetEvery) {
            lastSent_ = now;
            for (const Address& t : targets_) transmit(t, greeting(host_ ? Offer : Hello));
        }
        return;
    }
    if (now - lastHeard_ > kTimeout) { error_ = "THE CONNECTION WAS LOST"; return; }
    if (now - lastSent_ >= kSendEvery) sendSession(now);
    const uint16_t pieces = clipPieces(clips_.size());
    if (!holdClips_ && clipAcked_ < pieces && now - clipSent_ >= kClipEvery) {   // a few ahead of the answers, then again from the last
        clipSent_ = now;
        for (int i = 0; i < kClipBurst; ++i) {   // a few at once: a slow picture must not make this slow
            std::vector<uint8_t> piece = clipPiece(clips_, clipNext_);
            piece.insert(piece.begin(), clipSet_);
            transmitSealed(Clip, piece);
            if (++clipNext_ >= std::min<int>(pieces, clipAcked_ + kClipWindow)) clipNext_ = clipAcked_;
        }
    }
}
