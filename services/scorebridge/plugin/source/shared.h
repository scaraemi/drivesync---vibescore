// What the processor (audio thread, host's state) and the controller (the editor, the link to MuseScore) share.
// Hosts run both in one process; the processor tells the controller this object's id in a message when they are
// connected. Nothing here blocks the audio thread: new sequences and synths reach it through Handover.
#pragma once

#include "sequence.h"
#include "synth.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace scorebridge {

//! One-way handover of an object to the audio thread: the producer publishes, the audio thread takes the newest
//! and gives back the one it replaces, which the producer side frees later (never the audio thread).
template<typename T>
class Handover
{
public:
    ~Handover()
    {
        delete m_pending.exchange(nullptr);
        collect();
    }

    void publish(std::shared_ptr<T> value)
    {
        delete m_pending.exchange(new Node { std::move(value), nullptr });
        collect();
    }

    //! Audio thread: swaps in the newest published value, if any. True if current changed.
    bool take(std::shared_ptr<T>& current)
    {
        Node* n = m_pending.exchange(nullptr);
        if (!n) {
            return false;
        }
        std::swap(current, n->value);   // n now holds the old value
        n->next = m_retired.load();
        while (!m_retired.compare_exchange_weak(n->next, n)) {
        }
        return true;
    }

    //! Frees what the audio thread gave back
    void collect()
    {
        Node* n = m_retired.exchange(nullptr);
        while (n) {
            Node* next = n->next;
            delete n;
            n = next;
        }
    }

private:
    struct Node {
        std::shared_ptr<T> value;
        Node* next;
    };
    std::atomic<Node*> m_pending { nullptr };
    std::atomic<Node*> m_retired { nullptr };
};

class Shared
{
public:
    static std::shared_ptr<Shared> create();
    static std::shared_ptr<Shared> find(int64_t id);
    ~Shared();

    int64_t id() const { return m_id; }

    // The score: the .mscz (kept in the host's project) and its MIDI export (what plays)
    void setScore(std::string mscz);
    std::string score() const;
    //! Parses the MIDI and hands it to the audio thread. False (and nothing changes) if it is not MIDI.
    bool setMidi(std::string smf, std::string* error = nullptr);
    std::string midi() const;
    //! Changes every time the score or its MIDI change
    uint64_t revision() const { return m_revision.load(); }

    Handover<const Sequence> sequences;

    // The SoundFont: empty = MuseScore's MS Basic
    void setSoundFont(std::string path);
    std::string soundFont() const;
    uint64_t soundFontRevision() const { return m_soundFontRevision.load(); }

    // The transport, written by the audio thread for the editor's cursor
    std::atomic<bool> playing { false };
    std::atomic<double> tick { 0 };       // in the sequence's ticks (MuseScore's: 480 per quarter note)

    // The DAW scripts' link (sync.h): the plugin's id, kept in its state, and the track's name
    void setSyncId(int id);
    int syncId() const { return m_syncId.load(); }
    void setTrackName(std::string name);
    //! Writes the score for the DAW scripts again (after the id or the name changed)
    void writeSyncFiles();

    // What the editor shows about the sound
    void setSoundStatus(std::string s);
    std::string soundStatus() const;

private:
    Shared() = default;
    int64_t m_id = 0;
    mutable std::mutex m_mutex;
    std::string m_mscz, m_smf, m_soundFont, m_soundStatus;
    std::atomic<uint64_t> m_revision { 0 };
    std::atomic<uint64_t> m_soundFontRevision { 0 };
    std::atomic<int> m_syncId { 0 };
    std::string m_trackName;
    std::shared_ptr<const Sequence> m_lastSequence;   // of m_smf
    std::mutex m_syncMutex;                           // one writer of the sync files at a time
};
}
