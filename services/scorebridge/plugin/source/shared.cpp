#include "shared.h"

#include "sync.h"

#include <map>

namespace scorebridge {
namespace {
std::mutex& registryMutex()
{
    static std::mutex m;
    return m;
}

std::map<int64_t, std::weak_ptr<Shared>>& registry()
{
    static std::map<int64_t, std::weak_ptr<Shared>> r;
    return r;
}
}

std::shared_ptr<Shared> Shared::create()
{
    static int64_t next = 1;
    std::shared_ptr<Shared> s(new Shared);
    std::lock_guard<std::mutex> lock(registryMutex());
    s->m_id = next++;
    registry()[s->m_id] = s;
    return s;
}

std::shared_ptr<Shared> Shared::find(int64_t id)
{
    std::lock_guard<std::mutex> lock(registryMutex());
    auto it = registry().find(id);
    return it == registry().end() ? nullptr : it->second.lock();
}

Shared::~Shared()
{
    std::lock_guard<std::mutex> lock(registryMutex());
    registry().erase(m_id);
}

void Shared::setScore(std::string mscz)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mscz = std::move(mscz);
    }
    ++m_revision;
}

std::string Shared::score() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mscz;
}

bool Shared::setMidi(std::string smf, std::string* error)
{
    std::shared_ptr<const Sequence> seq;
    if (!smf.empty()) {
        seq = parseSmf(reinterpret_cast<const uint8_t*>(smf.data()), smf.size(), error);
        if (!seq) {
            return false;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_smf = std::move(smf);
        m_lastSequence = seq;
    }
    sequences.publish(std::move(seq));
    ++m_revision;
    writeSyncFiles();
    return true;
}

void Shared::setSyncId(int id)
{
    if (m_syncId.exchange(id) != id) {
        writeSyncFiles();
    }
}

void Shared::setTrackName(std::string name)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_trackName == name) {
            return;
        }
        m_trackName = std::move(name);
    }
    writeSyncFiles();
}

void Shared::writeSyncFiles()
{
    std::lock_guard<std::mutex> writing(m_syncMutex);
    std::string smf, name;
    std::shared_ptr<const Sequence> seq;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        smf = m_smf;
        name = m_trackName;
        seq = m_lastSequence;
    }
    if (seq && !smf.empty()) {
        writeSync(m_syncId.load(), name, smf, *seq);
    }
}

std::string Shared::midi() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_smf;
}

void Shared::setSoundFont(std::string path)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_soundFont == path) {
            return;
        }
        m_soundFont = std::move(path);
    }
    ++m_soundFontRevision;
}

std::string Shared::soundFont() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_soundFont;
}

void Shared::setSoundStatus(std::string s)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_soundStatus = std::move(s);
}

std::string Shared::soundStatus() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_soundStatus;
}
}
