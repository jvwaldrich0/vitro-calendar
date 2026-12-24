// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "bundle.h"
#include "clock.h"
#include "edit.h"
#include "store.h"

#include <QJsonArray>

// What can be asked of the calendars and what can be done with them, in JSON. Times are written as the clock here shows
// them (2026-12-24T09:30), days of whole days as days (2026-12-24, the last one included).
// A change is on the disk when it returns; if not, nothing changed and problem() says why.
class Keeper : public QObject
{
    Q_OBJECT

public:
    Keeper(Store *store, Clock *clock, QObject *parent = nullptr);
    void start(); // when the store is open
    QString problem() { return std::exchange(m_problem, {}); }

    QJsonArray calendars() const;
    QJsonObject settings() const;
    QJsonArray conflicts() const;
    QJsonArray refused() const;
    QJsonObject events(const QDate &from, const QDate &to) const; // {events, cut}
    QJsonObject event(qint64 id, const QString &key) const; // everything of one
    QJsonArray search(const QString &words) const;

    QJsonObject save(const QJsonObject &fields); // {id, key, undo, lost}
    QJsonObject remove(qint64 id, const QString &key, const QString &scope); // {undo}
    void undo(const QString &token);
    QString saveCalendar(const QJsonObject &fields);
    void removeCalendar(const QString &id);
    void setSettings(const QJsonObject &fields);
    void clearNotice(const QString &id);
    void retry(qint64 id); // one that the server refused

    static Bundle::Events readFile(const QString &path); // slow
    QJsonObject look(const Bundle::Events &file, const QString &calendar) const; // {name, events, fresh, same, changed, problem}
    void take(const std::shared_ptr<Bundle::Events> &file, const QString &calendar, bool update, const std::function<void(const QJsonObject &)> &then); // a bit at a time
    int write(const QString &path, const QString &calendar); // how many

private:
    struct Before { qint64 id; Item item; }; // item.id 0: there was none
    QJsonObject brief(const Occurrence &one, const Series &series, qint64 id, const Folder &folder) const;
    QString writable(const QString &wanted) const; // the calendar for a new one
    QString whyNot(const Folder &folder, const Series &series) const; // it can't be changed, or empty
    void touch(Item &item, const QByteArray &ics) const;
    QString finish(const QList<Before> &before); // commits: the token to undo it
    QString local(qint64 moment) const;
    QJsonObject fail(const QString &problem);
    Store *m_store;
    Clock *m_clock;
    QString m_problem;
    QList<QPair<QString, QList<Before>>> m_undo;
};
