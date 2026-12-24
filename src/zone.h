// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "rule.h"

#include <QTimeZone>
#include <memory>

// What a VTIMEZONE says, for names that nobody else knows.
struct Observance {
    int from = 0, to = 0; // seconds ahead of UTC, before and since its onset
    Civil start = 0;
    bool repeats = false;
    Rule rule; // its end is in UTC here
    QList<Civil> more;
};

// From the clock on the wall to the moment, and back.
class Zone
{
public:
    enum Kind { Floating, Utc, Named, Own }; // Floating: wherever the computer is
    Zone() = default;
    static Zone utc();
    static Zone named(const QTimeZone &zone);
    static Zone own(const QList<Observance> &observances);
    static QTimeZone find(const QByteArray &id); // also what Windows and old programs call them; invalid when it isn't known

    Kind kind() const { return m_kind; }
    QTimeZone named() const { return m_named; }
    // Local is the zone of the computer. An hour that is skipped is an hour later, one that comes twice is the first one.
    qint64 moment(Civil time, const QTimeZone &local) const;
    Civil civil(qint64 moment, const QTimeZone &local) const;

private:
    int ahead(qint64 when, bool isMoment) const;
    Kind m_kind = Floating;
    QTimeZone m_named;
    std::shared_ptr<const QList<Observance>> m_own;
};
