#include "bridge.h"

#include "config.h"
#include "version.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
using socket_t = SOCKET;
static const socket_t kNoSocket = INVALID_SOCKET;
static void closeSocket(socket_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <spawn.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
using socket_t = int;
static const socket_t kNoSocket = -1;
static void closeSocket(socket_t s) { close(s); }
#endif

using Clock = std::chrono::steady_clock;

namespace scorebridge {

struct Bridge::Native {
    socket_t listener = kNoSocket;
    socket_t client = kNoSocket;
    int port = 0;
    std::string inbox;
    bool hello = false;
    Clock::time_point launchedAt;
#ifdef _WIN32
    HANDLE process = nullptr;
#else
    pid_t pid = 0;
#endif
};

namespace {
std::string randomToken()
{
    std::random_device rd;
    std::mt19937_64 g((uint64_t(rd()) << 32) ^ rd() ^ uint64_t(Clock::now().time_since_epoch().count()));
    static const char* hex = "0123456789abcdef";
    std::string t;
    for (int i = 0; i < 32; ++i) {
        t += hex[g() & 15];
    }
    return t;
}

std::string safeFileName(const std::string& name)
{
    std::string out;
    for (unsigned char c : name) {
        if (c < 0x20 || std::strchr("\\/:*?\"<>|", c)) {
            out += '_';
        } else {
            out += char(c);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    return out.empty() ? "Partitura" : out.substr(0, 80);
}

std::string keyValue(const std::string& text, const std::string& key)
{
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind(key + "=", 0) == 0) {
            return line.substr(key.size() + 1);
        }
    }
    return {};
}

#ifdef _WIN32
std::wstring widen(const std::string& s)
{
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring quoteArg(const std::wstring& a)
{
    std::wstring q = L"\"";
    int backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            q.append(size_t(backslashes * 2 + 1), L'\\');
        } else {
            q.append(size_t(backslashes), L'\\');
        }
        backslashes = 0;
        q += c;
    }
    q.append(size_t(backslashes * 2), L'\\');
    return q + L"\"";
}
#endif
}

Bridge::Bridge(std::shared_ptr<Shared> shared)
    : m_shared(std::move(shared)), m_native(new Native)
{
#ifdef _WIN32
    static bool wsa = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }();
    (void)wsa;
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    m_token = randomToken();
    m_thread = std::thread([this] { loop(); });
}

Bridge::~Bridge()
{
    m_quit = true;
    if (m_thread.joinable()) {
        m_thread.join();
    }
    if (!m_workDir.empty()) {
        removeTree(m_workDir);
    }
}

std::string Bridge::statusText() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

void Bridge::setStatus(State s, const std::string& text)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_state = s;
    m_status = text;
}

void Bridge::open(uintptr_t embedInto)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_wantOpen = true;
    m_wantHide = false;
    m_embed = embedInto;
}

void Bridge::hide()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_wantHide = true;
    m_wantOpen = false;
    m_embed = 0;
}

void Bridge::restart()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_wantRestart = true;
}

void Bridge::setTrackName(const std::string& name)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_trackName == name) {
            return;
        }
        m_trackName = name;
    }
    if (m_state == State::Connected) {
        send('N', name);
    }
}

void Bridge::send(char type, const std::string& payload)
{
    std::string frame = "SB";
    frame += type;
    frame += '\0';
    const uint32_t n = uint32_t(payload.size());
    for (int i = 0; i < 4; ++i) {
        frame += char((n >> (8 * i)) & 0xFF);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_outbox += frame;
    m_outbox += payload;
}

bool Bridge::launch()
{
    const MuseScoreInstall ms = findMuseScore();
    if (ms.executable.empty()) {
        setStatus(State::NotFound, "MuseScore non trovato: installa MuseScore Drive e aprilo una volta, oppure scegli «MuseScore…»");
        return false;
    }

    std::string name;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        name = m_trackName;
        if (m_workDir.empty()) {
            m_workDir = joinPath(tempDir(), std::to_string(uint64_t(m_shared->id())) + "-" + m_token.substr(0, 8));
        }
    }
    makeDirs(m_workDir);
    const std::string file = joinPath(m_workDir, safeFileName(name) + ".mscz");
    const std::string mscz = m_shared->score();
    const bool haveScore = !mscz.empty() && writeFile(file, mscz);

    std::vector<std::string> args { ms.executable };
    if (haveScore) {
        args.push_back(file);
    } else {
        args.insert(args.end(), { "--session-type", "start-with-new" });
    }
    std::vector<std::pair<std::string, std::string>> env {
        { "SCOREBRIDGE_PORT", std::to_string(m_native->port) },
        { "SCOREBRIDGE_TOKEN", m_token },
        { "SCOREBRIDGE_FILE", file },
        { "SCOREBRIDGE_PROTOCOL", std::to_string(SCOREBRIDGE_PROTOCOL) },
        { "SCOREBRIDGE_NAME", name },
    };

#ifdef _WIN32
    std::wstring cmd;
    for (const auto& a : args) {
        cmd += (cmd.empty() ? L"" : L" ") + quoteArg(widen(a));
    }
    // The host's environment plus ours
    std::wstring block;
    if (wchar_t* cur = GetEnvironmentStringsW()) {
        for (wchar_t* p = cur; *p; p += wcslen(p) + 1) {
            if (_wcsnicmp(p, L"SCOREBRIDGE_", 12) != 0) {
                block += p;
                block += L'\0';
            }
        }
        FreeEnvironmentStringsW(cur);
    }
    for (const auto& [k, v] : env) {
        block += widen(k) + L"=" + widen(v);
        block += L'\0';
    }
    block += L'\0';
    STARTUPINFOW si {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi {};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(0);
    const std::wstring exe = widen(ms.executable);
    if (!CreateProcessW(exe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, block.data(),
                        nullptr, &si, &pi)) {
        setStatus(State::Failed, "MuseScore non si avvia (errore " + std::to_string(GetLastError()) + "): " + ms.executable);
        return false;
    }
    CloseHandle(pi.hThread);
    m_native->process = pi.hProcess;
#else
    std::vector<std::string> envStrings;
    for (char** e = environ; e && *e; ++e) {
        if (std::strncmp(*e, "SCOREBRIDGE_", 12) != 0) {
            envStrings.emplace_back(*e);
        }
    }
    for (const auto& [k, v] : env) {
        envStrings.push_back(k + "=" + v);
    }
    std::vector<char*> argv, envp;
    for (auto& a : args) {
        argv.push_back(a.data());
    }
    argv.push_back(nullptr);
    for (auto& e : envStrings) {
        envp.push_back(e.data());
    }
    envp.push_back(nullptr);
    pid_t pid = 0;
    const int r = posix_spawn(&pid, ms.executable.c_str(), nullptr, nullptr, argv.data(), envp.data());
    if (r != 0) {
        setStatus(State::Failed, "MuseScore non si avvia (" + std::string(std::strerror(r)) + "): " + ms.executable);
        return false;
    }
    m_native->pid = pid;
#endif
    m_native->launchedAt = Clock::now();
    m_native->hello = false;
    setStatus(State::Starting, "Avvio di MuseScore…");
    return true;
}

bool Bridge::processAlive()
{
#ifdef _WIN32
    if (!m_native->process) {
        return false;
    }
    if (WaitForSingleObject(m_native->process, 0) == WAIT_TIMEOUT) {
        return true;
    }
    CloseHandle(m_native->process);
    m_native->process = nullptr;
    return false;
#else
    if (m_native->pid <= 0) {
        return false;
    }
    int status = 0;
    if (waitpid(m_native->pid, &status, WNOHANG) == 0) {
        return true;
    }
    m_native->pid = 0;
    return false;
#endif
}

void Bridge::stopProcess(bool kill)
{
#ifdef _WIN32
    if (m_native->process) {
        if (kill) {
            TerminateProcess(m_native->process, 1);
        }
        WaitForSingleObject(m_native->process, kill ? 2000 : 0);
        CloseHandle(m_native->process);
        m_native->process = nullptr;
    }
#else
    if (m_native->pid > 0) {
        if (kill) {
            ::kill(m_native->pid, SIGTERM);
            for (int i = 0; i < 40 && waitpid(m_native->pid, nullptr, WNOHANG) == 0; ++i) {
                usleep(50000);
            }
            if (waitpid(m_native->pid, nullptr, WNOHANG) == 0) {
                ::kill(m_native->pid, SIGKILL);
                waitpid(m_native->pid, nullptr, 0);
            }
        }
        m_native->pid = 0;
    }
#endif
}

void Bridge::handleFrame(char type, std::string& payload)
{
    if (!m_native->hello) {
        if (type != 'H' || keyValue(payload, "token") != m_token) {
            closeSocket(m_native->client);
            m_native->client = kNoSocket;
            return;
        }
        if (keyValue(payload, "protocol") != std::to_string(SCOREBRIDGE_PROTOCOL)) {
            setStatus(State::Failed, "Versione di MuseScore diversa da quella del plugin: aggiorna entrambi");
            send('X', "");
            return;
        }
        m_native->hello = true;
        setStatus(State::Connected, "MuseScore collegato");
        bool show;
        uintptr_t embed;
        std::string name;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            show = !m_wantHide;
            embed = m_embed;
            name = m_trackName;
            m_wantOpen = false;
        }
        if (!name.empty()) {
            send('N', name);
        }
        send(show ? 'V' : 'D', show ? "embed=" + std::to_string(uint64_t(embed)) + "\n" : "");
        return;
    }
    switch (type) {
    case 'S':
        m_shared->setScore(std::move(payload));
        break;
    case 'M': {
        std::string error;
        if (!m_shared->setMidi(std::move(payload), &error)) {
            setStatus(State::Connected, "MIDI di MuseScore non leggibile: " + error);
        }
        break;
    }
    case 'W':
        m_window = uintptr_t(std::strtoull(payload.c_str(), nullptr, 10));
        break;
    case 'E':
        setStatus(State::Connected, payload);
        break;
    default:
        break;
    }
}

void Bridge::loop()
{
    Native& n = *m_native;
    n.listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    socklen_t len = sizeof(addr);
    if (n.listener == kNoSocket || bind(n.listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0
        || listen(n.listener, 4) != 0 || getsockname(n.listener, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        setStatus(State::Failed, "Il plugin non può aprire la connessione locale con MuseScore");
        return;
    }
    n.port = ntohs(addr.sin_port);

    auto lastPos = Clock::now();
    bool sentPlaying = false;
    double sentTick = -1;
    Clock::time_point quitAt {};
    Clock::time_point restartAt {};

    for (;;) {
        // Requests from the editor
        bool open = false, hide = false, restart = false;
        uintptr_t embed = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            std::swap(open, m_wantOpen);
            hide = m_wantHide && n.hello;
            if (hide) {
                m_wantHide = false;
            }
            std::swap(restart, m_wantRestart);
            embed = m_embed;
        }
        if (m_quit && quitAt == Clock::time_point {}) {
            quitAt = Clock::now();
            if (n.hello) {
                send('X', "");
            }
        }
        if (restart && !m_quit) {
            // The running one gets a moment to send its score and go, then the chosen executable starts
            if (n.hello) {
                send('X', "");
            }
            restartAt = Clock::now();
            open = false;
        }
        if (restartAt != Clock::time_point {}
            && (!processAlive() || Clock::now() - restartAt > std::chrono::seconds(4))) {
            restartAt = {};
            stopProcess(processAlive());
            if (n.client != kNoSocket) {
                closeSocket(n.client);
                n.client = kNoSocket;
            }
            n.hello = false;
            m_window = 0;
            open = true;
        }
        if (!m_quit && open && restartAt == Clock::time_point {}) {
            if (n.hello) {
                send('V', "embed=" + std::to_string(uint64_t(embed)) + "\n");
            } else if (state() != State::Starting || !processAlive()) {
                stopProcess(processAlive());   // one that disconnected but did not quit
                launch();
            }   // else: starting; it is shown when it says hello
        }
        if (hide) {
            send('D', "");
        }

        // Position for MuseScore's cursor, ~15 times a second while the DAW plays
        if (n.hello && Clock::now() - lastPos > std::chrono::milliseconds(66)) {
            lastPos = Clock::now();
            const bool playing = m_shared->playing.load();
            const double tick = m_shared->tick.load();
            if (playing || sentPlaying || std::abs(tick - sentTick) > 1) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.1f %d\n", tick, playing ? 1 : 0);
                send('P', buf);
                sentPlaying = playing;
                sentTick = tick;
            }
        }

        // Network
        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(n.listener, &rd);
        socket_t maxfd = n.listener;
        bool wantWrite;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            wantWrite = !m_outbox.empty();
        }
        if (n.client != kNoSocket) {
            FD_SET(n.client, &rd);
            if (wantWrite) {
                FD_SET(n.client, &wr);
            }
            maxfd = std::max(maxfd, n.client);
        }
        timeval tv { 0, 30000 };
        const int ready = select(int(maxfd + 1), &rd, &wr, nullptr, &tv);
        if (ready > 0 && FD_ISSET(n.listener, &rd)) {
            socket_t c = accept(n.listener, nullptr, nullptr);
            if (c != kNoSocket) {
                if (n.client == kNoSocket) {
                    n.client = c;
                    n.inbox.clear();
                    n.hello = false;
                    int one = 1;
                    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
                } else {
                    closeSocket(c);   // one MuseScore per plugin
                }
            }
        }
        if (ready > 0 && n.client != kNoSocket && FD_ISSET(n.client, &wr)) {
            std::string out;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                out.swap(m_outbox);
            }
            size_t sent = 0;
            while (sent < out.size()) {
                const int w = int(::send(n.client, out.data() + sent, int(std::min<size_t>(out.size() - sent, 1 << 20)), 0));
                if (w <= 0) {
                    break;
                }
                sent += size_t(w);
            }
            if (sent < out.size()) {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_outbox.insert(0, out.substr(sent));
            }
        }
        bool lost = false;
        if (ready > 0 && n.client != kNoSocket && FD_ISSET(n.client, &rd)) {
            char buf[65536];
            const int r = int(recv(n.client, buf, sizeof(buf), 0));
            if (r <= 0) {
                lost = true;
            } else {
                n.inbox.append(buf, size_t(r));
                while (n.inbox.size() >= 8 && n.client != kNoSocket) {
                    if (n.inbox[0] != 'S' || n.inbox[1] != 'B') {
                        lost = true;
                        break;
                    }
                    const uint32_t plen = uint32_t(uint8_t(n.inbox[4])) | uint32_t(uint8_t(n.inbox[5])) << 8
                                          | uint32_t(uint8_t(n.inbox[6])) << 16 | uint32_t(uint8_t(n.inbox[7])) << 24;
                    if (plen > (512u << 20)) {
                        lost = true;
                        break;
                    }
                    if (n.inbox.size() < 8 + size_t(plen)) {
                        break;
                    }
                    const char type = n.inbox[2];
                    std::string payload = n.inbox.substr(8, plen);
                    n.inbox.erase(0, 8 + size_t(plen));
                    handleFrame(type, payload);
                }
            }
        }
        if (lost && n.client != kNoSocket) {
            closeSocket(n.client);
            n.client = kNoSocket;
        }
        if (lost || (n.client == kNoSocket && n.hello)) {
            n.hello = false;
            m_window = 0;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_outbox.clear();
            }
            setStatus(State::Exited, "MuseScore chiuso: la partitura è salvata nel plugin");
        }

        // MuseScore that never says hello
        if (state() == State::Starting) {
            if (!processAlive() && !n.hello) {
                setStatus(State::Failed, "MuseScore si è chiuso subito");
            } else if (Clock::now() - n.launchedAt > std::chrono::seconds(120)) {
                setStatus(State::Failed, "MuseScore non risponde al plugin: serve MuseScore Drive con la modalità DAW");
            }
        }

        if (m_quit) {
            // Wait a little for the last score, then make sure the process is gone
            if (!n.hello || Clock::now() - quitAt > std::chrono::seconds(3)) {
                break;
            }
        }
    }
    if (n.client != kNoSocket) {
        closeSocket(n.client);
    }
    closeSocket(n.listener);
    for (int i = 0; i < 20 && processAlive(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    stopProcess(processAlive());
}
}
