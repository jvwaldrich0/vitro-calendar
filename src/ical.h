// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "zone.h"

#include <QDate>
#include <QMap>
#include <QString>
#include <QStringList>

QByteArray stamp(Civil time); // 20261224T093000
QByteArray dayKey(Civil time); // 20261224

// A line of iCalendar, or of vCard, as it came: what isn't understood is written back letter by letter.
struct Line {
    QByteArray raw; // unfolded
    QByteArray name() const; // in capitals
    QByteArray value() const; // as it is written
    QString text() const; // of a TEXT: without the backslashes
    QByteArray parameter(const char *name) const;
    static Line text(const QByteArray &name, const QString &value);
    static QByteArray escape(const QString &text);
    static QString plain(const QByteArray &escaped);

private:
    qsizetype colon() const;
};

struct Part {
    QByteArray name; // VCALENDAR, VEVENT
    QList<Line> lines;
    QList<Part> parts;

    const Line *line(const char *name) const;
    QByteArray value(const char *name) const;
    QString text(const char *name) const;
    void remove(const char *name);
    void set(const Line &line); // in the place of the ones with its name
    void put(const char *name, const QString &text); // away when it is empty
    QByteArray bytes() const;

    // The components at the top. An empty list, and why, when it isn't one.
    static QList<Part> read(const QByteArray &bytes, QString *problem = nullptr);
};

struct When {
    bool valid = false, day = false; // day: a DATE
    Civil civil = 0;
    Zone zone;
    QByteArray zoneName; // as it is written, for names that aren't known
    bool lost = false; // nobody knows its zone: it is read as the time here
};

struct Alarm {
    bool absolute = false, fromEnd = false;
    qint64 at = 0; // seconds: since 1970, or from the start or the end
    int days = 0; // of a trigger in days or weeks, which are of the calendar and not of 24 hours
    int again = 0;
    qint64 every = 0;
    qint64 seen = 0; // somebody dealt with it on another device, until this moment
};

// One VEVENT, understood.
struct Event {
    const Part *part = nullptr;
    When start, end, instead; // instead: the one of the series that this replaces (RECURRENCE-ID)
    bool onwards = false; // and all after it
    bool cancelled = false;
    qint64 length = 0; // seconds, exact; days when it is of whole days
    int nominalDays = 0; // of a DURATION in days
    QList<Rule> rules;
    QList<When> more, except;
    QList<qint64> moreLength; // of `more`, -1 without one of its own
    QList<Alarm> alarms;
    bool strange = false; // a repetition that can't be computed
    bool whole() const { return start.day; }
};

struct Occurrence {
    QByteArray key; // which one of the series
    int event = 0; // in Series::events
    bool whole = false;
    qint64 start = 0, end = 0; // moments, without whole days
    Civil first = 0, last = 0; // days here, both included
};

// Everything with the same UID: an event, its repetitions and the ones that were changed.
class Series
{
public:
    static constexpr int MostEach = 1500; // times of one series that are shown together

    Series() = default;
    explicit Series(const QByteArray &ics); // see good()
    explicit Series(const Part &calendar);
    Series(const Series &) = delete;
    Series &operator=(const Series &) = delete;

    bool good() const { return !m_events.isEmpty(); }
    QString problem() const { return m_problem; }
    const Part &calendar() const { return m_calendar; }
    const QList<Event> &events() const { return m_events; }
    const Event *master() const { return m_master < 0 ? nullptr : &m_events[m_master]; }
    QString uid() const { return m_uid; }
    bool repeats() const { return m_master >= 0 && (!m_events[m_master].rules.isEmpty() || !m_events[m_master].more.isEmpty()); }

    // Those that touch a day from `from` to `to`, where the computer is. False when there were more than can be shown.
    bool each(Civil from, Civil to, const QTimeZone &local, const std::function<void(const Occurrence &)> &use, bool cancelled = false) const;
    // One by its key: also when it was moved far away.
    bool find(const QByteArray &key, const QTimeZone &local, Occurrence *out) const;
    // The moments that it can touch, with room for other time zones.
    std::pair<qint64, qint64> span() const;
    // And those at which it can remind; (0, -1) without reminders.
    std::pair<qint64, qint64> remindSpan() const;
    QList<qint64> reminders(const Occurrence &occurrence, const QTimeZone &local) const; // moments

    static QByteArray key(const When &when, const QTimeZone &local);
    When read(const Line &line) const; // DTSTART and the like
    static qint64 duration(const QByteArray &text, int *days = nullptr, bool *ok = nullptr);

private:
    void understand();
    QList<When> readAll(const Line &line, QList<qint64> *lengths = nullptr) const;
    Occurrence make(int event, Civil start, qint64 length, const QByteArray &key, const QTimeZone &local) const;
    bool walk(Civil from, Civil to, const QTimeZone &local, const std::function<bool(const Occurrence &)> &use) const;
    Part m_calendar;
    QMap<QByteArray, Zone> m_zones;
    QList<Event> m_events;
    int m_master = -1;
    QString m_uid, m_problem;
};
