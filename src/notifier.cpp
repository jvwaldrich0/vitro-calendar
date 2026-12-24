// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QProcess>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = u"org.freedesktop.Notifications"_s, Path = u"/org/freedesktop/Notifications"_s;
}

Notifier::Notifier(QObject *parent)
    : Teller(parent)
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"ActionInvoked"_s, this, SLOT(acted(uint, QString)));
    bus.connect(Name, Path, Name, u"NotificationClosed"_s, this, SLOT(closed(uint, uint)));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Teller::back);
}

void Notifier::show(const QString &id, const Note &note, const std::function<void(bool)> &then)
{
    auto call = QDBusMessage::createMethodCall(Name, Path, Name, u"Notify"_s);
    const QVariantMap hints{{u"desktop-entry"_s, QStringLiteral(APP_ID)}, {u"urgency"_s, QVariant::fromValue(uchar(1))}, {u"category"_s, u"x-vitro.calendar"_s}, {u"sound-name"_s, u"bell"_s}};
    QStringList actions{u"default"_s, tr("Open")};
    if (!note.link.isEmpty())
        actions << u"join/"_s + id << tr("Join");
    actions << u"snooze/"_s + id << tr("Remind in 10 minutes");
    call << u"Vitro Calendar"_s << 0u << QStringLiteral(APP_ID) << note.title << note.text.toHtmlEscaped() << actions << hints << 0; // until somebody closes it
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [=, this] {
        const QDBusPendingReply<uint> reply = *watch;
        watch->deleteLater();
        if (!reply.isError())
            m_shown.insert(id, {reply.value(), note});
        then(!reply.isError());
    });
}

void Notifier::close(const QString &id)
{
    if (const uint number = m_shown.take(id).number)
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(Name, Path, Name, u"CloseNotification"_s) << number);
}

void Notifier::acted(uint number, const QString &action)
{
    const auto it = std::find_if(m_shown.cbegin(), m_shown.cend(), [&](const Shown &one) { return one.number == number; });
    if (action.startsWith("snooze/"_L1)) { // the id is in it, so the buttons of before a crash work too
        Q_EMIT snooze(action.mid(7));
    } else if (it == m_shown.cend()) {
        return;
    } else if (action.startsWith("join/"_L1)) {
        QProcess::startDetached(u"xdg-open"_s, {it->note.link}); // always https, of a service that is known
    } else if (action == "default"_L1) {
        Q_EMIT wanted(it->note.item, it->note.key);
    }
}

void Notifier::closed(uint number, uint)
{
    const auto it = std::find_if(m_shown.cbegin(), m_shown.cend(), [&](const Shown &one) { return one.number == number; });
    if (it == m_shown.cend())
        return;
    const QString id = it.key();
    m_shown.erase(it);
    Q_EMIT gone(id);
}
