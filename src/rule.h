// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <functional>
#include <limits>

// Seconds since 1970 as a clock on the wall counts them, without any time zone: every day has 86400.
using Civil = qint64;
constexpr qint64 Day = 86400;

namespace Days
{
struct Date { int year, month, day; };
Civil from(int year, int month, int day); // days since 1970
Date to(Civil day);
int inMonth(int year, int month);
inline int weekday(Civil day) { return int((day % 7 + 10) % 7); } // 0 is Monday
inline Civil of(Civil time) { return time >= 0 ? time / 86400 : -((86399 - time) / 86400); }
}

// A repetition (RRULE of RFC 5545), and the times it gives.
class Rule
{
public:
    enum Freq { Secondly, Minutely, Hourly, Daily, Weekly, Monthly, Yearly };
    static constexpr Civil Forever = std::numeric_limits<Civil>::max() / 4;
    static constexpr int MostCount = 10'000; // a rule that ends after more than these doesn't end

    static Rule read(const QByteArray &text); // see good
    QByteArray text() const; // what was read, with the changes to the fields; parts that it doesn't know are kept

    // Every time from `from` to `to`, both included, in order; `use` returns false to stop.
    // The start counts as the first one, as the RFC says, also when the rule doesn't give it.
    // False when it gave up, as a rule can be made to give nothing for ever.
    bool each(Civil start, bool wholeDays, Civil from, Civil to, const std::function<bool(Civil)> &use) const;
    Civil last(Civil start, bool wholeDays) const; // or Forever

    bool good = false; // else there is something in it that can't be computed
    Freq freq = Daily;
    int interval = 1, count = 0; // 0: without
    Civil until = Forever; // on the clock of the event: who reads it converts it
    QByteArray untilText; // as it is written
    int weekStart = 0;
    struct Day { int nth, day; };
    QList<Day> days;
    QList<int> months, weeks, yearDays, monthDays, hours, minutes, seconds, positions;

private:
    struct Times;
    bool dayFits(Civil day, const Days::Date &date, int startDay, const Days::Date &start) const;
    QList<QByteArray> m_other; // parts as they came
};
