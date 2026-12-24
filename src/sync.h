// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clock.h"
#include "google.h"
#include "secrets.h"
#include "store.h"
#include "task.h"

#include <QSet>
#include <map>

// Keeps the calendars of accounts the same here and on their servers. What it doesn't do: it never takes an event away
// here because a server left it out of a list, and never chooses between two changes of the same event.
class Sync : public QObject
{
    Q_OBJECT

public:
    static constexpr qint64 Second = 1000, Minute = 60 * Second;
    Sync(Store *store, Clock *clock, Secrets *secrets, const Google::Places &places = {}, QObject *parent = nullptr);
    ~Sync() override;

    void start(); // when the store is open
    qint64 next() const; // by the clock of the computer since it started, 0 is never
    void check(); // it is time
    void now(const QString &account = {}); // because somebody asked: all of them without one

    using Added = std::function<void(const QString &id, const QString &problem, const QString &kind)>; // kind: plain, when it isn't encrypted and has to be confirmed
    void add(const QJsonObject &fields, const Added &then); // {kind: dav or ics, url, user, password, name, plain}
    void setPassword(const QString &account, const QString &password, const std::function<void(const QString &problem)> &then);
    bool remove(const QString &account);

    struct Signing {
        QString state; // waiting for the browser, working, done, failed, or empty
        QString problem, account;
    };
    void signIn(const QJsonObject &fields, const std::function<void(const QString &url, const QString &problem)> &then); // {file} or {client, secret}, or {account} to do it again, and look: true to only read
    void stopSignIn();
    Signing signing() const { return m_signing; }

    void resolve(qint64 item, const QString &how); // mine, theirs, both
    void answer(const QString &folder, bool gone); // about most of it missing: true lets them go

    struct Status {
        QString state; // syncing, fine, offline, password, error, or empty before the first time
        QString problem;
        qint64 last = 0; // when it went well, ms since 1970
        QString page; // that helps
    };
    Status status(const QString &account) const;

Q_SIGNALS:
    void changed(); // a status, or next()

private:
    struct Run {
        std::unique_ptr<Dav> dav;
        Task<bool> task;
        qint64 next = 0;
        int failures = 0, laps = 0;
        bool again = false, ready = false;
        Status status, before;
        QString access; // to Google, and until when: only here
        qint64 until = 0, asked = 0;
        QString project; // the page of it
        bool writes = true;
        QHash<qint64, int> denied; // how often, of each
        int wait = 0; // seconds, as the server asked
        int code = 0; // of what failed
        bool off = false;
        bool stop() const { return code < 2 || code == 401 || code == 429 || code == 503; } // the rest wouldn't go better
        QString problem;
    };
    void begin(const QString &account);
    void finish(const QString &account, bool ok);
    bool failed(Run &run, const Dav::Answer &answer);
    bool written(Run &run, bool ok);
    Task<bool> whole(QString account);
    Task<bool> feed(QString account);
    Task<bool> enter(QString account); // signed in at Google, for some time
    Task<bool> sign(QJsonObject fields, std::function<void(const QString &, const QString &)> then);
    void stand(const QString &state, const QString &problem = {}, const QString &account = {});
    bool atGoogle(const QString &folder) const;
    Task<bool> push(QString account, QString folder);
    Task<bool> pull(QString account, QString folder, QString token, QString tag);
    Task<bool> fetch(QString account, QString folder, QStringList hrefs, QStringList *gone);
    Task<bool> look(QString account, qint64 id, QString href); // what the server has now of one that we changed
    Task<QString> adding(QJsonObject fields, Added then, std::shared_ptr<Dav> dav);
    void take(const QString &folder, const QString &href, const QByteArray &ics, const QString &tag);
    void sent(qint64 id, qint64 rev, const QByteArray &ics, const QString &href, const QString &tag);
    void lose(const QString &folder, const QStringList &hrefs);
    bool tooMany(const QString &folder, qsizetype gone, qsizetype all); // and asks the person
    void refuse(qint64 id, qint64 rev, const QString &problem);
    void later();
    QUrl server(const QString &folder) const;
    bool save(); // commit, and remember when the disk is full
    void told(const QString &kind, const QJsonObject &what);

    Store *m_store;
    Clock *m_clock;
    Secrets *m_secrets;
    std::map<QString, Run> m_runs;
    std::map<int, Task<QString>> m_adding;
    Google m_google;
    Task<bool> m_sign;
    Signing m_signing;
    QSet<QString> m_letGo; // folders of which the person said so
    bool m_mine = false; // the changes to the store are from here
    int m_number = 0;
};
