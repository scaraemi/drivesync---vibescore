// SPDX-License-Identifier: GPL-3.0-only
#include "syncengine.h"

#include <QCryptographicHash>
#include <algorithm>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSysInfo>

using namespace drivesync;

static QString parentDir(const QString& relPath)
{
    const int slash = relPath.lastIndexOf('/');
    return slash < 0 ? QString() : relPath.left(slash);
}

static QString fileName(const QString& relPath)
{
    return relPath.mid(relPath.lastIndexOf('/') + 1);
}

static QString md5Of(const QString& path, bool* ok)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *ok = false;
        return QString();
    }
    QCryptographicHash hash(QCryptographicHash::Md5);
    *ok = hash.addData(&file);
    return QString::fromLatin1(hash.result().toHex());
}

SyncEngine::SyncEngine(DriveClient* client, SyncConfig config, QObject* parent)
    : QObject(parent), m_client(client), m_config(std::move(config))
{
    m_config.localRoot = QDir::cleanPath(m_config.localRoot);
    if (m_config.deviceLabel.isEmpty()) {
        m_config.deviceLabel = QSysInfo::machineHostName();
    }
}

QString SyncEngine::manifestPath() const
{
    return m_config.localRoot + "/.drivesync/manifest.json";
}

QString SyncEngine::localTrashPath() const
{
    return m_config.localRoot + "/.drivesync/trash";
}

QString SyncEngine::abs(const QString& relPath) const
{
    return m_config.localRoot + '/' + relPath;
}

QString SyncEngine::conflictCopyName(const QString& path, const QString& label, const QString& device, const QDateTime& when)
{
    const QString dir = parentDir(path);
    const QString name = fileName(path);
    const int dot = name.lastIndexOf('.');
    const QString base = dot > 0 ? name.left(dot) : name;
    const QString ext = dot > 0 ? name.mid(dot) : QString();

    QStringList parts { label };
    if (!device.isEmpty()) {
        parts << device;
    }
    parts << when.toString("yyyy-MM-dd HHmm");

    const QString copy = QStringLiteral("%1 (%2)%3").arg(base, parts.join(' '), ext);
    return dir.isEmpty() ? copy : dir + '/' + copy;
}

QString SyncEngine::uniqueConflictPath(const QString& path) const
{
    const QString first = conflictCopyName(path, m_config.conflictLabel, m_config.deviceLabel, m_clock());
    QString candidate = first;
    for (int i = 2; QFileInfo::exists(abs(candidate)) || m_remote.contains(candidate)
         || m_manifest.entries.contains(candidate); ++i) {
        const int dot = first.lastIndexOf('.');
        candidate = dot > first.lastIndexOf('/') + 1
                    ? QStringLiteral("%1 %2%3").arg(first.left(dot)).arg(i).arg(first.mid(dot))
                    : QStringLiteral("%1 %2").arg(first).arg(i);
    }
    return candidate;
}

bool SyncEngine::isExcluded(const QString& relPath) const
{
    const QStringList segments = relPath.split('/');
    for (const QString& s : segments) {
        if (s.startsWith('.')) {
            return true;
        }
    }

    const QString name = segments.last();
    for (const QString& pattern : m_config.excludePatterns) {
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pattern),
                                    QRegularExpression::CaseInsensitiveOption);
        if (re.match(name).hasMatch()) {
            return true;
        }
    }
    return false;
}

bool SyncEngine::isSyncedFile(const QString& relPath) const
{
    if (isExcluded(relPath)) {
        return false;
    }
    if (m_config.includePatterns.isEmpty()) {
        return true;
    }

    const QString name = relPath.mid(relPath.lastIndexOf('/') + 1);
    for (const QString& pattern : m_config.includePatterns) {
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pattern),
                                    QRegularExpression::CaseInsensitiveOption);
        if (re.match(name).hasMatch()) {
            return true;
        }
    }
    return false;
}

QStringList SyncEngine::remoteFolders() const
{
    QStringList folders;
    for (auto it = m_remoteDirs.keyBegin(); it != m_remoteDirs.keyEnd(); ++it) {
        if (!it->isEmpty()) {
            folders << *it;
        }
    }
    folders.sort();
    return folders;
}

bool SyncEngine::removeFromDevice(const QString& localRoot, const QString& relPath, QString* error)
{
    const QString root = QDir::cleanPath(localRoot);
    const QString manifestFile = root + "/.drivesync/manifest.json";
    SyncManifest manifest;
    manifest.load(manifestFile);

    const QString path = root + '/' + relPath;
    const QFileInfo info(path);
    const auto entry = manifest.entries.constFind(relPath);
    if (!info.exists()) {
        manifest.entries.remove(relPath);
        return manifest.save(manifestFile);
    }

    // Only a copy of what is on Drive can go: same size and time as at the last sync, or same content
    bool same = entry != manifest.entries.cend() && entry->localSize == info.size()
                && entry->localMtimeMs == info.lastModified().toMSecsSinceEpoch();
    if (!same && entry != manifest.entries.cend()) {
        bool ok = false;
        same = md5Of(path, &ok) == entry->baseMd5 && ok;
    }
    if (!same) {
        if (error) {
            *error = QStringLiteral("it has changes that are not on Drive yet");
        }
        return false;
    }

    if (!QFile::remove(path)) {
        if (error) {
            *error = QStringLiteral("cannot delete the file");
        }
        return false;
    }
    manifest.entries.remove(relPath);
    return manifest.save(manifestFile);
}

bool SyncEngine::relocateLocal(const QString& localRoot, const QString& fromRelPath, const QString& toRelPath, QString* error)
{
    const QString root = QDir::cleanPath(localRoot);
    const QString manifestFile = root + "/.drivesync/manifest.json";
    SyncManifest manifest;
    manifest.load(manifestFile);

    const QString from = root + '/' + fromRelPath;
    const QString to = root + '/' + toRelPath;
    if (QFileInfo::exists(from)) {
        if (QFileInfo::exists(to)) {
            if (error) {
                *error = QStringLiteral("'%1' exists already").arg(toRelPath);
            }
            return false;
        }
        QDir().mkpath(QFileInfo(to).absolutePath());
        if (!QDir().rename(from, to)) {
            if (error) {
                *error = QStringLiteral("cannot move '%1'").arg(fromRelPath);
            }
            return false;
        }
    }

    // The file itself, or everything under the folder
    QHash<QString, ManifestEntry> moved;
    for (auto it = manifest.entries.begin(); it != manifest.entries.end();) {
        if (it.key() == fromRelPath || it.key().startsWith(fromRelPath + '/')) {
            ManifestEntry entry = it.value();
            const QString newPath = toRelPath + it.key().mid(fromRelPath.size());
            const QFileInfo info(root + '/' + newPath);
            if (info.exists()) {
                entry.localMtimeMs = info.lastModified().toMSecsSinceEpoch(); // a rename may touch it
            }
            moved.insert(newPath, entry);
            it = manifest.entries.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = moved.cbegin(); it != moved.cend(); ++it) {
        manifest.entries.insert(it.key(), it.value());
    }
    return manifest.save(manifestFile);
}

// ---------------------------------------------------------------------------------------------------------------------
// Run

void SyncEngine::run()
{
    if (m_running) {
        return;
    }
    m_running = true;
    m_report = SyncReport();
    m_remote.clear();
    m_local.clear();
    m_queue.clear();
    m_duplicateRemote.clear();

    m_manifest.load(manifestPath());
    checkRoot();
}

//! The folder must be reachable with the signed-in account before its contents are trusted: Drive answers a list
//! of the children of a folder that the account cannot see with no files and no error, which would look like an
//! empty folder (and could make the local copies look deleted).
void SyncEngine::checkRoot()
{
    m_client->getFile(m_config.remoteRootId, [this](Result<DriveFile> result) {
        if (!result.ok()) {
            if (result.error.httpStatus == 404) {
                m_report.errors << QStringLiteral(
                    "This Google account cannot see the Drive folder. Ask its owner to share it with this account "
                    "(as Editor), then open the folder with the link they shared.");
            } else {
                m_report.errors << QStringLiteral("Cannot open the Drive folder: %1").arg(result.error.toString());
            }
            m_report.aborted = true;
            finish();
            return;
        }

        const DriveFile& root = *result.value;
        if (root.isShortcut() && !root.shortcutTargetId.isEmpty() && root.shortcutTargetId != m_config.remoteRootId) {
            // A shortcut to the shared folder ("Add shortcut to Drive"): sync the folder it points to
            m_config.remoteRootId = root.shortcutTargetId;
            checkRoot();
            return;
        }
        if (!root.isFolder()) {
            m_report.errors << QStringLiteral("The Drive link is not a folder: '%1'.").arg(root.name);
            m_report.aborted = true;
            finish();
            return;
        }
        if (root.trashed) {
            m_report.errors << QStringLiteral("The Drive folder '%1' is in the trash.").arg(root.name);
            m_report.aborted = true;
            finish();
            return;
        }
        if (!root.canAddChildren) {
            m_report.errors << QStringLiteral(
                "The Drive folder '%1' is shared with this account as Viewer: changes made here cannot be uploaded. "
                "Ask its owner to make you an Editor.").arg(root.name);
        }

        if (m_manifest.remoteRootId != m_config.remoteRootId) {
            // Another Drive folder: nothing from the old one is a valid base
            m_manifest.entries.clear();
            m_manifest.remoteRootId = m_config.remoteRootId;
        }

        listRemote();
    });
}

void SyncEngine::listRemote()
{
    m_remoteDirs.clear();
    m_remoteDirs.insert(QString(), m_config.remoteRootId);
    m_folderQueue = { { m_config.remoteRootId, QString() } };
    listNextRemoteFolder();
}

void SyncEngine::listNextRemoteFolder()
{
    if (m_folderQueue.isEmpty()) {
        planAndProcess();
        return;
    }

    const auto [folderId, relDir] = m_folderQueue.takeFirst();

    m_client->listChildren(folderId, [this, relDir = relDir](Result<QList<DriveFile> > result) {
        if (!result.ok()) {
            m_report.errors << QStringLiteral("Cannot list the Drive folder '%1': %2").arg(relDir, result.error.toString());
            m_report.aborted = true;
            finish();
            return;
        }

        for (const DriveFile& f : *result.value) {
            if (f.name.contains('/')) {
                m_report.skipped << QStringLiteral("%1/%2: '/' in a Drive name").arg(relDir, f.name);
                continue;
            }
            const QString rel = relDir.isEmpty() ? f.name : relDir + '/' + f.name;
            if (f.isGoogleNative() || (f.isFolder() ? isExcluded(rel) : !isSyncedFile(rel))) {
                continue;
            }

            if (f.isFolder()) {
                if (m_remoteDirs.contains(rel)) {
                    m_report.skipped << rel + ": more than one Drive folder with this name";
                    continue;
                }
                m_remoteDirs.insert(rel, f.id);
                m_folderQueue.append({ f.id, rel });
            } else if (m_remote.contains(rel) || m_duplicateRemote.contains(rel)) {
                // Drive allows duplicate names; a file system does not. Leave the path alone until it is fixed.
                m_remote.remove(rel);
                if (!m_duplicateRemote.contains(rel)) {
                    m_duplicateRemote.insert(rel);
                    m_report.skipped << rel + ": more than one Drive file with this name";
                }
            } else {
                m_remote.insert(rel, f);
            }
        }

        listNextRemoteFolder();
    });
}

bool SyncEngine::scanLocal()
{
    QDir().mkpath(m_config.localRoot);
    const QDir root(m_config.localRoot);

    QDirIterator it(m_config.localRoot, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString rel = root.relativeFilePath(path);
        if (!isSyncedFile(rel)) {
            continue;
        }

        const QFileInfo info(path);
        LocalFile local;
        local.size = info.size();
        local.mtimeMs = info.lastModified().toMSecsSinceEpoch();

        const auto base = m_manifest.entries.constFind(rel);
        if (base != m_manifest.entries.cend() && base->localSize == local.size && base->localMtimeMs == local.mtimeMs) {
            local.md5 = base->baseMd5; // unchanged since the last sync
        } else {
            bool ok = false;
            local.md5 = md5Of(path, &ok);
            if (!ok) {
                m_report.skipped << rel + ": cannot read the file";
                m_duplicateRemote.insert(rel); // keep the path out of the plan, so it is not deleted remotely
                continue;
            }
        }
        m_local.insert(rel, local);
    }
    return true;
}

//! A file moved or renamed on Drive (by another device, or on the web) keeps its id: the local copy follows it,
//! instead of being deleted at the old path and listed as new at the other one
void SyncEngine::followRemoteMoves()
{
    QHash<QString, QString> pathById;
    for (auto it = m_remote.cbegin(); it != m_remote.cend(); ++it) {
        if (!it->id.isEmpty()) {
            pathById.insert(it->id, it.key());
        }
    }

    const QString root = QDir::cleanPath(m_config.localRoot);
    const QHash<QString, ManifestEntry> entries = m_manifest.entries;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        const QString& from = it.key();
        if (it->fileId.isEmpty() || m_remote.contains(from)) {
            continue;
        }
        const QString to = pathById.value(it->fileId);
        if (to.isEmpty() || to == from || m_manifest.entries.contains(to)) {
            continue;
        }
        if (m_config.isOpenInApp && m_config.isOpenInApp(from)) {
            m_duplicateRemote.insert(from); // left alone, not deleted: it follows once closed
            m_report.skipped << from + ": open in the app";
            continue;
        }

        ManifestEntry entry = it.value();
        const QString fromAbs = root + '/' + from;
        const QString toAbs = root + '/' + to;
        if (QFileInfo::exists(fromAbs)) {
            if (QFileInfo::exists(toAbs)) {
                continue; // another file there: the plan decides as usual
            }
            QDir().mkpath(QFileInfo(toAbs).absolutePath());
            if (!QDir().rename(fromAbs, toAbs)) {
                m_duplicateRemote.insert(from);
                m_report.skipped << from + ": cannot follow its move on Drive";
                continue;
            }
            entry.localMtimeMs = QFileInfo(toAbs).lastModified().toMSecsSinceEpoch();
            ++m_report.moved;
        }
        m_manifest.entries.remove(from);
        m_manifest.entries.insert(to, entry);
    }
}

void SyncEngine::planAndProcess()
{
    followRemoteMoves();
    scanLocal();

    QHash<QString, LocalState> local;
    for (auto it = m_local.cbegin(); it != m_local.cend(); ++it) {
        local.insert(it.key(), LocalState { it->md5 });
    }

    QHash<QString, RemoteState> remote;
    for (auto it = m_remote.cbegin(); it != m_remote.cend(); ++it) {
        remote.insert(it.key(), RemoteState { it->id, it->headRevisionId, it->md5 });
    }

    QHash<QString, ManifestEntry> base = m_manifest.entries;

    // Paths that cannot be compared safely stay out of this run
    for (const QString& path : std::as_const(m_duplicateRemote)) {
        local.remove(path);
        remote.remove(path);
        base.remove(path);
    }

    m_queue = SyncPlanner::plan(local, remote, base);

    if (m_config.onDemand) {
        // New on Drive and never on this device: listed, not downloaded, unless asked for
        m_queue.erase(std::remove_if(m_queue.begin(), m_queue.end(), [&](const PlannedItem& item) {
            return item.action == SyncAction::Download && !base.contains(item.path) && !local.contains(item.path)
                   && !(m_config.wanted && m_config.wanted(item.path));
        }), m_queue.end());
    }

    int deletions = 0;
    for (const PlannedItem& item : std::as_const(m_queue)) {
        if (item.action == SyncAction::DeleteLocal || item.action == SyncAction::DeleteRemote) {
            ++deletions;
        }
    }
    const int synced = m_manifest.entries.size();
    if (!m_config.allowMassDelete && deletions >= m_config.minDeletionsForGuard
        && deletions > m_config.maxDeleteShare * synced) {
        m_report.errors << QStringLiteral("Stopped: %1 of %2 synced files would be deleted. "
                                          "Check the folders, then allow it explicitly.").arg(deletions).arg(synced);
        for (const PlannedItem& item : std::as_const(m_queue)) {
            if (item.action == SyncAction::DeleteLocal) {
                m_report.heldDeletions << item.path + QStringLiteral(" (here)");
            } else if (item.action == SyncAction::DeleteRemote) {
                m_report.heldDeletions << item.path + QStringLiteral(" (on Drive)");
            }
        }
        m_report.aborted = true;
        m_queue.clear();
        finish();
        return;
    }

    processNext();
}

void SyncEngine::processNext()
{
    if (m_queue.isEmpty()) {
        finish();
        return;
    }

    const PlannedItem item = m_queue.takeFirst();
    emit itemStarted(item.path, item.action);
    process(item);
}

void SyncEngine::done(const QString& path, const QString& error)
{
    if (!error.isEmpty()) {
        m_report.errors << path + ": " + error;
    }
    // Queued, so long runs do not grow the stack
    QMetaObject::invokeMethod(this, &SyncEngine::processNext, Qt::QueuedConnection);
}

void SyncEngine::finish()
{
    if (!m_manifest.save(manifestPath())) {
        m_report.errors << "Cannot save " + manifestPath();
    }
    m_running = false;
    emit finished(m_report);
}

void SyncEngine::process(const PlannedItem& item)
{
    const QString& path = item.path;

    const bool changesLocalFile = item.action == SyncAction::Download || item.action == SyncAction::DeleteLocal
                                  || item.action == SyncAction::Conflict;
    if (changesLocalFile && m_config.isOpenInApp && m_config.isOpenInApp(path)) {
        m_report.skipped << path + ": open in the app";
        done(path);
        return;
    }

    switch (item.action) {
    case SyncAction::None:
        done(path);
        return;
    case SyncAction::Adopt:
        record(path, m_remote.value(path));
        done(path);
        return;
    case SyncAction::Forget:
        m_manifest.entries.remove(path);
        done(path);
        return;
    case SyncAction::Download:
        if (!localUnchangedSinceScan(path)) {
            m_report.skipped << path + ": changed locally during the sync";
            done(path);
            return;
        }
        download(path, m_remote.value(path), [this, path]() { done(path); });
        return;
    case SyncAction::UploadNew:
        uploadNew(path, [this, path]() { done(path); });
        return;
    case SyncAction::UploadUpdate:
        uploadUpdate(path);
        return;
    case SyncAction::DeleteLocal:
        deleteLocal(path);
        return;
    case SyncAction::DeleteRemote:
        deleteRemote(path);
        return;
    case SyncAction::Conflict:
        resolveConflict(path);
        return;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Actions. Each one ends with done(): directly on failure, through `then` on success.

bool SyncEngine::localUnchangedSinceScan(const QString& path) const
{
    const QFileInfo info(abs(path));
    const auto scanned = m_local.constFind(path);
    if (scanned == m_local.cend()) {
        return !info.exists();
    }
    return info.exists() && info.size() == scanned->size && info.lastModified().toMSecsSinceEpoch() == scanned->mtimeMs;
}

void SyncEngine::record(const QString& path, const DriveFile& remote)
{
    // Stats from the scan when the content was read then (uploads, adopt): if the file changed after the scan,
    // the stats will not match and the next run hashes it again. Stats from disk when we just wrote it.
    ManifestEntry entry { remote.id, remote.headRevisionId, remote.md5, -1, -1 };
    const auto scanned = m_local.constFind(path);
    if (scanned != m_local.cend()) {
        entry.localSize = scanned->size;
        entry.localMtimeMs = scanned->mtimeMs;
    } else {
        const QFileInfo info(abs(path));
        entry.localSize = info.size();
        entry.localMtimeMs = info.lastModified().toMSecsSinceEpoch();
    }
    m_manifest.entries.insert(path, entry);
}

void SyncEngine::download(const QString& path, const DriveFile& remote, std::function<void()> then)
{
    m_client->download(remote.id, abs(path), [=](Result<QString> result) {
        if (!result.ok()) {
            done(path, "download failed: " + result.error.toString());
            return;
        }
        if (!remote.md5.isEmpty() && *result.value != remote.md5) {
            done(path, "download corrupted (checksum mismatch)");
            return;
        }
        m_local.remove(path); // the file on disk is new: take its stats from disk
        record(path, remote);
        ++m_report.downloaded;
        then();
    });
}

void SyncEngine::uploadNew(const QString& path, std::function<void()> then)
{
    ensureRemoteDir(parentDir(path), [=](const QString& folderId, const DriveError& error) {
        if (folderId.isEmpty()) {
            done(path, "cannot create the Drive folder: " + error.toString());
            return;
        }
        m_client->createFile(folderId, fileName(path), abs(path), [=](Result<DriveFile> result) {
            if (!result.ok()) {
                done(path, "upload failed: " + result.error.toString());
                return;
            }
            m_remote.insert(path, *result.value);
            record(path, *result.value);
            ++m_report.uploaded;
            then();
        });
    });
}

void SyncEngine::uploadUpdate(const QString& path)
{
    const ManifestEntry base = m_manifest.entries.value(path);

    // Optimistic check: the plan was made from a listing that may be minutes old
    m_client->getFile(base.fileId, [=](Result<DriveFile> current) {
        if (!current.ok() && current.error.httpStatus == 404) {
            m_manifest.entries.remove(path);
            uploadNew(path, [this, path]() { done(path); });
            return;
        }
        if (!current.ok()) {
            done(path, current.error.toString());
            return;
        }

        const DriveFile remote = *current.value;
        if (remote.trashed) {
            m_manifest.entries.remove(path);
            uploadNew(path, [this, path]() { done(path); });
            return;
        }
        if (remote.headRevisionId != base.baseRevision) {
            m_remote.insert(path, remote);
            resolveConflict(path);
            return;
        }
        if (remote.locked && m_config.canLiftLock && m_config.canLiftLock(remote)) {
            m_client->setLocked(remote.id, false, QString(), [=](Result<DriveFile> unlocked) {
                if (!unlocked.ok()) {
                    done(path, "cannot unlock: " + unlocked.error.toString());
                    return;
                }
                m_client->updateContent(base.fileId, abs(path), [=](Result<DriveFile> result) {
                    if (!result.ok()) {
                        done(path, "upload failed: " + result.error.toString());
                        return;
                    }
                    m_remote.insert(path, *result.value);
                    record(path, *result.value);
                    ++m_report.uploaded;
                    done(path);
                });
            });
            return;
        }
        if (remote.locked) {
            m_report.skipped << QStringLiteral("%1: locked on Drive%2").arg(path,
                                                                           remote.lockReason.isEmpty() ? QString()
                                                                           : " (" + remote.lockReason + ")");
            done(path);
            return;
        }

        m_client->updateContent(base.fileId, abs(path), [=](Result<DriveFile> result) {
            if (!result.ok()) {
                done(path, "upload failed: " + result.error.toString());
                return;
            }
            m_remote.insert(path, *result.value);
            record(path, *result.value);
            ++m_report.uploaded;
            done(path);
        });
    });
}

void SyncEngine::deleteLocal(const QString& path)
{
    if (!localUnchangedSinceScan(path)) {
        m_report.skipped << path + ": changed locally during the sync";
        done(path);
        return;
    }

    const QString target = localTrashPath() + '/' + m_clock().toString("yyyyMMdd-HHmmss") + '/' + path;
    QDir().mkpath(QFileInfo(target).absolutePath());
    if (!QFile::rename(abs(path), target)) {
        done(path, "cannot move the local file to " + target);
        return;
    }

    m_manifest.entries.remove(path);
    ++m_report.deletedLocal;
    done(path);
}

void SyncEngine::deleteRemote(const QString& path)
{
    const ManifestEntry base = m_manifest.entries.value(path);

    m_client->getFile(base.fileId, [=](Result<DriveFile> current) {
        if (!current.ok() && current.error.httpStatus == 404) {
            m_manifest.entries.remove(path);
            done(path);
            return;
        }
        if (!current.ok()) {
            done(path, current.error.toString());
            return;
        }
        if (current.value->trashed) {
            m_manifest.entries.remove(path);
            done(path);
            return;
        }
        if (current.value->headRevisionId != base.baseRevision) {
            // Changed on Drive after the listing: bring it back instead of deleting it
            download(path, *current.value, [this, path]() { done(path); });
            return;
        }

        m_client->trash(base.fileId, [=](Result<DriveFile> result) {
            if (!result.ok()) {
                done(path, "cannot move the Drive file to the trash: " + result.error.toString());
                return;
            }
            m_manifest.entries.remove(path);
            m_remote.remove(path);
            ++m_report.deletedRemote;
            done(path);
        });
    });
}

void SyncEngine::resolveConflict(const QString& path)
{
    if (m_config.conflictPolicy == ConflictPolicy::ReportOnly) {
        m_report.conflicts << path;
        done(path);
        return;
    }

    if (!localUnchangedSinceScan(path)) {
        m_report.skipped << path + ": changed locally during the sync";
        done(path);
        return;
    }

    // The remote version keeps the name, the local version becomes a copy next to it, on both sides.
    const QString copy = uniqueConflictPath(path);
    if (!QFile::rename(abs(path), abs(copy))) {
        done(path, "cannot rename the local file to " + copy);
        return;
    }
    m_local.insert(copy, m_local.take(path)); // same content and stats, new name

    download(path, m_remote.value(path), [=]() {
        uploadNew(copy, [=]() {
            m_report.conflicts << copy;
            done(path);
        });
    });
}

void SyncEngine::ensureRemoteDir(const QString& relDir, std::function<void(const QString&, const DriveError&)> then)
{
    const auto known = m_remoteDirs.constFind(relDir);
    if (known != m_remoteDirs.cend()) {
        then(*known, DriveError());
        return;
    }

    ensureRemoteDir(parentDir(relDir), [=](const QString& parentId, const DriveError& error) {
        if (parentId.isEmpty()) {
            then(QString(), error);
            return;
        }
        m_client->createFolder(parentId, fileName(relDir), [=](Result<DriveFile> result) {
            if (!result.ok()) {
                then(QString(), result.error);
                return;
            }
            m_remoteDirs.insert(relDir, result.value->id);
            then(result.value->id, DriveError());
        });
    });
}
