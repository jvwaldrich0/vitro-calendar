// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "bell.h"
#include "keeper.h"
#include "sync.h"

#include <QDBusContext>

// The calendars on the session bus, for the window and for other programs, like Dynamic Island.
// What it answers to a change is already on the disk; if it couldn't be written it answers with an error, and nothing changed.
// Times are the ones of the clock here (2026-12-24T09:30); `at` and `until` are the same as ms since 1970.
class Service : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroCalendar")

public:
    Service(Store *store, Clock *clock, Secrets *secrets, Teller *teller, const Google::Places &places = {}, QObject *parent = nullptr);
    void start(Store::Opened how);
    bool claim(); // false when it is already running

public Q_SLOTS:
    Q_SCRIPTABLE QString State() const; // {calendars, accounts, conflicts, refused, notices, settings, zone}
    Q_SCRIPTABLE QString Events(const QString &from, const QString &to) const; // days, both included: {events: [{id, key, calendar, title, allDay, start, end, at, until, place, repeats, reminds, link...}], cut}
    Q_SCRIPTABLE QString Event(qlonglong id, const QString &key) const;
    Q_SCRIPTABLE QString Search(const QString &words) const;
    Q_SCRIPTABLE QString Save(const QString &fields); // {id, key, scope: one, following or all, calendar, title, place, notes, start, end, allDay, zone, repeat, reminders, force}: only what changes; without an id it is a new one
    Q_SCRIPTABLE QString Remove(qlonglong id, const QString &key, const QString &scope);
    Q_SCRIPTABLE void Undo(const QString &token);
    Q_SCRIPTABLE QString SaveCalendar(const QString &fields); // {id, name, color, hidden}
    Q_SCRIPTABLE void RemoveCalendar(const QString &id);
    Q_SCRIPTABLE QString AddAccount(const QString &fields); // {kind: dav or ics, url, user, password, name, plain}: {id, problem, kind}
    Q_SCRIPTABLE QString SetPassword(const QString &account, const QString &password);
    Q_SCRIPTABLE QString SignIn(const QString &fields); // at Google: {file} or {client, secret}, or {account} to do it again, and look: true to only read: {url, problem}. The url is for the browser, and State() has a signIn with how it goes
    Q_SCRIPTABLE void StopSignIn();
    Q_SCRIPTABLE void RemoveAccount(const QString &id);
    Q_SCRIPTABLE void SyncNow();
    Q_SCRIPTABLE void Resolve(qlonglong id, const QString &how); // mine, theirs, both
    Q_SCRIPTABLE void Answer(const QString &calendar, bool gone); // most of it is missing on the server: is that right?
    Q_SCRIPTABLE void Retry(qlonglong id); // what the server refused
    Q_SCRIPTABLE QString Look(const QString &path, const QString &calendar); // what a file has, before it is taken in
    Q_SCRIPTABLE QString Import(const QString &path, const QString &calendar, bool update);
    Q_SCRIPTABLE int Export(const QString &path, const QString &calendar); // all of them without one
    Q_SCRIPTABLE void SetSettings(const QString &fields); // {calendar, remind}
    Q_SCRIPTABLE void ClearNotice(const QString &id);
    Q_SCRIPTABLE void Show(qlonglong id, const QString &key); // the window; 0 without an event

Q_SIGNALS:
    Q_SCRIPTABLE void Changed();

private:
    void woke();
    void arm();
    void tell();
    void network();
    void answer(); // with an error, when there was one
    template<class Work>
    QString slow(const Work &work); // answers later: work gets a function to call with the answer
    void read(const QString &path, const std::function<void(const std::shared_ptr<Bundle::Events> &)> &then);
    Store *m_store;
    Clock *m_clock;
    Keeper m_keeper;
    Sync m_sync;
    Bell m_bell;
    QDate m_day;
    QString m_zone;
    bool m_telling = false, m_watching = false;
};
