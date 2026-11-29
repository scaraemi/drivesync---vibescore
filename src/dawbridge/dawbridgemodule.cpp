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
#include "dawbridgemodule.h"

#include "internal/dawbridgeservice.h"

using namespace mu::dawbridge;
using namespace muse;

std::string DawBridgeModule::moduleName() const
{
    return "dawbridge";
}

void DawBridgeModule::onInit(const IApplication::RunMode& mode)
{
    if (mode != IApplication::RunMode::GuiApp) {
        return;
    }
    // Early: the environment is read (and cleared, so other windows this app opens are plain MuseScore) before
    // anything starts another process
    m_service = std::make_shared<DawBridgeService>(iocContext());
    m_service->readEnvironment();
}

void DawBridgeModule::onAllInited(const IApplication::RunMode& mode)
{
    if (mode != IApplication::RunMode::GuiApp || !m_service) {
        return;
    }
    m_service->init();
}

void DawBridgeModule::onDeinit()
{
    if (m_service) {
        m_service->deinit();
    }
    m_service.reset();
}
