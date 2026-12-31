// SPDX-License-Identifier: GPL-3.0-or-later
// Two copies of the match, joined by real sockets on this PC, with clocks that disagree, lost packets and
// added delay. Time is simulated, so a whole song takes a moment.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <memory>
#include <random>

#include "../src/net.h"
#include <winsock2.h>
#include "song.h"

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

struct Side {
    std::unique_ptr<Link> link;
    std::unique_ptr<Match> match;
    std::unique_ptr<Cpu> cpu;
    double tried = -1;
    int tries = 0;
    uint64_t clock = 0, start = 0;   // this PC's clock is so far ahead
    int me = 0, refused = 0;
    double latest = 0;               // ticks
};

static bool same(const Tally& a, const Tally& b) {
    return a.perfect == b.perfect && a.good == b.good && a.nearly == b.nearly && a.missed == b.missed && a.voided == b.voided;
}

static void song(const Song& s, Mode mode, int delay, int drop, uint16_t port, int hostLateMs = 0, int hostSide = 0) {
    const uint64_t kMs = 1000000;
    uint64_t t = 50 * kMs;
    Side side[2];
    side[1].clock = 7777777777777ull;
    for (int i = 0; i < 2; ++i) {
        side[i].me = i ^ hostSide;
        side[i].link = std::make_unique<Link>(i == 0, i ? Link::Setup{} : Link::Setup{mode, true, 7, true, hostSide, true}, 42, std::vector<std::string>{"127.0.0.1"}, t + side[i].clock,
                                              static_cast<uint16_t>(port + i), static_cast<uint16_t>(port + 1 - i));
        side[i].link->dropOneIn = drop;
    }
    side[1].link->pretendDelay(delay);   // set on one PC, used by both
    bool started = false;
    const uint64_t limit = t + 400000 * kMs;
    for (; t < limit; t += kMs) {
        bool finished = true;
        for (Side& p : side) {
            const uint64_t now = t + p.clock;
            if (p.link->host() && hostLateMs-- > 0) { finished = false; continue; }   // not there yet
            p.link->update(now);
            if (p.link->synced()) p.link->setReady();
            if (!started && p.link->host() && p.link->ready() && p.link->peerReady()) { started = true; p.link->startRound(now + 1000 * kMs, 1); }
            if (auto r = p.link->takeRound()) {
                CHECK(p.link->side() == p.me);
                CHECK(r->setup.mode == mode && r->setup.easy && r->setup.missLimit == 7 && r->setup.rising && r->setup.punishing);
                p.start = r->startAt;
                p.match = std::make_unique<Match>(s, mode, r->firstServer);
                p.match->setRemote(1 - p.me);
                p.match->setPunishing(true);
                p.cpu = std::make_unique<Cpu>(p.me, 5u + p.me + delay, 0.12, 0.0);
            }
            if (!p.match) { finished = false; continue; }
            const double tick = -400 + static_cast<double>(static_cast<int64_t>(now - p.start)) / 1e9 / s.secondsPerTick;
            for (const Outcome& o : p.link->takeOutcomes()) {
                p.latest = std::max(p.latest, tick - o.tick);
                if (!p.match->apply(o)) ++p.refused;
            }
            if (p.match->expected(p.me) && p.match->due(p.me) != p.tried && tick >= p.match->due(p.me) - 20 && !p.match->serving(p.me)) {
                p.tried = p.match->due(p.me);
                if (++p.tries % 9 == 0) p.match->press(p.me, Button::A, tick);   // now and then too early
            }
            p.cpu->update(*p.match, tick);
            p.match->update(tick);
            for (const Outcome& o : p.match->takeOutcomes()) p.link->send(o, now);
            p.match->takeSounds();
            p.match->takeEvents();
            finished = finished && p.match->finished();
        }
        if (finished) break;
    }
    CHECK(side[0].match && side[1].match);
    if (!side[0].match || !side[1].match) return;
    const double apart = std::abs(static_cast<double>(static_cast<int64_t>(side[1].start - side[1].clock - side[0].start))) / 1e6;
    CHECK(side[0].match->finished() && side[1].match->finished());
    CHECK(side[0].refused == 0 && side[1].refused == 0);
    CHECK(side[0].match->bestRally() == side[1].match->bestRally() && side[0].match->totalHits() == side[1].match->totalHits());
    CHECK(same(side[0].match->tally(0), side[1].match->tally(0)) && same(side[0].match->tally(1), side[1].match->tally(1)));
    CHECK(side[0].match->tally(0).perfect > 10 && side[0].match->tally(1).perfect > 10);
    CHECK(apart < 2);
    std::printf("%s, %3d ms each way, 1 in %d lost: songs %.2f ms apart, latest news %.0f ms, misses %d-%d\n",
                mode == Mode::Versus ? "versus" : "co-op ", delay, drop, apart,
                std::max(side[0].latest, side[1].latest) * s.secondsPerTick * 1000, side[0].match->misses(0), side[0].match->misses(1));
    side[1].link.reset();
    for (int i = 0; i < 200 && !side[0].link->ended(); ++i) side[0].link->update((t += kMs));
    CHECK(side[0].link->ended() || drop || delay);   // told that the other one left
}

int main() {
    const Song s = madeUp();
    uint16_t port = 47900;
    for (Mode mode : {Mode::Versus, Mode::CoopTraining, Mode::CoopEasy})
        for (int delay : {0, 40, 100})
            for (int drop : {0, 4}) song(s, mode, delay, drop, port += 2);
    for (int late : {300, 1200, 2500}) song(s, Mode::Versus, 50, 0, port += 2, late);   // the one with the delay setting was there first
    for (Mode mode : {Mode::Versus, Mode::CoopEasy}) song(s, mode, 40, 4, port += 2, 0, 1);   // the host plays on the right
    {   // codes
        unsigned x = 12345;
        const auto random = [&] { return x = x * 1664525u + 1013904223u, x >> 8; };
        int wrong = 0;
        for (int i = 0; i < 20000; ++i) {
            const uint32_t ip = (1 + random() % 223) | (random() % 0x1000000) << 8;   // network order: the first number comes first
            const Code c{{ip, static_cast<uint16_t>(1 + random() % 65535)}, static_cast<uint8_t>(random() % 128)};
            std::string s = encodeCode(c);
            const auto back = decodeCode(s);
            CHECK(s.size() == 14 && back && back->place == c.place && back->token == c.token);
            const size_t at = random() % 14;
            if (s[at] == '-') continue;
            s[at] = s[at] == 'K' ? 'M' : 'K';
            wrong += decodeCode(s).has_value() && s != encodeCode(c);
        }
        CHECK(wrong < 1000);   // a wrong letter is noticed 31 times out of 32
        CHECK(tidyCode(" k7m4-q2ol/iu. ") == "K7M4Q2011V" && !decodeCode("") && !decodeCode("K7M4"));
        CHECK(privateAddress(parsePlace("192.168.2.25:1")->ip) && privateAddress(parsePlace("100.72.0.1:1")->ip) && !privateAddress(parsePlace("8.8.8.8:1")->ip) && !parsePlace("1.2.3:4"));
        const uint8_t id[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        std::vector<uint8_t> a{1, 1, 0, 12, 0x21, 0x12, 0xA4, 0x42};
        a.insert(a.end(), id, id + 12);
        for (int b : {0, 0x20, 0, 8, 0, 1, 0x21 ^ 0x12, 0x12 ^ 0x34, 0x21 ^ 9, 0x12 ^ 8, 0xA4 ^ 7, 0x42 ^ 6}) a.push_back(static_cast<uint8_t>(b));
        CHECK(stunAnswer(a, id) == parsePlace("9.8.7.6:4660"));
        for (size_t n = 0; n < a.size(); ++n) CHECK(!stunAnswer({a.begin(), a.begin() + n}, id));
        a[9] = 0;
        CHECK(!stunAnswer(a, id));   // the answer to another question
    }
    for (int token : {0, 5}) {   // a guest without the right token stays outside
        Link a(true, {}, 1, {}, 0, 47984, 47985), b(false, {}, 1, {"127.0.0.1"}, 0, 47985, 47984);
        a.setToken(5);
        b.setToken(static_cast<uint8_t>(token));
        for (uint64_t t = 0; t < 1000000000; t += 1000000) { a.update(t); b.update(t); }
        CHECK(a.connected() == (token == 5) && b.connected() == (token == 5));
    }
    for (int seed = 1; seed <= 12; ++seed) {   // the pretend delay changed over and over, also right before and in a round
        std::mt19937 random(seed);
        Link a(true, {}, 1, {}, 0, 47986, 47987), b(false, {}, 1, {"127.0.0.1"}, 0, 47987, 47986);
        const uint64_t ahead = 5000000000000ull;
        int rounds = 0;
        double worst = 0;
        uint64_t startA = 0;
        for (uint64_t t = 1; t < 30000000000ull; t += 2000000) {
            if (random() % 400 == 0) (random() % 2 ? a : b).pretendDelay(10 * static_cast<int>(random() % 12));
            a.update(t);
            b.update(t + ahead);
            if (a.synced()) a.setReady();
            if (b.synced()) b.setReady();
            if (a.synced() && a.ready() && a.peerReady() && random() % 500 == 0) a.startRound(t + 1000000000, 0);
            if (auto r = a.takeRound()) { startA = r->startAt; ++rounds; }
            if (auto r = b.takeRound()) worst = std::max(worst, std::abs(static_cast<double>(static_cast<int64_t>(r->startAt - ahead - startA))) / 1e6);
        }
        CHECK(a.connected() && b.connected() && !a.ended() && !b.ended());
        CHECK(rounds > 1);
        if (worst > 130) std::printf("seed %d: rounds %d, starts apart by %.1f ms\n", seed, rounds, worst);
        CHECK(worst < 130);
    }
    {   // the host chooses another match while both are there; a round is given up
        Link a(true, {}, 1, {}, 0, 47988, 47989), b(false, {}, 1, {"127.0.0.1"}, 0, 47989, 47988);
        uint64_t t = 1;
        const auto run = [&](int ms) { for (int i = 0; i < ms; ++i, t += 1000000) { a.update(t); b.update(t); } };
        run(2000);
        CHECK(a.synced() && b.synced());
        b.setReady();
        run(50);
        CHECK(a.peerReady());
        const Link::Setup other{Mode::CoopMemory, true, 0, true, 1, true};
        a.setSetup(other);
        CHECK(!a.peerReady());          // not for this match
        a.setReady();
        run(50);
        CHECK(b.setup() == other && b.side() == 0 && a.side() == 1 && !b.ready() && !a.peerReady() && b.peerReady() && b.takeChanged() && !b.takeChanged());
        a.setSetup(other);              // the same again changes nothing
        CHECK(a.ready());
        b.setReady();
        run(50);
        CHECK(a.ready() && a.peerReady());
        a.startRound(t + 1000000000, 0);
        run(50);
        CHECK(a.takeRound().has_value());
        const auto r = b.takeRound();
        CHECK(r && r->setup == other && !b.peerLeftRound() && !a.ready() && !b.ready());
        b.leaveRound();
        run(50);
        CHECK(a.peerLeftRound() && a.connected() && !a.ended() && !b.ended());
        a.setReady(); b.setReady();
        run(50);
        a.startRound(t + 1000000000, 0);
        run(50);
        CHECK(b.takeRound().has_value() && !a.peerLeftRound() && !b.peerLeftRound());
    }
    {   // voice: squeezed, lost, late and out of order
        VoiceEncoder e;
        const auto tone = [](int i) { return static_cast<int16_t>(8000 * std::sin(i * 6.283185307 * 300 / kVoiceRate) + 3000 * std::sin(i * 6.283185307 * 1100 / kVoiceRate)); };
        std::vector<VoiceFrame> f;
        double off = 0, all = 0;
        for (int n = 0; n < 200; ++n) {
            VoiceSamples in;
            for (int i = 0; i < kVoiceSamples; ++i) in[i] = tone(n * kVoiceSamples + i);
            f.push_back(e.encode(in));
            const VoiceSamples out = decodeVoice(f.back());
            if (n) for (int i = 0; i < kVoiceSamples; ++i) { off += std::pow(out[i] - in[i], 2); all += std::pow(in[i], 2); }
        }
        CHECK(f[1].number == f[0].number + 1 && 10 * std::log10(all / off) > 20);   // dB above the noise it adds
        VoiceBuffer b;
        VoiceSamples out;
        CHECK(!b.pull(out));
        b.put(f[0]);
        CHECK(!b.pull(out));                    // waits for more
        b.put(f[2]); b.put(f[1]);
        for (int n = 0; n < 3; ++n) CHECK(b.pull(out) && out == decodeVoice(f[n]));
        CHECK(b.pull(out));                     // late: fades instead of clicking
        b.put(f[3]);
        CHECK(b.pull(out) && out == decodeVoice(f[3]));
        b.put(f[5]); b.put(f[6]);
        CHECK(b.pull(out) && b.hidden() == 0 + 1);   // number 4 was lost
        CHECK(b.pull(out) && out == decodeVoice(f[5]));
        b.put(f[4]);                            // too late now
        CHECK(b.pull(out) && out == decodeVoice(f[6]));
        int silent = 0;
        for (int n = 0; n < 10; ++n) silent += !b.pull(out);
        CHECK(silent == 7);
        for (int n = 20; n < 40; ++n) b.put(f[n]);   // a pile: the delay must not stay
        int left = 0;
        while (b.pull(out) && left < 50) ++left;
        CHECK(left < 13);
        VoiceGate g;
        VoiceSamples quiet, loud;
        for (int i = 0; i < kVoiceSamples; ++i) { quiet[i] = static_cast<int16_t>(500 + (i * 7919 % 61) - 30); loud[i] = tone(i); }
        int passed = 0;
        for (int n = 0; n < 200; ++n) passed += g.speaking(quiet);
        CHECK(passed == 0 && g.speaking(loud));
        for (int n = 0; n < 19; ++n) CHECK(g.speaking(quiet));
        CHECK(!g.speaking(quiet));
        Link a(true, {}, 1, {}, 0, 47994, 47995), c(false, {}, 1, {"127.0.0.1"}, 0, 47995, 47994);
        uint64_t t = 1;
        for (; t < 1000000000; t += 1000000) { a.update(t); c.update(t); }
        a.sendVoice(f[0]); a.sendVoice(f[1]);
        for (int i = 0; i < 30; ++i, t += 1000000) { a.update(t); c.update(t); }
        const auto got = c.takeVoice();
        CHECK(got.size() == 2 && got[1].number == f[1].number && got[1].start == f[1].start && got[1].step == f[1].step && got[1].data == f[1].data && a.takeVoice().empty());
    }
    {   // sealing
        KeyPair a, b, c;
        const Cipher ab = a.agree(b.open(), true, 9), ba = b.agree(a.open(), false, 9), cb = c.agree(b.open(), true, 9), other = b.agree(a.open(), false, 10);
        CHECK(ab && ba && a.open() != b.open());
        const Bytes head{1, 2, 3}, plain{'h', 'e', 'l', 'l', 'o'};
        Bytes sealed = ab.seal(1, 7, head, plain);
        CHECK(sealed.size() == 21 && std::search(sealed.begin(), sealed.end(), plain.begin(), plain.end()) == sealed.end());
        CHECK(ba.open(1, 7, head, sealed.data(), sealed.size()) == plain);
        CHECK(!ba.open(0, 7, head, sealed.data(), sealed.size()) && !ba.open(1, 8, head, sealed.data(), sealed.size()) && !ba.open(1, 7, {1, 2, 4}, sealed.data(), sealed.size()));
        CHECK(!cb.open(1, 7, head, sealed.data(), sealed.size()) && !other.open(1, 7, head, sealed.data(), sealed.size()));
        for (size_t i = 0; i < sealed.size(); ++i) { Bytes x = sealed; x[i] ^= 1; CHECK(!ba.open(1, 7, head, x.data(), x.size())); CHECK(!ba.open(1, 7, head, sealed.data(), i)); }
        CHECK(ab.seal(1, 7, head, {}).empty() && !ba.open(1, 7, head, Bytes(16, 0).data(), 16));
        PublicKey bad{};
        CHECK(!a.agree(bad, true, 9) && !a.agree(a.open(), true, 9));
        bad.fill(7);                    // not a point of the curve
        CHECK(!a.agree(bad, true, 9));
    }
    {   // the host's greeting comes first, as with two codes: the guest's own never went to the host by itself
        Link a(true, {}, 1, {"127.0.0.1"}, 0, 47992, 47993), b(false, {}, 1, {}, 0, 47993, 47999);
        b.onlyTargets();
        for (uint64_t t = 1; t < 1500000000; t += 1000000) { a.update(t); b.update(t); }
        CHECK(a.synced() && b.synced());
    }
    {   // texts, with every third packet lost, before, in and after a round
        Link a(true, {}, 1, {}, 0, 47990, 47991), b(false, {}, 1, {"127.0.0.1"}, 0, 47991, 47990);
        a.dropOneIn = b.dropOneIn = 3;
        uint64_t t = 1;
        std::vector<std::string> atA, atB, sentA, sentB;
        for (int i = 0; i < 6000; ++i, t += 1000000) {
            a.update(t); b.update(t);
            if (i == 3000) a.startRound(t + 1000000000, 0);
            if (i > 1500 && i % 200 == 0) { sentA.push_back("a" + std::to_string(i)); a.say(sentA.back()); }
            if (i > 1500 && i % 500 == 0) { sentB.push_back(std::string(240, 'b')); b.say(sentB.back()); b.say(std::string(241, 'x')); b.say(""); }
            for (auto& s : a.takeTexts()) atA.push_back(s);
            for (auto& s : b.takeTexts()) atB.push_back(s);
        }
        for (int i = 0; i < 1000; ++i, t += 1000000) { a.update(t); b.update(t); }
        for (auto& s : a.takeTexts()) atA.push_back(s);
        for (auto& s : b.takeTexts()) atB.push_back(s);
        CHECK(sentA.size() > 20 && atB == sentA && atA == sentB && a.allHeard() && b.allHeard() && !a.ended() && !b.ended());
        // A stranger who sends a farewell or rubbish in their name changes nothing.
        const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(47990);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        for (int type = 0; type < 4; ++type) {
            std::vector<char> x(60, 0);
            std::memcpy(x.data(), "AR2P\x0a", 5);
            x[5] = static_cast<char>(type);
            sendto(s, x.data(), static_cast<int>(x.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
        }
        closesocket(s);
        for (int i = 0; i < 200; ++i, t += 1000000) { a.update(t); b.update(t); }
        CHECK(a.connected() && !a.ended() && a.takeTexts().empty());
    }
    {   // different discs must not be paired; rubbish must not be believed
        Link a(true, {}, 1, {}, 0, 47980, 47981), b(false, {}, 2, {"127.0.0.1"}, 0, 47981, 47980);
        for (uint64_t t = 0; t < 1000000000 && !b.ended(); t += 1000000) { a.update(t); b.update(t); }
        CHECK(b.ended() && !a.connected());
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
