// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clock.h"
#include "store.h"

#include <QSet>

// What the person sees of a reminder. The tests have one of their own.
class Teller : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    struct Note {
        QString title, text, link; // link: where to join, or empty
        qint64 item = 0; // the first one
        QString key;
    };
    // `then` says if it was shown, later
    virtual void show(const QString &id, const Note &note, const std::function<void(bool shown)> &then) = 0;
    virtual void close(const QString &id) = 0;

Q_SIGNALS:
    void snooze(const QString &id);
    void gone(const QString &id); // the person closed it
    void back(); // the desktop can show them again
};

// The reminders: each one once, at its moment, also when the computer was asleep or this program ended in between.
class Bell : public QObject
{
    Q_OBJECT

public:
    static constexpr qint64 Second = 1000, Minute = 60 * Second, Hour = 60 * Minute;
    static constexpr int Together = 3; // more than these at once are one
    Bell(Store *store, Clock *clock, Teller *teller, QObject *parent = nullptr);
    void check();
    qint64 next() const { return m_next; } // ms since 1970

private:
    struct Due {
        Store::Reminder reminder;
        Occurrence when;
        std::shared_ptr<const Series> series;
    };
    static QString id(const Store::Reminder &one) { return QString::number(one.item) + u'/' + one.key + u'/' + QString::number(one.at); }
    QList<Due> between(qint64 from, qint64 to) const;
    bool lookUp(const Store::Reminder &reminder, Due *out) const;
    QString text(const Due &due) const;
    void tell(const QList<Due> &all);
    Store *m_store;
    Clock *m_clock;
    Teller *m_teller;
    QHash<QString, QList<Store::Reminder>> m_shown;
    QSet<QString> m_plan; // those until the horizon, as they were known before a change
    QSet<qint64> m_touched;
    qint64 m_seen = 0, m_next = 0, m_retry = 0;
};

QString meetingLink(const Part &event); // of the services that are known
