// SPDX-License-Identifier: GPL-3.0-or-later
#include "tasks.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDate>
#include <QJsonDocument>
#include <QTime>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = u"io.github.jvwaldrich0.VitroTasks"_s, Path = u"/Tasks"_s;
constexpr int Long = 30; // minutes on the page of hours: a task has no end

QString text(const QVariantMap &fields)
{
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(fields)).toJson(QJsonDocument::Compact));
}

// The names that Todoist gives to colors, as Vitro Tasks shows them.
QString tint(const QString &color)
{
    static const QHash<QString, QString> colors{{u"berry_red"_s, u"#b8255f"_s}, {u"red"_s, u"#dc4c3e"_s}, {u"orange"_s, u"#c77100"_s}, {u"yellow"_s, u"#b29104"_s}, {u"olive_green"_s, u"#949c31"_s},
                                                {u"lime_green"_s, u"#65a33a"_s}, {u"green"_s, u"#369307"_s}, {u"mint_green"_s, u"#42a393"_s}, {u"teal"_s, u"#148fad"_s}, {u"sky_blue"_s, u"#319dc0"_s},
                                                {u"light_blue"_s, u"#6988a4"_s}, {u"blue"_s, u"#4180ff"_s}, {u"grape"_s, u"#692ec2"_s}, {u"violet"_s, u"#ca3fee"_s}, {u"lavender"_s, u"#a4698c"_s},
                                                {u"magenta"_s, u"#e05095"_s}, {u"salmon"_s, u"#c9766f"_s}, {u"grey"_s, u"#999999"_s}, {u"taupe"_s, u"#8f7a69"_s}};
    return colors.value(color, u"#808080"_s);
}

QString plain(const QString &text) // for searching
{
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_D))
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}
}

Tasks::Tasks(QObject *parent)
    : QObject(parent)
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"Changed"_s, this, SLOT(refresh()));
    bus.connect(Name, Path, Name, u"Trouble"_s, this, SLOT(trouble(QString)));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Tasks::owner);
    m_grace.setSingleShot(true);
    m_grace.setInterval(Grace);
    connect(&m_grace, &QTimer::timeout, this, &Tasks::refresh);
}

void Tasks::set(const QString &state)
{
    if (state != "fine"_L1 && state != "silent"_L1) {
        m_all = {};
        m_lists.clear();
        m_text.clear();
    } else if (state == m_state) {
        return;
    }
    m_state = state;
    Q_EMIT changed();
}

void Tasks::setShown(bool on)
{
    if (m_shown == on)
        return;
    m_shown = on;
    Q_EMIT changed();
}

void Tasks::owner()
{
    const auto *bus = QDBusConnection::sessionBus().interface();
    if (bus && bus->isServiceRegistered(Name))
        refresh();
    else if (m_state == "fine"_L1 || m_state == "silent"_L1)
        m_grace.start(); // systemd starts it again in a second
}

void Tasks::ask(const QString &method, const QVariantList &arguments, bool starts, const std::function<void(const QDBusMessage &)> &then)
{
    auto message = QDBusMessage::createMethodCall(Name, Path, Name, method);
    message.setArguments(arguments);
    message.setAutoStartService(starts);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 8000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [watch, then] {
        watch->deleteLater();
        then(watch->reply());
    });
}

void Tasks::refresh()
{
    const auto *bus = QDBusConnection::sessionBus().interface();
    if (!bus)
        return;
    if (!bus->isServiceRegistered(Name)) {
        if (!m_grace.isActive())
            set(bus->activatableServiceNames().value().contains(Name) ? u"stopped"_s : QString());
        return;
    }
    read({});
}

void Tasks::read(const std::function<void(bool)> &then)
{
    ask(u"State"_s, {}, false, [this, then](const QDBusMessage &reply) {
        const QString now = reply.arguments().value(0).toString();
        const QJsonObject all = reply.type() == QDBusMessage::ReplyMessage ? QJsonDocument::fromJson(now.toUtf8()).object() : QJsonObject();
        if (const bool good = all.value("tasks"_L1).isArray(); !good) {
            const auto *bus = QDBusConnection::sessionBus().interface();
            if (bus && bus->isServiceRegistered(Name)) // else owner() knows
                set(u"silent"_s);
            if (then)
                then(false);
            return;
        }
        m_grace.stop();
        if (now != m_text || m_state != "fine"_L1) {
            m_text = now;
            m_all = all.value("tasks"_L1).toArray();
            QList<QJsonObject> lists;
            for (const auto lists_ = all.value("projects"_L1).toArray(); const auto &one : lists_)
                lists << one.toObject();
            std::stable_sort(lists.begin(), lists.end(), [](const QJsonObject &a, const QJsonObject &b) { return a["order"_L1].toInt() < b["order"_L1].toInt(); });
            m_lists.clear();
            for (const QJsonObject &one : std::as_const(lists)) {
                const QString id = one["id"_L1].toString(), name = one["name"_L1].toString();
                m_lists << QVariantMap{{u"id"_s, id}, {u"name"_s, id == "inbox"_L1 ? tr("Inbox") : name}, {u"color"_s, tint(one["color"_L1].toString())}};
            }
            m_state = u"fine"_s;
            Q_EMIT changed();
        }
        if (then)
            then(true);
    });
}

QJsonObject Tasks::task(const QString &id) const
{
    for (const auto &one : m_all)
        if (one["id"_L1].toString() == id && !one["gone"_L1].toBool())
            return one.toObject();
    return {};
}

QVariantMap Tasks::show(const QJsonObject &one, const QString &today) const
{
    const QString date = one["date"_L1].toString(), time = one["time"_L1].toString(), list = one["project"_L1].toString();
    const bool done = one["done"_L1].toBool(), overdue = !date.isEmpty() && !done && date < today, whole = time.isEmpty() || overdue;
    const QString day = overdue ? today : date; // it waits today, as in Vitro Tasks
    QVariantMap out{{u"task"_s, one["id"_L1].toString()}, {u"title"_s, one["text"_L1].toString()}, {u"calendar"_s, u"tasks"_s}, {u"list"_s, list}, {u"date"_s, date}, {u"time"_s, time},
                    {u"done"_s, done}, {u"overdue"_s, overdue}, {u"repeats"_s, !one["repeat"_L1].toString().isEmpty()}, {u"repeat"_s, one["repeat"_L1].toString()}, {u"allDay"_s, whole}, {u"start"_s, day}, {u"end"_s, day}};
    for (const QVariant &each : m_lists)
        if (const QVariantMap its = each.toMap(); its[u"id"_s] == list) {
            out[u"color"_s] = its[u"color"_s];
            out[u"listName"_s] = its[u"name"_s];
        }
    if (!whole) {
        const QTime from = QTime::fromString(time, u"HH:mm"_s);
        out[u"start"_s] = QString(day + u'T' + time);
        out[u"end"_s] = QString(day + u'T' + QTime(0, 0).addSecs(std::min(from.msecsSinceStartOfDay() / 60000 + Long, 1439) * 60).toString(u"HH:mm"_s));
    }
    return out;
}

QVariantList Tasks::dated(const QString &today) const
{
    QVariantList out;
    if (m_shown)
        for (const auto &one : m_all) {
            const QString date = one["date"_L1].toString(), time = one["time"_L1].toString();
            if (one["gone"_L1].toBool() || !QDate::fromString(date, Qt::ISODate).isValid() || (!time.isEmpty() && !QTime::fromString(time, u"HH:mm"_s).isValid()))
                continue;
            if (one["done"_L1].toBool() && (one["doneOn"_L1].toString() != today || !one["doneWith"_L1].toString().isEmpty()))
                continue; // the ones of today can be taken back; the others are history, and Vitro Tasks has it
            out << show(one.toObject(), today);
        }
    return out;
}

QVariantList Tasks::undated() const
{
    QVariantList out;
    if (m_shown)
        for (const auto &one : m_all)
            if (!one["gone"_L1].toBool() && !one["done"_L1].toBool() && one["date"_L1].toString().isEmpty() && one["parent"_L1].toString().isEmpty())
                out << show(one.toObject(), {});
    return out;
}

QVariantList Tasks::find(const QString &words, const QString &today) const
{
    QVariantList out;
    const QString wanted = plain(words).simplified();
    if (m_shown && !wanted.isEmpty())
        for (const auto &one : m_all)
            if (!one["gone"_L1].toBool() && !one["done"_L1].toBool() && plain(one["text"_L1].toString()).contains(wanted) && out.size() < 50)
                out << show(one.toObject(), today);
    return out;
}

// ---- Changes

void Tasks::send(const QString &id, const QString &method, const QVariantList &arguments, const Check &check, const Then &then)
{
    if (m_busy.contains(id))
        return;
    m_busy.insert(id);
    m_trouble.clear();
    ask(method, arguments, true, [this, id, check, then](const QDBusMessage &reply) {
        const bool answered = reply.type() == QDBusMessage::ReplyMessage;
        const QString problem = m_trouble, answer = reply.arguments().value(0).toString(); // it says what it couldn't write before it answers
        read([=, this](bool good) {
            m_busy.remove(id);
            if (!answered)
                then(good ? tr("Vitro Tasks didn't answer. What you see now is what it has.") : tr("Vitro Tasks doesn't answer. Look there whether this was changed."));
            else if (!problem.isEmpty())
                then(problem);
            else if (good && !check(answer))
                then(tr("Vitro Tasks didn't take this change. The task may be gone there."));
            else
                then({}); // what it answered is on its disk, also when it ended right after that
        });
    });
}

void Tasks::make(const QVariantMap &fields, const Then &then)
{
    const auto made = std::make_shared<QString>();
    send(u"new"_s, u"Create"_s, {text(fields)}, [this, made](const QString &id) { *made = id; return !task(id).isEmpty(); }, [this, made, then](const QString &problem) {
        if (problem.isEmpty())
            m_back = [this, id = *made](const Then &then) { drop(id, then); };
        then(problem);
    });
}

void Tasks::change(const QString &id, const QVariantMap &fields, const Then &then)
{
    const QJsonObject before = task(id);
    QVariantMap old;
    QStringList keys = fields.keys();
    if (fields.contains(u"date"_s))
        keys << u"time"_s << u"repeat"_s; // they go away with it
    for (const QString &key : std::as_const(keys))
        old[key] = before[key].toVariant();
    const auto check = [this, id, fields](const QString &) {
        const QJsonObject now = task(id);
        return !now.isEmpty() && std::all_of(fields.keyValueBegin(), fields.keyValueEnd(), [&](const auto &field) {
            const QString wanted = field.second.toString(), is = now[field.first].toString();
            return field.first == "text"_L1 ? is == wanted.simplified().left(500) : field.first == "repeat"_L1 ? is.isEmpty() == wanted.isEmpty() /* it writes the rule in its own words */ : is == wanted;
        });
    };
    send(id, u"Edit"_s, {id, text(fields)}, check, [this, id, old, then](const QString &problem) {
        if (problem.isEmpty())
            m_back = [this, id, old](const Then &then) { change(id, old, then); };
        then(problem);
    });
}

void Tasks::finish(const QString &id, bool done, const Then &then)
{
    const QJsonObject before = task(id);
    const bool repeats = done && !before["repeat"_L1].toString().isEmpty();
    const auto check = [=, this](const QString &) {
        const QJsonObject now = task(id);
        return now["done"_L1].toBool() == done || (repeats && now["date"_L1] != before["date"_L1]); // a repeating one goes on, on another day
    };
    send(id, u"SetDone"_s, {id, done}, [=](const QString &a) { return check(a); }, [=, this](const QString &problem) {
        if (problem.isEmpty())
            m_back = [=, this](const Then &then) {
                if (!repeats)
                    return finish(id, !done, then);
                QJsonObject now = task(id); // only its day goes back, and what was changed since then stays
                now[u"date"_s] = before["date"_L1];
                now[u"done"_s] = false;
                send(id, u"Revert"_s, {text(now.toVariantMap())}, [=, this](const QString &) { return task(id)["date"_L1] == before["date"_L1] && !task(id)["done"_L1].toBool(); }, then);
            };
        then(problem);
    });
}

void Tasks::drop(const QString &id, const Then &then)
{
    send(id, u"Remove"_s, {id}, [this, id](const QString &) { return task(id).isEmpty(); }, [this, id, then](const QString &problem) {
        if (problem.isEmpty())
            m_back = [this, id](const Then &then) { send(id, u"Restore"_s, {id}, [this, id](const QString &) { return !task(id).isEmpty(); }, then); };
        then(problem);
    });
}

void Tasks::back(const Then &then)
{
    if (const auto what = std::exchange(m_back, {}))
        what(then);
}

Tasks::Then Tasks::call(const QJSValue &then)
{
    return [then](const QString &problem) {
        if (then.isCallable())
            then.call({problem});
    };
}

void Tasks::open(const QString &id)
{
    ask(u"Show"_s, {id}, true, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage)
            Q_EMIT failed(tr("Vitro Tasks doesn't answer."));
    });
}

void Tasks::start()
{
    auto call = QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s, u"StartServiceByName"_s);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call << Name << 0u), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        watch->deleteLater();
        if (watch->isError())
            Q_EMIT failed(tr("Vitro Tasks couldn't be started."));
        else
            refresh();
    });
}
