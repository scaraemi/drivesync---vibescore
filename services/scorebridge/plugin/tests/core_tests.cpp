// Unit tests of the MIDI reader and the player: ctest, or run sb_tests
#include "../source/player.h"
#include "../source/sequence.h"
#include "../source/shared.h"
#include "../source/sync.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace scorebridge;

static int failures = 0;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);             \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static void vlq(std::string& s, uint32_t v)
{
    char buf[5];
    int n = 0;
    buf[n++] = char(v & 0x7F);
    while (v >>= 7) {
        buf[n++] = char(0x80 | (v & 0x7F));
    }
    while (n--) {
        s += buf[n];
    }
}

static void be(std::string& s, uint32_t v, int n)
{
    for (int i = n - 1; i >= 0; --i) {
        s += char((v >> (8 * i)) & 0xFF);
    }
}

struct Ev {
    uint32_t delta;
    std::string bytes;
};

static std::string track(const std::vector<Ev>& evs)
{
    std::string t;
    for (const auto& e : evs) {
        vlq(t, e.delta);
        t += e.bytes;
    }
    vlq(t, 0);
    t += char(0xFF);
    t += char(0x2F);
    t += char(0x00);
    std::string out = "MTrk";
    be(out, uint32_t(t.size()), 4);
    return out + t;
}

static std::string smf(const std::vector<std::string>& tracks)
{
    std::string s = "MThd";
    be(s, 6, 4);
    be(s, 1, 2);
    be(s, uint32_t(tracks.size()), 2);
    be(s, 480, 2);
    for (const auto& t : tracks) {
        s += t;
    }
    return s;
}

static std::string b(std::initializer_list<int> v)
{
    std::string s;
    for (int x : v) {
        s += char(x);
    }
    return s;
}

struct Rec : Sink {
    struct M {
        int offset, ch, st, d1, d2;
    };
    std::vector<M> got;
    void midi(int offset, uint8_t channel, uint8_t status, uint8_t d1, uint8_t d2) override
    {
        got.push_back({ offset, channel, status, d1, d2 });
    }
    int count(int st) const
    {
        int n = 0;
        for (const auto& m : got) {
            n += m.st == st;
        }
        return n;
    }
};

int main()
{
    // Tempo 60 BPM; port 1 (channels 16..31): program 40, a note at beat 1 lasting 2 beats, another at beat 4
    const std::string conductor = track({ { 0, b({ 0xFF, 0x51, 0x03, 0x0F, 0x42, 0x40 }) },
                                          { 0, b({ 0xFF, 0x58, 0x04, 3, 2, 24, 8 }) },          // 3/4
                                          { 1440, b({ 0xFF, 0x58, 0x04, 6, 3, 24, 8 }) },       // 6/8 after a bar
                                          { 0, b({ 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20 }) } }); // 120 BPM
    const std::string part = track({
        { 0, b({ 0xFF, 0x21, 0x01, 0x01 }) },
        { 0, b({ 0xC2, 40 }) },
        { 0, b({ 0xB2, 7, 100 }) },
        { 480, b({ 0x92, 60, 90 }) },
        { 960, b({ 0x92, 60, 0 }) },   // note off as velocity 0
        { 480, b({ 0x92, 64, 80 }) },
        { 240, b({ 0x82, 64, 0 }) },
    });
    const std::string file = smf({ conductor, part });
    std::string error;
    auto seq = parseSmf(reinterpret_cast<const uint8_t*>(file.data()), file.size(), &error);
    CHECK(seq);
    if (!seq) {
        std::printf("parse: %s\n", error.c_str());
        return 1;
    }
    CHECK(seq->division == 480);
    CHECK(seq->channels == 32);
    CHECK(seq->events.size() == 6);
    CHECK(seq->events[2].status == 0x90 && seq->events[2].channel == 18 && seq->events[2].offTick == 1440);
    CHECK(std::abs(seq->tickToSeconds(960) - 2.0) < 1e-9);   // 60 BPM
    CHECK(std::abs(seq->secondsToTick(1.5) - 720) < 1e-9);
    CHECK(seq->timeSigs.size() == 2 && seq->timeSigs[0].numerator == 3 && seq->timeSigs[0].denominator == 4
          && seq->timeSigs[1].tick == 1440 && seq->timeSigs[1].numerator == 6 && seq->timeSigs[1].denominator == 8);
    CHECK(seq->tempos.size() == 2 && std::abs(seq->tickToSeconds(1440 + 480) - 3.5) < 1e-9);   // 3 s, then 120 BPM

    // The text the DAW scripts read
    const std::string text = syncText(*seq, 42, "Violino", midiHash(file));
    CHECK(text.find("id 42\n") != std::string::npos);
    CHECK(text.find("name Violino\n") != std::string::npos);
    CHECK(text.find("tempo 0.000000 60.000\n") != std::string::npos);
    CHECK(text.find("tempo 3.000000 120.000\n") != std::string::npos);
    CHECK(text.find("timesig 3.000000 6 8\n") != std::string::npos);
    CHECK(text.find("note 1.000000 2.000000 2 60 90\n") != std::string::npos);   // port 1 channel 2 -> 2
    CHECK(text.find("program 0.000000 2 40\n") != std::string::npos);
    CHECK(midiHash(file) != midiHash(file + "x"));

    // Playing from the start, 100 ticks per sample block of 10 samples = 1000 ticks per block
    Player p;
    p.setSequence(seq);
    Rec r;
    p.process(true, 0, 100, 10, r);   // 0..1000: program, volume, note on at 480 (offset 4)
    CHECK(r.count(0xC0) == 1 && r.count(0xB0) == 1 && r.count(0x90) == 1);
    CHECK(r.got.back().offset == 4);
    r.got.clear();
    p.process(true, 1000, 100, 10, r);   // 1000..2000: note off at 1440, note on 64 at 1920
    CHECK(r.count(0x80) == 1 && r.count(0x90) == 1);
    r.got.clear();

    // Stop: the note that sounds is ended
    p.process(false, 2000, 100, 10, r);
    CHECK(r.count(0x80) == 1);
    r.got.clear();

    // Start in the middle of the first note: program and volume restored, the note starts again
    p.process(true, 1000, 100, 10, r);
    bool program = false, volume = false, chased = false;
    for (const auto& m : r.got) {
        program = program || (m.st == 0xC0 && m.d1 == 40 && m.ch == 18 && m.offset == 0);
        volume = volume || (m.st == 0xB0 && m.d1 == 7 && m.d2 == 100);
        chased = chased || (m.st == 0x90 && m.d1 == 60 && m.offset == 0);
    }
    CHECK(program && volume && chased);
    r.got.clear();

    // A jump back (loop) while a note sounds: it stops, the state is restored at the new place
    p.process(false, 0, 100, 10, r);
    p.process(true, 500, 10, 10, r);   // 500..600: note 60 sounds (chased)
    r.got.clear();
    p.process(true, 0, 10, 10, r);
    CHECK(r.count(0x80) == 1 && r.got.front().st == 0x80 && r.got.front().d1 == 60);
    r.got.clear();

    // A new sequence while playing: same, at the same place
    p.process(true, 500, 10, 10, r);
    r.got.clear();
    p.setSequence(seq);
    p.process(true, 600, 10, 10, r);
    CHECK(r.count(0x80) == 1 && r.count(0x90) == 1);   // ended and started again
    r.got.clear();

    // The handover gives the newest and keeps the old for the other thread to free
    Handover<const Sequence> h;
    std::shared_ptr<const Sequence> cur;
    h.publish(seq);
    CHECK(h.take(cur) && cur == seq);
    CHECK(!h.take(cur));
    h.publish(nullptr);
    CHECK(h.take(cur) && !cur);
    h.collect();

    // Not MIDI
    const std::string junk = "hello world, not a midi file";
    CHECK(!parseSmf(reinterpret_cast<const uint8_t*>(junk.data()), junk.size(), &error));

    std::printf(failures ? "%d failures\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
