// Where things are on this computer. MuseScore's DAW mode (src/dawbridge in the app) writes, at every start,
// <configDir>/musescore.txt:
//     musescore=<the app's executable>
//     soundfont=<MS Basic.sf3 of that install>
//     soundfonts=<a folder with SoundFonts>        (one line per folder: the user's SoundFonts folders)
// so the plugin finds the app and its sounds without asking. The user's own choice (the editor's "MuseScore…"
// button) is kept in <configDir>/settings.txt and wins.
#pragma once

#include <string>
#include <vector>

namespace scorebridge {

std::string configDir();   // Windows %APPDATA%\ScoreBridge, macOS ~/Library/Application Support/ScoreBridge,
                           // Linux $XDG_CONFIG_HOME/ScoreBridge
std::string tempDir();     // a folder of this computer's temporary files, for the scores being edited

struct MuseScoreInstall {
    std::string executable;               // empty: not found
    std::string soundFont;                // MS Basic.sf3, empty if not found
    std::vector<std::string> soundFontDirs;
};

MuseScoreInstall findMuseScore();
void setChosenMuseScore(const std::string& executable);

//! The editor's choices, in <configDir>/settings.txt (key=value)
std::string setting(const std::string& key, const std::string& fallback = {});
void setSetting(const std::string& key, const std::string& value);

//! UTF-8 file helpers (wide APIs on Windows)
bool fileExists(const std::string& path);
bool readFile(const std::string& path, std::string& out);
bool writeFile(const std::string& path, const std::string& data);   // atomic: temp file + rename
bool makeDirs(const std::string& path);
void removeTree(const std::string& path);
std::string joinPath(const std::string& a, const std::string& b);
std::string fileName(const std::string& path);
//! A path the C runtime's fopen can open (on Windows: the 8.3 short name of a non-ASCII path)
std::string nativeCPath(const std::string& path);
}
