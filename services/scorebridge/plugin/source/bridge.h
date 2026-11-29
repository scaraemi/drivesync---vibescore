// The link with MuseScore: the editor of the score is MuseScore itself (the app built from this repository, which
// has a "DAW mode": src/dawbridge), started as its own process when the plugin's editor opens.
//
//   plugin                                        MuseScore (DAW mode)
//   listens on 127.0.0.1:<port>  <-- connects --  SCOREBRIDGE_PORT, SCOREBRIDGE_TOKEN (environment)
//                                <-- H hello      protocol, token, pid
//   V show (embed=<window>) -->                   embeds its window in the plugin's (Windows) or shows it
//   D hide -->
//   P position (tick, playing) -->                 moves its playback cursor
//   N name (the DAW track's name) -->
//   X quit -->                                     sends the score one last time, quits without asking
//                                <-- S score      the .mscz, after every change
//                                <-- M midi       its MIDI export (repeats unrolled): what the plugin plays
//                                <-- W window     its native window handle (Windows: to size it)
//                                <-- E error      a message to show in the plugin
//
// Frames: 'S' 'B' <type> 0 <length: uint32 little endian> <payload>.
#pragma once

#include "shared.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace scorebridge {

class Bridge
{
public:
    explicit Bridge(std::shared_ptr<Shared> shared);
    ~Bridge();   // MuseScore is asked to quit (it sends the score first), and stopped if it does not

    enum class State { Idle, NotFound, Starting, Connected, Exited, Failed };
    State state() const { return m_state.load(); }
    std::string statusText() const;

    //! Starts MuseScore if needed and shows the score: embedded in the given native window (Windows), or as its
    //! own window (0)
    void open(uintptr_t embedInto);
    //! The editor closed: MuseScore hides its window (and leaves the plugin's)
    void hide();
    //! Restart with another executable (the editor's "MuseScore…" button)
    void restart();

    //! MuseScore's window, once it reported it (Windows: an HWND inside embedInto)
    uintptr_t museScoreWindow() const { return m_window.load(); }
    void setTrackName(const std::string& name);

private:
    void loop();
    bool launch();
    void stopProcess(bool kill);
    bool processAlive();
    void handleFrame(char type, std::string& payload);
    void send(char type, const std::string& payload);
    void setStatus(State s, const std::string& text);

    std::shared_ptr<Shared> m_shared;
    std::thread m_thread;
    std::atomic<bool> m_quit { false };
    std::atomic<State> m_state { State::Idle };
    std::atomic<uintptr_t> m_window { 0 };

    mutable std::mutex m_mutex;   // what follows
    std::string m_status;
    std::string m_trackName;
    std::string m_token;
    std::string m_workDir;
    bool m_wantOpen = false;
    bool m_wantHide = false;
    bool m_wantRestart = false;
    uintptr_t m_embed = 0;
    std::string m_outbox;         // frames waiting to be written

    struct Native;
    std::unique_ptr<Native> m_native;
};
}
