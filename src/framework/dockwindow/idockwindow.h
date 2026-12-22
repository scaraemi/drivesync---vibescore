/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-CLA-applies
 *
 * MuseScore
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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
#ifndef MUSE_DOCK_IDOCKWINDOW_H
#define MUSE_DOCK_IDOCKWINDOW_H

#include <QQuickItem>
#include <QString>

#include "async/channel.h"
#include "async/notification.h"

class QPoint;

namespace muse::dock {
class DockPageView;
class IDockWindow
{
public:
    virtual ~IDockWindow() = default;

    virtual bool isDockOpen(const QString& dockName) const = 0;
    virtual void setDockOpen(const QString& dockName, bool open) = 0;
    virtual void toggleDock(const QString& dockName) = 0;

    virtual async::Channel<QStringList> docksOpenStatusChanged() const = 0;

    virtual bool isDockFloating(const QString& dockName) const = 0;
    virtual void toggleDockFloating(const QString& dockName) = 0;

    virtual DockPageView* currentPage() const = 0;
    virtual QQuickItem& asItem() const = 0;

    virtual void restoreDefaultLayout() = 0;

    //! Focus mode: only the score is shown (no panels, toolbars, menu or status bar), full screen.
    //! Leaving it brings back what was shown before.
    virtual bool isFocusMode() const { return false; }
    virtual void setFocusMode(bool /*on*/) {}
    virtual async::Notification focusModeChanged() const { return async::Notification(); }

    //! Focus mode keeps the panels (palettes, properties, layout...): they can still be moved, or floated
    virtual bool focusModeKeepsPanels() const { return false; }
    virtual void setFocusModeKeepsPanels(bool /*keep*/) {}
};
}

#endif // MUSE_DOCK_IDOCKWINDOW_H
