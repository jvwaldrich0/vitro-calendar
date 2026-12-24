// SPDX-License-Identifier: GPL-3.0-or-later
#include "rule.h"

#include <algorithm>

// From Howard Hinnant's description of the civil calendar (public domain): exact for every year.
Civil Days::from(int y, int m, int d)
{
    y -= m <= 2;
    const Civil era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400), doy = (153u * unsigned(m + (m > 2 ? -3 : 9)) + 2) / 5 + unsigned(d) - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + Civil(doe) - 719468;
}

Days::Date Days::to(Civil z)
{
    z += 719468;
    const Civil era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = unsigned(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int month = int(mp < 10 ? mp + 3 : mp - 9);
    return {int(yoe + era * 400) + (month <= 2), month, int(doy - (153 * mp + 2) / 5 + 1)};
}

int Days::inMonth(int year, int month)
{
    static constexpr int length[]{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0) ? 29 : length[month - 1];
}

namespace
{
constexpr const char *Names[]{"SECONDLY", "MINUTELY", "HOURLY", "DAILY", "WEEKLY", "MONTHLY", "YEARLY"};
constexpr const char *WeekDays[]{"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
constexpr int MostSteps = 100'000; // days or times looked at without finding one

int weekdayOf(const QByteArray &name)
{
    for (int i = 0; i < 7; ++i)
        if (name == WeekDays[i])
            return i;
    return -1;
}

bool numbers(const QByteArray &text, int low, int high, bool negative, QList<int> &out)
{
    const auto all = text.split(',');
    for (const QByteArray &one : all) {
        bool ok;
        const int n = one.toInt(&ok);
        if (!ok || !((n >= low && n <= high) || (negative && n >= -high && n <= -1)))
            return false;
        if (!out.contains(n))
            out << n;
    }
    std::sort(out.begin(), out.end());
    return true;
}

bool has(const QList<int> &list, int n, int length) // from the front, or from the back
{
    return list.contains(n) || list.contains(n - length - 1);
}

// The number of the week that a day is in, and how many weeks that year has; weeks belong to the year with most of their days.
std::pair<int, int> weekOf(Civil day, int year, int weekStart)
{
    const auto first = [&](int y) { // the first day of week 1
        const Civil jan4 = Days::from(y, 1, 4);
        return jan4 - (Days::weekday(jan4) - weekStart + 7) % 7;
    };
    Civil begin = first(year), end = first(year + 1);
    if (day < begin) {
        end = begin;
        begin = first(year - 1);
    } else if (day >= end) {
        begin = end;
        end = first(year + 2);
    }
    return {int((day - begin) / 7) + 1, int((end - begin) / 7)};
}
}

Rule Rule::read(const QByteArray &text)
{
    Rule r;
    bool ok = true, freq = false;
    const auto parts = text.trimmed().toUpper().split(';');
    for (const QByteArray &part : parts) {
        if (part.isEmpty())
            continue;
        const qsizetype eq = part.indexOf('=');
        const QByteArray name = part.left(eq).trimmed(), value = part.mid(eq + 1).trimmed();
        if (name == "FREQ") {
            const auto it = std::find_if(std::begin(Names), std::end(Names), [&](const char *n) { return value == n; });
            freq = it != std::end(Names);
            r.freq = freq ? Freq(it - std::begin(Names)) : Daily;
        } else if (name == "INTERVAL") {
            r.interval = value.toInt(&ok);
            ok = ok && r.interval > 0;
        } else if (name == "COUNT") {
            const qint64 n = value.toLongLong(&ok);
            ok = ok && n > 0;
            r.count = n > MostCount ? 0 : int(n);
            if (n > MostCount)
                r.m_other << part;
        } else if (name == "UNTIL") {
            r.untilText = value;
        } else if (name == "WKST") {
            r.weekStart = weekdayOf(value);
            ok = r.weekStart >= 0;
        } else if (name == "BYDAY") {
            const auto all = value.split(',');
            for (const QByteArray &one : all) {
                const QByteArray n = one.chopped(qMin<qsizetype>(2, one.size()));
                bool number = true;
                const Day day{n.isEmpty() ? 0 : n.toInt(&number), weekdayOf(one.right(2))};
                ok = ok && number && day.day >= 0 && qAbs(day.nth) <= 53 && (n.isEmpty() || day.nth);
                r.days << day;
            }
        } else if (name == "BYMONTH") {
            ok = numbers(value, 1, 12, false, r.months);
        } else if (name == "BYWEEKNO") {
            ok = numbers(value, 1, 53, true, r.weeks);
        } else if (name == "BYYEARDAY") {
            ok = numbers(value, 1, 366, true, r.yearDays);
        } else if (name == "BYMONTHDAY") {
            ok = numbers(value, 1, 31, true, r.monthDays);
        } else if (name == "BYHOUR") {
            ok = numbers(value, 0, 23, false, r.hours);
        } else if (name == "BYMINUTE") {
            ok = numbers(value, 0, 59, false, r.minutes);
        } else if (name == "BYSECOND") {
            ok = numbers(value, 0, 60, false, r.seconds);
        } else if (name == "BYSETPOS") {
            ok = numbers(value, 1, 366, true, r.positions);
        } else {
            r.m_other << part;
            ok = name.startsWith("X-") || part == "RSCALE=GREGORIAN" || part == "SKIP=OMIT"; // another calendar would give other days
        }
        if (!ok)
            break;
    }
    r.good = ok && freq;
    return r;
}

QByteArray Rule::text() const
{
    QByteArrayList out{QByteArray("FREQ=") + Names[freq]};
    const auto list = [&](const char *name, const QList<int> &all) {
        if (all.isEmpty())
            return;
        QByteArrayList items;
        for (int n : all)
            items << QByteArray::number(n);
        out << name + ('=' + items.join(','));
    };
    if (!untilText.isEmpty())
        out << "UNTIL=" + untilText;
    if (count)
        out << "COUNT=" + QByteArray::number(count);
    if (interval != 1)
        out << "INTERVAL=" + QByteArray::number(interval);
    list("BYSECOND", seconds);
    list("BYMINUTE", minutes);
    list("BYHOUR", hours);
    if (!days.isEmpty()) {
        QByteArrayList items;
        for (const Day &day : days)
            items << (day.nth ? QByteArray::number(day.nth) : QByteArray()) + WeekDays[day.day];
        out << "BYDAY=" + items.join(',');
    }
    list("BYMONTHDAY", monthDays);
    list("BYYEARDAY", yearDays);
    list("BYWEEKNO", weeks);
    list("BYMONTH", months);
    list("BYSETPOS", positions);
    if (weekStart)
        out << QByteArray("WKST=") + WeekDays[weekStart];
    return (out + m_other).join(';');
}

bool Rule::dayFits(Civil day, const Days::Date &date, int startDay, const Days::Date &start) const
{
    if (!months.isEmpty() && !months.contains(date.month))
        return false;
    const int length = Days::inMonth(date.year, date.month), weekday = Days::weekday(day);
    if (!monthDays.isEmpty() && !has(monthDays, date.day, length))
        return false;
    if (!yearDays.isEmpty()) {
        const Civil first = Days::from(date.year, 1, 1);
        if (!has(yearDays, int(day - first) + 1, int(Days::from(date.year + 1, 1, 1) - first)))
            return false;
    }
    if (!weeks.isEmpty()) {
        const auto [number, all] = weekOf(day, date.year, weekStart);
        if (!has(weeks, number, all))
            return false;
    }
    if (!days.isEmpty()) {
        const bool inYear = freq == Yearly && months.isEmpty(), counted = (freq == Yearly && weeks.isEmpty()) || freq == Monthly;
        const bool any = std::any_of(days.begin(), days.end(), [&](const Day &d) {
            if (d.day != weekday)
                return false;
            if (!d.nth || !counted)
                return true;
            const Civil first = inYear ? Days::from(date.year, 1, 1) : day - date.day + 1;
            const int at = int(day - first), all = inYear ? int(Days::from(date.year + 1, 1, 1) - first) : length;
            return d.nth > 0 ? at / 7 + 1 == d.nth : (all - 1 - at) / 7 + 1 == -d.nth;
        });
        if (!any)
            return false;
    }
    // what the rule doesn't say is as in the start
    if (freq >= Weekly && days.isEmpty() && monthDays.isEmpty() && yearDays.isEmpty()) {
        if (freq == Weekly || !weeks.isEmpty())
            return weekday == startDay;
        return date.day == start.day && (freq == Monthly || !months.isEmpty() || date.month == start.month);
    }
    return true;
}

bool Rule::each(Civil start, bool wholeDays, Civil from, Civil to, const std::function<bool(Civil)> &use) const
{
    if (!good) // as an event that doesn't repeat, which is better than none
        return start < from || start > to || use(start), true;
    to = qMin(to, until);
    const Civil startDay = Days::of(start);
    const int clock = int(start - startDay * 86400), startWeekday = Days::weekday(startDay);
    const Days::Date first = Days::to(startDay);
    int left = count ? count : -1, steps = 0;
    bool given = false; // the start
    const auto give = [&](Civil time) { // false to stop
        if (time > to)
            return false;
        if (time < start || (given && time == start))
            return true;
        if (left == 0)
            return false;
        if (left > 0)
            --left;
        steps = 0;
        given = given || time == start;
        return time < from || use(time);
    };
    if (from <= start || count) { // it is one of them, whatever the rule says
        if (!give(start))
            return true;
    }
    if (count)
        from = qMax(from, start); // each one has to be counted
    const Civil skip = count ? start : qMax(start, from); // else nothing before this is looked at

    // the times of a day; with a rule by hours or less they are chosen one by one below
    QList<int> times;
    const auto combine = [&](const QList<int> &h, const QList<int> &m, const QList<int> &s) {
        QList<int> out;
        for (int hour : h)
            for (int minute : m)
                for (int second : s)
                    out << hour * 3600 + minute * 60 + qMin(second, 59);
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    };
    const auto or_ = [](const QList<int> &list, int other) { return list.isEmpty() ? QList<int>{other} : list; };
    const QList<int> allMinutes = or_(minutes, clock / 60 % 60), allSeconds = or_(seconds, clock % 60);
    if (wholeDays)
        times = {0};
    else if (freq >= Daily)
        times = combine(or_(hours, clock / 3600), allMinutes, allSeconds);

    const auto choose = [&](const QList<Civil> &set) { // what BYSETPOS leaves of it
        if (positions.isEmpty()) {
            for (Civil time : set)
                if (!give(time))
                    return false;
            return true;
        }
        QList<Civil> some;
        for (int position : positions)
            if (const qsizetype i = position > 0 ? position - 1 : set.size() + position; i >= 0 && i < set.size() && !some.contains(set[i]))
                some << set[i];
        std::sort(some.begin(), some.end());
        for (Civil time : some)
            if (!give(time))
                return false;
        return true;
    };

    if (freq >= Daily || wholeDays) {
        const Freq by = wholeDays ? qMax(freq, Daily) : freq;
        const Civil week = startDay - (startWeekday - weekStart + 7) % 7; // the week of the start
        const Civil month = first.year * 12 + first.month - 1;
        const Days::Date near = Days::to(Days::of(skip));
        // the period where to begin: a multiple of the interval, and never after the first one that is wanted
        Civil k = by == Yearly ? near.year - first.year : by == Monthly ? near.year * 12 + near.month - 1 - month : by == Weekly ? (Days::of(skip) - week) / 7 : Days::of(skip) - startDay;
        k = qMax<Civil>(0, k / interval - 1);
        for (;; ++k) {
            const Civil n = k * interval;
            Civil begin, end;
            if (by == Yearly) {
                if (first.year + n > 9999)
                    return true;
                begin = Days::from(int(first.year + n), 1, 1);
                end = Days::from(int(first.year + n + 1), 1, 1);
            } else if (by == Monthly) {
                const Civil m = month + n;
                if (m / 12 > 9999)
                    return true;
                begin = Days::from(int(m / 12), int(m % 12) + 1, 1);
                end = begin + Days::inMonth(int(m / 12), int(m % 12) + 1);
            } else {
                begin = by == Weekly ? week + n * 7 : startDay + n;
                end = begin + (by == Weekly ? 7 : 1);
            }
            if (begin * 86400 > to)
                return true;
            if (steps > MostSteps)
                return false;
            QList<Civil> set;
            Days::Date date = Days::to(begin);
            for (Civil day = begin; day < end; ++day) {
                ++steps;
                if (dayFits(day, date, startWeekday, first))
                    for (int time : std::as_const(times))
                        set << day * 86400 + time;
                if (++date.day > Days::inMonth(date.year, date.month)) {
                    date.day = 1;
                    if (++date.month > 12) {
                        date.month = 1;
                        ++date.year;
                    }
                }
            }
            if (!choose(set))
                return true;
        }
    }

    const Civil unit = freq == Hourly ? 3600 : freq == Minutely ? 60 : 1, step = unit * interval, origin = start - start % unit - (start % unit < 0 ? unit : 0);
    const auto jump = [&](Civil past) { return origin + (past - origin + step - 1) / step * step; }; // the first period from there on
    for (Civil period = origin + qMax<Civil>(0, (skip - origin) / step - 1) * step; period <= to;) {
        if (++steps > MostSteps)
            return false;
        const Civil day = Days::of(period);
        const int at = int(period - day * 86400), hour = at / 3600, minute = at / 60 % 60;
        if (!dayFits(day, Days::to(day), startWeekday, first)) {
            period = jump((day + 1) * 86400);
            continue;
        }
        if (!hours.isEmpty() && !hours.contains(hour)) {
            period = jump(day * 86400 + (hour + 1) * 3600);
            continue;
        }
        if (freq < Hourly && !minutes.isEmpty() && !minutes.contains(minute)) {
            period = jump(period - period % 60 + 60);
            continue;
        }
        QList<Civil> set;
        if (freq == Secondly) {
            if (seconds.isEmpty() || seconds.contains(at % 60))
                set << period;
        } else {
            const QList<int> clocks = combine({hour}, freq == Hourly ? allMinutes : QList<int>{minute}, allSeconds);
            for (int one : clocks)
                set << day * 86400 + one;
        }
        if (!choose(set))
            return true;
        period += step;
    }
    return true;
}

Civil Rule::last(Civil start, bool wholeDays) const
{
    if (!good)
        return start;
    if (!count)
        return until;
    Civil at = start;
    return each(start, wholeDays, start, Forever, [&](Civil time) { at = time; return true; }) ? at : Forever;
}
