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
import QtQuick

import Muse.Ui
import Muse.UiComponents

//! The right button in "Arrange": the options of what is under the pointer
ContextMenuLoader {
    id: root

    required property var tool

    // The values of FreeBlocksTool::InsertType
    readonly property int typeStaff: 1
    readonly property int typeFreeStaff: 2
    readonly property int typeText: 3
    readonly property int typeShape: 4
    readonly property int typeLine: 5

    function openAt(viewPos) {
        root.show(viewPos, root.makeItems())
    }

    //! A property of the selected objects, with the values to choose
    function choice(title, key, values) {
        const current = root.tool.object[key]
        return {
            id: key,
            title: title,
            subitems: values.map(function(v) {
                const isCurrent = typeof v.value === "number" ? Math.abs(current - v.value) < 0.001 : current === v.value
                return { id: "set:" + key + ":" + JSON.stringify(v.value), title: v.title, checkable: true, checked: isCurrent }
            })
        }
    }

    function check(title, key) {
        return { id: "set:" + key + ":" + JSON.stringify(!root.tool.object[key]), title: title, checkable: true, checked: root.tool.object[key] === true }
    }

    function number(value, decimals) {
        return Number(value).toLocaleString(Qt.locale(), "f", decimals)
    }

    function clipboardItems() {
        return [
            { id: "cut", title: qsTrc("notation", "Cut"), icon: IconCode.CUT },
            { id: "copy", title: qsTrc("global", "Copy"), icon: IconCode.COPY },
            { id: "paste", title: qsTrc("notation", "Paste"), icon: IconCode.PASTE, enabled: root.tool.canPaste },
            { id: "duplicate", title: qsTrc("notation", "Duplicate") },
            { id: "delete", title: qsTrc("global", "Delete"), icon: IconCode.DELETE_TANK }
        ]
    }

    function placeItems() {
        const count = root.tool.selectionCount
        let items = [
            { id: "alignMenu", title: qsTrc("notation", "Align"), subitems: [
                { id: "align:left", title: qsTrc("notation", "Align left"), icon: IconCode.ALIGN_LEFT },
                { id: "align:center", title: qsTrc("notation", "Align to the center"), icon: IconCode.ALIGN_HORIZONTAL_CENTER },
                { id: "align:right", title: qsTrc("notation", "Align right"), icon: IconCode.ALIGN_RIGHT },
                { id: "align:top", title: qsTrc("notation", "Align to the top"), icon: IconCode.ALIGN_TOP },
                { id: "align:middle", title: qsTrc("notation", "Align to the middle"), icon: IconCode.ALIGN_VERTICAL_CENTER },
                { id: "align:bottom", title: qsTrc("notation", "Align to the bottom") },
                {},
                { id: "align:horizontally", title: qsTrc("notation", "Distribute horizontally"), enabled: count > 2 },
                { id: "align:vertically", title: qsTrc("notation", "Distribute vertically"), enabled: count > 2 }
            ] }
        ]
        if (root.tool.hasObject) {
            items.push({ id: "orderMenu", title: qsTrc("notation", "Order"), subitems: [
                { id: "order:front", title: qsTrc("notation", "Bring to front") },
                { id: "order:forward", title: qsTrc("notation", "Bring forward") },
                { id: "order:backward", title: qsTrc("notation", "Send backward") },
                { id: "order:back", title: qsTrc("notation", "Send to back") }
            ] })
        }
        if (root.tool.canGroup) {
            items.push({ id: "group", title: qsTrc("notation", "Group (Ctrl+G)") })
        }
        if (root.tool.canUngroup) {
            items.push({ id: "ungroup", title: qsTrc("notation", "Ungroup (Ctrl+Shift+G)") })
        }
        if (root.tool.canSelectBelow) {
            items.push({ id: "below", title: qsTrc("notation", "Select what is below") })
        }
        return items
    }

    function pageItems() {
        return [
            { id: "paste", title: qsTrc("notation", "Paste"), icon: IconCode.PASTE, enabled: root.tool.canPaste },
            { id: "selectAll", title: qsTrc("notation", "Select all") },
            {},
            { id: "insert:" + root.typeStaff, title: qsTrc("notation", "Draw a staff"), icon: IconCode.SCORE },
            { id: "insert:" + root.typeFreeStaff, title: qsTrc("notation", "Free staff"), icon: IconCode.CLOCK },
            { id: "insert:" + root.typeText, title: qsTrc("notation", "Text"), icon: IconCode.TEXT_FRAME },
            { id: "image", title: qsTrc("notation", "Insert Image"), icon: IconCode.IMAGE_MOUNTAINS },
            {},
            { id: "addPage", title: qsTrc("notation", "New blank page"), icon: IconCode.PLUS },
            { id: "duplicatePage", title: qsTrc("notation", "Duplicate this page") },
            { id: "removePage", title: qsTrc("notation", "Delete this page"), enabled: root.tool.pagesCount > 1 },
            {},
            { id: "grid", title: qsTrc("notation", "Show grid"), checkable: true, checked: root.tool.gridVisible },
            { id: "musicGrid", title: qsTrc("notation", "Show the grid of the music"), checkable: true, checked: root.tool.musicGridVisible }
        ]
    }

    function blockItems() {
        let parts = root.tool.blockParts.map(function(part) {
            return { id: "part:" + part.id, title: part.name, checkable: true, checked: part.shown }
        })
        parts.push({})
        parts.push({ id: "instruments", title: qsTrc("notation", "Add or change instruments…") })
        return [
            { id: "music", title: qsTrc("notation", "Write the music"), icon: IconCode.EDIT },
            { id: "partsMenu", title: qsTrc("notation", "Instruments"), subitems: parts },
            { id: "measuresMenu", title: qsTrc("notation", "Add measures"), subitems: [1, 2, 3, 4, 8, 12, 16].map(function(n) {
                return { id: "measures:" + n, title: String(n) }
            }) },
            { id: "meters", title: qsTrc("notation", "Meters of the instruments…"), enabled: !root.tool.blockFreeTime },
            { id: "freeTime", title: qsTrc("notation", "Without measures"), checkable: true, checked: root.tool.blockFreeTime },
            {}
        ]
    }

    function objectItems() {
        const object = root.tool.object
        const single = root.tool.selectionCount === 1
        let items = []

        if (object.image) {
            if (single) {
                items.push({ id: "crop", title: qsTrc("notation", "Crop") })
            }
            items.push({ id: "removeCrop", title: qsTrc("notation", "Remove the crop"), enabled: object.cropped })
            items.push({ id: "proportions", title: qsTrc("notation", "Restore the proportions") })
            if (single) {
                items.push({ id: "replaceImage", title: qsTrc("notation", "Replace the image…"), icon: IconCode.IMAGE_MOUNTAINS })
            }
            items.push({})
        } else if (single && (object.type === root.typeText || object.type === root.typeShape)) {
            items.push({ id: "text", title: qsTrc("notation", "Edit the text"), icon: IconCode.EDIT })
            if (object.type === root.typeText || object.hasText) {
                items.push(root.check(qsTrc("notation", "Bold"), "bold"))
                items.push(root.check(qsTrc("notation", "Italic"), "italic"))
                items.push(root.check(qsTrc("notation", "Underline"), "underline"))
                items.push(root.choice(qsTrc("notation", "Alignment of the text"), "align", [
                    { value: 0, title: qsTrc("notation", "Align left") },
                    { value: 1, title: qsTrc("notation", "Center") },
                    { value: 2, title: qsTrc("notation", "Align right") }
                ]))
            }
            items.push({})
        }

        if (!object.image && object.type !== root.typeText) {
            items.push(root.choice(qsTrc("notation", "Line width"), "lineWidth", [0.1, 0.2, 0.3, 0.5, 0.8, 1, 1.5, 2, 3, 5].map(function(w) {
                return { value: w, title: qsTrc("notation", "%1 mm").arg(root.number(w, 1)) }
            })))
            items.push(root.choice(qsTrc("notation", "Line style"), "dash", [
                { value: 0, title: qsTrc("notation", "Solid") },
                { value: 1, title: qsTrc("notation", "Dashed") },
                { value: 2, title: qsTrc("notation", "Dotted") },
                { value: 3, title: qsTrc("notation", "Dash and dot") }
            ]))
        }
        items.push(root.choice(qsTrc("notation", "Transparency"), "opacity", [0, 10, 25, 50, 75, 90].map(function(t) {
            return { value: 1 - t / 100, title: t + "%" }
        })))
        items.push(root.check(qsTrc("notation", "Shadow"), "shadow"))
        items.push(root.check(qsTrc("notation", "Behind the music"), "behind"))
        items.push(root.check(qsTrc("notation", "On every page"), "everyPage"))
        items.push({})
        return items
    }

    function makeItems() {
        if (root.tool.selectionCount === 0) {
            return root.pageItems()
        }
        const items = root.tool.hasBlock ? root.blockItems() : root.tool.hasObject ? root.objectItems() : []
        return items.concat(root.placeItems(), [{}], root.clipboardItems())
    }

    onHandleMenuItem: function(itemId) {
        const at = itemId.indexOf(":")
        const action = at < 0 ? itemId : itemId.substring(0, at)
        const value = itemId.substring(at + 1)
        const tool = root.tool
        // After the menu is closed: some of these open a window, or take the focus
        Qt.callLater(function() {
            switch (action) {
            case "set": {
                const colon = value.indexOf(":")
                tool.setObjectProperty(value.substring(0, colon), JSON.parse(value.substring(colon + 1)))
                break
            }
            case "cut": tool.cut(); break
            case "copy": tool.copy(); break
            case "paste": tool.paste(); break
            case "duplicate": tool.duplicateSelection(); break
            case "delete": tool.removeSelection(); break
            case "align": tool.align(value); break
            case "order": tool.changeOrder(value); break
            case "group": tool.group(); break
            case "ungroup": tool.ungroup(); break
            case "below": tool.selectBelow(); break
            case "selectAll": tool.selectAll(); break
            case "insert": tool.insertType = Number(value); break
            case "image": tool.insertImage(); break
            case "addPage": tool.addPage(); break
            case "duplicatePage": tool.duplicatePage(); break
            case "removePage": tool.removePage(); break
            case "grid": tool.gridVisible = !tool.gridVisible; break
            case "musicGrid": tool.musicGridVisible = !tool.musicGridVisible; break
            case "music": tool.writeMusic(); break
            case "part": {
                const part = tool.blockParts.find(function(p) { return p.id === value })
                tool.setBlockPartShown(value, !part.shown)
                break
            }
            case "instruments": tool.selectInstruments(); break
            case "measures": tool.addMeasures(Number(value)); break
            case "meters": tool.openMeters(); break
            case "freeTime": tool.blockFreeTime = !tool.blockFreeTime; break
            case "crop": tool.cropping = true; break
            case "removeCrop": tool.removeCrop(); break
            case "proportions": tool.restoreImageProportions(); break
            case "replaceImage": tool.replaceImage(); break
            case "text": tool.startTextEditing(); break
            }
        })
    }
}
