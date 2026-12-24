// SPDX-License-Identifier: GPL-3.0-or-later
#include "ical.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QSet>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
constexpr int MostZoneRules = 32, MostObservances = 1000;
constexpr int Deepest = 8;
constexpr qsizetype LongestLine = 8'000'000; // bytes: some put a picture in it

bool same(const QByteArray &a, const char *b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

bool readCivil(const QByteArray &text, Civil *out, bool *day, bool *utc)
{
    const auto number = [&](int at, int size) {
        int n = 0;
        for (int i = at; i < at + size; ++i) {
            if (text[i] < '0' || text[i] > '9')
                return -1;
            n = n * 10 + text[i] - '0';
        }
        return n;
    };
    if (text.size() != 8 && text.size() != 15 && text.size() != 16)
        return false;
    const int y = number(0, 4), m = number(4, 2), d = number(6, 2);
    if (y < 1 || m < 1 || m > 12 || d < 1 || d > Days::inMonth(y, m))
        return false;
    *out = Days::from(y, m, d) * Day;
    *day = text.size() == 8;
    *utc = text.size() == 16;
    if (*day)
        return true;
    const int hour = number(9, 2), minute = number(11, 2), second = number(13, 2);
    if (text[8] != 'T' || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60 || (*utc && text[15] != 'Z'))
        return false;
    *out += hour * 3600 + minute * 60 + qMin(second, 59);
    return true;
}

int readOffset(const QByteArray &text) // +0130
{
    const int digits = qAbs(text.mid(1).leftJustified(6, '0', true).toInt());
    const int seconds = digits / 10000 * 3600 + digits / 100 % 100 * 60 + digits % 100;
    return text.startsWith('-') ? -seconds : seconds;
}
}

QByteArray dayKey(Civil time)
{
    return stamp(time).left(8);
}

QByteArray stamp(Civil time)
{
    const Civil day = Days::of(time);
    const Days::Date date = Days::to(day);
    const int clock = int(time - day * Day);
    return QString::asprintf("%04d%02d%02dT%02d%02d%02d", date.year, date.month, date.day, clock / 3600, clock / 60 % 60, clock % 60).toLatin1();
}

// ---- Lines

qsizetype Line::colon() const
{
    bool quoted = false;
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] == '"')
            quoted = !quoted;
        else if (raw[i] == ':' && !quoted)
            return i;
    }
    return raw.indexOf(':'); // a quote that never ends
}

QByteArray Line::name() const
{
    qsizetype end = 0;
    while (end < raw.size() && raw[end] != ':' && raw[end] != ';')
        ++end;
    const QByteArray all = raw.left(end).toUpper();
    return all.mid(all.lastIndexOf('.') + 1); // the group of a vCard
}

QByteArray Line::value() const
{
    return raw.mid(colon() + 1);
}

QByteArray Line::parameter(const char *name) const
{
    const QByteArray head = raw.left(colon());
    bool quoted = false;
    for (qsizetype i = 0, from = -1; i <= head.size(); ++i) {
        if (i < head.size() && head[i] == '"')
            quoted = !quoted;
        if (i < head.size() && (head[i] != ';' || quoted))
            continue;
        if (from >= 0) {
            const QByteArray one = head.mid(from, i - from);
            if (const qsizetype eq = one.indexOf('='); eq > 0 && same(one.left(eq).trimmed(), name)) {
                const QByteArray value = one.mid(eq + 1).trimmed();
                return value.size() > 1 && value.startsWith('"') && value.endsWith('"') ? value.mid(1, value.size() - 2) : value;
            }
        }
        from = i + 1;
    }
    return {};
}

QString Line::plain(const QByteArray &from)
{
    QByteArray out;
    out.reserve(from.size());
    for (qsizetype i = 0; i < from.size(); ++i) {
        if (from[i] != '\\' || i + 1 == from.size()) {
            out += from[i];
            continue;
        }
        const char next = from[++i];
        if (next == 'n' || next == 'N')
            out += '\n';
        else
            out += next;
    }
    return QString::fromUtf8(out);
}

QString Line::text() const
{
    return plain(value());
}

QByteArray Line::escape(const QString &text)
{
    QByteArray out;
    const QByteArray from = QString(text).replace(u"\r\n"_s, u"\n"_s).replace(u'\r', u'\n').toUtf8();
    for (char c : from) {
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (c == '\\' || c == ';' || c == ',')
            out += '\\';
        if (uchar(c) >= 32 || c == '\t')
            out += c;
    }
    return out;
}

Line Line::text(const QByteArray &name, const QString &value)
{
    return {name + ':' + escape(value)};
}

// ---- Components

const Line *Part::line(const char *name) const
{
    for (const Line &one : lines)
        if (one.name() == name)
            return &one;
    return nullptr;
}

QByteArray Part::value(const char *name) const
{
    const Line *one = line(name);
    return one ? one->value().trimmed() : QByteArray();
}

QString Part::text(const char *name) const
{
    const Line *one = line(name);
    return one ? one->text() : QString();
}

void Part::remove(const char *name)
{
    lines.removeIf([&](const Line &one) { return one.name() == name; });
}

void Part::set(const Line &what)
{
    const QByteArray name = what.name();
    for (qsizetype i = 0; i < lines.size(); ++i)
        if (lines[i].name() == name) {
            lines[i] = what;
            for (qsizetype j = lines.size() - 1; j > i; --j)
                if (lines[j].name() == name)
                    lines.removeAt(j);
            return;
        }
    lines << what;
}

void Part::put(const char *name, const QString &text)
{
    if (text.isEmpty())
        return remove(name);
    set(Line::text(name, text));
}

QByteArray Part::bytes() const
{
    QByteArray out;
    const auto fold = [&](const QByteArray &line) { // 75 bytes, never inside of a letter
        qsizetype at = 0;
        while (line.size() - at > (at ? 74 : 75)) {
            qsizetype end = at + (at ? 74 : 75);
            while (end > at + 1 && (uchar(line[end]) & 0xC0) == 0x80)
                --end;
            out += line.mid(at, end - at) + "\r\n ";
            at = end;
        }
        out += line.mid(at) + "\r\n";
    };
    const std::function<void(const Part &)> write = [&](const Part &part) {
        fold("BEGIN:" + part.name);
        for (const Line &line : part.lines)
            fold(line.raw);
        for (const Part &one : part.parts)
            write(one);
        fold("END:" + part.name);
    };
    write(*this);
    return out;
}

QList<Part> Part::read(const QByteArray &given, QString *problem)
{
    const auto refuse = [&](const QString &why) {
        if (problem)
            *problem = why;
        return QList<Part>();
    };
    const auto tr = [](const char *text) { return QCoreApplication::translate("Calendar", text); };
    QByteArray bytes = given;
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    bytes.replace('\0', "");

    QList<Part> top;
    QList<Part *> open;
    QByteArray line;
    bool bad = false;
    const auto take = [&] {
        if (line.isEmpty())
            return;
        Line one{std::exchange(line, {})}; // whole: some fold in the middle of a letter
        if (!QUtf8StringView(one.raw).isValidUtf8())
            one.raw = QString::fromLatin1(one.raw).toUtf8();
        const QByteArray name = one.name();
        if (name == "BEGIN") {
            if (open.size() >= Deepest) {
                bad = true;
                return;
            }
            QList<Part> &to = open.isEmpty() ? top : open.last()->parts;
            // the list may move when it grows, but only the last one of each is open, and it is found again below
            to.append(Part{one.value().trimmed().toUpper(), {}, {}});
            open << &to.last();
        } else if (name == "END") {
            if (open.isEmpty() || one.value().trimmed().toUpper() != open.last()->name) {
                bad = true;
                return;
            }
            open.removeLast();
        } else if (!open.isEmpty()) {
            QList<Line> &to = open.last()->lines;
            if (one.raw.contains(':'))
                to << one;
            else if (!to.isEmpty() && !one.raw.trimmed().isEmpty()) // somebody forgot to fold it
                to.last().raw += "\\n" + one.raw;
        } else if (!one.raw.trimmed().isEmpty()) {
            bad = true;
        }
    };
    for (qsizetype at = 0; at < bytes.size() && !bad;) {
        qsizetype end = bytes.indexOf('\n', at);
        if (end < 0)
            end = bytes.size();
        qsizetype stop = end;
        while (stop > at && bytes[stop - 1] == '\r')
            --stop;
        if (at < stop && (bytes[at] == ' ' || bytes[at] == '\t') && !line.isEmpty()) {
            line.append(bytes.constData() + at + 1, stop - at - 1);
            if (line.size() > LongestLine)
                return refuse(tr("It has a line that is too long."));
        } else {
            take();
            line = bytes.mid(at, stop - at);
        }
        at = end + 1;
    }
    take();
    if (bad || top.isEmpty())
        return refuse(tr("This isn't a calendar file."));
    if (!open.isEmpty())
        return refuse(tr("The file ends in the middle of something."));
    return top;
}

// ---- Events

qint64 Series::duration(const QByteArray &given, int *days, bool *fine)
{
    const QByteArray text = given.trimmed().toUpper();
    qint64 out = 0, number = 0;
    int whole = 0;
    bool ok = false, time = false, digits = false;
    qsizetype i = 0;
    const bool minus = text.startsWith('-');
    if (minus || text.startsWith('+'))
        ++i;
    if (i < text.size() && text[i] == 'P')
        for (ok = true, ++i; ok && i < text.size(); ++i) {
            const char c = text[i];
            if (c >= '0' && c <= '9') {
                number = qMin<qint64>(number * 10 + c - '0', 1'000'000'000);
                digits = true;
                continue;
            }
            if (c == 'T' && !time && !digits) {
                time = true;
                continue;
            }
            ok = digits;
            if (c == 'W' || c == 'D')
                whole += int(qMin<qint64>(number * (c == 'W' ? 7 : 1), 1'000'000));
            else if (time && c == 'H')
                out += number * 3600;
            else if (time && c == 'M')
                out += number * 60;
            else if (time && c == 'S')
                out += number;
            else
                ok = false;
            number = 0;
            digits = false;
        }
    if (fine)
        *fine = ok && !digits;
    if (days)
        *days = minus ? -whole : whole;
    else
        out += whole * Day;
    return minus ? -out : out;
}

When Series::read(const Line &line) const
{
    When when;
    bool utc = false;
    when.valid = readCivil(line.value().trimmed().toUpper(), &when.civil, &when.day, &utc);
    if (when.day)
        return when;
    if (utc) {
        when.zone = Zone::utc();
        return when;
    }
    when.zoneName = line.parameter("TZID");
    if (when.zoneName.isEmpty())
        return when;
    if (const auto it = m_zones.constFind(when.zoneName); it != m_zones.constEnd()) {
        when.zone = *it;
    } else if (const QTimeZone zone = Zone::find(when.zoneName); zone.isValid()) {
        when.zone = Zone::named(zone);
    } else {
        when.lost = true;
    }
    return when;
}

QList<When> Series::readAll(const Line &line, QList<qint64> *lengths) const
{
    QList<When> out;
    const auto values = line.value().split(',');
    const QByteArray head = line.raw.left(line.raw.size() - line.value().size());
    for (const QByteArray &value : values) {
        const auto period = value.split('/'); // of an RDATE
        const When one = read({head + period[0]});
        if (!one.valid)
            continue;
        out << one;
        if (!lengths)
            continue;
        qint64 length = -1;
        if (period.size() == 2) {
            if (const When end = read({head + period[1]}); end.valid)
                length = qMax<qint64>(0, end.civil - one.civil);
            else
                length = qMax<qint64>(0, duration(period[1]));
        }
        *lengths << length;
    }
    return out;
}

Series::Series(const QByteArray &ics)
{
    const QList<Part> all = Part::read(ics, &m_problem);
    if (all.isEmpty())
        return;
    m_calendar = all.first();
    understand();
}

Series::Series(const Part &calendar)
    : m_calendar(calendar)
{
    understand();
}

void Series::understand()
{
    const auto readRule = [&](const Line &line, const When &start) {
        Rule rule = Rule::read(line.value());
        if (rule.untilText.isEmpty())
            return rule;
        bool day = false, utc = false;
        Civil until = 0;
        if (!readCivil(rule.untilText, &until, &day, &utc)) {
            rule.good = false;
            return rule;
        }
        if (day || start.day)
            until = Days::of(until) * Day + Day - 1;
        else if (utc && start.zone.kind() != Zone::Floating)
            until = start.zone.civil(until, {});
        rule.until = until;
        return rule;
    };
    for (const Part &part : std::as_const(m_calendar.parts)) {
        if (part.name != "VTIMEZONE")
            continue;
        const QByteArray id = part.value("TZID");
        if (const QTimeZone zone = Zone::find(id); zone.isValid()) { // the real one, also when the file has an old copy of it
            m_zones.insert(id, Zone::named(zone));
            continue;
        }
        QList<Observance> all;
        int rules = 0;
        for (const Part &one : part.parts) {
            if (all.size() >= MostObservances)
                break;
            Observance seen;
            bool day, utc;
            if (!readCivil(one.value("DTSTART").toUpper(), &seen.start, &day, &utc))
                continue;
            seen.from = readOffset(one.value("TZOFFSETFROM"));
            seen.to = readOffset(one.value("TZOFFSETTO"));
            for (const Line &line : one.lines) {
                if (line.name() == "RRULE") {
                    When start;
                    start.zone = Zone::utc(); // its end stays in UTC
                    seen.rule = readRule(line, start);
                    // a change of the clock is once a year: anything else is there to keep us busy
                    seen.repeats = seen.rule.good && seen.rule.freq == Rule::Yearly && seen.rule.hours.isEmpty() && seen.rule.minutes.isEmpty() && seen.rule.seconds.isEmpty() && ++rules <= MostZoneRules;
                } else if (line.name() == "RDATE") {
                    const auto more = readAll(line);
                    for (const When &when : more)
                        seen.more << when.civil;
                }
            }
            all << seen;
        }
        if (!all.isEmpty())
            m_zones.insert(id, Zone::own(all));
    }

    for (const Part &part : std::as_const(m_calendar.parts)) {
        if (part.name != "VEVENT")
            continue;
        Event event;
        event.part = &part;
        QList<const Line *> rules;
        const Line *length = nullptr;
        for (const Line &line : part.lines) {
            const QByteArray name = line.name();
            if (name == "DTSTART")
                event.start = read(line);
            else if (name == "DTEND")
                event.end = read(line);
            else if (name == "DURATION")
                length = &line;
            else if (name == "RECURRENCE-ID") {
                event.instead = read(line);
                event.onwards = same(line.parameter("RANGE"), "THISANDFUTURE");
            } else if (name == "RRULE")
                rules << &line;
            else if (name == "RDATE")
                event.more << readAll(line, &event.moreLength);
            else if (name == "EXDATE")
                event.except << readAll(line);
            else if (name == "STATUS")
                event.cancelled = same(line.value().trimmed(), "CANCELLED");
        }
        if (!event.start.valid)
            continue;
        for (const Line *line : std::as_const(rules)) {
            event.rules << readRule(*line, event.start);
            event.strange = event.strange || !event.rules.last().good;
        }
        const When &start = event.start;
        if (event.end.valid) {
            // an event that ends before it starts is a mistake that some programs make
            if (start.day || event.end.day)
                event.length = qMax<qint64>(1, Days::of(event.end.civil) - Days::of(start.civil));
            else
                event.length = qMax<qint64>(0, event.end.zone.moment(event.end.civil, QTimeZone::utc()) - start.zone.moment(start.civil, QTimeZone::utc()));
            if (!start.day && event.end.day)
                event.length *= Day;
        } else if (length) {
            int days = 0;
            const qint64 seconds = duration(length->value(), &days);
            if (start.day)
                event.length = qMax<qint64>(1, days + seconds / Day);
            else {
                event.length = qMax<qint64>(0, seconds);
                event.nominalDays = qMax(0, days);
            }
        } else {
            event.length = start.day ? 1 : 0;
        }
        for (const Part &one : part.parts) {
            const Line *trigger = one.line("TRIGGER");
            const QByteArray action = one.value("ACTION").toUpper();
            if (one.name != "VALARM" || !trigger || action == "NONE" || action == "EMAIL" || event.alarms.size() >= 20)
                continue;
            Alarm alarm;
            if (const When at = read(*trigger); at.valid && !at.day) {
                alarm.absolute = true;
                alarm.at = at.zone.moment(at.civil, QTimeZone::utc());
            } else {
                bool ok;
                alarm.at = duration(trigger->value(), &alarm.days, &ok);
                if (!ok)
                    continue;
                alarm.fromEnd = same(trigger->parameter("RELATED"), "END");
            }
            alarm.every = duration(one.value("DURATION"));
            alarm.again = alarm.every >= 60 ? qBound(0, one.value("REPEAT").toInt(), 10) : 0;
            if (const Line *seen = one.line("ACKNOWLEDGED"))
                if (const When at = read(*seen); at.valid)
                    alarm.seen = at.civil;
            event.alarms << alarm;
        }
        const QString uid = part.text("UID").trimmed();
        if (m_events.isEmpty())
            m_uid = uid;
        else if (uid != m_uid) // one object, one event
            continue;
        if (!event.instead.valid) {
            if (m_master >= 0)
                continue;
            m_master = int(m_events.size());
        }
        m_events << event;
    }
    if (m_events.isEmpty() && m_problem.isEmpty())
        m_problem = QCoreApplication::translate("Calendar", "There is no event in it.");
}

QByteArray Series::key(const When &when, const QTimeZone &local)
{
    if (when.day)
        return dayKey(when.civil);
    // a time without a zone stays the same one when the computer travels
    return when.zone.kind() == Zone::Floating ? stamp(when.civil) : stamp(when.zone.moment(when.civil, local)) + 'Z';
}

Occurrence Series::make(int index, Civil start, qint64 length, const QByteArray &key, const QTimeZone &local) const
{
    const Event &event = m_events[index];
    Occurrence out;
    out.key = key;
    out.event = index;
    out.whole = event.whole();
    if (out.whole) {
        out.first = Days::of(start);
        out.last = out.first + length - 1;
        return out;
    }
    out.start = event.start.zone.moment(start, local);
    out.end = (event.nominalDays ? event.start.zone.moment(start + event.nominalDays * Day, local) : out.start) + length;
    static const Zone here;
    out.first = Days::of(here.civil(out.start, local));
    out.last = qMax(out.first, Days::of(here.civil(out.end - 1, local))); // until midnight isn't the next day
    return out;
}

bool Series::walk(Civil from, Civil to, const QTimeZone &local, const std::function<bool(const Occurrence &)> &use) const
{
    // Ones that take the place of others. Two ways to write the same time are the same one.
    QSet<QByteArray> replaced;
    QList<int> onwards;
    bool go = true, all = true;
    for (int i = 0; i < m_events.size(); ++i) {
        if (i == m_master)
            continue;
        const Event &event = m_events[i];
        const QByteArray key = Series::key(event.instead, local);
        replaced << key;
        if (m_master >= 0 && m_events[m_master].whole())
            replaced << dayKey(event.instead.civil);
        if (event.onwards)
            onwards << i;
        if (const Occurrence one = make(i, event.start.civil, event.length, key, local); go && one.last >= from && one.first <= to)
            go = use(one);
    }
    if (m_master < 0 || !go)
        return true;
    const Event &event = m_events[m_master];
    const Zone &zone = event.start.zone;
    QSet<QByteArray> except;
    for (const When &when : event.except)
        except << (event.whole() ? dayKey(when.civil) : key(when, local));
    std::sort(onwards.begin(), onwards.end(), [&](int a, int b) { return m_events[a].instead.civil < m_events[b].instead.civil; });

    // the days here and the days there can be one apart, and one that was moved with all after it more than that
    const qint64 long_ = event.whole() ? event.length : event.length / Day + event.nominalDays + 1;
    qint64 back = 2 + long_, ahead = 2;
    for (int i : std::as_const(onwards)) {
        const Event &other = m_events[i];
        const Civil moved = Days::of(other.start.civil) - Days::of(other.instead.civil);
        back = qMax(back, 3 + moved + (other.whole() ? other.length : other.length / Day + other.nominalDays + 1));
        ahead = qMax(ahead, 3 - moved);
    }
    const Civil low = (from - back) * Day, high = (to + ahead) * Day + Day - 1;
    QSet<Civil> used;
    int shown = 0;
    const auto one = [&](Civil start, qint64 length) {
        if (used.contains(start))
            return true;
        if (event.rules.size() > 1 || !event.more.isEmpty())
            used << start;
        When when = event.start;
        when.civil = start;
        const QByteArray key = Series::key(when, local);
        if (replaced.contains(key) || except.contains(key))
            return true;
        if (!event.whole()) { // written as a day: all of that day, there
            const QByteArray day = dayKey(start);
            if (except.contains(day) || replaced.contains(day))
                return true;
        }
        int index = m_master;
        for (int i : std::as_const(onwards))
            if (m_events[i].instead.civil <= start && m_events[i].instead.zone.kind() == zone.kind())
                index = i;
        const Civil shift = index == m_master ? 0 : m_events[index].start.civil - m_events[index].instead.civil;
        const Occurrence out = make(index, start + shift, index == m_master && length >= 0 ? length : m_events[index].length, key, local);
        if (out.last < from || out.first > to)
            return true;
        if (++shown > MostEach) {
            all = false;
            return false;
        }
        return go = use(out);
    };
    if (event.rules.isEmpty()) {
        if (event.start.civil >= low && event.start.civil <= high)
            one(event.start.civil, -1);
    }
    for (const Rule &rule : event.rules)
        if (go && all)
            all = rule.each(event.start.civil, event.whole(), low, high, [&](Civil start) { return one(start, -1); }) && all;
    for (int i = 0; i < event.more.size() && go && all; ++i) {
        const When &more = event.more[i];
        // on the clock of the series, whatever it is written in
        const Civil start = more.day && !event.whole() ? more.civil + event.start.civil - Days::of(event.start.civil) * Day
            : event.whole()                            ? Days::of(more.civil) * Day
            : more.zone.kind() == Zone::Floating       ? more.civil
                                                       : zone.civil(more.zone.moment(more.civil, local), local);
        if (start >= low && start <= high)
            one(start, event.moreLength.value(i, -1) < 0 ? -1 : event.whole() ? qMax<qint64>(1, event.moreLength[i] / Day) : event.moreLength[i]);
    }
    return all;
}

bool Series::each(Civil from, Civil to, const QTimeZone &local, const std::function<void(const Occurrence &)> &use, bool cancelled) const
{
    return walk(from, to, local, [&](const Occurrence &one) {
        if (cancelled || !m_events[one.event].cancelled || one.event == m_master)
            use(one);
        return true;
    });
}

bool Series::find(const QByteArray &key, const QTimeZone &local, Occurrence *out) const
{
    for (int i = 0; i < m_events.size(); ++i)
        if (i != m_master && Series::key(m_events[i].instead, local) == key) {
            *out = make(i, m_events[i].start.civil, m_events[i].length, key, local);
            return true;
        }
    Civil at = 0;
    bool day, utc;
    if (m_master < 0 || !readCivil(key, &at, &day, &utc))
        return false;
    bool found = false;
    walk(Days::of(at) - 2, Days::of(at) + 2, local, [&](const Occurrence &one) {
        if (one.key == key) {
            *out = one;
            found = true;
        }
        return !found;
    });
    if (!found && !m_events.isEmpty()) // moved with all after it: look where it is, not where it was
        walk(Days::of(at) - 400, Days::of(at) + 400, local, [&](const Occurrence &one) {
            if (one.key == key) {
                *out = one;
                found = true;
            }
            return !found;
        });
    return found;
}

std::pair<qint64, qint64> Series::span() const
{
    qint64 first = Rule::Forever, last = -Rule::Forever;
    const QTimeZone utc = QTimeZone::utc();
    for (const Event &event : m_events) {
        const qint64 length = event.whole() ? event.length * Day : event.length + event.nominalDays * Day;
        const auto take = [&](Civil start, qint64 long_) {
            first = qMin(first, start);
            last = qMax(last, start + long_);
        };
        take(event.start.zone.moment(event.start.civil, utc), length);
        if (event.onwards)
            last = Rule::Forever;
        for (const Rule &rule : event.rules)
            if (const Civil end = rule.last(event.start.civil, event.whole()); end == Rule::Forever)
                last = Rule::Forever;
            else
                take(end, length);
        for (int i = 0; i < event.more.size(); ++i)
            take(event.more[i].zone.moment(event.more[i].civil, utc), qMax<qint64>(length, event.moreLength.value(i, 0)));
    }
    return {first - 2 * Day, last >= Rule::Forever ? Rule::Forever : last + 2 * Day};
}

std::pair<qint64, qint64> Series::remindSpan() const
{
    auto [first, last] = span();
    qint64 before = 0, after = 0;
    bool any = false;
    qint64 low = Rule::Forever, high = -Rule::Forever;
    for (const Event &event : m_events)
        for (const Alarm &alarm : event.alarms) {
            any = true;
            const qint64 repeats = alarm.again * alarm.every;
            if (alarm.absolute) {
                low = qMin(low, alarm.at);
                high = qMax(high, alarm.at + repeats);
                continue;
            }
            const qint64 at = alarm.at + alarm.days * Day;
            before = qMin(before, at);
            after = qMax(after, at + repeats);
        }
    if (!any)
        return {0, -1};
    return {qMin(low, first + before), last >= Rule::Forever ? last : qMax(high, last + after)};
}

QList<qint64> Series::reminders(const Occurrence &one, const QTimeZone &local) const
{
    const Event &event = m_events[one.event];
    const Zone here;
    QList<qint64> out;
    for (const Alarm &alarm : event.alarms) {
        qint64 at;
        if (alarm.absolute) {
            // of a series it is about the first one, or it would come with each
            if (one.event == m_master && repeats() && one.key != key(event.start, local))
                continue;
            at = alarm.at;
        } else if (one.whole) {
            at = here.moment((alarm.fromEnd ? one.last + 1 : one.first) * Day + alarm.days * Day + alarm.at, local);
        } else {
            const qint64 from = alarm.fromEnd ? one.end : one.start;
            at = (alarm.days ? here.moment(here.civil(from, local) + alarm.days * Day, local) : from) + alarm.at;
        }
        for (int i = 0; i <= alarm.again; ++i)
            if (const qint64 again = at + i * alarm.every; again > alarm.seen && !out.contains(again))
                out << again;
    }
    std::sort(out.begin(), out.end());
    return out;
}
