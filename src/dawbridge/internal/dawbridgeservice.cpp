/*
 * SPDX-License-Identifier: GPL-3.0-only
 * VibeScore - MuseScore Studio for mobile devices
 *
 * Copyright (C) 2026 VibeScore contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "dawbridgeservice.h"

#include <cmath>

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QWindow>

#include "actions/actiontypes.h"
#include "engraving/dom/score.h"
#include "notation/imasternotation.h"
#include "notation/inotation.h"
#include "project/inotationproject.h"

#ifdef DAWBRIDGE_HAS_MIDI
#include "importexport/midi/internal/midiexport/exportmidi.h"
#endif

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "log.h"

using namespace mu::dawbridge;
using namespace muse;

//! Must match services/scorebridge/plugin/source/version.h
static constexpr int PROTOCOL = 1;
static constexpr int PUSH_DELAY_MS = 700;

namespace {
QString envString(const char* name)
{
    return qEnvironmentVariable(name);
}

QString configDir()
{
#if defined(Q_OS_WIN)
    return QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) + "/ScoreBridge";
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + "/Library/Application Support/ScoreBridge";
#else
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (base.isEmpty()) {
        base = QDir::homePath() + "/.config";
    }
    return base + "/ScoreBridge";
#endif
}
}

DawBridgeService::DawBridgeService(const modularity::ContextPtr& iocCtx)
    : Contextable(iocCtx)
{
    m_pushTimer.setSingleShot(true);
    m_pushTimer.setInterval(PUSH_DELAY_MS);
    connect(&m_pushTimer, &QTimer::timeout, this, [this]() { push(); });
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, [this]() { connectToPlugin(); });
}

DawBridgeService::~DawBridgeService() = default;

void DawBridgeService::readEnvironment()
{
    m_port = envString("SCOREBRIDGE_PORT").toInt();
    m_token = envString("SCOREBRIDGE_TOKEN").toUtf8();
    m_file = envString("SCOREBRIDGE_FILE");
    m_name = envString("SCOREBRIDGE_NAME");
    if (m_port > 0 && envString("SCOREBRIDGE_PROTOCOL").toInt() != PROTOCOL) {
        LOGE() << "ScoreBridge plugin of another protocol: " << envString("SCOREBRIDGE_PROTOCOL");
    }
    // Scores this window opens in new windows (new processes) are not the plugin's
    for (const char* v : { "SCOREBRIDGE_PORT", "SCOREBRIDGE_TOKEN", "SCOREBRIDGE_FILE", "SCOREBRIDGE_PROTOCOL",
                           "SCOREBRIDGE_NAME" }) {
        qunsetenv(v);
    }
    if (m_token.isEmpty() || m_file.isEmpty()) {
        m_port = 0;
    }
}

void DawBridgeService::init()
{
    writeInstallInfo();
    if (!isActive()) {
        return;
    }
    LOGI() << "DAW mode: score " << m_file << ", plugin on port " << m_port;

    globalContext()->currentProjectChanged().onNotify(this, [this]() { onProjectChanged(); });
    onProjectChanged();
    connectToPlugin();
}

void DawBridgeService::deinit()
{
    if (!isActive()) {
        return;
    }
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->flush();
        m_socket->waitForBytesWritten(2000);
        m_socket->disconnectFromHost();
    }
}

void DawBridgeService::writeInstallInfo()
{
    QStringList lines;
    lines << "musescore=" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath());

    // MS Basic, under the app's data folder (Windows: <install>/sound, macOS: Contents/Resources/sound)
    const QString data = globalConfiguration()->appDataPath().toQString();
    QDirIterator it(data, { "MS Basic.sf3", "MS Basic.sf2" }, QDir::Files, QDirIterator::Subdirectories);
    if (it.hasNext()) {
        lines << "soundfont=" + QDir::toNativeSeparators(it.next());
    }
    for (const io::path_t& dir : audioConfiguration()->userSoundFontDirectories()) {
        lines << "soundfonts=" + QDir::toNativeSeparators(dir.toQString());
    }

    QDir().mkpath(configDir());
    QSaveFile f(configDir() + "/musescore.txt");
    if (f.open(QIODevice::WriteOnly)) {
        f.write(lines.join("\n").toUtf8() + "\n");
        f.commit();
    }
}

// ---- The connection ---------------------------------------------------------------------------------------------

void DawBridgeService::connectToPlugin()
{
    if (!m_socket) {
        m_socket = new QTcpSocket(this);
        m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(m_socket, &QTcpSocket::connected, this, [this]() {
            m_connectTries = 0;
            send('H', "protocol=" + QByteArray::number(PROTOCOL) + "\ntoken=" + m_token + "\npid="
                 + QByteArray::number(QCoreApplication::applicationPid()) + "\n");
            m_hello = true;
            push();   // the plugin gets the MIDI of what is open, even unchanged
        });
        connect(m_socket, &QTcpSocket::readyRead, this, [this]() { onReadyRead(); });
        connect(m_socket, &QTcpSocket::disconnected, this, [this]() {
            if (m_hello && !m_quitting) {
                // The plugin is gone (track deleted, DAW closed or crashed): its score is in the DAW's project
                LOGI() << "DAW mode: the plugin went, quitting";
                quitApp();
            }
            m_hello = false;
        });
        connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError err) {
            if (!m_hello && err != QAbstractSocket::RemoteHostClosedError && ++m_connectTries < 20) {
                m_retryTimer.start(500);
            }
        });
    }
    m_socket->connectToHost(QStringLiteral("127.0.0.1"), quint16(m_port));
}

void DawBridgeService::send(char type, const QByteArray& payload)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    QByteArray frame("SB");
    frame += type;
    frame += '\0';
    const quint32 n = quint32(payload.size());
    for (int i = 0; i < 4; ++i) {
        frame += char((n >> (8 * i)) & 0xFF);
    }
    m_socket->write(frame + payload);
}

void DawBridgeService::onReadyRead()
{
    m_inbox += m_socket->readAll();
    while (m_inbox.size() >= 8) {
        if (m_inbox[0] != 'S' || m_inbox[1] != 'B') {
            LOGE() << "DAW mode: bad data from the plugin";
            m_socket->abort();
            return;
        }
        const quint32 n = quint32(quint8(m_inbox[4])) | quint32(quint8(m_inbox[5])) << 8
                          | quint32(quint8(m_inbox[6])) << 16 | quint32(quint8(m_inbox[7])) << 24;
        if (quint32(m_inbox.size()) < 8 + n) {
            return;
        }
        const char type = m_inbox[2];
        const QByteArray payload = m_inbox.mid(8, int(n));
        m_inbox.remove(0, int(8 + n));
        handleFrame(type, payload);
    }
}

void DawBridgeService::handleFrame(char type, const QByteArray& payload)
{
    auto value = [&payload](const QByteArray& key) {
        for (const QByteArray& line : payload.split('\n')) {
            if (line.startsWith(key + "=")) {
                return line.mid(key.size() + 1);
            }
        }
        return QByteArray();
    };

    switch (type) {
    case 'V':
        show(quintptr(value("embed").toULongLong()));
        break;
    case 'D':
        hide();
        break;
    case 'P': {
        const QList<QByteArray> parts = payload.trimmed().split(' ');
        if (parts.size() >= 2) {
            followPosition(parts[0].toDouble(), parts[1] == "1");
        }
        break;
    }
    case 'N':
        m_name = QString::fromUtf8(payload);
        break;
    case 'X':
        quitApp();
        break;
    default:
        break;
    }
}

// ---- The score ----------------------------------------------------------------------------------------------------

void DawBridgeService::onProjectChanged()
{
    project::INotationProjectPtr project = globalContext()->currentProject();
    if (!project) {
        return;
    }
    // A new score (the plugin had none) gets the plugin's file at once: from now on it saves there silently
    if (project->isNewlyCreated() || project->path().empty()) {
        Ret ret = project->save(io::path_t(m_file), project::SaveMode::Save, false);
        if (!ret) {
            LOGE() << "DAW mode: could not save the new score to " << m_file << ": " << ret.toString();
        }
    }
    project->needSave().notification.onNotify(this, [this]() { schedulePush(); });
    project->saveComplited().onReceive(this, [this](const io::path_t&, project::SaveMode) {
        if (!m_pushing) {
            push();
        }
    });
    if (m_hello) {
        push();
    }
}

void DawBridgeService::schedulePush()
{
    project::INotationProjectPtr project = globalContext()->currentProject();
    if (!m_pushing && project && project->needSave().val) {
        m_pushTimer.start();
    }
}

void DawBridgeService::push()
{
    m_pushTimer.stop();
    project::INotationProjectPtr project = globalContext()->currentProject();
    if (!project || m_pushing) {
        return;
    }
    m_pushing = true;

    QByteArray mscz;
    const bool ours = project->path().toQString() == m_file || project->path().empty();
    if (ours) {
        // Saved where the plugin put it: no "save changes?" when the app quits
        if (project->needSave().val || project->path().empty()) {
            Ret ret = project->save(io::path_t(m_file), project::SaveMode::Save, false);
            if (!ret) {
                LOGE() << "DAW mode: save failed: " << ret.toString();
            }
        }
        QFile f(m_file);
        if (f.open(QIODevice::ReadOnly)) {
            mscz = f.readAll();
        }
    } else {
        // Another score opened in this window: it goes to the plugin too, but stays where it is on disk
        QBuffer buf(&mscz);
        buf.open(QIODevice::WriteOnly);
        project->writeToDevice(&buf);
    }
    m_pushing = false;

    if (!m_hello) {
        return;
    }
    if (!mscz.isEmpty()) {
        send('S', mscz);
    }
    const QByteArray midi = midiOf();
    if (!midi.isEmpty()) {
        send('M', midi);
    } else {
        send('E', QStringLiteral("L’editor di partiture non ha potuto esportare il MIDI della partitura").toUtf8());
    }
}

QByteArray DawBridgeService::midiOf() const
{
#ifdef DAWBRIDGE_HAS_MIDI
    notation::INotationPtr notation = globalContext()->currentMasterNotation()
                                      ? globalContext()->currentMasterNotation()->notation() : nullptr;
    if (!notation || !notation->elements() || !notation->elements()->msScore()) {
        return {};
    }
    engraving::Score* score = notation->elements()->msScore();
    QByteArray data;
    QBuffer buf(&data);
    buf.open(QIODevice::WriteOnly);
    // Repeats unrolled always: the plugin plays the timeline the DAW sees, which the cursor maps back
    iex::midi::ExportMidi exporter(score);
    if (!exporter.write(&buf, true, false, score->synthesizerState())) {
        return {};
    }
    return data;
#else
    return {};
#endif
}

// ---- The window ---------------------------------------------------------------------------------------------------

void DawBridgeService::show(quintptr embedInto)
{
    QWindow* w = mainWindow() ? mainWindow()->qWindow() : nullptr;
    if (!w) {
        return;
    }
#ifdef Q_OS_WIN
    if (embedInto) {
        embed(embedInto);
    } else {
        unembed();
    }
#else
    (void)embedInto;
#endif
    if (!m_embedded) {
        w->show();
        mainWindow()->requestShowOnFront();
    }
    send('W', QByteArray::number(quint64(w->winId())));
}

void DawBridgeService::hide()
{
    QWindow* w = mainWindow() ? mainWindow()->qWindow() : nullptr;
    if (!w) {
        return;
    }
    unembed();
    w->hide();
}

void DawBridgeService::embed(quintptr host)
{
#ifdef Q_OS_WIN
    QWindow* w = mainWindow()->qWindow();
    if (m_embedded && m_hostWindow && quintptr(m_hostWindow->winId()) == host) {
        w->show();
        return;
    }
    unembed();
    if (!IsWindow(reinterpret_cast<HWND>(host))) {
        return;
    }
    m_hostWindow = QWindow::fromWinId(WId(host));
    if (!m_hostWindow) {
        return;
    }
    if (w->windowState() != Qt::WindowNoState) {
        w->setWindowState(Qt::WindowNoState);
    }
    w->setParent(m_hostWindow);
    m_embedded = true;
    RECT rc;
    GetClientRect(reinterpret_cast<HWND>(host), &rc);
    w->show();
    SetWindowPos(reinterpret_cast<HWND>(w->winId()), nullptr, 0, 0, rc.right, rc.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
#else
    (void)host;
#endif
}

void DawBridgeService::unembed()
{
    if (!m_embedded) {
        return;
    }
    QWindow* w = mainWindow()->qWindow();
    w->setParent(nullptr);
    m_embedded = false;
    if (m_hostWindow) {
        delete m_hostWindow;   // the wrapper only: the plugin's window is not ours
    }
}

void DawBridgeService::followPosition(double tick, bool playing)
{
    if (!playing || !playbackController() || playbackController()->isPlaying()) {
        m_lastTick = -1;
        return;
    }
    if (std::abs(tick - m_lastTick) < 1) {
        return;
    }
    m_lastTick = tick;
    playbackController()->seekPlayedTick(int(tick), false);
}

void DawBridgeService::quitApp()
{
    if (m_quitting) {
        return;
    }
    m_quitting = true;
    push();   // the last changes, and nothing left to ask about
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->flush();
        m_socket->waitForBytesWritten(2000);
    }
    unembed();
    dispatcher()->dispatch("quit", actions::ActionData::make_arg1<bool>(false));
}
