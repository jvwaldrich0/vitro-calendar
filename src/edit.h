// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ical.h"

#include <QJsonObject>
#include <optional>

// What the person wants an event to be. What isn't given stays as it is.
struct Wish {
    std::optional<QString> title, place, notes;
    bool timed = false; // the times are given
    bool whole = false;
    Civil start = 0, end = 0; // on the clock of `zone`; of whole days the first one and the last one
    QTimeZone zone;
    std::optional<QJsonObject> repeat; // see Edit::rule(); empty: only once
    std::optional<QList<int>> reminders; // minutes before; of whole days, before their midnight

    static Wish read(const QJsonObject &fields, const QTimeZone &local, QString *problem);
};

// Changes an event as text, and leaves everything that it isn't about as it was.
namespace Edit
{
enum Scope { One, Onwards, All };

struct Result {
    QString problem;
    int lost = 0; // so many changed ones of the series have no place any more: nothing was done, ask first
    QByteArray ics; // empty: nothing is left of it
    QByteArray other; // the new series, when it was cut in two
    QByteArray key; // of what was changed, as it is now
};

QByteArray create(const Wish &wish, const QTimeZone &local, qint64 now, QString *problem);
Result change(const QByteArray &ics, const QByteArray &key, Scope scope, const Wish &wish, const QTimeZone &local, qint64 now, bool force = false);
Result remove(const QByteArray &ics, const QByteArray &key, Scope scope, const QTimeZone &local, qint64 now);
QByteArray withUid(const QByteArray &ics, const QString &uid);
QString newUid();

// {freq: daily, weekly, monthly, yearly; interval; days: [0 is Monday]; by: day, last, nth, lastNth; count; until: YYYY-MM-DD}
QJsonObject rule(const Event &event, const QTimeZone &local); // {other: the rule as it is written} when it is more than that
QList<int> reminders(const Event &event, int *others = nullptr); // in minutes; and how many can't be said so
}
