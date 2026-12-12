#include "sync.h"

#include "config.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

namespace scorebridge {

int newSyncId()
{
    std::random_device rd;
    std::mt19937 g(rd() ^ uint32_t(std::chrono::steady_clock::now().time_since_epoch().count()));
    return int(std::uniform_int_distribution<int>(1, kSyncIdRange - 1)(g));
}

std::string syncDir()
{
    return joinPath(configDir(), "sync");
}

uint64_t midiHash(const std::string& smf)
{
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (unsigned char c : smf) {
        h = (h ^ c) * 1099511628211ull;
    }
    return h;
}

std::string syncText(const Sequence& seq, int id, const std::string& name, uint64_t hash)
{
    std::string out;
    char line[160];
    const double div = seq.division;
    auto q = [div](int64_t tick) { return double(tick) / div; };
    std::snprintf(line, sizeof(line), "scorebridge 1\nid %d\nhash %016llx\n", id, (unsigned long long)hash);
    out += line;
    std::string clean;
    for (char c : name) {
        clean += (c == '\n' || c == '\r') ? ' ' : c;
    }
    out += "name " + clean + "\n";
    std::snprintf(line, sizeof(line), "division %d\nend %.6f\n", seq.division, q(seq.endTick));
    out += line;
    for (const Tempo& t : seq.tempos) {
        std::snprintf(line, sizeof(line), "tempo %.6f %.3f\n", q(t.tick), 60e6 / t.usPerQuarter);
        out += line;
    }
    for (const TimeSig& t : seq.timeSigs) {
        std::snprintf(line, sizeof(line), "timesig %.6f %d %d\n", q(t.tick), t.numerator, t.denominator);
        out += line;
    }
    for (const Event& e : seq.events) {
        const int ch = e.channel % 16;
        switch (e.status) {
        case 0x90: {
            const int64_t off = e.offTick >= 0 ? e.offTick : seq.endTick;
            std::snprintf(line, sizeof(line), "note %.6f %.6f %d %d %d\n", q(e.tick), q(std::max<int64_t>(off - e.tick, 1)),
                          ch, e.d1, e.d2);
            break;
        }
        case 0xB0:
            std::snprintf(line, sizeof(line), "cc %.6f %d %d %d\n", q(e.tick), ch, e.d1, e.d2);
            break;
        case 0xC0:
            std::snprintf(line, sizeof(line), "program %.6f %d %d\n", q(e.tick), ch, e.d1);
            break;
        case 0xE0:
            std::snprintf(line, sizeof(line), "bend %.6f %d %d\n", q(e.tick), ch, e.d1 | e.d2 << 7);
            break;
        default:
            continue;
        }
        out += line;
    }
    return out;
}

bool writeSync(int id, const std::string& name, const std::string& smf, const Sequence& seq)
{
    if (id <= 0 || !makeDirs(syncDir())) {
        return false;
    }
    const std::string base = joinPath(syncDir(), std::to_string(id));
    // The MIDI first: a script that sees the new .sb finds the new .mid too
    return writeFile(base + ".mid", smf) && writeFile(base + ".sb", syncText(seq, id, name, midiHash(smf)));
}
}
