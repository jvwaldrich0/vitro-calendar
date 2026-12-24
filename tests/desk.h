// SPDX-License-Identifier: GPL-3.0-or-later
// A computer with its storage, and somebody who uses it.
#pragma once

#include "keeper.h"
#include "rig.h"

#include <QNetworkReply>
#include <QTemporaryDir>
#include <QTest>

inline QByteArray vevent(const QByteArray &uid, const QByteArray &title, const QByteArray &day = "20260105")
{
    return ics("UID:" + uid + "\nDTSTART;TZID=America/Sao_Paulo:" + day + "T080000\nDTEND;TZID=America/Sao_Paulo:" + day + "T090000\nSUMMARY:" + title);
}

struct Desk {
    QTemporaryDir own;
    FakeClock clock;
    FakeSecrets secrets;
    std::unique_ptr<Store> store;
    std::unique_ptr<Keeper> keeper;
    std::unique_ptr<Sync> sync;
    QString account;
    Google::Places at;

    explicit Desk(const Server *google = nullptr)
    {
        if (google)
            at = google->places();
        open();
    }
    void open()
    {
        sync.reset();
        keeper.reset();
        store.reset();
        store = std::make_unique<Store>(own.path());
        if (store->open(QDate(2025, 12, 24), clock.now) != Store::Fine)
            qFatal("the storage was damaged");
        keeper = std::make_unique<Keeper>(store.get(), &clock);
        keeper->start();
        sync = std::make_unique<Sync>(store.get(), &clock, &secrets, at);
        sync->start();
    }
    QString add(Server &server) { return AsGoogle ? enter(server) : add(server.url()); }
    QString add(const QString &url, const QJsonObject &more = {})
    {
        QJsonObject fields{{u"kind"_s, u"dav"_s}, {u"url"_s, url}, {u"user"_s, u"me"_s}, {u"password"_s, u"secret"_s}};
        for (auto it = more.begin(); it != more.end(); ++it)
            fields[it.key()] = it.value();
        QString problem;
        bool done = false;
        sync->add(fields, [&](const QString &id, const QString &what, const QString &kind) {
            account = id;
            problem = kind.isEmpty() ? what : kind;
            done = true;
        });
        if (!QTest::qWaitFor([&] { return done; }, 40'000))
            qFatal("no answer about the account");
        if (!account.isEmpty())
            settle();
        return problem;
    }
    QString enter(Server &google, const QJsonObject &fields = {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, const QString &says = u"code=4%2Fcode"_s) // with a browser that allows it
    {
        QString url, problem;
        bool done = false;
        sync->signIn(fields, [&](const QString &to, const QString &what) {
            url = to;
            problem = what;
            done = true;
        });
        if (!QTest::qWaitFor([&] { return done; }))
            qFatal("no address for the browser");
        if (!problem.isEmpty())
            return problem;
        google.asks = QUrl(url);
        const QUrlQuery query(google.asks);
        google.challenge = query.queryItemValue(u"code_challenge"_s).toLatin1();
        visit(query.queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded) + u"/?state="_s + query.queryItemValue(u"state"_s) + u'&' + says);
        if (!QTest::qWaitFor([&] { return QStringList{u"done"_s, u"failed"_s}.contains(sync->signing().state); }, 20'000))
            qFatal("the sign-in doesn't end");
        if (sync->signing().state == "done"_L1) {
            account = sync->signing().account;
            settle();
        }
        return sync->signing().problem;
    }
    static int visit(const QString &url)
    {
        QNetworkAccessManager net;
        QNetworkReply *reply = net.get(QNetworkRequest(QUrl(url)));
        (void)QTest::qWaitFor([&] { return reply->isFinished(); }, 3000);
        return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    }
    void settle() // until it is quiet, with everything that it wants to do soon
    {
        const auto wait = [&] {
            if (!QTest::qWaitFor([&] { return sync->status(account).state != "syncing"_L1; }, 20'000))
                qFatal("the synchronization doesn't end");
            QCoreApplication::processEvents();
        };
        wait();
        for (int i = 0; i < 12 && sync->next() && sync->next() - clock.up <= 5 * Sync::Second; ++i) {
            clock.up = qMax(clock.up, sync->next());
            sync->check();
            wait();
        }
    }
    void round() // the next one by itself
    {
        clock.up += 20 * Sync::Minute;
        clock.now += 20 * Sync::Minute;
        sync->check();
        settle();
    }
    QString work() const
    {
        const QList<Folder> all = store->folders();
        for (const Folder &one : all)
            if (one.account == account)
                return one.id;
        return {};
    }
    QStringList titles() const
    {
        QStringList out;
        const QJsonArray all = keeper->events(QDate(2026, 1, 1), QDate(2026, 1, 31)).value("events"_L1).toArray();
        for (const auto &one : all)
            out << one["title"_L1].toString();
        out.sort();
        return out;
    }
    QPair<qint64, QString> find(const QString &title) const
    {
        const QJsonArray all = keeper->events(QDate(2026, 1, 1), QDate(2026, 1, 31)).value("events"_L1).toArray();
        for (const auto &one : all)
            if (one["title"_L1].toString() == title)
                return {one["id"_L1].toInteger(), one["key"_L1].toString()};
        return {};
    }
    void rename(const QString &from, const QString &to)
    {
        const auto [id, key] = find(from);
        keeper->save({{u"id"_s, id}, {u"key"_s, key}, {u"title"_s, to}});
        const QString problem = keeper->problem();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
    }
    void remove(const QString &title)
    {
        const auto [id, key] = find(title);
        keeper->remove(id, key, u"all"_s);
        QCOMPARE(keeper->problem(), QString());
    }
    void make(const QString &title)
    {
        keeper->save({{u"title"_s, title}, {u"calendar"_s, work()}, {u"start"_s, u"2026-01-07T08:00"_s}, {u"end"_s, u"2026-01-07T09:00"_s}});
        QCOMPARE(keeper->problem(), QString());
    }
    QStringList told() const
    {
        QStringList out;
        const auto all = store->notices();
        for (const auto &one : all)
            out << one.kind;
        out.sort();
        return out;
    }
};
