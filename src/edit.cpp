// SPDX-License-Identifier: GPL-3.0-or-later
#include "edit.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <libical/ical.h>

using namespace Qt::StringLiterals;

namespace
{

Civil clockOf(Civil time)
{
    return time - Days::of(time) * Day;
}

QByteArray stampUtc(qint64 moment)
{
    return stamp(moment) + 'Z';
}

// A line for a time, written as `like` is.
Line timeLine(const QByteArray &name, Civil time, const When &like)
{
    if (like.day)
        return {name + ";VALUE=DATE:" + dayKey(time)};
    if (like.zone.kind() == Zone::Utc)
        return {name + ':' + stamp(time) + 'Z'};
    if (like.zoneName.isEmpty())
        return {name + ':' + stamp(time)};
    const bool quote = like.zoneName.contains(':') || like.zoneName.contains(';') || like.zoneName.contains(',');
    return {name + ";TZID=" + (quote ? '"' + like.zoneName + '"' : like.zoneName) + ':' + stamp(time)};
}

// The rules of a zone go along, for programs that don't know its name.
void bringZones(Part &calendar)
{
    QSet<QByteArray> there, used;
    for (const Part &part : std::as_const(calendar.parts)) {
        if (part.name == "VTIMEZONE")
            there << part.value("TZID");
        else if (part.name == "VEVENT")
            for (const Line &line : part.lines)
                if (line.name().startsWith("DT") || line.name().endsWith("DATE") || line.name() == "RECURRENCE-ID")
                    used << line.parameter("TZID");
    }
    for (const QByteArray &id : used - there) {
        icaltimezone_set_tzid_prefix("");
        icaltimezone *zone = QTimeZone::isTimeZoneIdAvailable(id) ? icaltimezone_get_builtin_timezone(id.constData()) : nullptr;
        icalcomponent *component = zone ? icaltimezone_get_component(zone) : nullptr;
        if (!component)
            continue;
        char *text = icalcomponent_as_ical_string_r(component);
        QList<Part> parts = Part::read(text);
        icalmemory_free_buffer(text);
        if (parts.isEmpty())
            continue;
        parts.first().set({"TZID:" + id});
        calendar.parts.prepend(parts.first());
    }
}

void touch(Part &event, qint64 now)
{
    event.set({"DTSTAMP:" + stampUtc(now)});
    event.set({"LAST-MODIFIED:" + stampUtc(now)});
    event.set({"SEQUENCE:" + QByteArray::number(event.value("SEQUENCE").toInt() + 1)});
}

bool plainAlarm(const Part &part)
{
    const Line *trigger = part.line("TRIGGER");
    const QByteArray action = part.value("ACTION").toUpper();
    bool ok = false;
    if (part.name == "VALARM" && trigger)
        Series::duration(trigger->value(), nullptr, &ok);
    return ok && (action == "DISPLAY" || action == "AUDIO") && !trigger->parameter("RELATED").toUpper().startsWith("END") && !part.line("REPEAT");
}

int minutesOf(const Part &alarm)
{
    return int(-Series::duration(alarm.value("TRIGGER")) / 60);
}

void setReminders(Part &event, const QList<int> &minutes)
{
    QList<int> wanted = minutes;
    event.parts.removeIf([&](const Part &part) { return plainAlarm(part) && wanted.removeAll(minutesOf(part)) == 0; });
    for (int before : std::as_const(wanted)) {
        const int all = qAbs(before), days = before > 0 && all % 1440 == 0 ? all / 1440 : 0;
        QByteArray trigger = before > 0 ? "-P" : "P";
        if (days)
            trigger += QByteArray::number(days) + 'D';
        else
            trigger += 'T' + (all % 60 ? QByteArray::number(all) + 'M' : QByteArray::number(all / 60) + 'H');
        event.parts << Part{"VALARM", {{"ACTION:DISPLAY"}, Line::text("DESCRIPTION", event.text("SUMMARY")), {"TRIGGER:" + trigger}}, {}};
    }
}

void setTexts(Part &event, const Wish &wish, const Part *usual = nullptr) // usual: only where it says the same as this one
{
    const auto put = [&](const char *name, const std::optional<QString> &text) {
        if (!text || (usual && event.text(name) != usual->text(name)))
            return;
        event.put(name, *text);
        if (qstrcmp(name, "DESCRIPTION") == 0) // the same text in HTML would go on saying the old one
            event.remove("X-ALT-DESC");
    };
    put("SUMMARY", wish.title);
    put("LOCATION", wish.place);
    put("DESCRIPTION", wish.notes);
}

// Writes the times, in the zone that the event has if it is the one that is meant. Gives back how the start is written.
When setTimes(Part &event, const Wish &wish, const When &old, const QTimeZone &local, Civil *start = nullptr)
{
    When like;
    like.valid = true;
    like.day = wish.whole;
    Civil from = wish.start, to = wish.end;
    if (!wish.whole) {
        const auto same = [&](const QTimeZone &a) { return a == wish.zone; };
        const bool keep = old.valid && !old.day && (old.zone.kind() == Zone::Named ? same(old.zone.named()) : old.zone.kind() == Zone::Utc ? same(QTimeZone::utc()) || same(local) : same(local));
        const Zone given = Zone::named(wish.zone);
        if (keep) {
            like.zone = old.zone;
            like.zoneName = old.lost ? QByteArray() : old.zoneName;
            if (old.zone.kind() != Zone::Floating) {
                from = old.zone.civil(given.moment(from, local), local);
                to = old.zone.civil(given.moment(to, local), local);
            }
        } else if (wish.zone == QTimeZone::utc()) {
            like.zone = Zone::utc();
        } else {
            like.zone = given;
            like.zoneName = wish.zone.id();
        }
    }
    event.set(timeLine("DTSTART", from, like));
    event.remove("DURATION");
    event.set(timeLine("DTEND", wish.whole ? to + Day : to, like));
    if (start)
        *start = from;
    return like;
}

Part *eventOf(Part &calendar, const Part &source, const Part *part) // the same one, in a copy
{
    return &calendar.parts[part - source.parts.constData()];
}

QByteArray write(const Part &calendar)
{
    Part out = calendar;
    out.remove("METHOD"); // it was a message; now it is kept
    bringZones(out);
    return out.bytes();
}

// {freq…} to a rule for an event that starts then
Rule ruleFrom(const QJsonObject &from, Civil start, bool whole, const Zone &zone, QString *problem)
{
    Rule rule;
    rule.good = true;
    const QString freq = from.value("freq"_L1).toString(), by = from.value("by"_L1).toString();
    const Days::Date date = Days::to(Days::of(start));
    const int weekday = Days::weekday(Days::of(start)), nth = (date.day - 1) / 7 + 1;
    rule.interval = qBound(1, from.value("interval"_L1).toInt(1), 999);
    if (freq == "daily"_L1) {
        rule.freq = Rule::Daily;
    } else if (freq == "weekly"_L1) {
        rule.freq = Rule::Weekly;
        const QJsonArray days = from.value("days"_L1).toArray();
        QList<int> all;
        for (const auto &day : days)
            if (day.toInt(-1) >= 0 && day.toInt() < 7 && !all.contains(day.toInt()))
                all << day.toInt();
        if (!all.contains(weekday)) // the first one is always one of them
            all << weekday;
        std::sort(all.begin(), all.end());
        for (int day : std::as_const(all))
            rule.days << Rule::Day{0, day};
        if (rule.interval > 1)
            rule.weekStart = qBound(0, from.value("weekStart"_L1).toInt(), 6);
    } else if (freq == "monthly"_L1 || freq == "yearly"_L1) {
        rule.freq = freq == "monthly"_L1 ? Rule::Monthly : Rule::Yearly;
        if (rule.freq == Rule::Yearly && !by.isEmpty() && by != "day"_L1)
            rule.months = {date.month};
        if (by == "last"_L1 && date.day == Days::inMonth(date.year, date.month))
            rule.monthDays = {-1};
        else if (by == "lastNth"_L1 && date.day + 7 > Days::inMonth(date.year, date.month))
            rule.days = {{-1, weekday}};
        else if (by == "nth"_L1 && nth < 5)
            rule.days = {{nth, weekday}};
        else if (!by.isEmpty() && by != "day"_L1)
            *problem = QCoreApplication::translate("Edit", "This day can't be repeated that way.");
    } else {
        *problem = QCoreApplication::translate("Edit", "This repetition isn't understood.");
    }
    if (const QDate until = QDate::fromString(from.value("until"_L1).toString(), Qt::ISODate); until.isValid()) {
        const Civil end = Days::from(until.year(), until.month(), until.day()) * Day + Day - 1;
        if (end < start)
            *problem = QCoreApplication::translate("Edit", "The repetition ends before the event starts.");
        rule.until = end;
        rule.untilText = whole ? dayKey(end) : zone.kind() == Zone::Floating ? stamp(end) : stampUtc(zone.moment(end, {}));
    } else if (const int count = from.value("count"_L1).toInt(); count > 0) {
        rule.count = qMin(count, Rule::MostCount);
    }
    return rule;
}

void setUntil(Rule &rule, Civil until, const When &like)
{
    rule.count = 0;
    rule.until = until;
    rule.untilText = like.day ? dayKey(until) : like.zone.kind() == Zone::Floating ? stamp(until) : stampUtc(like.zone.moment(until, QTimeZone::utc()));
}

// The rule when the event moves to another day. False when nobody can say what it should be.
bool adapt(Rule &rule, Civil from, Civil to)
{
    const Civil days = Days::of(to) - Days::of(from);
    if (days == 0)
        return true;
    const Days::Date a = Days::to(Days::of(from)), b = Days::to(Days::of(to));
    if (!rule.weeks.isEmpty() || !rule.yearDays.isEmpty())
        return false;
    if (rule.freq == Rule::Weekly) {
        for (Rule::Day &day : rule.days)
            day.day = int(((day.day + days) % 7 + 7) % 7);
        std::sort(rule.days.begin(), rule.days.end(), [](const Rule::Day &x, const Rule::Day &y) { return x.day < y.day; });
        return rule.months.isEmpty() && rule.monthDays.isEmpty() && rule.positions.isEmpty();
    }
    if (rule.freq < Rule::Weekly)
        return rule.days.isEmpty() && rule.months.isEmpty() && rule.monthDays.isEmpty();
    if (!rule.months.isEmpty()) {
        if (rule.months != QList<int>{a.month})
            return false;
        rule.months = {b.month};
    }
    if (!rule.monthDays.isEmpty()) {
        if (rule.monthDays == QList<int>{a.day})
            rule.monthDays = {b.day};
        else if (rule.monthDays != QList<int>{-1} || b.day != Days::inMonth(b.year, b.month))
            return false;
    }
    if (!rule.days.isEmpty()) {
        const int position = rule.positions.size() == 1 ? rule.positions.first() : rule.days.first().nth;
        if (rule.days.size() != 1 || !position || (rule.freq == Rule::Yearly && rule.months.isEmpty()))
            return false;
        const int nth = (b.day - 1) / 7 + 1;
        const bool last = b.day + 7 > Days::inMonth(b.year, b.month);
        rule.positions.clear();
        rule.days = {{(position < 0 && last) || nth > 4 ? -1 : nth, Days::weekday(Days::of(to))}};
    }
    return rule.positions.isEmpty();
}

struct Work { // a series, and which one of it is meant
    Series series;
    Occurrence shown;
    bool own = false; // it was changed by itself
    int index = -1; // of the one that was changed by itself, or of the master
    Civil original = 0; // where the rule puts it, on the clock of the series
    explicit Work(const QByteArray &ics, const QByteArray &key, const QTimeZone &local, QString *problem)
        : series(ics)
    {
        if (!series.good() || !series.find(key, local, &shown)) {
            *problem = QCoreApplication::translate("Edit", "This event isn't there any more.");
            return;
        }
        index = shown.event;
        own = &series.events()[index] != series.master() && Series::key(series.events()[index].instead, local) == key;
        if (const Event *master = series.master()) {
            When when = series.read({"X" + QByteArray(key.size() == 8 ? ";VALUE=DATE:" : ":") + key});
            original = key.endsWith('Z') ? master->start.zone.civil(when.civil, local) : when.civil;
        }
    }
};

// A copy of the usual one, to take the place of one of the series.
Part single(const Work &work, const QTimeZone &local)
{
    const Event &event = work.series.events()[work.index], &master = *work.series.master();
    Part one = *event.part;
    for (const char *name : {"RRULE", "RDATE", "EXDATE", "EXRULE", "DURATION", "RECURRENCE-ID"})
        one.remove(name);
    const When &like = event.start;
    if (work.shown.whole) {
        one.set(timeLine("DTSTART", work.shown.first * Day, like));
        one.set(timeLine("DTEND", (work.shown.last + 1) * Day, like));
    } else {
        one.set(timeLine("DTSTART", like.zone.civil(work.shown.start, local), like));
        one.set(timeLine("DTEND", like.zone.civil(work.shown.end, local), like));
    }
    one.set(timeLine("RECURRENCE-ID", work.original, master.start));
    return one;
}

// Every time of a line of EXDATE or RDATE, one in each line
void rewrite(Part &event, const char *name, const QList<When> &all, const QList<qint64> &lengths, const When &like, const std::function<Civil(const When &)> &to)
{
    event.remove(name);
    for (int i = 0; i < all.size(); ++i) {
        const qint64 length = lengths.value(i, -1);
        Line line = timeLine(name, to(all[i]), like);
        if (length >= 0 && !like.day) {
            line.raw.insert(qstrlen(name), ";VALUE=PERIOD");
            line.raw += "/PT" + QByteArray::number(length) + 'S';
        }
        event.lines << line;
    }
}

Edit::Result changeAll(const QByteArray &ics, const QByteArray &key, const Wish &wish, const QTimeZone &local, qint64 now, bool force)
{
    Edit::Result out;
    const Work work(ics, key, local, &out.problem);
    if (!out.problem.isEmpty())
        return out;
    const Series &series = work.series;
    const Event &master = *series.master();
    Part calendar = series.calendar();
    Part &event = *eventOf(calendar, series.calendar(), master.part);
    const QList<Event> &all = series.events();
    const bool onwards = std::any_of(all.begin(), all.end(), [](const Event &one) { return one.onwards; });
    if (onwards && (wish.timed || wish.repeat)) {
        out.problem = QCoreApplication::translate("Edit", "Another program made this series change from one day on. Change only this one.");
        return out;
    }
    setTexts(event, wish);
    if (wish.reminders)
        setReminders(event, *wish.reminders);
    touch(event, now);

    When like = master.start;
    Civil start = master.start.civil;
    std::function<Civil(Civil)> map = [](Civil time) { return time; };
    if (wish.timed) {
        // where the wanted time is in the zone of the series, and how far that is from what was shown
        Part scratch;
        Civil wanted = 0;
        like = setTimes(scratch, wish, master.start, local, &wanted);
        const Civil shown = work.shown.whole ? work.shown.first * Day : master.start.zone.civil(work.shown.start, local);
        const Civil days = Days::of(wanted) - Days::of(shown), clock = clockOf(wanted), old = clockOf(master.start.civil);
        start = (Days::of(master.start.civil) + days) * Day + clock;
        map = [=](Civil time) { return (Days::of(time) + days) * Day + clock + (master.start.day || like.day ? 0 : clockOf(time) - old); };
        const bool again = start != master.start.civil || like.day != master.start.day || like.zoneName != master.start.zoneName || like.zone.kind() != master.start.zone.kind();
        event.set(timeLine("DTSTART", start, like));
        event.remove("DURATION");
        event.set(timeLine("DTEND", start + (wish.whole ? wish.end - wish.start + Day : wish.end - wish.start), like));
        if (again) {
            event.remove("RRULE");
            for (Rule rule : master.rules) {
                const bool clocks = !rule.hours.isEmpty() || !rule.minutes.isEmpty() || !rule.seconds.isEmpty() || rule.freq < Rule::Daily;
                if (!wish.repeat && (!rule.good || (clocks && (clock != old || like.day)) || !adapt(rule, shown, wanted))) {
                    out.problem = QCoreApplication::translate("Edit", "This repetition is too special to be moved as a whole. Change only this one.");
                    return out;
                }
                if (!rule.untilText.isEmpty())
                    setUntil(rule, rule.until + start - master.start.civil, like);
                event.lines << Line{"RRULE:" + rule.text()};
            }
            const auto at = [&](const When &when) { return map(when.day || when.zone.kind() == Zone::Floating ? when.civil : master.start.zone.civil(when.zone.moment(when.civil, local), local)); };
            if (!master.except.isEmpty())
                rewrite(event, "EXDATE", master.except, {}, like, [&](const When &when) { return when.day && !master.whole() ? map(when.civil + old) : at(when); });
            if (!master.more.isEmpty())
                rewrite(event, "RDATE", master.more, master.moreLength, like, at);
        }
    }
    if (wish.repeat) {
        event.remove("RRULE");
        if (wish.repeat->isEmpty()) {
            event.remove("RDATE");
            event.remove("EXDATE");
        } else if (wish.repeat->contains("other"_L1)) {
            out.problem = QCoreApplication::translate("Edit", "This repetition isn't understood.");
        } else {
            const Rule rule = ruleFrom(*wish.repeat, start, like.day, like.zone, &out.problem);
            event.lines << Line{"RRULE:" + rule.text()};
        }
        if (!out.problem.isEmpty())
            return out;
    }

    // the ones that were changed by themselves go along
    Part alone = calendar; // without them, to see what the rule gives now
    alone.parts.removeIf([](const Part &part) { return part.name == "VEVENT" && part.line("RECURRENCE-ID"); });
    for (Part &part : alone.parts)
        part.remove("EXDATE");
    const Series usual(alone);
    QList<qsizetype> lost;
    for (const Event &other : all) {
        if (&other == &master)
            continue;
        Part &part = *eventOf(calendar, series.calendar(), other.part);
        setTexts(part, wish, master.part);
        if (wish.reminders && Edit::reminders(other) == Edit::reminders(master))
            setReminders(part, *wish.reminders);
        const Civil was = other.instead.day || other.instead.zone.kind() == Zone::Floating ? other.instead.civil : master.start.zone.civil(other.instead.zone.moment(other.instead.civil, local), local);
        const Civil now_ = map(other.instead.day && !master.whole() ? was + clockOf(master.start.civil) : was);
        if (wish.timed) {
            part.set(timeLine("RECURRENCE-ID", now_, like));
            const Civil its = other.start.zone.kind() == master.start.zone.kind() ? other.start.civil : -1;
            if (its == was && other.length == master.length && other.start.day == master.start.day) { // it was only called something else
                part.remove("DURATION");
                part.set(timeLine("DTSTART", now_, like));
                part.set(timeLine("DTEND", now_ + (wish.whole ? wish.end - wish.start + Day : wish.end - wish.start), like));
            }
        }
        touch(part, now);
        When when = like;
        when.civil = now_;
        if (Occurrence found; !usual.find(Series::key(when, local), local, &found))
            lost << other.part - series.calendar().parts.constData();
    }
    if (!lost.isEmpty()) {
        if (!force) {
            out.lost = int(lost.size());
            return out;
        }
        for (qsizetype i = lost.size() - 1; i >= 0; --i)
            calendar.parts.removeAt(lost[i]);
    }
    out.ics = write(calendar);

    // is it what was asked for?
    const Series done(out.ics);
    When when = like;
    when.civil = wish.timed && !work.own ? map(work.original) : work.original;
    out.key = Series::key(work.own ? done.master() ? done.master()->start : when : when, local);
    if (wish.timed && !work.own) {
        const Civil first = Days::of(wish.start);
        Occurrence found;
        const bool there = done.find(out.key, local, &found);
        if (!there || (wish.whole ? found.first != first : found.start != Zone::named(wish.zone).moment(wish.start, local))) {
            if (there || !wish.repeat) { // with another repetition this one may be gone, and that is what was asked for
                out = {};
                out.problem = QCoreApplication::translate("Edit", "This repetition is too special to be moved as a whole. Change only this one.");
                return out;
            }
        }
    }
    if (Occurrence found; done.master() && !done.find(out.key, local, &found))
        out.key = Series::key(done.master()->start, local);
    return out;
}

// The series until just before the one that is meant, and the same from it on. False when there is nothing before it.
bool cut(const Work &work, const QTimeZone &local, qint64 now, QByteArray *before, QByteArray *after)
{
    const Series &series = work.series;
    const Event &master = *series.master();
    const Civil at = work.original;
    int earlier = 0;
    const auto place = [&](const When &when) { return when.day || when.zone.kind() == Zone::Floating ? when.civil : master.start.zone.civil(when.zone.moment(when.civil, local), local); };
    QList<Rule> head, tail;
    for (const Rule &rule : master.rules) {
        int n = 0;
        if (rule.count)
            rule.each(master.start.civil, master.whole(), master.start.civil, at - 1, [&](Civil) { ++n; return true; });
        else if (at > master.start.civil)
            n = 1;
        earlier += n;
        Rule a = rule, b = rule;
        if (rule.count) {
            a.count = n;
            b.count = rule.count - n;
        } else {
            setUntil(a, at - 1, master.start);
        }
        if (!rule.count || n > 0)
            head << a;
        if (!rule.count || b.count > 0)
            tail << b;
    }
    for (const When &when : master.more)
        earlier += place(when) < at;
    if (!earlier)
        return false;
    for (const bool first : {true, false}) {
        QByteArray *to = first ? before : after;
        if (!to)
            continue;
        Part calendar = series.calendar();
        Part &event = *eventOf(calendar, series.calendar(), master.part);
        event.remove("RRULE");
        for (const Rule &rule : first ? head : tail)
            event.lines << Line{"RRULE:" + rule.text()};
        const auto pick = [&](const QList<When> &all, const QList<qint64> &lengths, const char *name) {
            QList<When> some;
            QList<qint64> their;
            for (int i = 0; i < all.size(); ++i)
                if ((place(all[i]) < at) == first) {
                    some << all[i];
                    their << lengths.value(i, -1);
                }
            if (some.size() != all.size())
                rewrite(event, name, some, their, master.start, [&](const When &when) { return when.day && !master.whole() ? when.civil + clockOf(master.start.civil) : place(when); });
        };
        pick(master.except, {}, "EXDATE");
        pick(master.more, master.moreLength, "RDATE");
        if (!first) {
            event.remove("DURATION");
            event.set(timeLine("DTSTART", at, master.start));
            Civil end = at + (master.whole() ? master.length * Day : master.length + master.nominalDays * Day);
            if (!master.whole() && !master.nominalDays) // exact, also over a change of the clock
                end = master.start.zone.civil(master.start.zone.moment(at, local) + master.length, local);
            event.set(timeLine("DTEND", end, master.start));
        }
        touch(event, now);
        QList<const Part *> drop;
        for (const Event &other : series.events())
            if (&other != &master && (place(other.instead) < at) != first)
                drop << other.part;
        for (qsizetype i = drop.size() - 1; i >= 0; --i)
            calendar.parts.removeAt(drop[i] - series.calendar().parts.constData());
        *to = write(calendar);
    }
    if (after)
        *after = Edit::withUid(*after, Edit::newUid());
    return true;
}
}

Wish Wish::read(const QJsonObject &from, const QTimeZone &local, QString *problem)
{
    Wish wish;
    const auto text = [&](QLatin1StringView name, std::optional<QString> &to, int most) {
        if (from.contains(name))
            to = from.value(name).toString().left(most);
    };
    text("title"_L1, wish.title, 1000);
    if (wish.title)
        wish.title = wish.title->simplified();
    text("place"_L1, wish.place, 2000);
    text("notes"_L1, wish.notes, 100'000);
    if (from.contains("start"_L1)) {
        wish.timed = true;
        wish.whole = from.value("allDay"_L1).toBool();
        const QByteArray zone = from.value("zone"_L1).toString().toUtf8();
        wish.zone = zone.isEmpty() ? local : QTimeZone(zone); // Qt takes an empty name for the zone of the system
        if (!wish.zone.isValid())
            wish.zone = local;
        const auto time = [&](QLatin1StringView name) {
            const QString text = from.value(name).toString();
            const QDate date = QDate::fromString(text.left(10), Qt::ISODate);
            const QTime clock = wish.whole ? QTime(0, 0) : QTime::fromString(text.mid(11), text.size() > 16 ? u"HH:mm:ss"_s : u"HH:mm"_s);
            if (!date.isValid() || !clock.isValid() || date.year() < 1 || date.year() > 9999) {
                *problem = QCoreApplication::translate("Edit", "The date or the time isn't right.");
                return Civil(0);
            }
            return Days::from(date.year(), date.month(), date.day()) * Day + clock.msecsSinceStartOfDay() / 1000;
        };
        wish.start = time("start"_L1);
        wish.end = time("end"_L1);
        if (wish.end < wish.start)
            *problem = QCoreApplication::translate("Edit", "It ends before it starts.");
    }
    if (from.contains("repeat"_L1))
        wish.repeat = from.value("repeat"_L1).toObject();
    if (from.contains("reminders"_L1)) {
        QList<int> all;
        const QJsonArray given = from.value("reminders"_L1).toArray();
        for (const auto &one : given)
            if (const int minutes = one.toInt(); !all.contains(minutes) && qAbs(minutes) <= 366 * 1440 && all.size() < 10)
                all << minutes;
        wish.reminders = all;
    }
    return wish;
}

QString Edit::newUid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QByteArray Edit::withUid(const QByteArray &ics, const QString &uid)
{
    QList<Part> all = Part::read(ics);
    if (all.isEmpty())
        return {};
    for (Part &part : all.first().parts)
        if (part.name != "VTIMEZONE")
            part.set(Line::text("UID", uid));
    return all.first().bytes();
}

QByteArray Edit::create(const Wish &wish, const QTimeZone &local, qint64 now, QString *problem)
{
    if (!wish.timed && problem->isEmpty())
        *problem = QCoreApplication::translate("Edit", "The date or the time isn't right.");
    Part calendar{"VCALENDAR", {{"VERSION:2.0"}, {"PRODID:-//Vitro//Vitro Calendar " APP_VERSION "//EN"}}, {}};
    Part event{"VEVENT", {Line::text("UID", newUid()), {"DTSTAMP:" + stampUtc(now)}, {"CREATED:" + stampUtc(now)}, {"LAST-MODIFIED:" + stampUtc(now)}}, {}};
    Civil start = 0;
    const When like = setTimes(event, wish, {}, local, &start);
    setTexts(event, wish);
    if (wish.repeat && !wish.repeat->isEmpty())
        event.lines << Line{"RRULE:" + ruleFrom(*wish.repeat, start, wish.whole, like.zone, problem).text()};
    if (wish.reminders)
        setReminders(event, *wish.reminders);
    calendar.parts << event;
    return problem->isEmpty() ? write(calendar) : QByteArray();
}

Edit::Result Edit::change(const QByteArray &ics, const QByteArray &key, Scope scope, const Wish &wish, const QTimeZone &local, qint64 now, bool force)
{
    Result out;
    const Work work(ics, key, local, &out.problem);
    if (!out.problem.isEmpty())
        return out;
    const Series &series = work.series;
    if (scope != One && series.master() && series.repeats()) {
        if (scope == Onwards) {
            QByteArray before, after;
            if (cut(work, local, now, &before, &after)) {
                Result rest = changeAll(after, key, wish, local, now, force);
                if (!rest.problem.isEmpty() || rest.lost)
                    return rest;
                rest.other = rest.ics;
                rest.ics = before;
                return rest;
            }
        }
        return changeAll(ics, key, wish, local, now, force);
    }
    const Event &event = series.events()[work.index];
    if (series.master() == &event && !series.repeats()) // there is only one
        return changeAll(ics, key, wish, local, now, force);
    if (wish.repeat) {
        out.problem = QCoreApplication::translate("Edit", "One of a series can't have a repetition of its own.");
        return out;
    }
    Part calendar = series.calendar();
    Part *part;
    if (work.own) {
        part = eventOf(calendar, series.calendar(), event.part);
    } else {
        calendar.parts << single(work, local);
        part = &calendar.parts.last();
    }
    setTexts(*part, wish);
    if (wish.timed)
        setTimes(*part, wish, event.start, local);
    if (wish.reminders)
        setReminders(*part, *wish.reminders);
    touch(*part, now);
    out.ics = write(calendar);
    out.key = key;
    return out;
}

Edit::Result Edit::remove(const QByteArray &ics, const QByteArray &key, Scope scope, const QTimeZone &local, qint64 now)
{
    Result out;
    const Work work(ics, key, local, &out.problem);
    if (!out.problem.isEmpty())
        return out;
    const Series &series = work.series;
    if (!series.master() && series.events().size() > 1 && scope != All) { // some of a series that lives somewhere else
        Part calendar = series.calendar();
        calendar.parts.removeAt(series.events()[work.index].part - series.calendar().parts.constData());
        out.ics = write(calendar);
        return out;
    }
    if (scope == All || !series.master() || !series.repeats())
        return out;
    if (scope == Onwards) {
        cut(work, local, now, &out.ics, nullptr);
    } else {
        Part calendar = series.calendar();
        const Event &master = *series.master();
        Part &event = *eventOf(calendar, series.calendar(), master.part);
        event.lines << timeLine("EXDATE", work.original, master.start);
        touch(event, now);
        if (const Event &one = series.events()[work.index]; &one != &master && !one.onwards)
            calendar.parts.removeAt(one.part - series.calendar().parts.constData());
        out.ics = write(calendar);
    }
    if (out.ics.isEmpty())
        return out;
    // nothing may be left of it
    const Series left(out.ics);
    if (const auto [first, last] = left.span(); last < Rule::Forever) {
        bool any = false;
        left.each(Days::of(first), Days::of(last), local, [&](const Occurrence &) { any = true; });
        if (!any)
            out.ics.clear();
    }
    return out;
}

QJsonObject Edit::rule(const Event &event, const QTimeZone &local)
{
    if (event.rules.isEmpty() && event.more.isEmpty())
        return {};
    const auto other = [&] {
        QByteArrayList all;
        for (const Line &line : event.part->lines)
            if (line.name() == "RRULE" || line.name() == "RDATE")
                all << line.value();
        return QJsonObject{{u"other"_s, QString::fromUtf8(all.join("; ")).left(500)}};
    };
    if (event.rules.size() != 1 || !event.more.isEmpty() || event.strange)
        return other();
    const Rule &rule = event.rules.first();
    const Days::Date date = Days::to(Days::of(event.start.civil));
    const int weekday = Days::weekday(Days::of(event.start.civil)), nth = (date.day - 1) / 7 + 1;
    QJsonObject out{{u"interval"_s, rule.interval}};
    if (!rule.hours.isEmpty() || !rule.minutes.isEmpty() || !rule.seconds.isEmpty() || !rule.weeks.isEmpty() || !rule.yearDays.isEmpty() || rule.freq < Rule::Daily)
        return other();
    if (rule.freq == Rule::Daily) {
        out.insert(u"freq"_s, u"daily"_s);
        if (!rule.days.isEmpty() || !rule.months.isEmpty() || !rule.monthDays.isEmpty() || !rule.positions.isEmpty())
            return other();
    } else if (rule.freq == Rule::Weekly) {
        out.insert(u"freq"_s, u"weekly"_s);
        QJsonArray days;
        for (const Rule::Day &day : rule.days)
            days << day.day;
        if (days.isEmpty())
            days << weekday;
        out.insert(u"days"_s, days);
        if (!rule.months.isEmpty() || !rule.monthDays.isEmpty() || !rule.positions.isEmpty() || !days.contains(weekday))
            return other();
    } else {
        out.insert(u"freq"_s, rule.freq == Rule::Monthly ? u"monthly"_s : u"yearly"_s);
        QString by = u"day"_s;
        if (rule.freq == Rule::Yearly && !rule.months.isEmpty() && rule.months != QList<int>{date.month})
            return other();
        if (rule.freq == Rule::Yearly && rule.months.isEmpty() && (!rule.days.isEmpty() || !rule.monthDays.isEmpty()))
            return other();
        if (rule.freq == Rule::Monthly && !rule.months.isEmpty())
            return other();
        if (!rule.days.isEmpty()) {
            const int position = rule.positions.size() == 1 && !rule.days.first().nth ? rule.positions.first() : rule.positions.isEmpty() ? rule.days.first().nth : 0;
            if (rule.days.size() != 1 || rule.days.first().day != weekday || !rule.monthDays.isEmpty() || (position != nth && position != -1))
                return other();
            if (position == -1 && date.day + 7 <= Days::inMonth(date.year, date.month))
                return other();
            by = position == -1 ? u"lastNth"_s : u"nth"_s;
        } else if (!rule.positions.isEmpty()) {
            return other();
        } else if (rule.monthDays == QList<int>{-1} && date.day == Days::inMonth(date.year, date.month)) {
            by = u"last"_s;
        } else if (!rule.monthDays.isEmpty() && rule.monthDays != QList<int>{date.day}) {
            return other();
        }
        out.insert(u"by"_s, by);
    }
    if (rule.count)
        out.insert(u"count"_s, rule.count);
    else if (!rule.untilText.isEmpty())
        out.insert(u"until"_s, QDate(1970, 1, 1).addDays(Days::of(rule.until)).toString(Qt::ISODate));
    Q_UNUSED(local)
    return out;
}

QList<int> Edit::reminders(const Event &event, int *others)
{
    QList<int> out;
    for (const Part &part : event.part->parts) {
        if (part.name != "VALARM" || part.value("ACTION").toUpper() == "NONE")
            continue;
        if (plainAlarm(part))
            out << minutesOf(part);
        else if (others)
            ++*others;
    }
    return out;
}
