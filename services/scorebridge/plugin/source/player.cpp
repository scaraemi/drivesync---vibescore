#include "player.h"

#include <algorithm>
#include <cmath>

namespace scorebridge {

void Player::setSequence(std::shared_ptr<const Sequence> seq)
{
    m_seq = std::move(seq);
    m_needSeek = true;
}

void Player::emit(const Event& e, int offset, Sink& out)
{
    if (e.status == 0x90) {
        if (m_on[e.channel].test(e.d1)) {   // the same key again: end the previous one first
            out.midi(offset, e.channel, 0x80, e.d1, 0);
        }
        m_on[e.channel].set(e.d1);
    } else if (e.status == 0x80) {
        if (!m_on[e.channel].test(e.d1)) {
            return;
        }
        m_on[e.channel].reset(e.d1);
    }
    out.midi(offset, e.channel, e.status, e.d1, e.d2);
}

void Player::silence(Sink& out, int offset)
{
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        if (m_on[size_t(ch)].none()) {
            continue;
        }
        for (int k = 0; k < 128; ++k) {
            if (m_on[size_t(ch)].test(size_t(k))) {
                out.midi(offset, uint8_t(ch), 0x80, uint8_t(k), 0);
            }
        }
        m_on[size_t(ch)].reset();
        out.midi(offset, uint8_t(ch), 0xB0, 64, 0);   // sustain pedal up
    }
}

void Player::seek(double tick, Sink& out)
{
    silence(out);
    m_cursor = 0;
    if (!m_seq) {
        return;
    }
    const auto& ev = m_seq->events;
    // First event at or after the position: it is played by the block itself
    m_cursor = size_t(std::lower_bound(ev.begin(), ev.end(), tick, [](const Event& e, double t) {
        return double(e.tick) < t;
    }) - ev.begin());

    // The state at the position, channel by channel: bank and program first, then controllers, pitch bend, notes
    struct ChannelState {
        int16_t program = -1;
        int16_t bend = -1;
        std::array<int16_t, 128> cc;
    };
    // Per channel on the stack would be 33 KB: kept small by walking channel groups
    for (int base = 0; base < m_seq->channels && base < kMaxChannels; base += 16) {
        std::array<ChannelState, 16> st;
        for (auto& s : st) {
            s.cc.fill(-1);
        }
        bool any = false;
        for (size_t i = 0; i < m_cursor; ++i) {
            const Event& e = ev[i];
            if (e.channel < base || e.channel >= base + 16) {
                continue;
            }
            ChannelState& s = st[size_t(e.channel - base)];
            switch (e.status) {
            case 0xB0: s.cc[e.d1] = e.d2; any = true; break;
            case 0xC0: s.program = e.d1; any = true; break;
            case 0xE0: s.bend = int16_t(e.d1 | e.d2 << 7); any = true; break;
            default: break;
            }
        }
        if (!any) {
            continue;
        }
        for (int c = 0; c < 16; ++c) {
            ChannelState& s = st[size_t(c)];
            const uint8_t ch = uint8_t(base + c);
            for (int n : { 0, 32 }) {   // bank select before the program
                if (s.cc[size_t(n)] >= 0) {
                    out.midi(0, ch, 0xB0, uint8_t(n), uint8_t(s.cc[size_t(n)]));
                }
            }
            if (s.program >= 0) {
                out.midi(0, ch, 0xC0, uint8_t(s.program), 0);
            }
            for (int n = 1; n < 128; ++n) {
                if (n != 32 && s.cc[size_t(n)] >= 0 && (n < 120 || n > 127)) {   // not the channel mode messages
                    out.midi(0, ch, 0xB0, uint8_t(n), uint8_t(s.cc[size_t(n)]));
                }
            }
            if (s.bend >= 0) {
                out.midi(0, ch, 0xE0, uint8_t(s.bend & 0x7F), uint8_t(s.bend >> 7));
            }
        }
    }
    // Notes held across the position start again there
    for (size_t i = 0; i < m_cursor; ++i) {
        const Event& e = ev[i];
        if (e.status == 0x90 && (e.offTick < 0 || double(e.offTick) > tick)) {
            emit(e, 0, out);
        }
    }
}

void Player::process(bool playing, double startTick, double ticksPerSample, int frames, Sink& out)
{
    if (!playing) {
        if (m_playing) {
            silence(out);
            m_playing = false;
        }
        m_needSeek = true;
        return;
    }
    if (frames <= 0 || !(ticksPerSample > 0)) {
        return;
    }
    // A jump: anything beyond a tick of difference (hosts round their positions)
    const double tolerance = std::max(1.0, ticksPerSample * 2);
    if (!m_playing || m_needSeek || std::fabs(startTick - m_expected) > tolerance) {
        seek(startTick, out);
        m_needSeek = false;
    }
    m_playing = true;
    const double endTick = startTick + ticksPerSample * frames;
    m_expected = endTick;
    if (!m_seq) {
        return;
    }
    const auto& ev = m_seq->events;
    while (m_cursor < ev.size() && double(ev[m_cursor].tick) < endTick) {
        const Event& e = ev[m_cursor++];
        const int offset = std::clamp(int((double(e.tick) - startTick) / ticksPerSample), 0, frames - 1);
        emit(e, offset, out);
    }
}
}
