// SPDX-License-Identifier: GPL-3.0-or-later
#include "birthdays.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = u"io.github.jvwaldrich0.VitroContacts"_s, Path = u"/Contacts"_s;
}

Birthdays::Birthdays(QObject *parent)
    : QObject(parent)
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"Changed"_s, this, SLOT(refresh()));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Birthdays::refresh);
}

void Birthdays::setShown(bool on)
{
    if (m_shown == on)
        return;
    m_shown = on;
    Q_EMIT changed();
}

void Birthdays::load(const QString &from, const QString &to)
{
    if (from == m_from && to == m_to)
        return;
    m_from = from;
    m_to = to;
    refresh();
}

void Birthdays::refresh()
{
    if (m_from.isEmpty())
        return;
    auto message = QDBusMessage::createMethodCall(Name, Path, Name, u"Birthdays"_s);
    message.setArguments({m_from, m_to});
    message.setAutoStartService(false); // whoever doesn't use it doesn't get it started
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 8000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, from = m_from, to = m_to] {
        watch->deleteLater();
        if (from != m_from || to != m_to)
            return; // another answer is on its way
        const QDBusMessage reply = watch->reply();
        const QString now = reply.arguments().value(0).toString();
        const bool there = reply.type() == QDBusMessage::ReplyMessage && QJsonDocument::fromJson(now.toUtf8()).isArray();
        if (there == m_there && (!there || now == m_text))
            return;
        m_there = there;
        m_text = there ? now : QString();
        Q_EMIT changed();
    });
}

QVariantList Birthdays::dated() const
{
    QVariantList out;
    const QJsonArray all = m_shown ? QJsonDocument::fromJson(m_text.toUtf8()).array() : QJsonArray();
    for (const auto &one : all) {
        const QString day = one["date"_L1].toString(), name = one["name"_L1].toString();
        if (!QDate::fromString(day, Qt::ISODate).isValid())
            continue;
        const int age = one["age"_L1].toInt(); // not there without a year
        out << QVariantMap{{u"person"_s, one["id"_L1].toDouble()}, {u"title"_s, age > 0 ? tr("%1 turns %n", "", age).arg(name) : tr("Birthday of %1").arg(name)}, {u"allDay"_s, true},
                           {u"start"_s, day}, {u"end"_s, day}, {u"calendar"_s, u"birthdays"_s}, {u"color"_s, u"#ec4899"_s}, {u"readOnly"_s, true}};
    }
    return out;
}

void Birthdays::open(double person)
{
    auto message = QDBusMessage::createMethodCall(Name, Path, Name, u"Show"_s);
    QDBusConnection::sessionBus().send(message << qlonglong(person));
}
