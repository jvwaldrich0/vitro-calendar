// SPDX-License-Identifier: GPL-3.0-or-later
// What is only of Google. The rest is tst_sync with AS_GOOGLE=1.
#include "desk.h"
#include "service.h"

#include <QDirIterator>
#include <QJsonDocument>
#include <QStandardPaths>

class TstGoogle : public QObject
{
    Q_OBJECT

    static QByteArray calendar(const QByteArray &id, const QByteArray &rest) { return "{\"id\":\"" + id + "\",\"summary\":\"" + id + "\"," + rest + "}"; }
    static bool inFiles(const Desk &desk, const QByteArray &word)
    {
        for (QDirIterator it(desk.own.path(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            QFile file(it.next());
            if (!file.open(QIODevice::ReadOnly) || file.readAll().contains(word))
                return true;
        }
        return false;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY2(AsGoogle, "run it with AS_GOOGLE=1");
    }

    void theRealPlaces()
    {
        const Google::Places is;
        for (const QString &one : {is.auth, is.token, is.revoke, is.list, is.dav})
            QVERIFY(one.startsWith("https://"_L1) && (QUrl(one).host().endsWith(".google.com"_L1) || QUrl(one).host().endsWith(".googleapis.com"_L1) || QUrl(one).host() == "apidata.googleusercontent.com"_L1));
        // what lets the program in goes to one host, over https, and nowhere else
        Dav dav(Dav::Calendars);
        dav.setToken(QUrl(is.dav), u"t"_s, &Google::judge);
        QVERIFY(dav.allowed(QUrl(is.dav + u"x/events/"_s)));
        for (const QString &no : {u"http://apidata.googleusercontent.com/"_s, u"https://other.googleusercontent.com/"_s, u"https://apidata.googleusercontent.com:8443/"_s, u"https://www.googleapis.com/"_s, u"http://127.0.0.1/"_s})
            QVERIFY2(!dav.allowed(QUrl(no)), qPrintable(no));
    }

    void clientFile()
    {
        QCOMPARE(Google::Client::read("{\"installed\":{\"client_id\":\"1-a\",\"client_secret\":\"b\",\"redirect_uris\":[\"http:\\/\\/localhost\"]}}").id, u"1-a"_s);
        for (const char *bad : {"", "{}", "[]", "{\"web\":{\"client_id\":\"a\"}}", "{\"installed\":{}}", "\x89PNG"})
            QVERIFY2(!Google::Client::read(bad).problem.isEmpty(), bad);
        QCOMPARE(Google::enable(u"123-a.apps"_s).query(), u"project=123"_s);
        QCOMPARE(Google::enable(u"x&y=1"_s).query(), QString());
    }

    void signIn()
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        Desk desk(&google);
        QFile file(desk.own.filePath(u"client.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"installed\":{\"client_id\":\"77-app.example\",\"client_secret\":\"hush\"}}");
        file.close();
        QCOMPARE(desk.enter(google, {{u"file"_s, file.fileName()}}), QString());
        file.remove();
        const QUrlQuery asked(google.asks);
        const auto value = [&](const char *key) { return asked.queryItemValue(QLatin1StringView(key), QUrl::FullyDecoded); };
        QCOMPARE(value("client_id"), u"77-app.example"_s);
        QCOMPARE(value("response_type"), u"code"_s);
        QCOMPARE(value("scope"), u"https://www.googleapis.com/auth/calendar"_s);
        QCOMPARE(value("code_challenge_method"), u"S256"_s);
        QCOMPARE(value("access_type"), u"offline"_s);
        QVERIFY(value("state").size() == 43 && value("code_challenge").size() == 43);
        QVERIFY(QUrl(value("redirect_uri")).host() == "127.0.0.1"_L1 && QUrl(value("redirect_uri")).port() > 1023);
        QVERIFY(!google.asks.toString().contains("hush"_L1));
        QCOMPARE(desk.store->accounts().size(), 1);
        QCOMPARE(desk.store->accounts().first().user, u"me@example.org"_s);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        // kept in the keyring, and nowhere else
        QVERIFY(desk.secrets.all.value(desk.account).contains("refresh-"_L1));
        desk.store->backup(QDate(2030, 1, 1));
        QVERIFY(!inFiles(desk, "hush") && !inFiles(desk, "refresh-") && !inFiles(desk, "access-") && !inFiles(desk, "77-app"));
        // the same account once more is the same account
        const QString before = desk.account;
        QCOMPARE(desk.enter(google), QString());
        QCOMPARE(desk.account, before);
        QCOMPARE(desk.store->accounts().size(), 1);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        QVERIFY(QUrlQuery(google.asks).queryItemValue(u"state"_s) != value("state")); // for one time only
    }

    void whoKnocks() // others at the door while the browser is waited for
    {
        Server google;
        Desk desk(&google);
        QString url;
        desk.sync->signIn({{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, [&](const QString &to, const QString &) { url = to; });
        QTRY_VERIFY(!url.isEmpty());
        const QUrlQuery asked{QUrl(url)};
        google.challenge = asked.queryItemValue(u"code_challenge"_s).toLatin1();
        const QString door = asked.queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded), state = asked.queryItemValue(u"state"_s);
        for (const QString &bad : {u"/"_s, u"/favicon.ico"_s, u"/?code=4%2Fcode&state=guess"_s, u"/?code=4%2Fcode"_s, u"/?state="_s + state, u"/x?code=1&state="_s + state})
            QCOMPARE(Desk::visit(door + bad), 400);
        QTcpSocket flood; // never ends its request
        flood.connectToHost(QHostAddress::LocalHost, quint16(QUrl(door).port()));
        QVERIFY(flood.waitForConnected());
        flood.write(QByteArray(20'000, 'x'));
        QTRY_COMPARE(flood.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(desk.sync->signing().state, u"waiting"_s);
        QCOMPARE(google.log.size(), 0);
        QCOMPARE(Desk::visit(door + u"/?code=4%2Fcode&state="_s + state), 200);
        QTRY_COMPARE(desk.sync->signing().state, u"done"_s);
        QCOMPARE(Desk::visit(door + u"/?code=4%2Fcode&state="_s + state), 0); // closed
        // nobody comes: stopped
        desk.sync->signIn({{u"client"_s, u"77-app.example"_s}}, [&](const QString &to, const QString &) { url = to; });
        QTRY_COMPARE(desk.sync->signing().state, u"waiting"_s);
        const QString other = QUrlQuery(QUrl(url)).queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded);
        QCOMPARE(Desk::visit(other + u"/"_s), 400);
        desk.sync->stopSignIn();
        QCOMPARE(desk.sync->signing().state, QString());
        QCOMPARE(Desk::visit(other + u"/"_s), 0);
    }

    void notAllowed()
    {
        Server google;
        Desk desk(&google);
        QVERIFY(desk.enter(google, {}).contains("client ID"_L1));
        QVERIFY(desk.enter(google, {{u"file"_s, u"/nowhere"_s}}).size() > 5);
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, u"error=access_denied"_s).contains("wasn't allowed"_L1));
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, u"error=admin_policy_enforced"_s).contains("administrator"_L1));
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"wrong"_s}}).contains("client ID"_L1));
        google.scope = "https://www.googleapis.com/auth/userinfo.email"; // the box was unticked
        QVERIFY(desk.enter(google).contains("wasn't allowed"_L1));
        google.scope = "https://www.googleapis.com/auth/calendar";
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (!path.startsWith("/list"))
                return false;
            google.say(s, 403, "{\"error\":{\"errors\":[{\"reason\":\"accessNotConfigured\"}]}}", {}, "application/json");
            return true;
        };
        QVERIFY(desk.enter(google).contains("enabled"_L1));
        google.trick = {};
        desk.secrets.broken = u"locked"_s;
        QCOMPARE(desk.enter(google), u"locked"_s);
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.sync->next(), 0);
    }

    void onlyLooking()
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        google.scope += ".readonly";
        Desk desk(&google);
        QCOMPARE(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}, {u"look"_s, true}}), QString());
        QVERIFY(QUrlQuery(google.asks).queryItemValue(u"scope"_s, QUrl::FullyDecoded).endsWith("calendar.readonly"_L1));
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        QVERIFY(desk.store->folder(desk.work())->readOnly);
        const auto [id, key] = desk.find(u"A"_s);
        desk.keeper->save({{u"id"_s, id}, {u"key"_s, key}, {u"title"_s, u"B"_s}});
        QVERIFY(!desk.keeper->problem().isEmpty());
        // and later with everything
        google.scope = "https://www.googleapis.com/auth/calendar";
        QCOMPARE(desk.enter(google, {{u"account"_s, desk.account}}), QString());
        QVERIFY(!desk.store->folder(desk.work())->readOnly);
        desk.rename(u"A"_s, u"B"_s);
        desk.settle();
        QVERIFY(google.data("a.ics").contains("SUMMARY:B"));
        // the company takes it back: what was changed here waits, and nothing is sent
        google.scope += ".readonly";
        desk.rename(u"B"_s, u"C"_s);
        desk.sync->now();
        desk.clock.up += 61 * Sync::Minute;
        desk.sync->check();
        desk.settle();
        const int puts = google.asked("PUT");
        for (int i = 0; i < 4; ++i)
            desk.round();
        QVERIFY(desk.store->folder(desk.work())->readOnly);
        QVERIFY(google.asked("PUT") <= puts);
    }

    void anHour()
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.log.clear();
        for (int i = 0; i < 9; ++i) // three hours
            desk.round();
        QCOMPARE(google.asked("POST"), 3);
        QVERIFY(!desk.secrets.all.value(desk.account).contains("access"_L1));
        // it stops working before its time: another one, and nobody notices
        ++google.allowed;
        google.put("a.ics", vevent("a", "A2"));
        google.log.clear();
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        QCOMPARE(desk.titles(), QStringList{u"A2"_s});
        QCOMPARE(google.asked("POST"), 1);
        // one that gives another sign-in each time
        google.rotates = true;
        for (int i = 0; i < 9; ++i)
            desk.round();
        QVERIFY(desk.secrets.all.value(desk.account).contains(QString::fromLatin1(google.refresh)));
        desk.open();
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
    }

    void overAndAgain() // the sign-in isn't good any more: seven days, or taken away
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.revoked = true;
        desk.rename(u"A"_s, u"Mine"_s);
        desk.make(u"New"_s);
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"password"_s);
        QCOMPARE(desk.sync->next() - desk.clock.up, 60 * Sync::Minute); // not again and again
        google.put("b.ics", vevent("b", "B"));
        desk.open();
        QCOMPARE(desk.store->unsent(desk.account), 2);
        QCOMPARE(desk.titles(), (QStringList{u"Mine"_s, u"New"_s}));
        // somebody else signs in: nothing is mixed
        const QString mine = desk.account;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (path.startsWith("/list"))
                google.say(s, 200, "{\"items\":[{\"id\":\"other@example.org\",\"primary\":true,\"accessRole\":\"owner\"}]}", {}, "application/json");
            return path.startsWith("/list");
        };
        QVERIFY(desk.enter(google, {{u"account"_s, mine}}).contains("other@example.org"_L1));
        QCOMPARE(QUrlQuery(google.asks).queryItemValue(u"login_hint"_s, QUrl::FullyDecoded), u"me@example.org"_s);
        QCOMPARE(desk.store->unsent(mine), 2);
        google.trick = {};
        QCOMPARE(desk.enter(google, {{u"account"_s, mine}}), QString());
        desk.round();
        QCOMPARE(desk.store->unsent(mine), 0);
        QCOMPARE(desk.titles(), (QStringList{u"B"_s, u"Mine"_s, u"New"_s}));
        QCOMPARE(google.count(), 3);
        QCOMPARE(desk.told(), QStringList());
    }

    void tooManyRequests_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("403 without a word") << 403 << QByteArray(); // as its CalDAV does
        QTest::newRow("403 in words") << 403 << QByteArray("{\"error\":{\"errors\":[{\"reason\":\"rateLimitExceeded\"}]}}");
        QTest::newRow("429") << 429 << QByteArray();
        QTest::newRow("503") << 503 << QByteArray();
    }
    void tooManyRequests()
    {
        QFETCH(int, code);
        QFETCH(QByteArray, body);
        Server google;
        google.put("a.ics", vevent("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.put("b.ics", vevent("b", "B"));
        desk.rename(u"A"_s, u"A2"_s);
        desk.make(u"New"_s);
        int left = 1000;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (path == "/token" || left-- <= 0)
                return false;
            google.say(s, code, body, left == 999 ? "Retry-After: 600\r\n" : "");
            return true;
        };
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        QCOMPARE(desk.sync->next() - desk.clock.up, 10 * Sync::Minute); // as it asked
        for (int i = 0; i < 6; ++i) {
            desk.clock.up = desk.sync->next();
            desk.sync->check();
            desk.settle();
        }
        QCOMPARE(desk.sync->next() - desk.clock.up, 60 * Sync::Minute);
        QCOMPARE(desk.told(), QStringList()); // nothing was given up
        left = 0;
        desk.sync->now();
        desk.settle();
        desk.round();
        QCOMPARE(desk.store->unsent(desk.account), 0);
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"B"_s, u"New"_s}));
        QCOMPARE(google.count(), 3);
    }

    void switchedOff() // the project doesn't have the CalDAV API
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        Desk desk(&google);
        bool off = true;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (!off || !path.startsWith("/caldav"))
                return false;
            google.say(s, 403, "{\"error\":{\"code\":403,\"status\":\"PERMISSION_DENIED\",\"details\":[{\"reason\":\"SERVICE_DISABLED\"}]}}", {}, "application/json");
            return true;
        };
        QCOMPARE(desk.enter(google), QString()); // the account is there, and says what is missing
        QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        QVERIFY(desk.sync->status(desk.account).problem.contains("CalDAV API"_L1));
        QCOMPARE(desk.sync->status(desk.account).page, u"https://console.cloud.google.com/apis/library/caldav.googleapis.com?project=77"_s);
        off = false;
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        QCOMPARE(desk.sync->status(desk.account).page, QString());
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    void manyCalendars()
    {
        Server google;
        google.put("a.ics", vevent("a", "A"));
        google.more = calendar("team@group.calendar.google.com", "\"accessRole\":\"writer\",\"backgroundColor\":\"#00ff00\",\"summaryOverride\":\"Our team\",\"selected\":true") + ','
            + calendar("en.brazilian#holiday@group.v.calendar.google.com", "\"accessRole\":\"reader\",\"backgroundColor\":\"#0000FF\",\"selected\":false") + ',' + calendar("busy@example.org", "\"accessRole\":\"freeBusyReader\"") + ','
            + calendar("closed@example.org", "\"accessRole\":\"reader\",\"selected\":true") + ',' + calendar("old@example.org", "\"accessRole\":\"owner\",\"deleted\":true");
        google.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &) {
            const bool team = path.startsWith("/caldav/v2/team"), days = path.startsWith("/caldav/v2/en.brazilian%23holiday");
            if (!team && !days)
                return false;
            const QByteArray file = path + (path.endsWith(".ics") ? "" : "x.ics");
            const QByteArray data = team ? vevent("t", "Team") : ics("UID:h\nDTSTART;VALUE=DATE:20260101\nSUMMARY:New Year");
            if (method == "GET")
                google.say(s, 200, data, "ETag: \"1\"\r\n");
            else
                google.say(s, 207, Server::multi("<d:response><d:href>" + file + "</d:href><d:propstat><d:prop><d:getetag>\"1\"</d:getetag><s:getctag>1</s:getctag><c:calendar-data>" + data + "</c:calendar-data></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"));
            return true;
        };
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        const auto find = [&](const QString &name) {
            const QList<Folder> all = desk.store->folders();
            for (const Folder &one : all)
                if (one.name == name && one.account == desk.account)
                    return one;
            return Folder();
        };
        QCOMPARE(desk.store->folders().size(), 1 + 3); // without what can't be read
        QCOMPARE(find(u"Work"_s).color, u"#112233"_s);
        const Folder team = find(u"Our team"_s), days = find(u"en.brazilian#holiday@group.v.calendar.google.com"_s);
        QVERIFY(team.color == "#00ff00"_L1 && !team.readOnly && !team.hidden);
        QVERIFY(days.color == "#0000ff"_L1 && days.readOnly && days.hidden);
        QCOMPARE(desk.titles(), (QStringList{u"A"_s, u"Team"_s}));
        QCOMPARE(desk.store->count(days.id), 1);
        QStringList names;
        const QJsonArray calendars = desk.keeper->calendars();
        for (const auto &one : calendars)
            names << one["google"_L1].toString();
        names.sort();
        QCOMPARE(names, (QStringList{QString(), u"en.brazilian#holiday@group.v.calendar.google.com"_s, u"me@example.org"_s, u"team@group.calendar.google.com"_s}));
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        // a color of here stays until another one is chosen there
        desk.keeper->saveCalendar({{u"id"_s, team.id}, {u"color"_s, u"#ff0000"_s}});
        desk.round();
        QCOMPARE(find(u"Our team"_s).color, u"#ff0000"_s);
        google.more.replace("#00ff00", "#abcdef");
        desk.round();
        QCOMPARE(find(u"Our team"_s).color, u"#abcdef"_s);
        // one that says no doesn't stop the others
        auto before = google.trick;
        google.trick = [&, before](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &body) {
            if (path.startsWith("/caldav/v2/me")) {
                google.say(s, 403);
                return true;
            }
            return before(s, method, path, body);
        };
        google.more = calendar("late@example.org", "\"accessRole\":\"owner\",\"selected\":true") + ',' + google.more;
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        QCOMPARE(desk.titles(), (QStringList{u"A"_s, u"Team"_s}));
        // the list is empty by mistake: everything stays
        google.trick = {};
        google.calendar = false;
        google.more.clear();
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.titles(), (QStringList{u"A"_s, u"Team"_s}));
    }

    void takenAway()
    {
        Server google;
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        QVERIFY(desk.sync->remove(desk.account));
        QTRY_VERIFY(google.revoked);
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.told(), QStringList());
        QCOMPARE(desk.sync->next(), 0);
        // without a network it is said that Google doesn't know
        google.revoked = false;
        QCOMPARE(desk.enter(google), QString());
        google.off();
        QVERIFY(desk.sync->remove(desk.account));
        QTRY_COMPARE(desk.told(), QStringList{u"revoke"_s});
        QCOMPARE(desk.secrets.all.size(), 0);
    }

    void otherName() // it can keep an event under another name than the one it was sent with
    {
        Server google;
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.trick = [&](QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &body) {
            if (method != "PUT" || path.contains("their-"))
                return false;
            google.put("their-" + path.mid(Work.size()), body);
            google.say(s, 201);
            return true;
        };
        desk.make(u"New"_s);
        desk.settle();
        for (int i = 0; i < 3; ++i)
            desk.round();
        QCOMPARE(desk.titles(), QStringList{u"New"_s});
        QCOMPARE(google.count(), 1);
        QCOMPARE(desk.store->unsent(desk.account), 0);
        desk.rename(u"New"_s, u"New2"_s);
        desk.settle();
        desk.round();
        QCOMPARE(desk.titles(), QStringList{u"New2"_s});
        QCOMPARE(google.count(), 1);
    }

    void wholeEvents() // repetitions with a moved one, all day, reminders: there and back
    {
        Server google;
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        const auto save = [&](QJsonObject fields) {
            fields[u"calendar"_s] = desk.work();
            const QJsonObject out = desk.keeper->save(fields);
            [&] { QCOMPARE(desk.keeper->problem(), QString()); }();
            return out;
        };
        save({{u"title"_s, u"Daily"_s}, {u"start"_s, u"2026-01-05T08:00"_s}, {u"end"_s, u"2026-01-05T09:00"_s}, {u"repeat"_s, QJsonObject{{u"freq"_s, u"daily"_s}, {u"count"_s, 5}}}, {u"reminders"_s, QJsonArray{10}}});
        save({{u"title"_s, u"Trip"_s}, {u"start"_s, u"2026-01-20"_s}, {u"end"_s, u"2026-01-22"_s}, {u"allDay"_s, true}});
        const QJsonArray all = desk.keeper->events(QDate(2026, 1, 7), QDate(2026, 1, 7)).value("events"_L1).toArray();
        QCOMPARE(all.size(), 1);
        desk.keeper->save({{u"id"_s, all[0]["id"_L1]}, {u"key"_s, all[0]["key"_L1]}, {u"scope"_s, u"one"_s}, {u"start"_s, u"2026-01-07T15:00"_s}, {u"end"_s, u"2026-01-07T16:00"_s}});
        QCOMPARE(desk.keeper->problem(), QString());
        desk.settle();
        QCOMPARE(google.count(), 2);
        QByteArray daily, trip;
        for (const auto &file : std::as_const(google.files))
            (file.data.contains("Daily") ? daily : trip) = file.data;
        QVERIFY(daily.contains("RRULE:") && daily.contains("RECURRENCE-ID") && daily.contains("T150000") && daily.contains("BEGIN:VALARM") && daily.contains("ACTION:DISPLAY"));
        QVERIFY(trip.contains("DTSTART;VALUE=DATE:20260120"));
        // the same seen from another computer
        Desk other(&google);
        QCOMPARE(other.enter(google), QString());
        const auto brief = [](const Desk &from) {
            QStringList out;
            const QJsonArray all = from.keeper->events(QDate(2026, 1, 1), QDate(2026, 1, 31)).value("events"_L1).toArray();
            for (const auto &one : all)
                out << one["title"_L1].toString() + u' ' + one["start"_L1].toString() + u' ' + one["end"_L1].toString() + u' ' + QString::number(one["allDay"_L1].toBool()) + QString::number(one["reminds"_L1].toBool());
            return out;
        };
        QCOMPARE(brief(other).size(), 6);
        QCOMPARE(brief(other), brief(desk));
        // moved there: seen here
        for (auto it = google.files.begin(); it != google.files.end(); ++it)
            if (it->data.contains("Daily"))
                google.put(it.key().mid(Work.size()), QByteArray(it->data).replace("T150000", "T170000").replace("T160000", "T180000"));
        // both signed in with the same sign-in here, so the older token has to be asked for again
        desk.clock.up += 61 * Sync::Minute;
        google.refresh = QJsonDocument::fromJson(desk.secrets.all.value(desk.account).toUtf8())["token"_L1].toString().toLatin1();
        desk.round();
        QVERIFY(brief(desk).filter(u"T17:00"_s).size() == 1);
        QVERIFY(brief(desk).filter(u"T15:00"_s).isEmpty());
    }

    void whatTheServiceTells()
    {
        Server google;
        FakeClock clock;
        FakeSecrets secrets;
        FakeTeller teller;
        QTemporaryDir own;
        Store store(own.path());
        QCOMPARE(store.open(QDate(2025, 12, 24), clock.now), Store::Fine);
        Service service(&store, &clock, &secrets, &teller, google.places());
        service.start(Store::Fine);
        const auto state = [&] { return QJsonDocument::fromJson(service.State().toUtf8()); };
        QCOMPARE(state()["signIn"_L1]["state"_L1].toString(), QString());
        service.SignIn(u"{\"client\":\"77-app.example\",\"secret\":\"hush\"}"_s);
        QTRY_COMPARE(state()["signIn"_L1]["state"_L1].toString(), u"waiting"_s);
        QVERIFY(!service.State().contains("hush"_L1));
        service.StopSignIn();
        QCOMPARE(state()["signIn"_L1]["state"_L1].toString(), QString());
    }
};

QTEST_GUILESS_MAIN(TstGoogle)
#include "tst_google.moc"
