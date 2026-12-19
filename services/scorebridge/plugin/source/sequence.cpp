#include "sequence.h"

#include <algorithm>
#include <map>

namespace scorebridge {
namespace {
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;

    size_t left() const { return size_t(end - p); }
    uint8_t u8()
    {
        if (p >= end) {
            ok = false;
            return 0;
        }
        return *p++;
    }

    uint32_t be(int n)
    {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            v = v << 8 | u8();
        }
        return v;
    }

    uint32_t vlq()
    {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const uint8_t b = u8();
            v = v << 7 | (b & 0x7F);
            if (!(b & 0x80)) {
                return v;
            }
        }
        ok = false;
        return v;
    }
};

int order(const Event& e)
{
    if (e.status == 0x80 || (e.status == 0x90 && e.d2 == 0)) {
        return 0;
    }
    return e.status == 0x90 ? 2 : 1;
}
}

double Sequence::tickToSeconds(double tick) const
{
    auto it = std::upper_bound(tempos.begin(), tempos.end(), tick, [](double t, const Tempo& x) { return t < double(x.tick); });
    const Tempo& t = *(it == tempos.begin() ? it : it - 1);
    return t.seconds + (tick - double(t.tick)) * t.usPerQuarter / 1e6 / division;
}

double Sequence::secondsToTick(double seconds) const
{
    auto it = std::upper_bound(tempos.begin(), tempos.end(), seconds, [](double s, const Tempo& x) { return s < x.seconds; });
    const Tempo& t = *(it == tempos.begin() ? it : it - 1);
    return double(t.tick) + (seconds - t.seconds) * 1e6 * division / t.usPerQuarter;
}

std::shared_ptr<const Sequence> parseSmf(const uint8_t* data, size_t size, std::string* error)
{
    auto fail = [error](const char* why) -> std::shared_ptr<const Sequence> {
        if (error) {
            *error = why;
        }
        return nullptr;
    };

    Reader r { data, data + size };
    if (size < 14 || r.be(4) != 0x4D546864 /* MThd */) {
        return fail("not a MIDI file");
    }
    const uint32_t headerLen = r.be(4);
    const uint32_t format = r.be(2);
    const uint32_t ntracks = r.be(2);
    const uint32_t division = r.be(2);
    if (headerLen < 6 || format > 1 || (division & 0x8000) || division == 0) {
        return fail("unsupported MIDI file (format 2 or SMPTE time)");
    }
    r.p += headerLen - 6;

    auto seq = std::make_shared<Sequence>();
    seq->division = int(division);
    std::map<int64_t, double> tempoAt;   // the last tempo at a tick wins
    std::map<int64_t, std::pair<int, int>> timeSigAt;
    int maxChannel = 0;

    for (uint32_t t = 0; t < ntracks && r.ok && r.left() >= 8; ++t) {
        const uint32_t id = r.be(4);
        const uint32_t len = r.be(4);
        if (len > r.left()) {
            return fail("truncated MIDI track");
        }
        Reader tr { r.p, r.p + len };
        r.p += len;
        if (id != 0x4D54726B /* MTrk */) {
            continue;
        }
        int64_t tick = 0;
        uint8_t running = 0;
        int port = 0;
        while (tr.ok && tr.left() > 0) {
            tick += tr.vlq();
            uint8_t status = tr.u8();
            if (status < 0x80) {   // running status
                if (!running) {
                    return fail("bad MIDI data");
                }
                --tr.p;
                status = running;
            }
            if (status == 0xFF) {
                const uint8_t type = tr.u8();
                const uint32_t mlen = tr.vlq();
                if (mlen > tr.left()) {
                    return fail("truncated meta event");
                }
                if (type == 0x51 && mlen == 3) {
                    tempoAt[tick] = double(uint32_t(tr.p[0]) << 16 | uint32_t(tr.p[1]) << 8 | tr.p[2]);
                } else if (type == 0x58 && mlen >= 2 && tr.p[0] > 0 && tr.p[1] < 8) {
                    timeSigAt[tick] = { tr.p[0], 1 << tr.p[1] };
                } else if (type == 0x21 && mlen == 1) {
                    port = tr.p[0];
                } else if (type == 0x2F) {
                    seq->endTick = std::max(seq->endTick, tick);
                }
                tr.p += mlen;
                continue;
            }
            if (status == 0xF0 || status == 0xF7) {
                const uint32_t slen = tr.vlq();
                if (slen > tr.left()) {
                    return fail("truncated sysex");
                }
                tr.p += slen;
                continue;
            }
            running = status;
            const uint8_t kind = status & 0xF0;
            Event e;
            e.tick = tick;
            e.status = kind;
            e.channel = uint8_t((port * 16 + (status & 0x0F)) % kMaxChannels);
            e.d1 = tr.u8() & 0x7F;
            if (kind != 0xC0 && kind != 0xD0) {
                e.d2 = tr.u8() & 0x7F;
            }
            if (kind == 0x90 && e.d2 == 0) {
                e.status = 0x80;
            }
            maxChannel = std::max(maxChannel, int(e.channel));
            seq->events.push_back(e);
            seq->endTick = std::max(seq->endTick, tick);
        }
        if (!tr.ok) {
            return fail("truncated MIDI track");
        }
    }

    std::stable_sort(seq->events.begin(), seq->events.end(), [](const Event& a, const Event& b) {
        return a.tick != b.tick ? a.tick < b.tick : order(a) < order(b);
    });

    // Pair note ons with their note offs (first in, first out per key)
    std::vector<std::vector<size_t>> open(size_t(kMaxChannels) * 128);
    for (size_t i = 0; i < seq->events.size(); ++i) {
        Event& e = seq->events[i];
        auto& q = open[size_t(e.channel) * 128 + e.d1];
        if (e.status == 0x90) {
            q.push_back(i);
        } else if (e.status == 0x80 && !q.empty()) {
            seq->events[q.front()].offTick = e.tick;
            q.erase(q.begin());
        }
    }

    if (tempoAt.empty() || tempoAt.begin()->first != 0) {
        tempoAt.emplace(0, 500000.0);
    }
    double seconds = 0;
    seq->tempos.reserve(tempoAt.size());   // prev points into it
    const Tempo* prev = nullptr;
    for (const auto& [tick, us] : tempoAt) {
        if (prev) {
            seconds += double(tick - prev->tick) * prev->usPerQuarter / 1e6 / seq->division;
        }
        seq->tempos.push_back({ tick, us, seconds });
        prev = &seq->tempos.back();
    }
    if (timeSigAt.empty() || timeSigAt.begin()->first != 0) {
        timeSigAt.emplace(0, std::make_pair(4, 4));
    }
    for (const auto& [tick, ts] : timeSigAt) {
        seq->timeSigs.push_back({ tick, ts.first, ts.second });
    }
    seq->channels = (maxChannel / 16 + 1) * 16;
    return seq;
}
}
