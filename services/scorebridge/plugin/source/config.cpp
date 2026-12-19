#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace scorebridge {
namespace {
fs::path u8path(const std::string& s)
{
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(s.begin(), s.end()));
#else
    return fs::u8path(s);
#endif
}

std::string u8str(const fs::path& p)
{
#if defined(__cpp_char8_t)
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
#else
    return p.u8string();
#endif
}

std::string env(const char* name)
{
#ifdef _WIN32
    wchar_t wname[64];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 64);
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(wname, buf, 32768);
    if (n == 0 || n >= 32768) {
        return {};
    }
    return u8str(fs::path(std::wstring(buf, n)));
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

void readKeyValues(const std::string& path, void (*fn)(const std::string&, const std::string&, void*), void* ctx)
{
    std::string text;
    if (!readFile(path, text)) {
        return;
    }
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t eq = line.find('=');
        if (eq != std::string::npos && line[0] != '#') {
            fn(line.substr(0, eq), line.substr(eq + 1), ctx);
        }
    }
}
}

std::string configDir()
{
    if (const std::string over = env("SCOREBRIDGE_CONFIG_DIR"); !over.empty()) {   // tests
        return over;
    }
#ifdef _WIN32
    return joinPath(env("APPDATA"), "ScoreBridge");
#elif defined(__APPLE__)
    return joinPath(env("HOME"), "Library/Application Support/ScoreBridge");
#else
    std::string base = env("XDG_CONFIG_HOME");
    if (base.empty()) {
        base = joinPath(env("HOME"), ".config");
    }
    return joinPath(base, "ScoreBridge");
#endif
}

std::string tempDir()
{
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec);
    return joinPath(ec ? std::string("/tmp") : u8str(p), "ScoreBridge");
}

MuseScoreInstall findMuseScore()
{
    MuseScoreInstall m;
    readKeyValues(joinPath(configDir(), "musescore.txt"), [](const std::string& k, const std::string& v, void* c) {
        auto* m = static_cast<MuseScoreInstall*>(c);
        if (k == "musescore") {
            m->executable = v;
        } else if (k == "soundfont") {
            m->soundFont = v;
        } else if (k == "soundfonts") {
            m->soundFontDirs.push_back(v);
        }
    }, &m);
    if (!m.executable.empty() && !fileExists(m.executable)) {   // uninstalled or moved since
        m.executable.clear();
    }
    std::string chosen;
    readKeyValues(joinPath(configDir(), "settings.txt"), [](const std::string& k, const std::string& v, void* c) {
        if (k == "musescore") {
            *static_cast<std::string*>(c) = v;
        }
    }, &chosen);
    if (!chosen.empty() && fileExists(chosen)) {
        m.executable = chosen;
    }
    if (const std::string e = env("SCOREBRIDGE_MUSESCORE"); !e.empty()) {
        m.executable = e;
    }

    // The usual install places, for an app that never ran since the plugin was installed
    std::vector<std::pair<std::string, std::string>> places;   // executable, MS Basic
#ifdef _WIN32
    for (const char* var : { "ProgramW6432", "ProgramFiles" }) {
        const std::string pf = env(var);
        if (pf.empty()) {
            continue;
        }
        for (const char* dir : { "MuseScore 4", "MuseScore Studio 4", "MuseScore 4 Development" }) {
            const std::string root = joinPath(pf, dir);
            places.push_back({ joinPath(root, "bin\\MuseScore4.exe"), joinPath(root, "sound\\MS Basic.sf3") });
        }
    }
#elif defined(__APPLE__)
    for (const char* app : { "/Applications/MuseScore 4.app", "/Applications/MuseScore Studio 4.app",
                             "/Applications/MuseScore 4 Development.app" }) {
        places.push_back({ std::string(app) + "/Contents/MacOS/mscore", std::string(app) + "/Contents/Resources/sound/MS Basic.sf3" });
    }
#endif
    for (const auto& [exe, sf] : places) {
        if (m.executable.empty() && fileExists(exe)) {
            m.executable = exe;
        }
        if (m.soundFont.empty() && fileExists(sf)) {
            m.soundFont = sf;
        }
    }
    if (const std::string e = env("SCOREBRIDGE_SOUNDFONT"); !e.empty()) {
        m.soundFont = e;
    }
    if (!m.soundFont.empty() && !fileExists(m.soundFont)) {
        m.soundFont.clear();
    }
    return m;
}

void setChosenMuseScore(const std::string& executable)
{
    setSetting("musescore", executable);
}

std::string setting(const std::string& key, const std::string& fallback)
{
    struct Ctx {
        const std::string& key;
        std::string value;
        bool found;
    } ctx { key, fallback, false };
    readKeyValues(joinPath(configDir(), "settings.txt"), [](const std::string& k, const std::string& v, void* c) {
        auto* x = static_cast<Ctx*>(c);
        if (k == x->key) {
            x->value = v;
            x->found = true;
        }
    }, &ctx);
    return ctx.value;
}

void setSetting(const std::string& key, const std::string& value)
{
    std::string text, out;
    readFile(joinPath(configDir(), "settings.txt"), text);
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty() && line.rfind(key + "=", 0) != 0) {
            out += line + "\n";
        }
    }
    out += key + "=" + value + "\n";
    makeDirs(configDir());
    writeFile(joinPath(configDir(), "settings.txt"), out);
}

bool fileExists(const std::string& path)
{
    std::error_code ec;
    return !path.empty() && fs::is_regular_file(u8path(path), ec);
}

bool readFile(const std::string& path, std::string& out)
{
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) {
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool writeFile(const std::string& path, const std::string& data)
{
    const fs::path target = u8path(path);
    fs::path tmp = target;
    tmp += ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            return false;
        }
        f.write(data.data(), std::streamsize(data.size()));
        if (!f) {
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool makeDirs(const std::string& path)
{
    std::error_code ec;
    fs::create_directories(u8path(path), ec);
    return fs::is_directory(u8path(path), ec);
}

void removeTree(const std::string& path)
{
    std::error_code ec;
    fs::remove_all(u8path(path), ec);
}

std::string joinPath(const std::string& a, const std::string& b)
{
    if (a.empty()) {
        return b;
    }
    return u8str(u8path(a) / u8path(b));
}

std::string fileName(const std::string& path)
{
    return u8str(u8path(path).filename());
}

std::string nativeCPath(const std::string& path)
{
#ifdef _WIN32
    bool ascii = true;
    for (unsigned char c : path) {
        ascii = ascii && c < 0x80;
    }
    if (ascii) {
        return path;
    }
    const std::wstring w = u8path(path).wstring();
    wchar_t buf[MAX_PATH];
    const DWORD n = GetShortPathNameW(w.c_str(), buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return path;
    }
    char out[MAX_PATH * 3];
    WideCharToMultiByte(CP_ACP, 0, buf, -1, out, sizeof(out), nullptr, nullptr);
    return out;
#else
    return path;
#endif
}
}
