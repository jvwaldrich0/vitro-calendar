// SPDX-License-Identifier: GPL-3.0-or-later
#include "mirror.h"

#include <KHolidays/HolidayRegion>
#include <QCollator>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = QStringLiteral(APP_ID), Path = u"/Calendar"_s;
const QString Tasks = u"io.github.jvwaldrich0.VitroTasks"_s, TasksPath = u"/Tasks"_s;

// Dates have a language of their own in the settings of the system. Asking the C library fails when that isn't generated.
QLocale ofTimes()
{
    for (const char *name : {"LC_ALL", "LC_TIME", "LANG"})
        if (const QString value = qEnvironmentVariable(name); !value.isEmpty())
            return QLocale(value);
    return QLocale::c();
}

QString capital(const QString &text)
{
    return text.isEmpty() ? text : text.left(1).toUpper() + text.mid(1);
}

int minutesOf(const QString &when) // 2026-12-24T09:30
{
    return when.mid(11, 2).toInt() * 60 + when.mid(14, 2).toInt();
}

QDateTime wall(const QString &when) // as if every day had 24 hours
{
    return QDateTime(QDate::fromString(when.left(10), Qt::ISODate), QTime(0, 0).addSecs(minutesOf(when) * 60), QTimeZone::UTC);
}
}

Mirror::Mirror(QObject *parent)
    : QObject(parent)
    , m_locale(ofTimes())
    , m_today(QDate::currentDate().toString(Qt::ISODate))
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"Changed"_s, this, SLOT(refresh()));
    bus.connect(Tasks, TasksPath, Tasks, u"Changed"_s, this, SLOT(refreshTasks()));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Mirror::refresh);
    auto *other = new QDBusServiceWatcher(Tasks, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(other, &QDBusServiceWatcher::serviceOwnerChanged, this, &Mirror::refreshTasks);
    beat();
}

// The line of the hour is moved by the window; here it is only another day.
void Mirror::beat()
{
    const QString now = QDate::currentDate().toString(Qt::ISODate);
    if (now != m_today) {
        m_today = now;
        Q_EMIT dayChanged();
    }
    const qint64 left = QDateTime::currentDateTime().msecsTo(QDate::currentDate().addDays(1).startOfDay());
    QTimer::singleShot(std::clamp<qint64>(left + 500, 500, 3'600'000), Qt::CoarseTimer, this, &Mirror::beat); // an hour at most: a timer doesn't count while the computer sleeps
}

qreal Mirror::pace() const
{
    return qBound(0.0, QSettings(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/kdeglobals"_s, QSettings::IniFormat).value(u"KDE/AnimationDurationFactor"_s, 1.0).toDouble(), 4.0);
}

// ---- Days and hours

QString Mirror::shift(const QString &day, int days, int months) const
{
    return read(day).addMonths(months).addDays(days).toString(Qt::ISODate);
}

int Mirror::apart(const QString &from, const QString &to) const
{
    return int(read(from).daysTo(read(to)));
}

QString Mirror::weekOf(const QString &day) const
{
    const QDate date = read(day);
    return date.addDays(-((date.dayOfWeek() - weekStart() + 7) % 7)).toString(Qt::ISODate);
}

QString Mirror::monthOf(const QString &day) const
{
    return day.left(8) + u"01"_s;
}

int Mirror::weekday(const QString &day) const
{
    return read(day).dayOfWeek();
}

int Mirror::number(const QString &day) const
{
    return read(day).day();
}

int Mirror::isoWeek(const QString &day) const
{
    return read(day).weekNumber();
}

QString Mirror::write(const QString &day, const QString &how) const
{
    const QDate date = read(day);
    if (how == "month"_L1)
        return capital(m_locale.standaloneMonthName(date.month())) + u' ' + QString::number(date.year());
    if (how == "monthShort"_L1)
        return capital(m_locale.standaloneMonthName(date.month(), QLocale::ShortFormat)).remove(u'.');
    if (how == "weekday"_L1)
        return capital(m_locale.standaloneDayName(date.dayOfWeek(), QLocale::ShortFormat)).remove(u'.');
    if (how == "weekdayLong"_L1)
        return capital(m_locale.standaloneDayName(date.dayOfWeek()));
    if (how == "narrow"_L1)
        return m_locale.standaloneDayName(date.dayOfWeek(), QLocale::NarrowFormat).toUpper();
    if (how == "short"_L1)
        return m_locale.toString(date, QLocale::ShortFormat);
    if (how == "long"_L1) // without the year when it is this one
        return capital(m_locale.toString(date, QLocale::LongFormat));
    if (how == "relative"_L1) {
        const qint64 ahead = read(m_today).daysTo(date);
        return ahead == 0 ? tr("Today") : ahead == 1 ? tr("Tomorrow") : ahead == -1 ? tr("Yesterday") : ahead > 1 && ahead < 7 ? write(day, u"weekdayLong"_s) : write(day, u"short"_s);
    }
    return day;
}

QString Mirror::span(const QString &first, const QString &last) const
{
    const QDate a = read(first), b = read(last);
    if (a == b)
        return write(first, u"long"_s);
    const auto month = [&](const QDate &date) { return m_locale.standaloneMonthName(date.month(), QLocale::ShortFormat).remove(u'.'); };
    if (a.year() != b.year())
        return u"%1 %2 %3 – %4 %5 %6"_s.arg(a.day()).arg(month(a)).arg(a.year()).arg(b.day()).arg(month(b)).arg(b.year());
    if (a.month() != b.month())
        return u"%1 %2 – %3 %4 %5"_s.arg(a.day()).arg(month(a)).arg(b.day()).arg(month(b)).arg(b.year());
    return u"%1 – %2 %3 %4"_s.arg(a.day()).arg(b.day()).arg(m_locale.standaloneMonthName(a.month())).arg(a.year());
}

QString Mirror::clock(int minutes, bool brief) const
{
    const QTime time = QTime(0, 0).addSecs(((minutes % 1440) + 1440) % 1440 * 60);
    const QString format = m_locale.timeFormat(QLocale::ShortFormat);
    if (brief && format.contains(u'a', Qt::CaseInsensitive) && time.minute() == 0)
        return m_locale.toString(time, u"h AP"_s);
    return m_locale.toString(time, QLocale::ShortFormat);
}

QString Mirror::time(const QString &when) const
{
    return clock(minutesOf(when));
}

QString Mirror::readTime(const QString &typed) const
{
    static const QRegularExpression some(u"^\\s*(\\d{1,2})(?:\\s*[:.hH,]\\s*(\\d{0,2})|(\\d{2}))?\\s*(?:m|min)?\\s*([^\\d\\s:.].*)?$"_s);
    const auto match = some.match(typed.simplified());
    if (!match.hasMatch())
        return {};
    int hour = match.captured(1).toInt();
    const int minute = (match.captured(2).isEmpty() ? match.captured(3) : match.captured(2)).toInt();
    const QString tail = match.captured(4).toLower().remove(u'.').remove(u' ');
    if (!tail.isEmpty()) {
        const bool after = tail == "pm"_L1 || tail == "p"_L1 || tail == m_locale.pmText().simplified().toLower().remove(u'.').remove(u' '), before = tail == "am"_L1 || tail == "a"_L1 || tail == m_locale.amText().simplified().toLower().remove(u'.').remove(u' ');
        if ((!after && !before) || hour < 1 || hour > 12)
            return {};
        hour = hour % 12 + (after ? 12 : 0);
    }
    return hour < 24 && minute < 60 ? QTime(hour, minute).toString(u"HH:mm"_s) : QString();
}

QString Mirror::readDay(const QString &typed, const QString &near) const
{
    const QString text = typed.trimmed();
    if (const QDate iso = QDate::fromString(text, Qt::ISODate); iso.isValid())
        return iso.toString(Qt::ISODate);
    // the order of the locale, with any sign in between, with or without the year
    const QString format = m_locale.dateFormat(QLocale::ShortFormat);
    QString order;
    for (QChar c : format)
        if (const QChar l = c.toLower(); (l == u'd' || l == u'm' || l == u'y') && !order.contains(l))
            order += l;
    static const QRegularExpression split(u"[^\\d]+"_s);
    const QStringList parts = text.split(split, Qt::SkipEmptyParts);
    if (parts.size() < 1 || parts.size() > 3)
        return {};
    const QDate from = read(near);
    int day = from.day(), month = from.month(), year = from.year();
    if (parts.size() == 1) {
        day = parts[0].toInt();
    } else {
        if (parts.size() == 2)
            order.remove(u'y');
        for (int i = 0; i < parts.size() && i < order.size(); ++i) {
            const int n = parts[i].toInt();
            if (order[i] == u'd')
                day = n;
            else if (order[i] == u'm')
                month = n;
            else
                year = parts[i].size() <= 2 ? 2000 + n : n;
        }
    }
    const QDate out(year, month, day);
    return out.isValid() && year > 0 && year < 10000 ? out.toString(Qt::ISODate) : QString();
}

int Mirror::minutes() const
{
    return QTime::currentTime().msecsSinceStartOfDay() / 60000;
}

QString Mirror::later(const QString &when, int minutes) const
{
    return wall(when).addSecs(qint64(minutes) * 60).toString(u"yyyy-MM-ddTHH:mm"_s);
}

int Mirror::between(const QString &from, const QString &to) const
{
    return int(wall(from).secsTo(wall(to)) / 60);
}

QString Mirror::moment(double ms) const
{
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(qint64(ms));
    const QString time = m_locale.toString(when.time(), QLocale::ShortFormat);
    return when.date() == QDate::currentDate() ? time : write(when.date().toString(Qt::ISODate), u"relative"_s) + u", "_s + time;
}

QString Mirror::duration(int minutes) const
{
    const int days = minutes / 1440, hours = minutes / 60 % 24, rest = minutes % 60;
    QStringList out;
    if (days)
        out << (days % 7 ? tr("%n day(s)", nullptr, days) : tr("%n week(s)", nullptr, days / 7));
    if (hours)
        out << tr("%1 h").arg(hours);
    if (rest || out.isEmpty())
        out << tr("%1 min").arg(rest);
    return out.join(u' ');
}

QString Mirror::zoneName(const QString &zone) const
{
    return zone.section(u'/', -1).replace(u'_', u' ');
}

QVariantList Mirror::zones() const
{
    static const QStringList places{u"Africa"_s, u"America"_s, u"Antarctica"_s, u"Arctic"_s, u"Asia"_s, u"Atlantic"_s, u"Australia"_s, u"Europe"_s, u"Indian"_s, u"Pacific"_s};
    QList<QPair<QString, QVariantMap>> found;
    const auto ids = QTimeZone::availableTimeZoneIds();
    for (const QByteArray &id : ids) {
        const QString zone = QString::fromLatin1(id);
        if (!places.contains(zone.section(u'/', 0, 0)))
            continue;
        const QLocale::Territory land = QTimeZone(id).territory();
        found.append({zoneName(zone), {{u"zone"_s, zone}, {u"name"_s, zoneName(zone)}, {u"symbol"_s, land == QLocale::AnyTerritory ? QString() : QLocale::territoryToString(land)}}});
    }
    std::sort(found.begin(), found.end(), [order = QCollator()](const auto &a, const auto &b) { return order(a.first, b.first); });
    QVariantList out{QVariantMap{{u"zone"_s, u"UTC"_s}, {u"name"_s, u"UTC"_s}}};
    for (const auto &one : std::as_const(found))
        out << one.second;
    return out;
}

bool Mirror::known(const QString &zone) const
{
    return !zone.isEmpty() && QTimeZone(zone.toLatin1()).isValid();
}

QString Mirror::elsewhere(const QString &when, const QString &zone) const
{
    const QDateTime here = QDateTime(read(when.left(10)), QTime(0, 0).addSecs(minutesOf(when) * 60), QTimeZone(zone.toLatin1())).toLocalTime();
    return write(here.date().toString(Qt::ISODate), u"weekday"_s) + u", "_s + m_locale.toString(here, QLocale::ShortFormat);
}

bool Mirror::sameZone(const QString &zone, const QString &when) const
{
    const QTimeZone there(zone.toLatin1());
    if (!there.isValid())
        return false;
    const QDateTime moment(QDate::fromString(when.left(10), Qt::ISODate), QTime(0, 0).addSecs(minutesOf(when) * 60));
    return there.offsetFromUtc(moment) == moment.offsetFromUtc();
}

// ---- The service

void Mirror::ask(const QString &method, const QVariantList &arguments, const std::function<void(const QString &)> &then)
{
    auto message = QDBusMessage::createMethodCall(Name, Path, Name, method);
    message.setArguments(arguments);
    static const QStringList slow{u"AddAccount"_s, u"SetPassword"_s, u"SignIn"_s, u"Import"_s, u"Look"_s, u"Export"_s}; // a server, a file, or the person who opens the keyring
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, slow.contains(method) ? 600'000 : 10'000), this); // the bus starts the service if it has to
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, then] {
        watch->deleteLater();
        const QDBusMessage reply = watch->reply();
        if (reply.type() == QDBusMessage::ErrorMessage)
            Q_EMIT failed(reply.errorName() == QString(Name + u".Error"_s) ? reply.errorMessage() : tr("The service that keeps the calendars doesn't answer."));
        else if (then)
            then(reply.arguments().value(0).toString());
    });
}

void Mirror::refresh()
{
    ask(u"State"_s, {}, [this](const QString &now) {
        if (now == m_text)
            return;
        m_text = now;
        m_state = QJsonDocument::fromJson(now.toUtf8()).object().toVariantMap();
        Q_EMIT changed();
    });
    reload();
}

void Mirror::refreshTasks()
{
    auto bus = QDBusConnection::sessionBus();
    const bool there = bus.interface() && bus.interface()->isServiceRegistered(Tasks);
    if (there != m_hasTasks) {
        m_hasTasks = there;
        Q_EMIT extrasChanged();
    }
    if (!there || !m_tasks) {
        if (!m_taskEvents.isEmpty()) {
            m_taskEvents.clear();
            place();
        }
        return;
    }
    auto call = QDBusMessage::createMethodCall(Tasks, TasksPath, Tasks, u"State"_s);
    call.setAutoStartService(false);
    auto *watch = new QDBusPendingCallWatcher(bus.asyncCall(call, 8000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        watch->deleteLater();
        const QJsonArray all = QJsonDocument::fromJson(watch->reply().arguments().value(0).toString().toUtf8()).object().value("tasks"_L1).toArray();
        QVariantList now;
        for (const auto &one : all) {
            const QString date = one["date"_L1].toString(), time = one["time"_L1].toString();
            if (one["done"_L1].toBool() || !QDate::fromString(date, Qt::ISODate).isValid())
                continue;
            const QString start = time.isEmpty() ? date : date + u'T' + time;
            now << QVariantMap{{u"task"_s, one["id"_L1].toString()}, {u"title"_s, one["text"_L1].toString()}, {u"allDay"_s, time.isEmpty()}, {u"start"_s, start}, {u"end"_s, time.isEmpty() ? date : later(start, 30)}, {u"readOnly"_s, true}, {u"calendar"_s, u"tasks"_s}};
        }
        if (now != m_taskEvents) {
            m_taskEvents = now;
            place();
        }
    });
}

void Mirror::setTasks(bool on)
{
    if (m_tasks == on)
        return;
    m_tasks = on;
    refreshTasks();
    Q_EMIT extrasChanged();
}

void Mirror::load(const QString &from, const QString &to)
{
    if (!m_wantedFrom.isEmpty() && from >= m_wantedFrom && to <= m_wantedTo && apart(m_wantedFrom, from) >= 7 && apart(to, m_wantedTo) >= 7)
        return; // it is here, with something around it
    m_wantedFrom = shift(from, -45);
    m_wantedTo = shift(to, 45);
    reload();
}

void Mirror::reload()
{
    if (m_wantedFrom.isEmpty())
        return;
    ask(u"Events"_s, {m_wantedFrom, m_wantedTo}, [this, from = m_wantedFrom, to = m_wantedTo](const QString &now) {
        if (from != m_wantedFrom || to != m_wantedTo || (now == m_eventText && from == m_from && to == m_to))
            return;
        m_eventText = now;
        m_from = from;
        m_to = to;
        const QJsonObject all = QJsonDocument::fromJson(now.toUtf8()).object();
        m_events = all.value("events"_L1).toArray().toVariantList();
        m_cut = all.value("cut"_L1).toBool();
        setHolidays(m_holidays);
        place();
    });
}

void Mirror::place()
{
    m_all = m_events + m_taskEvents;
    m_places.clear();
    m_places.reserve(m_all.size());
    for (const QVariant &one : std::as_const(m_all)) {
        const QVariantMap event = one.toMap();
        const QString start = event[u"start"_s].toString(), end = event[u"end"_s].toString();
        Board::Event at;
        at.whole = event[u"allDay"_s].toBool();
        at.first = read(start.left(10)).toJulianDay();
        at.last = read(end.left(10)).toJulianDay();
        if (!at.whole) {
            at.from = minutesOf(start);
            at.to = minutesOf(end);
            if (at.to == 0 && at.last > at.first) { // until midnight isn't the next day
                --at.last;
                at.to = 1440;
            }
        }
        m_places << at;
    }
    ++m_stamp;
    Q_EMIT eventsChanged();
}

QVariantMap Mirror::at(int event) const
{
    if (event < 0 || event >= m_all.size()) // while the views change
        return {{u"start"_s, QString()}, {u"end"_s, QString()}};
    return m_all[event].toMap();
}

int Mirror::find(double id, const QString &key) const
{
    for (int i = 0; i < m_events.size(); ++i)
        if (const QVariantMap one = m_events[i].toMap(); one[u"id"_s].toDouble() == id && one[u"key"_s].toString() == key)
            return i;
    return -1;
}

QVariantList Mirror::bars(const QString &first, int days, bool all) const
{
    QVariantList out;
    const auto bars = Board::bars(m_places, read(first).toJulianDay(), days, all);
    for (const Board::Bar &one : bars)
        out << QVariantMap{{u"event"_s, one.event}, {u"day"_s, one.day}, {u"days"_s, one.days}, {u"lane"_s, one.lane}, {u"begins"_s, one.begins}, {u"ends"_s, one.ends}, {u"wide"_s, m_places[one.event].wide()}};
    return out;
}

QVariantList Mirror::boxes(const QString &day) const
{
    QVariantList out;
    const auto boxes = Board::boxes(m_places, read(day).toJulianDay());
    for (const Board::Box &one : boxes)
        out << QVariantMap{{u"event"_s, one.event}, {u"from"_s, one.from}, {u"to"_s, one.to}, {u"column"_s, one.column}, {u"columns"_s, one.columns}, {u"span"_s, one.span}};
    return out;
}

QVariantList Mirror::on(const QString &day) const
{
    const qint64 number = read(day).toJulianDay();
    QList<int> found;
    for (int i = 0; i < m_places.size(); ++i)
        if (m_places[i].first <= number && m_places[i].last >= number)
            found << i;
    std::stable_sort(found.begin(), found.end(), [&](int a, int b) {
        const auto from = [&](int i) { return m_places[i].wide() || m_places[i].first < number ? -1 : m_places[i].from; };
        return from(a) < from(b);
    });
    QVariantList out;
    for (int one : std::as_const(found))
        out << one;
    return out;
}

QVariantList Mirror::agenda(const QString &from, int days) const
{
    QVariantList out;
    for (int i = 0; i < days; ++i) {
        const QString day = shift(from, i);
        const QVariantList all = on(day);
        bool first = true;
        if (const QString name = holiday(day); !name.isEmpty()) {
            out << QVariantMap{{u"day"_s, day}, {u"event"_s, -1}, {u"first"_s, true}, {u"holiday"_s, name}};
            first = false;
        }
        for (const QVariant &event : all) {
            out << QVariantMap{{u"day"_s, day}, {u"event"_s, event}, {u"first"_s, first}, {u"holiday"_s, QString()}};
            first = false;
        }
    }
    return out;
}

QString Mirror::holidayPlace() const
{
    static const QString code = KHolidays::HolidayRegion::defaultRegionCode(QLocale::territoryToCode(m_locale.territory()).toLower(), QLocale::languageToCode(m_locale.language()));
    return m_locale.territory() == QLocale::AnyTerritory || m_locale == QLocale::c() ? QString() : code.isEmpty() ? QString() : KHolidays::HolidayRegion(code).name();
}

void Mirror::setHolidays(bool on)
{
    const bool other = on != m_holidays;
    m_holidays = on;
    m_holidayNames.clear();
    if (on && !m_wantedFrom.isEmpty() && !holidayPlace().isEmpty()) {
        static const KHolidays::HolidayRegion region(KHolidays::HolidayRegion::defaultRegionCode(QLocale::territoryToCode(m_locale.territory()).toLower(), QLocale::languageToCode(m_locale.language())));
        const auto all = region.rawHolidaysWithAstroSeasons(read(m_wantedFrom), read(m_wantedTo));
        for (const KHolidays::Holiday &one : all) {
            if (one.dayType() != KHolidays::Holiday::NonWorkday)
                continue;
            for (int i = 0; i < one.duration(); ++i) {
                QString &name = m_holidayNames[one.observedStartDate().addDays(i).toString(Qt::ISODate)];
                name += (name.isEmpty() ? u""_s : u", "_s) + one.name();
            }
        }
    }
    if (other) {
        ++m_stamp;
        Q_EMIT eventsChanged();
        Q_EMIT extrasChanged();
    }
}

QString Mirror::holiday(const QString &day) const
{
    return m_holidayNames.value(day);
}

void Mirror::act(const QString &method, const QVariantList &arguments, const QJSValue &then)
{
    QVariantList real;
    for (const QVariant &one : arguments) // numbers of JavaScript are double; the only ones that go there are of events
        real << (one.typeId() == QMetaType::Double || one.typeId() == QMetaType::Int ? QVariant(qlonglong(one.toDouble())) : one);
    ask(method, real, [this, then](const QString &said) {
        if (!then.isCallable())
            return;
        const QJsonDocument json = QJsonDocument::fromJson(said.toUtf8());
        then.call({json.isObject() ? qjsEngine(this)->toScriptValue(json.object().toVariantMap()) : QJSValue(said)});
    });
}

void Mirror::tell(const QString &method, const QVariantMap &fields, const QJSValue &then)
{
    act(method, {QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(fields)).toJson(QJsonDocument::Compact))}, then);
}

void Mirror::openTask(const QString &id)
{
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(Tasks, TasksPath, Tasks, u"Show"_s) << id);
}

void Mirror::visit(const QString &link) const
{
    if (const QUrl url(link); url.scheme() == "https"_L1 || url.scheme() == "http"_L1)
        QDesktopServices::openUrl(url);
}
