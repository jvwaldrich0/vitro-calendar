// SPDX-License-Identifier: GPL-3.0-or-later
#include "keeper.h"
#include "rig.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

namespace
{
QByteArray vevent(const QByteArray &uid, const QByteArray &title, const QByteArray &day = "20260105")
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

    Desk() { open(); }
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
        sync = std::make_unique<Sync>(store.get(), &clock, &secrets);
        sync->start();
    }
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

const QByteArray Work = "/cal/work/";
}

class TstSync : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void bothWays()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        server.put("b.ics", vevent("b", "B"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        QCOMPARE(desk.titles(), (QStringList{u"A"_s, u"B"_s}));
        QCOMPARE(desk.store->folder(desk.work())->name, u"Work"_s);
        QCOMPARE(desk.store->folder(desk.work())->color, u"#112233"_s);
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        // from here
        desk.make(u"C"_s);
        desk.rename(u"A"_s, u"A2"_s);
        desk.remove(u"B"_s);
        desk.settle();
        QCOMPARE(server.count(), 2);
        QVERIFY(server.data("a.ics").contains("SUMMARY:A2"));
        QVERIFY(server.data("b.ics").isEmpty());
        QCOMPARE(desk.store->unsent(desk.account), 0);
        // from there
        server.put("a.ics", vevent("a", "A3"));
        server.put("d.ics", vevent("d", "D"));
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A3"_s, u"C"_s, u"D"_s}));
        server.drop("d.ics");
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A3"_s, u"C"_s}));
        // nothing new is one small question
        server.log.clear();
        desk.round();
        QCOMPARE(server.log.size(), 1);
        QCOMPARE(desk.told(), QStringList());
    }

    void withoutThisOrThat_data()
    {
        QTest::addColumn<QString>("what");
        for (const char *one : {"sync", "tags", "weak", "tagOnPut", "rewrites", "multiget", "all"})
            QTest::newRow(one) << QString::fromLatin1(one);
    }
    void withoutThisOrThat()
    {
        QFETCH(QString, what);
        const bool all = what == "all"_L1;
        Server server;
        server.hasSync = !(all || what == "sync"_L1);
        server.hasTags = !(all || what == "tags"_L1);
        server.weak = what == "weak"_L1;
        server.tagOnPut = !(all || what == "tagOnPut"_L1);
        server.rewrites = all || what == "rewrites"_L1;
        server.multiget = !(all || what == "multiget"_L1);
        server.put("a.ics", vevent("a", "A"));
        server.put("b.ics", vevent("b", "B"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        desk.make(u"C"_s);
        desk.rename(u"A"_s, u"A2"_s);
        desk.remove(u"B"_s);
        desk.settle();
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"C"_s}));
        QCOMPARE(server.count(), 2);
        QVERIFY(server.data("a.ics").contains("SUMMARY:A2"));
        QCOMPARE(desk.store->unsent(desk.account), 0);
        // changed there while it is changed here: seen also without tags
        server.put("a.ics", vevent("a", "Theirs"));
        desk.rename(u"A2"_s, u"Mine"_s);
        desk.settle();
        QCOMPARE(desk.keeper->conflicts().size(), 1);
        QVERIFY(server.data("a.ics").contains("Theirs"));
        desk.rename(u"C"_s, u"C2"_s);
        desk.rename(u"C2"_s, u"C3"_s);
        desk.settle();
        desk.round();
        QCOMPARE(desk.store->unsent(desk.account), 1); // only the one that waits for the person
        QCOMPARE(desk.told(), QStringList());
    }

    void changedOnBothSides_data()
    {
        QTest::addColumn<QString>("how");
        QTest::addColumn<QStringList>("here");
        QTest::newRow("mine") << u"mine"_s << QStringList{u"Mine"_s};
        QTest::newRow("theirs") << u"theirs"_s << QStringList{u"Theirs"_s};
        QTest::newRow("both") << u"both"_s << QStringList{u"Mine"_s, u"Theirs"_s};
    }
    void changedOnBothSides()
    {
        QFETCH(QString, how);
        QFETCH(QStringList, here);
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.put("a.ics", vevent("a", "Theirs"));
        desk.rename(u"A"_s, u"Mine"_s);
        desk.settle();
        QCOMPARE(desk.titles(), QStringList{u"Mine"_s});
        QVERIFY(server.data("a.ics").contains("Theirs")); // neither is lost
        const QJsonArray asked = desk.keeper->conflicts();
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked[0]["mine"_L1]["title"_L1].toString(), u"Mine"_s);
        QCOMPARE(asked[0]["theirs"_L1]["title"_L1].toString(), u"Theirs"_s);
        desk.open(); // it is still asked after a restart
        desk.round();
        QCOMPARE(desk.keeper->conflicts().size(), 1);
        desk.sync->resolve(asked[0]["id"_L1].toInteger(), how);
        desk.settle();
        desk.round();
        QCOMPARE(desk.keeper->conflicts().size(), 0);
        QCOMPARE(desk.titles(), here);
        QCOMPARE(server.count(), int(here.size()));
        if (how == "mine"_L1)
            QVERIFY(server.data("a.ics").contains("SUMMARY:Mine"));
        QCOMPARE(desk.store->unsent(desk.account), 0);
    }

    void sameChangeOnBothSides()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        desk.rename(u"A"_s, u"Same"_s);
        server.put("a.ics", vevent("a", "Same"));
        desk.settle();
        QCOMPARE(desk.keeper->conflicts().size(), 0);
        QCOMPARE(desk.store->unsent(desk.account), 0);
        // and the server only wrote it another way
        QByteArray other = vevent("a", "Same");
        other.replace("DTSTAMP:20250101T000000Z", "DTSTAMP:20250909T000000Z");
        server.put("a.ics", other);
        desk.rename(u"Same"_s, u"Again"_s);
        desk.settle();
        desk.settle();
        QCOMPARE(desk.keeper->conflicts().size(), 0);
        QVERIFY(server.data("a.ics").contains("SUMMARY:Again"));
    }

    void deletedOnOneSide()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        server.put("b.ics", vevent("b", "B"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        // deleted here, changed there: the change stays
        server.put("a.ics", vevent("a", "New there"));
        desk.remove(u"A"_s);
        // changed here, deleted there: the change stays
        server.drop("b.ics");
        desk.rename(u"B"_s, u"New here"_s);
        desk.settle();
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"New here"_s, u"New there"_s}));
        QCOMPARE(server.count(), 2);
        QCOMPARE(desk.told(), (QStringList{u"back"_s, u"kept"_s}));
        // deleted on both: nothing to tell
        server.drop("a.ics");
        desk.remove(u"New there"_s);
        desk.settle();
        desk.round();
        QCOMPARE(desk.titles(), QStringList{u"New here"_s});
        QCOMPARE(desk.told().size(), 2);
        QCOMPARE(desk.store->unsent(desk.account), 0);
    }

    void unknownThingsSurvive()
    {
        Server server;
        server.put("a.ics", ics("UID:a\nDTSTART:20260105T080000Z\nSUMMARY:A\nX-THEIRS;ODD=\"a:b\":kept ;, as it is\nCATEGORIES:one,two\nGEO:1.5;2.5\nCOLOR:red\nBEGIN:X-PART\nX-DEEP:1\nEND:X-PART"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        desk.rename(u"A"_s, u"B"_s);
        desk.settle();
        const QByteArray now = server.data("a.ics");
        for (const char *line : {"SUMMARY:B\r\n", "X-THEIRS;ODD=\"a:b\":kept ;, as it is\r\n", "CATEGORIES:one,two\r\n", "GEO:1.5;2.5\r\n", "COLOR:red\r\n", "BEGIN:X-PART\r\nX-DEEP:1\r\nEND:X-PART\r\n", "UID:a\r\n"})
            QVERIFY2(now.contains(line), line);
    }

    void offlineAndBack()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        const quint16 port = server.serverPort();
        server.off();
        desk.make(u"One"_s);
        desk.make(u"Two"_s);
        desk.rename(u"A"_s, u"A2"_s);
        desk.remove(u"One"_s);
        QCOMPARE(desk.store->unsent(desk.account), 3);
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"offline"_s);
        // it asks less and less, and never all the time
        QList<qint64> waits;
        for (int i = 0; i < 9; ++i) {
            waits << (desk.sync->next() - desk.clock.up) / Sync::Minute;
            desk.clock.up = desk.sync->next();
            desk.sync->check();
            desk.settle();
        }
        QCOMPARE(waits, (QList<qint64>{1, 2, 4, 8, 16, 32, 60, 60, 60}));
        desk.open(); // the changes are there after a restart
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"Two"_s}));
        QVERIFY(server.listen(QHostAddress::LocalHost, port));
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.store->unsent(desk.account), 0);
        QCOMPARE(server.count(), 2);
        QVERIFY(server.data("a.ics").contains("SUMMARY:A2"));
        QCOMPARE(desk.told(), QStringList());
    }

    // The connection breaks at the n-th request, before or after the server did it. In the end both have the same, once.
    void breaksAnywhere_data()
    {
        QTest::addColumn<int>("at");
        QTest::addColumn<QString>("how");
        for (const char *how : {"before", "after", "half", "500", "503", "garbage"})
            for (int at = 0; at < 9; ++at)
                QTest::addRow("%s %d", how, at) << at << QString::fromLatin1(how);
    }
    void breaksAnywhere()
    {
        QFETCH(int, at);
        QFETCH(QString, how);
        Server server;
        server.tagOnPut = at % 2;
        for (const char *one : {"a", "b", "c", "d"})
            server.put(QByteArray(one) + ".ics", vevent(one, QByteArray(one).toUpper()));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        desk.make(u"New1"_s);
        desk.make(u"New2"_s);
        desk.rename(u"A"_s, u"A2"_s);
        desk.remove(u"B"_s);
        server.put("c.ics", vevent("c", "C2"));
        server.drop("d.ics");
        server.put("e.ics", vevent("e", "E"));
        int n = 0;
        server.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &body) {
            if (n++ != at)
                return false;
            if (how == "after"_L1 && (method == "PUT" || method == "DELETE")) { // it was done, and nobody hears of it
                if (method == "PUT")
                    server.put(path.mid(10), body);
                else
                    server.drop(path.mid(10));
            }
            if (how == "500"_L1 || how == "503"_L1)
                server.say(s, how.toInt(), {}, "Retry-After: 120\r\n");
            else if (how == "garbage"_L1)
                server.say(s, method == "PUT" || method == "DELETE" ? 502 : 207, "<html>Sign in<br></html>");
            else if (how == "half"_L1)
                s->write("HTTP/1.1 207 X\r\nContent-Length: 5000\r\n\r\n<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\">");
            s->flush();
            if (how == "before"_L1 || how == "after"_L1 || how == "half"_L1)
                s->disconnectFromHost();
            return true;
        };
        desk.sync->now();
        desk.settle();
        for (int i = 0; i < 4; ++i)
            desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"C2"_s, u"E"_s, u"New1"_s, u"New2"_s}));
        QCOMPARE(server.count(), 5);
        QVERIFY(server.data("a.ics").contains("SUMMARY:A2"));
        QCOMPARE(desk.store->unsent(desk.account), 0);
        QCOMPARE(desk.keeper->conflicts().size(), 0);
        QCOMPARE(desk.store->count(desk.work()), 5);
    }

    void restartsAnywhere() // this program ends at each moment of a synchronization
    {
        for (int at = 0; at < 14; ++at) {
            Server server;
            server.put("a.ics", vevent("a", "A"));
            server.put("b.ics", vevent("b", "B"));
            Desk desk;
            QCOMPARE(desk.add(server.url()), QString());
            desk.make(u"New"_s);
            desk.rename(u"A"_s, u"A2"_s);
            desk.remove(u"B"_s);
            server.put("c.ics", vevent("c", "C"));
            server.log.clear();
            desk.sync->now();
            (void)QTest::qWaitFor([&] { return server.log.size() >= at || desk.sync->status(desk.account).state != "syncing"_L1; });
            desk.open();
            desk.sync->now();
            desk.settle();
            desk.round();
            QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"C"_s, u"New"_s}));
            QCOMPARE(server.count(), 3);
            QCOMPARE(desk.store->unsent(desk.account), 0);
        }
    }

    void changedAgainOnTheWay()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        desk.make(u"New"_s);
        desk.rename(u"A"_s, u"A2"_s);
        server.trick = [&](QTcpSocket *, const QByteArray &method, const QByteArray &path, const QByteArray &) {
            if (method == "PUT" && path.endsWith("/a.ics") && desk.find(u"A2"_s).first)
                desk.rename(u"A2"_s, u"A3"_s);
            else if (method == "PUT" && desk.find(u"New"_s).first)
                desk.remove(u"New"_s); // the server gets it a moment after it was deleted here
            return false;
        };
        desk.settle();
        desk.round();
        QCOMPARE(desk.titles(), QStringList{u"A3"_s});
        QCOMPARE(server.count(), 1);
        QVERIFY(server.data("a.ics").contains("SUMMARY:A3"));
        QCOMPARE(desk.keeper->conflicts().size(), 0);
    }

    void emptyByMistake()
    {
        Server server;
        server.hasSync = false;
        for (int i = 0; i < 20; ++i)
            server.put(QByteArray::number(i) + ".ics", vevent(QByteArray::number(i), "E" + QByteArray::number(i)));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        QCOMPARE(desk.titles().size(), 20);
        const auto files = server.files;
        // 1. an empty list, and the files are there: nothing goes away, whatever the person says
        server.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &) {
            if (method != "PROPFIND" || path != Work)
                return false;
            server.say(s, 207, Server::multi({}));
            return true;
        };
        ++server.revision;
        desk.round();
        QCOMPARE(desk.titles().size(), 20);
        QVERIFY(!desk.store->folder(desk.work())->doubt.isEmpty());
        desk.sync->answer(desk.work(), true);
        desk.settle();
        QCOMPARE(desk.titles().size(), 20);
        // 2. the server heals: nobody has to answer any more
        desk.store->begin();
        Folder folder = *desk.store->folder(desk.work());
        folder.tag = u"old"_s;
        desk.store->save(folder);
        desk.store->commit();
        desk.round();
        server.trick = {};
        desk.round();
        QVERIFY(desk.store->folder(desk.work())->doubt.isEmpty());
        // 3. they are really gone: asked, and then done
        for (auto &file : server.files)
            file.gone = true;
        ++server.revision;
        desk.round();
        QCOMPARE(desk.titles().size(), 20);
        QCOMPARE(desk.store->folder(desk.work())->doubt.value("gone"_L1).toInt(), 20);
        desk.sync->answer(desk.work(), true);
        desk.settle();
        QCOMPARE(desk.titles().size(), 0);
        QVERIFY(desk.store->folder(desk.work())->doubt.isEmpty());
    }

    void emptyAndPutBack()
    {
        for (const bool sync : {true, false}) {
            Server server;
            server.hasSync = sync;
            for (int i = 0; i < 8; ++i)
                server.put(QByteArray::number(i) + ".ics", vevent("u" + QByteArray::number(i), "E" + QByteArray::number(i)));
            Desk desk;
            QCOMPARE(desk.add(server.url()), QString());
            for (int i = 0; i < 8; ++i)
                server.drop(QByteArray::number(i) + ".ics");
            desk.round();
            desk.round();
            QCOMPARE(desk.titles().size(), 8);
            desk.sync->answer(desk.work(), false);
            desk.settle();
            desk.round();
            QCOMPARE(desk.titles().size(), 8);
            QCOMPARE(server.count(), 8);
            QCOMPARE(desk.store->unsent(desk.account), 0);
        }
    }

    void oneMissingFromTheList() // it is there all the same
    {
        Server server;
        server.hasSync = false;
        for (const char *one : {"a", "b", "c", "d"})
            server.put(QByteArray(one) + ".ics", vevent(one, one));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &) {
            if (method != "PROPFIND" || path != Work)
                return false;
            server.say(s, 207, Server::multi("<d:response><d:href>/cal/work/a.ics</d:href><d:propstat><d:prop><d:getetag>" + server.files[Work + "a.ics"].tag + "</d:getetag></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"
                                             "<d:response><d:href>/cal/work/b.ics</d:href><d:propstat><d:prop><d:getetag>" + server.files[Work + "b.ics"].tag + "</d:getetag></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"));
            return true;
        };
        ++server.revision;
        desk.round();
        QCOMPARE(desk.titles().size(), 4);
        server.files[Work + "d.ics"].gone = true;
        ++server.revision;
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
    }

    void forgottenToken()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        server.put("b.ics", vevent("b", "B"));
        server.put("c.ics", vevent("c", "C"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.put("a.ics", vevent("a", "A2"));
        server.drop("b.ics");
        server.oldest = server.revision;
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"C"_s}));
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
    }

    void manyInPages()
    {
        Server server;
        server.page = 7;
        Desk desk;
        server.put("first.ics", vevent("first", "first"));
        QCOMPARE(desk.add(server.url()), QString());
        for (int i = 0; i < 130; ++i)
            server.put(QByteArray::number(i) + ".ics", vevent(QByteArray::number(i), QByteArray::number(i)));
        desk.round();
        QCOMPARE(desk.titles().size(), 131);
        QVERIFY(server.asked("GET") == 0);
    }

    void calendarGone()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.calendar = false;
        desk.round();
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        QCOMPARE(desk.told(), QStringList{u"folder"_s});
        desk.round();
        QCOMPARE(desk.told().size(), 1);
        server.calendar = true;
        desk.round();
        QCOMPARE(desk.store->folder(desk.work())->state, QString());
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        server.calendar = false;
        desk.round();
        desk.keeper->removeCalendar(desk.work()); // now it can go
        QCOMPARE(desk.keeper->problem(), QString());
        QCOMPARE(desk.titles(), QStringList());
    }

    void refusedOne()
    {
        Server server;
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &, const QByteArray &body) {
            if (method != "PUT" || !body.contains("Bad"))
                return false;
            server.say(s, 403);
            return true;
        };
        desk.make(u"Bad"_s);
        desk.make(u"Good"_s);
        desk.settle();
        for (int i = 0; i < 3; ++i)
            desk.round();
        QCOMPARE(server.count(), 1);
        QCOMPARE(server.asked("PUT"), 2); // not again and again
        QCOMPARE(desk.titles(), (QStringList{u"Bad"_s, u"Good"_s}));
        QCOMPARE(desk.keeper->refused().size(), 1);
        QCOMPARE(desk.told(), QStringList{u"refused"_s});
        desk.rename(u"Bad"_s, u"Better"_s);
        desk.settle();
        QCOMPARE(server.count(), 2);
        QCOMPARE(desk.keeper->refused().size(), 0);
    }

    void alwaysNo() // a server that says 412 for ever isn't asked for ever
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &, const QByteArray &) {
            if (method != "PUT")
                return false;
            server.say(s, 412);
            return true;
        };
        desk.rename(u"A"_s, u"B"_s);
        desk.settle();
        QVERIFY(desk.sync->next() - desk.clock.up > Sync::Minute);
        QVERIFY2(server.asked("PUT") < 10, qPrintable(QString::number(server.asked("PUT"))));
        QCOMPARE(desk.titles(), QStringList{u"B"_s});
        QCOMPARE(desk.store->unsent(desk.account), 1);
    }

    void readOnly()
    {
        Server server;
        server.writable = false;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        const auto [id, key] = desk.find(u"A"_s);
        desk.keeper->save({{u"id"_s, id}, {u"key"_s, key}, {u"title"_s, u"B"_s}});
        QVERIFY(!desk.keeper->problem().isEmpty());
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    void invitationsAreOnlyShown()
    {
        Server server;
        server.put("a.ics", ics("UID:a\nDTSTART:20260105T080000Z\nSUMMARY:A\nORGANIZER;CN=Ana:mailto:ana@example.org\nATTENDEE;PARTSTAT=NEEDS-ACTION;CN=\"Rui, R.\":mailto:rui@example.org"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        const auto [id, key] = desk.find(u"A"_s);
        const QJsonObject one = desk.keeper->event(id, key);
        QCOMPARE(one.value("why"_L1).toString(), u"invitation"_s);
        QCOMPARE(one.value("people"_L1)[0]["name"_L1].toString(), u"Rui, R."_s);
        QCOMPARE(one.value("people"_L1)[0]["answer"_L1].toString(), u"needs-action"_s);
        QCOMPARE(one.value("organizer"_L1)["mail"_L1].toString(), u"ana@example.org"_s);
        desk.keeper->remove(id, key, u"all"_s);
        QVERIFY(!desk.keeper->problem().isEmpty());
        desk.settle();
        QCOMPARE(server.count(), 1);
    }

    void brokenEventThere()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        server.put("b.ics", vevent("b", "B"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.put("a.ics", "<html>oops</html>");
        server.put("b.ics", vevent("b", "B2"));
        server.put("t.ics", "BEGIN:VCALENDAR\r\nBEGIN:VTODO\r\nUID:t\r\nSUMMARY:Task\r\nEND:VTODO\r\nEND:VCALENDAR\r\n");
        desk.round();
        QCOMPARE(desk.titles(), (QStringList{u"A"_s, u"B2"_s})); // the old one stays, the others go on
        QCOMPARE(desk.store->count(desk.work()), 2);
    }

    void password()
    {
        Server server;
        Desk desk;
        QVERIFY(desk.add(server.url(), {{u"password"_s, u"wrong"_s}}).contains("name and password"_L1));
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.add(server.url()), QString());
        QVERIFY(!desk.add(server.url()).isEmpty()); // twice is once
        QCOMPARE(desk.store->accounts().size(), 1);
        desk.account = desk.store->accounts().first().id;
        // changed on the server: asked once in an hour, not each minute
        server.wrongPassword = true;
        server.log.clear();
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"password"_s);
        QCOMPARE(desk.sync->next() - desk.clock.up, 60 * Sync::Minute);
        QCOMPARE(server.log.size(), 1);
        server.wrongPassword = false;
        QString said = u"?"_s;
        desk.sync->setPassword(desk.account, u"secret"_s, [&](const QString &problem) { said = problem; });
        QTRY_COMPARE(said, QString());
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        // it isn't in the files
        desk.store->backup(QDate(2030, 1, 1));
        for (QDirIterator it(desk.own.path(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            QFile file(it.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY2(!file.readAll().contains("secret"), qPrintable(file.fileName()));
        }
        // the keyring doesn't open
        desk.secrets.broken = u"locked"_s;
        desk.open();
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).problem, u"locked"_s);
        QVERIFY(desk.sync->remove(desk.account));
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.store->folders().size(), 1);
        QCOMPARE(desk.sync->next(), 0);
    }

    void whereThePasswordGoes()
    {
        Desk desk;
        QCOMPARE(desk.add(u"http://example.invalid/dav"_s), u"plain"_s); // not without asking
        QCOMPARE(Dav::address(u"cloud.example.org"_s), QUrl(u"https://cloud.example.org/"_s));
        QCOMPARE(Dav::address(u"webcal://example.org/a.ics"_s), QUrl(u"https://example.org/a.ics"_s));
        for (const QString &bad : {u""_s, u"ftp://x/"_s, u"file:///etc/passwd"_s, u"https://"_s, u"javascript://x"_s})
            QVERIFY2(!Dav::address(bad).isValid(), qPrintable(bad));
        Dav dav(Dav::Calendars);
        dav.setServer(QUrl(u"https://dav.example.co.uk/"_s), u"me"_s, u"x"_s, false);
        QVERIFY(dav.allowed(QUrl(u"https://dav.example.co.uk/b"_s)));
        QVERIFY(dav.allowed(QUrl(u"https://p12.example.co.uk/"_s))); // of the same house
        QVERIFY(!dav.allowed(QUrl(u"http://dav.example.co.uk/"_s)));
        QVERIFY(!dav.allowed(QUrl(u"https://other.co.uk/"_s)));
        QVERIFY(!dav.allowed(QUrl(u"https://example.co.uk.evil.org/"_s)));
        QVERIFY(!dav.allowed(QUrl(u"http://127.0.0.1/"_s)));
        dav.setServer(QUrl(u"http://nas.lan/"_s), u"me"_s, u"x"_s, true);
        QVERIFY(dav.allowed(QUrl(u"http://nas.lan/x"_s)));
        QVERIFY(!dav.allowed(QUrl(u"http://nas2.lan/x"_s)));

        // a server that sends us to another one: the password doesn't go along
        Server evil, server;
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &, const QByteArray &) {
            server.say(s, 302, {}, "Location: " + evil.url(u"/dav/"_s).replace("127.0.0.1"_L1, "localhost"_L1).toUtf8() + "\r\n");
            return true;
        };
        QVERIFY(!desk.add(server.url()).isEmpty());
        QCOMPARE(evil.log.size(), 0);
        QVERIFY(!evil.last.contains("authorization"));
        // and one that sends us around
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            server.say(s, 302, {}, "Location: " + path + "x\r\n");
            return true;
        };
        server.log.clear();
        QVERIFY(!desk.add(server.url()).isEmpty());
        QVERIFY(server.log.size() < 30);
    }

    void movedServer()
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (path.startsWith("/new/")) {
                return false;
            }
            if (path == "/cal/" && server.last.value("x") != "1") {
                server.say(s, 301, {}, "Location: /cal/?moved\r\n");
                return true;
            }
            return false;
        };
        desk.round();
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    void discovery()
    {
        Server server;
        for (const QString &path : {u"/"_s, u"/dav/"_s, u"/me/"_s, u"/cal/"_s, u"/cal/work/"_s}) {
            Desk desk;
            const QString problem = desk.add(server.url(path));
            QVERIFY2(problem.isEmpty(), qPrintable(path + u": "_s + problem));
            QVERIFY2(!desk.work().isEmpty(), qPrintable(path));
        }
        Desk desk;
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &, const QByteArray &) {
            server.say(s, 200, "<html>A site</html>", {}, "text/html");
            return true;
        };
        QVERIFY(!desk.add(server.url()).isEmpty());
        QCOMPARE(desk.store->accounts().size(), 0);
    }

    void hostileXml()
    {
        bool ok = true;
        QByteArray bomb = "<?xml version=\"1.0\"?><!DOCTYPE x [<!ENTITY a \"aaaaaaaaaa\">";
        for (char c = 'b'; c < 'l'; ++c)
            bomb += QByteArray("<!ENTITY ") + c + " \"" + (QByteArray("&") + char(c - 1) + ';').repeated(10) + "\">";
        bomb += "]><d:multistatus xmlns:d=\"DAV:\"><d:response><d:href>&k;</d:href></d:response></d:multistatus>";
        QCOMPARE(Dav::read(Dav::Calendars, bomb, &ok).size(), 0);
        QVERIFY(!ok);
        Dav::read(Dav::Calendars, "<d:multistatus xmlns:d=\"DAV:\">" + QByteArray("<a>").repeated(100'000), &ok);
        QVERIFY(!ok);
        Dav::read(Dav::Calendars, {}, &ok);
        QVERIFY(!ok);
    }

    void tooMuch() // an answer that never ends
    {
        Server server;
        server.put("a.ics", vevent("a", "A"));
        Desk desk;
        QCOMPARE(desk.add(server.url()), QString());
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &, const QByteArray &) {
            s->write("HTTP/1.1 207 X\r\nContent-Length: 4000000000\r\n\r\n");
            const auto more = [s] {
                for (int i = 0; s->isOpen() && s->bytesToWrite() < 10'000'000 && i < 20; ++i)
                    s->write(QByteArray(1'000'000, ' '));
            };
            connect(s, &QTcpSocket::bytesWritten, s, more);
            more();
            return true;
        };
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"offline"_s);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    // ---- an address of an .ics

    void feed()
    {
        Server server;
        QByteArray body = "BEGIN:VCALENDAR\r\nX-WR-CALNAME:Matches\r\n";
        const auto some = [&](int from, int to) {
            QByteArray out = "BEGIN:VCALENDAR\r\nX-WR-CALNAME:Matches\r\n";
            for (int i = from; i < to; ++i)
                out += "BEGIN:VEVENT\r\nUID:m" + QByteArray::number(i) + "\r\nDTSTART:20260105T080000Z\r\nSUMMARY:M" + QByteArray::number(i) + "\r\nEND:VEVENT\r\n";
            return out + "END:VCALENDAR\r\n";
        };
        body = some(0, 10);
        QByteArray tag = "\"1\"";
        int code = 200, whole = 0;
        server.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &, const QByteArray &) {
            if (server.last.value("if-none-match") == tag && code == 200) {
                server.say(s, 304);
            } else {
                server.say(s, code, body, "ETag: " + tag + "\r\n", "text/calendar");
                ++whole;
            }
            return true;
        };
        const QString url = server.url(u"/feed/private-0123/basic.ics"_s);
        Desk desk;
        QCOMPARE(desk.add(url, {{u"kind"_s, u"ics"_s}}), QString());
        QCOMPARE(desk.titles().size(), 10);
        QCOMPARE(desk.store->folder(desk.work())->name, u"Matches"_s);
        QVERIFY(desk.store->folder(desk.work())->readOnly);
        QCOMPARE(desk.store->accounts().first().mark, QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256).toHex());
        const auto later = [&] {
            desk.clock.up += 70 * Sync::Minute;
            desk.sync->check();
            desk.settle();
        };
        const int before = whole;
        later();
        QCOMPARE(whole, before); // nothing new
        body = some(2, 11);
        tag = "\"2\"";
        later();
        QCOMPARE(desk.titles().size(), 9);
        // garbage, an error, half of it: what is here stays
        for (const QByteArray &bad : {QByteArray("<html>Sign in</html>"), QByteArray(), some(2, 11).left(300)}) {
            body = bad;
            tag += "x";
            later();
            QCOMPARE(desk.titles().size(), 9);
            QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        }
        code = 500;
        later();
        QCOMPARE(desk.titles().size(), 9);
        // empty by mistake: asked
        code = 200;
        body = some(0, 0);
        tag = "\"3\"";
        later();
        QCOMPARE(desk.titles().size(), 9);
        QVERIFY(!desk.store->folder(desk.work())->doubt.isEmpty());
        desk.sync->answer(desk.work(), false);
        later();
        later();
        QCOMPARE(desk.titles().size(), 9);
        QVERIFY(desk.store->folder(desk.work())->doubt.isEmpty());
        body = some(2, 12);
        tag = "\"4\"";
        later();
        QCOMPARE(desk.titles().size(), 10);
        body = some(0, 0);
        tag = "\"5\"";
        later();
        desk.sync->answer(desk.work(), true);
        desk.settle();
        QCOMPARE(desk.titles().size(), 0);
        // the address is a secret
        for (QDirIterator it(desk.own.path(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            QFile file(it.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(!file.readAll().contains("private-0123"));
        }
    }

    void tenThousandThere()
    {
        Server server;
        for (int i = 0; i < 10'000; ++i)
            server.put(QByteArray::number(i) + ".ics", vevent(QByteArray::number(i), QByteArray::number(i)));
        Desk desk;
        QElapsedTimer time;
        time.start();
        QCOMPARE(desk.add(server.url()), QString());
        const qint64 first = time.restart();
        server.put("7.ics", vevent("7", "seven"));
        desk.round();
        QVERIFY(desk.titles().contains(u"seven"_s));
        qInfo("10,000 events: the first time %lld ms, one change %lld ms", first, time.elapsed());
        QCOMPARE(desk.store->count(desk.work()), 10'000);
    }
};

QTEST_GUILESS_MAIN(TstSync)
#include "tst_sync.moc"
