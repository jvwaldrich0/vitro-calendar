// SPDX-License-Identifier: GPL-3.0-or-later
#include "keeper.h"
#include "rig.h"

#include <QJsonDocument>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>
#include <sys/resource.h>

namespace
{
QJsonObject json(const QByteArray &text)
{
    QJsonParseError error;
    const QJsonObject out = QJsonDocument::fromJson(text, &error).object();
    if (error.error)
        qFatal("%s: %s", qPrintable(error.errorString()), text.constData());
    return out;
}

struct Desk { // everything but the bus
    QTemporaryDir own;
    QString folder;
    FakeClock clock;
    std::unique_ptr<Store> store;
    std::unique_ptr<Keeper> keeper;
    std::unique_ptr<Bell> bell;
    FakeTeller teller;
    Store::Opened how = Store::Failed;

    explicit Desk(const QString &where = {}) : folder(where.isEmpty() ? own.path() + u"/data"_s : where)
    {
        teller.clock = &clock;
        open();
    }
    void open()
    {
        bell.reset();
        keeper.reset();
        store.reset();
        store = std::make_unique<Store>(folder);
        how = store->open(QDateTime::fromMSecsSinceEpoch(clock.now, clock.where).date(), clock.now);
        keeper = std::make_unique<Keeper>(store.get(), &clock);
        keeper->start();
        teller.disconnect();
        clock.disconnect();
        bell = std::make_unique<Bell>(store.get(), &clock, &teller);
        const auto check = [this] {
            bell->check();
            clock.wake(bell->next(), 0);
        };
        QObject::connect(&clock, &Clock::woke, bell.get(), check);
        QObject::connect(store.get(), &Store::changed, bell.get(), check, Qt::QueuedConnection);
        QObject::connect(&teller, &Teller::back, bell.get(), check);
        check();
    }
    qint64 add(const QByteArray &fields)
    {
        const QJsonObject out = keeper->save(json(fields));
        const QString problem = keeper->problem();
        if (!problem.isEmpty())
            qWarning("%s", qPrintable(problem));
        QCoreApplication::processEvents();
        return out.value("id"_L1).toInteger();
    }
    QStringList shown(const char *from, const char *to)
    {
        QStringList out;
        const QJsonArray all = keeper->events(QDate::fromString(QString::fromLatin1(from), Qt::ISODate), QDate::fromString(QString::fromLatin1(to), Qt::ISODate)).value("events"_L1).toArray();
        for (const auto &one : all)
            out << one["title"_L1].toString() + u' ' + one["start"_L1].toString();
        return out;
    }
    QString key(const char *from, int n = 0) { return keeper->events(QDate::fromString(QString::fromLatin1(from), Qt::ISODate), QDate::fromString(QString::fromLatin1(from), Qt::ISODate)).value("events"_L1)[n]["key"_L1].toString(); }
};

void spoil(const QString &path, qint64 at, const QByteArray &with)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    file.seek(at < 0 ? file.size() + at : at);
    file.write(with);
}
}

class TstStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void keepsWhatItSaid()
    {
        Desk desk;
        QCOMPARE(desk.how, Store::Fine);
        QCOMPARE(desk.keeper->calendars().size(), 1);
        QVERIFY(desk.add(R"({"title":"Dentist","start":"2025-12-29T09:00","end":"2025-12-29T10:00","reminders":[10]})"));
        QVERIFY(desk.add(R"({"title":"Trip","start":"2025-12-30","end":"2026-01-02","allDay":true})"));
        desk.open();
        QCOMPARE(desk.how, Store::Fine);
        QCOMPARE(desk.shown("2025-12-29", "2025-12-30"), (QStringList{u"Dentist 2025-12-29T09:00"_s, u"Trip 2025-12-30"_s}));
        QCOMPARE(desk.shown("2026-01-02", "2026-01-02"), (QStringList{u"Trip 2025-12-30"_s}));
        QCOMPARE(desk.shown("2026-01-03", "2026-01-03"), QStringList());
    }

    void scopesAndUndo()
    {
        Desk desk;
        const qint64 id = desk.add(R"({"title":"Class","start":"2026-01-05T08:00","end":"2026-01-05T09:00","repeat":{"freq":"weekly","interval":1,"days":[0]}})");
        QCOMPARE(desk.shown("2026-01-01", "2026-01-31").size(), 4);
        QString key = desk.key("2026-01-12");
        const QJsonObject one = desk.keeper->save({{u"id"_s, id}, {u"key"_s, key}, {u"scope"_s, u"one"_s}, {u"title"_s, u"Moved"_s}, {u"start"_s, u"2026-01-13T10:00"_s}, {u"end"_s, u"2026-01-13T11:00"_s}});
        QCOMPARE(desk.shown("2026-01-01", "2026-01-31"), (QStringList{u"Class 2026-01-05T08:00"_s, u"Moved 2026-01-13T10:00"_s, u"Class 2026-01-19T08:00"_s, u"Class 2026-01-26T08:00"_s}));
        const QJsonObject rest = desk.keeper->save({{u"id"_s, id}, {u"key"_s, desk.key("2026-01-19")}, {u"scope"_s, u"following"_s}, {u"title"_s, u"New"_s}});
        QCOMPARE(desk.shown("2026-01-01", "2026-02-03"), (QStringList{u"Class 2026-01-05T08:00"_s, u"Moved 2026-01-13T10:00"_s, u"New 2026-01-19T08:00"_s, u"New 2026-01-26T08:00"_s, u"New 2026-02-02T08:00"_s}));
        QVERIFY(rest.value("id"_L1).toInteger() != id);
        desk.keeper->undo(rest.value("undo"_L1).toString());
        QCOMPARE(desk.keeper->problem(), QString());
        QCOMPARE(desk.shown("2026-01-14", "2026-01-31"), (QStringList{u"Class 2026-01-19T08:00"_s, u"Class 2026-01-26T08:00"_s}));
        desk.keeper->undo(one.value("undo"_L1).toString());
        QCOMPARE(desk.shown("2026-01-01", "2026-01-31").size(), 4);
        QCOMPARE(desk.shown("2026-01-12", "2026-01-12"), (QStringList{u"Class 2026-01-12T08:00"_s}));
        // delete one, the following ones, all
        const QString undo = desk.keeper->remove(id, desk.key("2026-01-12"), u"one"_s).value("undo"_L1).toString();
        QCOMPARE(desk.shown("2026-01-01", "2026-01-31").size(), 3);
        desk.keeper->remove(id, desk.key("2026-01-19"), u"following"_s);
        QCOMPARE(desk.shown("2026-01-01", "2026-12-31"), (QStringList{u"Class 2026-01-05T08:00"_s}));
        const QString all = desk.keeper->remove(id, desk.key("2026-01-05"), u"all"_s).value("undo"_L1).toString();
        QCOMPARE(desk.shown("2026-01-01", "2026-12-31"), QStringList());
        desk.keeper->undo(all);
        QCOMPARE(desk.shown("2026-01-01", "2026-12-31"), (QStringList{u"Class 2026-01-05T08:00"_s}));
        desk.keeper->undo(all);
        QVERIFY(!desk.keeper->problem().isEmpty()); // only once
        Q_UNUSED(undo)
    }

    void otherCalendar()
    {
        Desk desk;
        const QString work = desk.keeper->saveCalendar({{u"name"_s, u"Work"_s}, {u"color"_s, u"#123456"_s}});
        const qint64 id = desk.add(R"({"title":"A","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        const QJsonObject out = desk.keeper->save({{u"id"_s, id}, {u"key"_s, desk.key("2026-01-05")}, {u"calendar"_s, work}});
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").size(), 1);
        QCOMPARE(desk.keeper->events(QDate(2026, 1, 5), QDate(2026, 1, 5)).value("events"_L1)[0]["calendar"_L1].toString(), work);
        desk.keeper->undo(out.value("undo"_L1).toString());
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").size(), 1);
        QCOMPARE(desk.keeper->events(QDate(2026, 1, 5), QDate(2026, 1, 5)).value("events"_L1)[0]["calendar"_L1].toString(), u"local"_s);
        desk.keeper->saveCalendar({{u"id"_s, u"local"_s}, {u"hidden"_s, true}});
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").size(), 0);
        QCOMPARE(desk.keeper->search(u"A"_s).size(), 0);
        desk.keeper->removeCalendar(u"local"_s);
        QCOMPARE(desk.keeper->calendars().size(), 1);
        QVERIFY(QFile::exists(desk.folder + u"/backups/before-removal.db"_s));
    }

    void nothingWrongIsSaved_data()
    {
        QTest::addColumn<QByteArray>("fields");
        QTest::newRow("no date") << QByteArray(R"({"title":"x"})");
        QTest::newRow("backwards") << QByteArray(R"({"title":"x","start":"2026-01-05T08:00","end":"2026-01-05T07:00"})");
        QTest::newRow("no such day") << QByteArray(R"({"title":"x","start":"2026-02-30T08:00","end":"2026-02-30T09:00"})");
        QTest::newRow("calendar") << QByteArray(R"({"title":"x","calendar":"nope","start":"2026-02-03T08:00","end":"2026-02-03T09:00"})");
        QTest::newRow("gone") << QByteArray(R"({"id":77,"key":"x","title":"x"})");
    }
    void nothingWrongIsSaved()
    {
        QFETCH(QByteArray, fields);
        Desk desk;
        QCOMPARE(desk.keeper->save(json(fields)), QJsonObject());
        QVERIFY(!desk.keeper->problem().isEmpty());
        QCOMPARE(desk.store->count({}), 0);
    }

    void search()
    {
        Desk desk;
        desk.add(R"({"title":"Reunião de Orçamento","place":"São Paulo","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        desk.add(R"({"title":"Old","notes":"orcamento","start":"2020-01-05T08:00","end":"2020-01-05T09:00"})");
        desk.add(R"({"title":"Birthday","start":"1990-03-04","end":"1990-03-04","allDay":true,"repeat":{"freq":"yearly"}})");
        const QJsonArray found = desk.keeper->search(u"ORCAMENTO"_s);
        QCOMPARE(found.size(), 2);
        QCOMPARE(found[0]["title"_L1].toString(), u"Reunião de Orçamento"_s); // what comes is first
        QCOMPARE(desk.keeper->search(u"orcamento sao"_s).size(), 1);
        QCOMPARE(desk.keeper->search(u"birth"_s)[0]["start"_L1].toString(), u"2026-03-04"_s);
        QCOMPARE(desk.keeper->search(u"  "_s).size(), 0);
        QCOMPARE(desk.keeper->search(u"%_'"_s).size(), 0);
    }

    // ---- the disk

    void damage_data()
    {
        QTest::addColumn<QString>("how");
        QTest::addColumn<int>("opened");
        QTest::addColumn<bool>("there");
        QTest::newRow("cut") << u"cut"_s << int(Store::FromTwin) << true;
        QTest::newRow("empty") << u"empty"_s << int(Store::FromTwin) << true;
        QTest::newRow("garbage") << u"garbage"_s << int(Store::FromTwin) << true;
        QTest::newRow("one letter") << u"letter"_s << int(Store::FromTwin) << true;
        QTest::newRow("gone") << u"gone"_s << int(Store::FromTwin) << true;
        QTest::newRow("twin") << u"twin"_s << int(Store::Fine) << true;
        QTest::newRow("both") << u"both"_s << int(Store::FromCopy) << false; // the copy is of the morning
        QTest::newRow("all") << u"all"_s << int(Store::Empty) << false;
    }
    void damage()
    {
        QFETCH(QString, how);
        QFETCH(int, opened);
        QFETCH(bool, there);
        Desk desk;
        desk.add(R"({"title":"Early","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        desk.store->backup(QDate(2025, 12, 25));
        desk.add(R"({"title":"LateLetter","start":"2026-01-06T08:00","end":"2026-01-06T09:00"})");
        const QString main = desk.folder + u"/calendar.db"_s, twin = main + u".twin"_s;
        desk.bell.reset();
        desk.keeper.reset();
        desk.store.reset();
        const auto ruin = [](const QString &path) { spoil(path, 0, QByteArray(3000, 'x')); };
        if (how == "cut"_L1)
            QFile::resize(main, QFileInfo(main).size() / 2);
        else if (how == "empty"_L1)
            QFile::resize(main, 0);
        else if (how == "gone"_L1)
            QFile::remove(main);
        else if (how == "letter"_L1) { // SQLite itself doesn't see this
            QFile file(main);
            QVERIFY(file.open(QIODevice::ReadWrite));
            const QByteArray all = file.readAll();
            const qsizetype at = all.indexOf("SUMMARY:LateLetter");
            QVERIFY(at > 0);
            file.close();
            spoil(main, at + 9, "u");
        } else if (how == "twin"_L1)
            ruin(twin);
        else
            ruin(main);
        if (how == "both"_L1 || how == "all"_L1)
            ruin(twin);
        if (how == "all"_L1)
            for (const QString &name : QDir(desk.folder + u"/backups"_s).entryList(QDir::Files))
                ruin(desk.folder + u"/backups/"_s + name);
        desk.open();
        QCOMPARE(int(desk.how), opened);
        QCOMPARE(desk.shown("2026-01-06", "2026-01-06").size(), there ? 1 : 0);
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").size(), how == "all"_L1 ? 0 : 1);
        if (how == "garbage"_L1 || how == "both"_L1 || how == "all"_L1)
            QVERIFY(!QDir(desk.folder).entryList({u"calendar.db.broken-*"_s}).isEmpty()); // nothing is thrown away
        QVERIFY(desk.add(R"({"title":"After","start":"2026-01-07T08:00","end":"2026-01-07T09:00"})"));
        desk.open();
        QCOMPARE(int(desk.how), int(Store::Fine));
        QCOMPARE(desk.shown("2026-01-07", "2026-01-07").size(), 1);
    }

    void copies()
    {
        Desk desk;
        const QDir folder(desk.folder + u"/backups"_s);
        desk.store->backup(QDate(2025, 12, 1));
        QCOMPARE(folder.entryList(QDir::Files).size(), 0); // nothing to copy
        desk.add(R"({"title":"x","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        for (int i = 0; i < 20; ++i)
            desk.store->backup(QDate(2025, 12, 1).addDays(i));
        const QStringList names = folder.entryList(QDir::Files, QDir::Name);
        QCOMPARE(names.size(), Store::Copies);
        QCOMPARE(names.last(), u"2025-12-20.db"_s);
        QCOMPARE(names.first(), u"2025-12-07.db"_s);
        QCOMPARE(int(QFileInfo(desk.folder + u"/calendar.db"_s).permissions() & (QFile::ReadGroup | QFile::ReadOther)), 0);
        QCOMPARE(int(QFileInfo(folder.filePath(names.first())).permissions() & (QFile::ReadGroup | QFile::ReadOther)), 0);
    }

    void fullDisk()
    {
        // a file can't grow past this, which is what a full disk looks like from here
        Desk desk;
        desk.add(R"({"title":"Before","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        signal(SIGXFSZ, SIG_IGN);
        rlimit old;
        getrlimit(RLIMIT_FSIZE, &old);
        rlimit tight{rlim_t(QFileInfo(desk.folder + u"/calendar.db"_s).size()), old.rlim_max};
        QVERIFY(setrlimit(RLIMIT_FSIZE, &tight) == 0);
        const QJsonObject out = desk.keeper->save({{u"title"_s, u"Big"_s}, {u"notes"_s, QString(90'000, u'x')}, {u"start"_s, u"2026-01-06T08:00"_s}, {u"end"_s, u"2026-01-06T09:00"_s}});
        setrlimit(RLIMIT_FSIZE, &old);
        QCOMPARE(out, QJsonObject());
        QVERIFY(!desk.keeper->problem().isEmpty());
        QCOMPARE(desk.shown("2026-01-05", "2026-01-06"), (QStringList{u"Before 2026-01-05T08:00"_s}));
        QVERIFY(desk.add(R"({"title":"Room again","start":"2026-01-06T08:00","end":"2026-01-06T09:00"})"));
        desk.open();
        QCOMPARE(int(desk.how), int(Store::Fine));
        QCOMPARE(desk.shown("2026-01-05", "2026-01-06").size(), 2);
    }

    // ---- files

    void importing()
    {
        Desk desk;
        const QByteArray one = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Mine\r\nBEGIN:VEVENT\r\nUID:a\r\nDTSTART:20260105T080000Z\r\nSUMMARY:A\r\nX-ODD;P=1:kept\r\nEND:VEVENT\r\n"
                               "BEGIN:VEVENT\r\nUID:a\r\nRECURRENCE-ID:20260112T080000Z\r\nDTSTART:20260112T090000Z\r\nSUMMARY:A2\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nDTSTART:20260106T080000Z\r\nSUMMARY:No name\r\nEND:VEVENT\r\n"
                               "BEGIN:VEVENT\r\nUID:broken\r\nSUMMARY:No date\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        const auto take = [&](const QByteArray &file, bool update) {
            QJsonObject got;
            desk.keeper->take(std::make_shared<Bundle::Events>(Bundle::split(file)), u"local"_s, update, [&](const QJsonObject &out) { got = out; });
            (void)QTest::qWaitFor([&] { return !got.isEmpty(); });
            return got;
        };
        QJsonObject out = take(one, false);
        QCOMPARE(out.value("added"_L1).toInt(), 2);
        QCOMPARE(out.value("bad"_L1).toInt(), 1);
        for (int i = 0; i < 2; ++i) { // never twice
            const QJsonObject again = take(one, i);
            QCOMPARE(again.value("added"_L1).toInt(), 0);
            QCOMPARE(again.value("kept"_L1).toInt(), 2);
        }
        QCOMPARE(desk.store->count({}), 2);
        QByteArray changed = one;
        changed.replace("SUMMARY:A\r\n", "SUMMARY:B\r\n");
        const QJsonObject look = desk.keeper->look(Bundle::split(changed), u"local"_s);
        QCOMPARE(look.value("changed"_L1).toInt(), 1);
        QCOMPARE(look.value("same"_L1).toInt(), 1);
        QCOMPARE(look.value("fresh"_L1).toInt(), 1); // the broken one
        QCOMPARE(take(changed, false).value("kept"_L1).toInt(), 2);
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").value(0).left(1), u"A"_s);
        out = take(changed, true);
        QCOMPARE(out.value("updated"_L1).toInt(), 1);
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").value(0).left(1), u"B"_s);
        desk.keeper->undo(out.value("undo"_L1).toString());
        QCOMPARE(desk.shown("2026-01-05", "2026-01-05").value(0).left(1), u"A"_s);

        // out and in again in an empty place: the same
        const QString path = desk.own.path() + u"/out.ics"_s;
        QCOMPARE(desk.keeper->write(path, {}), 2);
        Desk other;
        const Bundle::Events back = Keeper::readFile(path);
        QCOMPARE(back.problem, QString());
        QCOMPARE(back.all.size(), 2);
        QCOMPARE(other.keeper->look(back, u"local"_s).value("fresh"_L1).toInt(), 2);
        QCOMPARE(desk.keeper->look(back, u"local"_s).value("same"_L1).toInt(), 2);
        QVERIFY(back.all.first().ics.contains("X-ODD;P=1:kept"));
    }

    void twoWithOneUid()
    {
        const QByteArray file = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:x\r\nDTSTART:20260105T080000Z\r\nSUMMARY:A\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nUID:x\r\nDTSTART:20260106T080000Z\r\nSUMMARY:B\r\nEND:VEVENT\r\n"
                                "BEGIN:VEVENT\r\nUID:x\r\nDTSTART:20260105T080000Z\r\nSUMMARY:A\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        const Bundle::Events events = Bundle::split(file);
        QCOMPARE(events.all.size(), 2); // both of them are there, and the same one once
        QCOMPARE(Bundle::split(file).all.last().uid, events.all.last().uid);
    }

    void hostileFiles_data()
    {
        QTest::addColumn<QByteArray>("file");
        const auto event = [](const QByteArray &lines) { return ics(lines); };
        QTest::newRow("nothing") << QByteArray();
        QTest::newRow("zeros") << QByteArray(1'000'000, '\0');
        QTest::newRow("html") << QByteArray("<html><body>Sign in</body></html>");
        QTest::newRow("no end") << QByteArray("BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:a\r\nDTSTART:20260105T080000Z\r\nSUMM");
        QTest::newRow("deep") << QByteArray("BEGIN:VCALENDAR\r\n").repeated(200'000);
        QTest::newRow("one line") << "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:" + QByteArray(20'000'000, 'x');
        QTest::newRow("folds") << "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:a" + QByteArray("\r\n x").repeated(1'000'000);
        QTest::newRow("each second") << event("UID:a\nDTSTART:19000101T000000Z\nRRULE:FREQ=SECONDLY\nSUMMARY:x");
        QTest::newRow("never") << event("UID:a\nDTSTART:19000101T000000Z\nRRULE:FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=30\nSUMMARY:x");
        QTest::newRow("never, each second") << event("UID:a\nDTSTART:19000101T000000Z\nRRULE:FREQ=SECONDLY;BYMONTH=2;BYMONTHDAY=30;BYHOUR=3\nSUMMARY:x");
        QTest::newRow("big count") << event("UID:a\nDTSTART:19000101T000000Z\nRRULE:FREQ=MINUTELY;COUNT=2000000000\nSUMMARY:x");
        QTest::newRow("dates") << event("UID:a\nDTSTART:20260101T000000Z\nRDATE:" + QByteArray("20260102T000000Z,").repeated(300'000) + "20260103T000000Z\nSUMMARY:x");
        QTest::newRow("alarms") << event("UID:a\nDTSTART:20260101T000000Z\nBEGIN:VALARM\nTRIGGER:-PT1M\nREPEAT:2000000000\nDURATION:PT1S\nEND:VALARM\nSUMMARY:x");
        QTest::newRow("long") << event("UID:a\nDTSTART:00010101T000000Z\nDTEND:99991231T235959Z\nRRULE:FREQ=DAILY\nSUMMARY:x");
        QTest::newRow("duration") << event("UID:a\nDTSTART:20260101T000000Z\nDURATION:P99999999999999W\nRRULE:FREQ=DAILY\nSUMMARY:x");
        QTest::newRow("zone") << QByteArray("BEGIN:VCALENDAR\r\nBEGIN:VTIMEZONE\r\nTZID:z\r\n") + QByteArray("BEGIN:STANDARD\r\nDTSTART:19000101T000000\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\nRRULE:FREQ=SECONDLY\r\nEND:STANDARD\r\n").repeated(3000)
                + "END:VTIMEZONE\r\nBEGIN:VEVENT\r\nUID:a\r\nDTSTART;TZID=z:20260101T000000\r\nRRULE:FREQ=DAILY\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        QByteArray many = "BEGIN:VCALENDAR\r\n";
        for (int i = 0; i < 3000; ++i)
            many += "BEGIN:VEVENT\r\nUID:" + QByteArray::number(i) + "\r\nDTSTART:20200101T000000Z\r\nRRULE:FREQ=SECONDLY\r\nEND:VEVENT\r\n";
        QTest::newRow("3000 of each second") << many + "END:VCALENDAR\r\n";
        QTest::newRow("too many") << "BEGIN:VCALENDAR\r\n" + QByteArray("BEGIN:VEVENT\r\nDTSTART:20200101T000000Z\r\nEND:VEVENT\r\n").repeated(1'100'000) + "END:VCALENDAR\r\n";
    }
    void hostileFiles()
    {
        QFETCH(QByteArray, file);
        Desk desk;
        QElapsedTimer time;
        time.start();
        const auto events = std::make_shared<Bundle::Events>(Bundle::split(file));
        const qint64 reading = time.restart();
        qint64 longest = 0;
        bool done = false;
        QTimer beat; // the service answers others in the meantime
        connect(&beat, &QTimer::timeout, this, [&] { longest = qMax(longest, time.restart()); });
        beat.start(0);
        desk.keeper->take(events, u"local"_s, true, [&](const QJsonObject &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 60'000);
        time.restart();
        const QJsonObject shown = desk.keeper->events(QDate(2026, 1, 1), QDate(2026, 2, 15));
        desk.keeper->search(u"x"_s);
        QCoreApplication::processEvents();
        const qint64 showing = time.elapsed();
        qInfo("read %lld ms, stopped the others for %lld ms, shown in %lld ms, %lld times", reading, longest, showing, qlonglong(shown.value("events"_L1).toArray().size()));
        const int slower = qEnvironmentVariableIntValue("SLOWER") ? 20 : 1; // for the sanitizers
        QVERIFY(reading < 10'000 * slower);
        QVERIFY(longest < 2500 * slower);
        QVERIFY(showing < 6000 * slower);
        desk.open(); // and it starts again with it
        QVERIFY(desk.add(R"({"title":"Fine","start":"2030-01-05T08:00","end":"2030-01-05T09:00"})"));
    }

    void devicesArentFiles()
    {
        QVERIFY(!Keeper::readFile(u"/dev/zero"_s).problem.isEmpty());
        QVERIFY(!Keeper::readFile(u"/tmp"_s).problem.isEmpty());
        QVERIFY(!Keeper::readFile(u"/nowhere"_s).problem.isEmpty());
    }

    // ---- reminders

    void remindsOnce()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        desk.add(R"({"title":"Call","place":"https:\/\/meet.google.com/abc","start":"2026-01-05T09:00","end":"2026-01-05T10:00","reminders":[10,0]})");
        desk.clock.go(49 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 0);
        desk.clock.go(2 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(desk.teller.told[0].first, desk.clock.where).time(), QTime(8, 50));
        QCOMPARE(desk.teller.told[0].second.link, u"https://meet.google.com/abc"_s);
        desk.open(); // started again: not twice
        desk.clock.go(5 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.clock.go(10 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 2);
        desk.clock.go(3 * 24 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
    }

    void remindsEachTime()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T06:00"_s);
        desk.open();
        const qint64 id = desk.add(R"({"title":"Daily","start":"2026-01-05T09:00","end":"2026-01-05T09:15","reminders":[10],"repeat":{"freq":"daily"}})");
        desk.keeper->remove(id, desk.key("2026-01-07"), u"one"_s);
        desk.keeper->save({{u"id"_s, id}, {u"key"_s, desk.key("2026-01-08")}, {u"scope"_s, u"one"_s}, {u"start"_s, u"2026-01-08T15:00"_s}, {u"end"_s, u"2026-01-08T15:15"_s}});
        desk.clock.go(5 * 24 * Bell::Hour);
        QStringList at;
        for (const auto &[ms, note] : desk.teller.told)
            at << QDateTime::fromMSecsSinceEpoch(ms, desk.clock.where).toString(u"dd HH:mm"_s);
        QCOMPARE(at, (QStringList{u"05 08:50"_s, u"06 08:50"_s, u"08 14:50"_s, u"09 08:50"_s}));
    }

    void remindsAfterSleep()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        desk.add(R"({"title":"Going on","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.add(R"({"title":"Just over","start":"2026-01-05T10:35","end":"2026-01-05T10:40","reminders":[0]})");
        desk.add(R"({"title":"Long over","start":"2026-01-05T08:30","end":"2026-01-05T08:40","reminders":[10]})");
        desk.clock.sleep(3 * Bell::Hour); // 11:00
        QCOMPARE(desk.teller.titles(), (QStringList{u"Going on"_s, u"Just over"_s}));
        desk.clock.go(24 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
    }

    void remindsAfterBeingOff()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        desk.add(R"({"title":"Later","start":"2026-01-07T09:00","end":"2026-01-07T12:00","reminders":[60]})");
        desk.clock.now += 2 * 24 * Bell::Hour + 90 * Bell::Minute; // the 7th, 9:30, and nothing ran
        desk.open();
        QCoreApplication::processEvents(); // the desktop says that it shows it
        QCOMPARE(desk.teller.titles(), QStringList{u"Later"_s});
        desk.open();
        QCOMPARE(desk.teller.told.size(), 1);
    }

    void manyAtOnce()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        for (int i = 0; i < 12; ++i)
            desk.add(R"({"title":"T","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.clock.go(Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.open();
        desk.clock.go(Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 1);
    }

    void nobodyToShowThem()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        desk.teller.there = false;
        desk.add(R"({"title":"T","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.clock.go(Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 0);
        desk.teller.there = true;
        Q_EMIT desk.teller.back();
        QCoreApplication::processEvents();
        desk.clock.go(2 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.clock.go(Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 1);
    }

    void snoozes()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        const qint64 id = desk.add(R"({"title":"T","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.clock.go(52 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        Q_EMIT desk.teller.snooze(desk.teller.ids.last());
        QCoreApplication::processEvents();
        desk.open(); // and it knows that after a crash
        desk.clock.go(9 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.clock.go(2 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 2);
        desk.open();
        Q_EMIT desk.teller.snooze(desk.teller.ids.last()); // a button of before
        QCoreApplication::processEvents();
        desk.keeper->remove(id, desk.key("2026-01-05"), u"all"_s); // it isn't any more
        QCoreApplication::processEvents();
        desk.clock.go(2 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
    }

    void changesOfReminders()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        const qint64 id = desk.add(R"({"title":"T","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.clock.go(52 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        // moved to later: the old one goes away, and it comes again at its time
        desk.keeper->save({{u"id"_s, id}, {u"key"_s, desk.key("2026-01-05")}, {u"start"_s, u"2026-01-05T11:00"_s}, {u"end"_s, u"2026-01-05T12:00"_s}});
        QCoreApplication::processEvents();
        QCOMPARE(desk.teller.closed.size(), 1);
        desk.clock.go(3 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
        // made after the moment of its reminder: none
        desk.clock.set(u"2026-01-06T08:55"_s);
        desk.clock.sleep(0);
        desk.add(R"({"title":"Late","start":"2026-01-06T09:00","end":"2026-01-06T12:00","reminders":[10]})");
        desk.clock.go(Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
    }

    void clockAndZoneChange()
    {
        Desk desk;
        desk.clock.set(u"2026-01-05T08:00"_s);
        desk.open();
        desk.add(R"({"title":"T","start":"2026-01-05T09:00","end":"2026-01-05T12:00","reminders":[10]})");
        desk.add(R"({"title":"Day","start":"2026-01-06","end":"2026-01-06","allDay":true,"reminders":[-540]})"); // at 9 of that day
        desk.clock.go(52 * Bell::Minute);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.clock.now -= 2 * Bell::Hour; // set back: not again
        Q_EMIT desk.clock.woke();
        desk.clock.go(3 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 1);
        desk.clock.where = QTimeZone("Asia/Tokyo"); // a day of the calendar starts earlier there
        Q_EMIT desk.clock.woke();
        QCoreApplication::processEvents();
        desk.clock.go(24 * Bell::Hour);
        QCOMPARE(desk.teller.told.size(), 2);
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(desk.teller.told[1].first, desk.clock.where), QDateTime(QDate(2026, 1, 6), QTime(9, 0), desk.clock.where));
    }

    void quietWithoutEvents()
    {
        Desk desk;
        QCoreApplication::processEvents();
        int woken = 0;
        connect(&desk.clock, &Clock::woke, this, [&] { ++woken; });
        desk.clock.go(10 * 24 * Bell::Hour);
        QVERIFY2(woken <= 11, qPrintable(QString::number(woken)));
    }

    void tenThousand()
    {
        Desk desk;
        QByteArray file = "BEGIN:VCALENDAR\r\n";
        for (int i = 0; i < 10'000; ++i) {
            const QDate day = QDate(2022, 1, 1).addDays(i % 1800);
            file += "BEGIN:VEVENT\r\nUID:e" + QByteArray::number(i) + "\r\nSUMMARY:Event " + QByteArray::number(i) + "\r\nDTSTART:" + day.toString(u"yyyyMMdd"_s).toLatin1() + "T1" + QByteArray::number(i % 10) + "0000Z\r\nDURATION:PT1H\r\n" + (i % 20 ? "" : "RRULE:FREQ=WEEKLY\r\n")
                + "BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT10M\r\nEND:VALARM\r\nEND:VEVENT\r\n";
        }
        file += "END:VCALENDAR\r\n";
        QElapsedTimer time;
        time.start();
        bool done = false;
        desk.keeper->take(std::make_shared<Bundle::Events>(Bundle::split(file)), u"local"_s, false, [&](const QJsonObject &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 60'000);
        const qint64 importing = time.restart();
        desk.open();
        const qint64 opening = time.restart();
        const qsizetype month = desk.keeper->events(QDate(2025, 12, 1), QDate(2026, 1, 11)).value("events"_L1).toArray().size();
        const qint64 first = time.restart();
        desk.keeper->events(QDate(2026, 1, 1), QDate(2026, 2, 11));
        const qint64 next = time.restart();
        desk.keeper->search(u"event 77"_s);
        const qint64 searching = time.restart();
        desk.add(R"({"title":"One more","start":"2026-01-05T08:00","end":"2026-01-05T09:00"})");
        qInfo("10,000 events: imported in %lld ms, opened in %lld ms, a month (%lld times) in %lld ms, the next one in %lld ms, search %lld ms, a change %lld ms", importing, opening, qlonglong(month), first, next, searching, time.elapsed());
        QVERIFY(month > 200);
    }

    void manyNotices() // the oldest ones go away
    {
        Desk desk;
        desk.store->begin();
        for (int i = 0; i < 300; ++i)
            desk.store->notice(u"kept"_s, {{u"title"_s, QString(40, u'x') + QString::number(i)}}, i);
        QVERIFY(desk.store->commit());
        QCOMPARE(desk.store->notices().size(), 100);
        desk.open();
        QCOMPARE(desk.store->notices().size(), 100);
        QCOMPARE(desk.store->notices().first().at, 299);
    }

    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
};

QTEST_GUILESS_MAIN(TstStore)
#include "tst_store.moc"
