// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ical.h"

#include <QHash>

// Files with many events in them.
namespace Bundle
{
struct One {
    QString uid;
    QByteArray ics; // it alone, with the zones it uses
};
struct Events {
    QList<One> all; // each UID once
    QString name, problem;
};
constexpr qsizetype MostBytes = 60'000'000;
constexpr int MostEvents = 100'000;

Events split(const QByteArray &file); // slow with a big one: not where somebody waits
QByteArray join(const QList<QByteArray> &events, const QString &name);
}
