// Plays a Sequence on the DAW's clock: each block gets the events between its start and end tick. A jump of the
// DAW's position (seek, loop, a new sequence) silences the notes that sound and restores, at the new position, the
// state a listener would have there: program, controllers, pitch bend, and the notes that are still held.
// Runs on the audio thread: no allocation once the sequence is set.
#pragma once

#include "sequence.h"

#include <array>
#include <bitset>
#include <memory>

namespace scorebridge {

class Sink
{
public:
    virtual ~Sink() = default;
    //! offset: sample in the block, non-decreasing across calls in one block
    virtual void midi(int offset, uint8_t channel, uint8_t status, uint8_t d1, uint8_t d2) = 0;
};

class Player
{
public:
    void setSequence(std::shared_ptr<const Sequence> seq);
    const std::shared_ptr<const Sequence>& sequence() const { return m_seq; }

    //! startTick: where the block starts (in the sequence's ticks); ticksPerSample: the speed
    void process(bool playing, double startTick, double ticksPerSample, int frames, Sink& out);

    //! Note offs for every note that sounds
    void silence(Sink& out, int offset = 0);
    //! The next block starts afresh (e.g. the synth was replaced): state is restored where it plays
    void invalidate() { m_needSeek = true; }

    bool isPlaying() const { return m_playing; }
    double position() const { return m_expected; }

private:
    void seek(double tick, Sink& out);
    void emit(const Event& e, int offset, Sink& out);

    std::shared_ptr<const Sequence> m_seq;
    size_t m_cursor = 0;
    double m_expected = 0;
    bool m_playing = false;
    bool m_needSeek = true;
    std::array<std::bitset<128>, kMaxChannels> m_on {};
};
}
