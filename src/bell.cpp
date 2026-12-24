// SPDX-License-Identifier: GPL-3.0-or-later
#include "bell.h"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QSignalBlocker>

using namespace Qt::StringLiterals;

namespace
{
constexpr qint64 Horizon = 24 * Bell::Hour, Remember = 30 * Horizon, Snooze = 10 * Bell::Minute;
}

QString meetingLink(const Part &event)
{
    static const QRegularExpression known(u"https://(?:[\\w.-]+\\.)?(?:zoom\\.us/(?:j|my|w)/|meet\\.google\\.com/|teams\\.microsoft\\.com/(?:l/meetup-join|meet)/|teams\\.live\\.com/meet/|webex\\.com/|whereby\\.com/|meet\\.jit\\.si/|gotomeeting\\.com/join/|bluejeans\\.com/|chime\\.aws/|meet\\.proton\\.me/)[^\\s<>\"'\\\\]*"_s);
    for (const char *name : {"X-GOOGLE-CONFERENCE", "CONFERENCE", "URL", "LOCATION", "DESCRIPTION"})
        if (const auto match = known.match(event.text(name).left(20'000)); match.hasMatch())
            return match.captured();
    return {};
}

Bell::Bell(Store *store, Clock *clock, Teller *teller, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
    , m_teller(teller)
{
    connect(store, &Store::itemsChanged, this, [this](const QList<qint64> &ids) { m_touched.unite(QSet<qint64>(ids.begin(), ids.end())); });
    connect(teller, &Teller::snooze, this, [this](const QString &id) {
        const qint64 later = m_clock->wall() + Snooze;
        if (!m_shown.contains(id)) // of before this program was started again
            m_shown.insert(id, {{id.section(u'/', 0, 0).toLongLong(), id.section(u'/', 1, 1), id.section(u'/', 2).toLongLong(), true}});
        m_store->begin();
        for (Store::Reminder one : m_shown.take(id)) {
            one.later = later;
            m_store->save(one);
        }
        m_store->commit(); // tells, and so check() comes
    });
    connect(teller, &Teller::gone, this, [this](const QString &id) { m_shown.remove(id); });
    connect(teller, &Teller::back, this, [this] { m_retry = 0; });
}

bool Bell::lookUp(const Store::Reminder &reminder, Due *out) const
{
    out->reminder = reminder;
    out->series = m_store->series(reminder.item);
    return out->series && out->series->find(reminder.key.toLatin1(), m_clock->zone(), &out->when);
}

// (from, to], in ms
QList<Bell::Due> Bell::between(qint64 from, qint64 to) const
{
    QList<Due> out;
    const QTimeZone zone = m_clock->zone();
    const auto day = [&](qint64 seconds) { return Days::of(Zone().civil(seconds, zone)); };
    const QList<qint64> ids = m_store->remindingBetween(from / 1000 - 1, to / 1000 + 1);
    for (const qint64 item : ids) {
        const auto series = m_store->series(item);
        if (!series)
            continue;
        qint64 low = 0, high = 0; // seconds from an occurrence to its reminders
        bool any = false;
        for (const Event &event : series->events())
            for (const Alarm &alarm : event.alarms) {
                any = true;
                if (alarm.absolute) {
                    // only of one: look where that is
                    low = qMin(low, alarm.at - event.start.zone.moment(event.start.civil, zone) - Day);
                    high = qMax(high, alarm.at - event.start.zone.moment(event.start.civil, zone) + Day + alarm.again * alarm.every);
                    continue;
                }
                const qint64 length = event.whole() ? event.length * Day : event.length + event.nominalDays * Day;
                const qint64 at = alarm.at + alarm.days * Day + (alarm.fromEnd ? length : 0);
                low = qMin(low, at);
                high = qMax(high, at + alarm.again * alarm.every);
            }
        if (!any)
            continue;
        series->each(day(from / 1000 - high) - 1, day(to / 1000 - low) + 1, zone, [&](const Occurrence &one) {
            for (const qint64 at : series->reminders(one, zone))
                if (at * 1000 > from && at * 1000 <= to)
                    out << Due{{item, QString::fromLatin1(one.key), at * 1000}, one, series};
        });
    }
    std::sort(out.begin(), out.end(), [](const Due &a, const Due &b) { return std::tie(a.reminder.at, a.when.start, a.reminder.item) < std::tie(b.reminder.at, b.when.start, b.reminder.item); });
    return out;
}

void Bell::check()
{
    const qint64 now = m_clock->wall();
    if (!m_seen)
        m_seen = m_store->meta(u"seen"_s).toLongLong();
    if (!m_seen || m_seen > now) // the first time, or the clock was set back
        m_seen = now;
    const qint64 from = qMax(m_seen, now - 7 * Horizon);

    QHash<QString, Store::Reminder> known;
    const QList<Store::Reminder> old = m_store->reminders();
    for (const Store::Reminder &one : old)
        known.insert(id(one), one);
    QList<Due> due;
    QList<Store::Reminder> save;
    const auto over = [&](const Due &one) { // nobody needs it any more
        const qint64 end = one.when.whole ? Zone().moment((one.when.last + 1) * Day, m_clock->zone()) : one.when.end;
        return end * 1000 < now && one.reminder.at < now - Hour;
    };
    for (const Due &one : between(from, now)) {
        const QString name = id(one.reminder);
        // an event that is made after the moment of its reminder has none
        if (known.contains(name) || (m_touched.contains(one.reminder.item) && !m_plan.contains(name)))
            continue;
        Store::Reminder row = one.reminder;
        row.told = over(one);
        save << row;
        if (!row.told)
            due << one;
    }
    qint64 next = now + Horizon;
    for (Store::Reminder one : old) {
        const bool again = one.later > 0;
        if (one.told && !again)
            continue;
        if (again && one.later > now) {
            next = qMin(next, one.later);
            continue;
        }
        Due found;
        if (!again && m_retry > now) { // nobody could show it a moment ago
            next = qMin(next, m_retry);
            continue;
        }
        if (const bool there = lookUp(one, &found); !there || (!again && over(found))) {
            one.told = true;
            one.later = 0;
            save << one;
        } else if (std::none_of(m_shown.cbegin(), m_shown.cend(), [&](const auto &list) { return std::any_of(list.begin(), list.end(), [&](const auto &r) { return id(r) == id(one); }); })) {
            due << found;
        }
    }
    const bool daily = now - m_store->meta(u"seen"_s).toLongLong() > Horizon || now < m_store->meta(u"seen"_s).toLongLong();
    m_seen = now;
    if (!save.isEmpty() || daily) {
        // first on the disk that it is due, and after it was shown that it was: nothing is lost in between
        const QSignalBlocker quiet(m_store);
        m_store->begin();
        for (const Store::Reminder &one : std::as_const(save))
            m_store->save(one);
        m_store->setMeta(u"seen"_s, QString::number(now));
        m_store->forget(now - Remember);
        if (!m_store->commit())
            qWarning("The reminders couldn't be written: %s", qPrintable(m_store->problem()));
    }

    // what is shown and isn't true any more
    for (const QStringList names = m_shown.keys(); const QString &name : names) {
        const QList<Store::Reminder> &all = m_shown[name];
        const bool gone = std::all_of(all.begin(), all.end(), [&](const Store::Reminder &one) {
            Due found;
            if (!m_touched.contains(one.item))
                return false;
            return !lookUp(one, &found) || !found.series->reminders(found.when, m_clock->zone()).contains(one.at / 1000);
        });
        if (gone && !m_touched.isEmpty()) {
            m_shown.remove(name);
            m_teller->close(name);
        }
    }
    m_touched.clear();
    if (due.size() > Together) {
        tell(due);
    } else {
        for (const Due &one : std::as_const(due))
            tell({one});
    }

    m_plan.clear();
    for (const Due &one : between(now, now + Horizon)) {
        next = qMin(next, one.reminder.at);
        m_plan << id(one.reminder);
    }
    m_next = next;
}

QString Bell::text(const Due &due) const
{
    const QLocale locale;
    const QTimeZone zone = m_clock->zone();
    const auto dateOf = [](Civil day) { const Days::Date d = Days::to(day); return QDate(d.year, d.month, d.day); };
    const Civil today = Days::of(Zone().civil(m_clock->wall() / 1000, zone));
    const auto dayName = [&](Civil day) { return day == today ? tr("Today") : day == today + 1 ? tr("Tomorrow") : day == today - 1 ? tr("Yesterday") : locale.toString(dateOf(day), QLocale::ShortFormat); };
    const auto clock = [&](qint64 moment) { return locale.toString(QTime(0, 0).addSecs(int(Zone().civil(moment, zone) - Days::of(Zone().civil(moment, zone)) * Day)), QLocale::ShortFormat); };
    const Civil first = due.when.whole ? due.when.first : Days::of(Zone().civil(due.when.start, zone));
    QString out = due.when.whole ? dayName(first) : due.when.end > due.when.start ? tr("%1, %2 to %3").arg(dayName(first), clock(due.when.start), clock(due.when.end)) : tr("%1, %2").arg(dayName(first), clock(due.when.start));
    if (const QString place = due.series->events()[due.when.event].part->text("LOCATION").simplified(); !place.isEmpty() && !place.startsWith("https://"_L1))
        out += u'\n' + place.left(200);
    return out;
}

void Bell::tell(const QList<Due> &all)
{
    const auto title = [](const Due &one) {
        const QString text = one.series->events()[one.when.event].part->text("SUMMARY").simplified().left(300);
        return text.isEmpty() ? tr("(No title)") : text;
    };
    Teller::Note note;
    QList<Store::Reminder> rows;
    for (const Due &one : all)
        rows << one.reminder;
    note.item = rows.first().item;
    note.key = rows.first().key;
    if (all.size() == 1) {
        note.title = title(all.first());
        note.text = text(all.first());
        note.link = meetingLink(*all.first().series->events()[all.first().when.event].part);
    } else {
        note.title = tr("%n event(s)", nullptr, int(all.size()));
        QStringList lines;
        for (const Due &one : all.mid(0, 8))
            lines << title(one) + u" · "_s + text(one).section(u'\n', 0, 0);
        if (all.size() > 8)
            lines << u"…"_s;
        note.text = lines.join(u'\n');
    }
    const QString name = id(rows.first());
    m_shown.insert(name, rows);
    m_teller->show(name, note, [this, name, rows](bool shown) {
        if (!shown) { // try again: it stays in the database as not told
            m_shown.remove(name);
            m_retry = m_clock->wall() + Minute;
            m_next = m_next ? qMin(m_next, m_retry) : m_retry;
        }
        m_store->begin();
        for (Store::Reminder row : rows)
            if (shown) {
                row.told = true;
                row.later = 0;
                m_store->save(row);
            }
        m_store->commit();
    });
}
