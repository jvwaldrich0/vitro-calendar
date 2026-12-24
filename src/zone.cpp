// SPDX-License-Identifier: GPL-3.0-or-later
#include "zone.h"

#include <QDateTime>

namespace
{
// QDateTime answers for the years that a calendar has; outside of them time goes on without changes.
constexpr Civil Oldest = -62'135'596'800 + 86400 * 2, Newest = 253'402'300'799 - 86400 * 2; // the years 1 and 9999
}

Zone Zone::utc()
{
    Zone zone;
    zone.m_kind = Utc;
    return zone;
}

Zone Zone::named(const QTimeZone &named)
{
    Zone zone;
    zone.m_kind = Named;
    zone.m_named = named;
    return zone;
}

Zone Zone::own(const QList<Observance> &observances)
{
    Zone zone;
    zone.m_kind = Own;
    zone.m_own = std::make_shared<const QList<Observance>>(observances);
    return zone;
}

QTimeZone Zone::find(const QByteArray &written)
{
    QByteArray id = written.trimmed();
    if (id.startsWith('"') && id.endsWith('"'))
        id = id.mid(1, id.size() - 2);
    if (id.isEmpty() || id.size() > 200)
        return {};
    const auto known = [](const QByteArray &name) { return QTimeZone::isTimeZoneIdAvailable(name) ? QTimeZone(name) : QTimeZone(); };
    if (const QTimeZone zone = known(id); zone.isValid())
        return zone;
    if (const QByteArray iana = QTimeZone::windowsIdToDefaultIanaId(id); !iana.isEmpty())
        return known(iana);
    // "/freeassociation.sourceforge.net/Europe/Lisbon", "/citadel.org/20250101_1/America/Argentina/Ushuaia"
    if (id.startsWith('/')) {
        const auto parts = id.split('/');
        for (int n = 3; n >= 2; --n)
            if (parts.size() > n)
                if (const QTimeZone zone = known(parts.last(n).join('/')); zone.isValid())
                    return zone;
    }
    return {};
}

int Zone::ahead(qint64 when, bool isMoment) const
{
    // the last onset before it wins; two years back there is one of each kind
    const Observance *last = nullptr, *earliest = nullptr;
    qint64 at = 0;
    bool skipped = false; // the hour that a change jumps over
    for (const Observance &one : *m_own) {
        if (!earliest || one.start < earliest->start)
            earliest = &one;
        const Civil shift = isMoment ? one.from : 0; // onsets are on the clock of before them
        const auto take = [&](Civil onset) {
            const qint64 mark = onset - shift;
            if (mark <= when && (!last || mark >= at)) {
                last = &one;
                at = mark;
                skipped = !isMoment && when < onset + one.to - one.from;
            }
        };
        take(one.start);
        for (Civil more : one.more)
            take(more);
        if (one.repeats) {
            Rule rule = one.rule;
            if (rule.until != Rule::Forever)
                rule.until += one.from;
            const Civil to = when + shift;
            Civil found = one.start;
            if (rule.each(one.start, false, to - 2 * 366 * 86400, to, [&](Civil time) { found = time; return true; }); found != one.start)
                take(found);
            else if (rule.until < to && rule.until != Rule::Forever) { // it ended long ago, and may be the last one all the same
                rule.each(one.start, false, rule.until - 2 * 366 * 86400, rule.until, [&](Civil time) { found = time; return true; });
                take(found);
            }
        }
    }
    if (!last)
        return earliest ? earliest->from : 0;
    return skipped ? last->from : last->to;
}

qint64 Zone::moment(Civil time, const QTimeZone &local) const
{
    if (m_kind == Utc)
        return time;
    if (m_kind == Own)
        return time - ahead(time, false);
    const Civil kept = qBound(Oldest, time, Newest);
    const Civil day = Days::of(kept);
    const QDateTime when(QDate(1970, 1, 1).addDays(day), QTime::fromMSecsSinceStartOfDay(int(kept - day * 86400) * 1000), m_kind == Named ? m_named : local, QDateTime::TransitionResolution::RelativeToBefore);
    return when.toSecsSinceEpoch() + time - kept;
}

Civil Zone::civil(qint64 moment, const QTimeZone &local) const
{
    if (m_kind == Utc)
        return moment;
    if (m_kind == Own)
        return moment + ahead(moment, true);
    const qint64 kept = qBound(Oldest, moment, Newest);
    return moment + (m_kind == Named ? m_named : local).offsetFromUtc(QDateTime::fromSecsSinceEpoch(kept, QTimeZone::UTC));
}
