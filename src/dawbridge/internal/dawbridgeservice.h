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
#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include "async/asyncable.h"
#include "modularity/ioc.h"

#include "actions/iactionsdispatcher.h"
#include "audio/main/iaudioconfiguration.h"
#include "context/iglobalcontext.h"
#include "global/iglobalconfiguration.h"
#include "playback/iplaybackcontroller.h"
#include "ui/imainwindow.h"

class QTcpSocket;
class QWindow;

namespace mu::dawbridge {
//! The app's side of the ScoreBridge plugin (services/scorebridge/plugin/source/bridge.h has the protocol).
//!
//! Started by the plugin with, in the environment: SCOREBRIDGE_PORT and SCOREBRIDGE_TOKEN (where the plugin listens,
//! and the password), SCOREBRIDGE_FILE (the score's file, in a temporary folder of the plugin), SCOREBRIDGE_NAME
//! (the DAW track). Then:
//! - after every change, the score is saved to its file (no questions: the DAW's project is where it is kept) and
//!   sent to the plugin with its MIDI export, which is what the plugin plays on the DAW's clock;
//! - the playback cursor follows the DAW;
//! - the window shows, hides or lives in the plugin's window as the plugin's editor opens and closes;
//! - when the plugin goes (track removed, DAW closed) the app quits, without asking to save.
//!
//! Every start, DAW mode or not, writes where this app and its SoundFonts are, for the plugin to find
//! (<config>/ScoreBridge/musescore.txt; see services/scorebridge/plugin/source/config.h).
class DawBridgeService : public QObject, public muse::Contextable, public muse::async::Asyncable
{
    Q_OBJECT

    muse::GlobalInject<muse::IGlobalConfiguration> globalConfiguration;
    muse::GlobalInject<muse::audio::IAudioConfiguration> audioConfiguration;
    muse::ContextInject<context::IGlobalContext> globalContext = { this };
    muse::ContextInject<muse::actions::IActionsDispatcher> dispatcher = { this };
    muse::ContextInject<muse::ui::IMainWindow> mainWindow = { this };
    muse::ContextInject<playback::IPlaybackController> playbackController = { this };

public:
    explicit DawBridgeService(const muse::modularity::ContextPtr& iocCtx);
    ~DawBridgeService() override;

    void readEnvironment();
    void init();
    void deinit();

    bool isActive() const { return m_port > 0; }

private:
    void writeInstallInfo();
    void connectToPlugin();
    void onReadyRead();
    void handleFrame(char type, const QByteArray& payload);
    void send(char type, const QByteArray& payload);

    void onProjectChanged();
    void schedulePush();
    void push();
    QByteArray midiOf() const;

    void show(quintptr embedInto);
    void hide();
    void embed(quintptr host);
    void unembed();
    void followPosition(double tick, bool playing);
    void quitApp();

    int m_port = 0;
    QByteArray m_token;
    QString m_file;
    QString m_name;

    QTcpSocket* m_socket = nullptr;
    QByteArray m_inbox;
    bool m_hello = false;
    bool m_quitting = false;
    bool m_pushing = false;
    QTimer m_pushTimer;
    QTimer m_retryTimer;
    int m_connectTries = 0;

    QPointer<QWindow> m_hostWindow;   // the plugin's window, while embedded (Windows)
    bool m_embedded = false;
    double m_lastTick = -1;
};
}
