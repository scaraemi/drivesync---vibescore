/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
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

#include "instrumentname.h"

#include "measure.h"
#include "part.h"
#include "staff.h"
#include "style/style.h"
#include "system.h"

#include "log.h"

using namespace mu;
using namespace mu::engraving;

namespace mu::engraving {
//---------------------------------------------------------
//   longInstrumentStyle
//---------------------------------------------------------

static const ElementStyle longInstrumentStyle {
};

//---------------------------------------------------------
//   shortInstrumentStyle
//---------------------------------------------------------

static const ElementStyle shortInstrumentStyle {
};

//---------------------------------------------------------
//   InstrumentName
//---------------------------------------------------------

InstrumentName::InstrumentName(System* s)
    : TextBase(ElementType::INSTRUMENT_NAME, s, TextStyleType::INSTRUMENT_LONG, ElementFlag::NOTHING)
{
    setFlag(ElementFlag::MOVABLE, true);
    setInstrumentNameType(InstrumentNameType::LONG);
}

//---------------------------------------------------------
//   instrumentNameTypeName
//---------------------------------------------------------

String InstrumentName::instrumentNameTypeName() const
{
    return instrumentNameType() == InstrumentNameType::SHORT ? u"short" : u"long";
}

//---------------------------------------------------------
//   setInstrumentNameType
//---------------------------------------------------------

void InstrumentName::setInstrumentNameType(const String& s)
{
    if (s == u"short") {
        setInstrumentNameType(InstrumentNameType::SHORT);
    } else if (s == u"long") {
        setInstrumentNameType(InstrumentNameType::LONG);
    } else {
        LOGD("InstrumentName::setSubtype: unknown <%s>", muPrintable(s));
    }
}

String InstrumentName::offsetKey() const
{
    const std::vector<InstrumentName*>& names = m_sysStaff->instrumentNames;
    const size_t index = std::find(names.begin(), names.end(), this) - names.begin();
    return String(u"%1:%2:").arg(String::number(size_t(part()->id().toUint64())), String::number(index));
}

PointF InstrumentName::userOffset() const
{
    const MeasureBase* mb = system() && !system()->measures().empty() ? system()->first() : nullptr;
    if (!mb || !m_sysStaff || !part()) {
        return PointF();
    }
    const String& offsets = mb->freeBlockDataMeasure()->instrumentNameOffsets();
    if (offsets.empty()) {
        return PointF();
    }
    const String key = offsetKey();
    for (const String& offset : offsets.split(u',')) {
        if (offset.startsWith(key)) {
            const StringList values = offset.split(u':');
            if (values.size() == 4) {
                return PointF(values.at(2).toDouble(), values.at(3).toDouble()) * style().spatium();
            }
        }
    }
    return PointF();
}

void InstrumentName::undoChangeProperty(Pid id, const PropertyValue& v, PropertyFlags ps)
{
    const MeasureBase* mb = system() && !system()->measures().empty() ? system()->first() : nullptr;
    if (id != Pid::OFFSET || !mb || !m_sysStaff || !part()) {
        TextBase::undoChangeProperty(id, v, ps);
        return;
    }

    MeasureBase* data = const_cast<MeasureBase*>(mb->freeBlockDataMeasure());
    const PointF offset = (v.value<PointF>() - propertyDefault(Pid::OFFSET).value<PointF>()) / style().spatium();
    const String key = offsetKey();
    StringList offsets;
    for (const String& other : data->instrumentNameOffsets().split(u',')) {
        if (!other.empty() && !other.startsWith(key)) {
            offsets << other;
        }
    }
    if (!offset.isNull()) {
        offsets << key + String::number(offset.x(), 3) + u":" + String::number(offset.y(), 3);
    }
    data->undoChangeProperty(Pid::INSTRUMENT_NAME_OFFSETS, offsets.join(u","));
}

void InstrumentName::endDrag(EditData& ed)
{
    if (ed.getData(this)) {
        undoChangeProperty(Pid::OFFSET, offset(), PropertyFlags::NOSTYLE);
    }
}

double InstrumentName::largestStaffSpatium() const
{
    if (systemFlag() || (explicitParent() && parentItem()->systemFlag())) {
        return style().spatium();
    }

    // Get spatium for instrument names from largest staff of part,
    // instead of staff it is attached to
    Part* p = part();
    if (!part()) {
        return style().spatium();
    }
    double largestSpatium = 0;
    for (Staff* s: p->staves()) {
        double sp = s->spatium(tick());
        if (sp > largestSpatium) {
            largestSpatium = sp;
        }
    }
    return largestSpatium;
}

//---------------------------------------------------------
//   setInstrumentNameType
//---------------------------------------------------------

void InstrumentName::setInstrumentNameType(InstrumentNameType st)
{
    m_instrumentNameType = st;
    if (st == InstrumentNameType::SHORT) {
        setTextStyleType(TextStyleType::INSTRUMENT_SHORT);
        initElementStyle(&shortInstrumentStyle);
    } else {
        setTextStyleType(TextStyleType::INSTRUMENT_LONG);
        initElementStyle(&longInstrumentStyle);
    }
}

//---------------------------------------------------------
//   getProperty
//---------------------------------------------------------

PropertyValue InstrumentName::getProperty(Pid id) const
{
    switch (id) {
    case Pid::INAME_LAYOUT_POSITION:
        return m_layoutPos;
    default:
        return TextBase::getProperty(id);
    }
}

//---------------------------------------------------------
//   setProperty
//---------------------------------------------------------

bool InstrumentName::setProperty(Pid id, const PropertyValue& v)
{
    bool rv = true;
    switch (id) {
    case Pid::INAME_LAYOUT_POSITION:
        m_layoutPos = v.toInt();
        break;
    case Pid::VISIBLE:
        // not supported
        break;
    default:
        rv = TextBase::setProperty(id, v);
        break;
    }
    return rv;
}

//---------------------------------------------------------
//   propertyDefault
//---------------------------------------------------------

PropertyValue InstrumentName::propertyDefault(Pid id) const
{
    switch (id) {
    case Pid::INAME_LAYOUT_POSITION:
        return 0;
    default:
        return TextBase::propertyDefault(id);
    }
}
}
