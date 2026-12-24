// SPDX-License-Identifier: GPL-3.0-or-later
// The tasks of Vitro Tasks, with its real service, on a bus and in a folder of their own.
// VITRO_TASKSD=path/to/vitro-tasksd tst_tasks; without it there is nothing to test with.
#include "tasks.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusReply>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = u"io.github.jvwaldrich0.VitroTasks"_s, Path = u"/Tasks"_s;
QString home, service; // where its data is, and the file that lets the bus start it

QString day(int ahead) { return QDate::currentDate().addDays(ahead).toString(Qt::ISODate); }
}

// One that has the name, and doesn't do what it should.
class Bad : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroTasks")
public:
    QString state = u"{\"tasks\":[{\"id\":\"a\",\"text\":\"Bread\",\"date\":\"\",\"project\":\"inbox\"}],\"projects\":[]}"_s;
    bool quiet = false;
    int asked = 0;
public Q_SLOTS:
    Q_SCRIPTABLE QString State()
    {
        ++asked;
        if (quiet)
            setDelayedReply(true); // for ever
        return state;
    }
    Q_SCRIPTABLE void Edit(const QString &, const QString &) {} // as if it had
    Q_SCRIPTABLE void SetDone(const QString &, bool) {}
    Q_SCRIPTABLE void Remove(const QString &) {}
    Q_SCRIPTABLE QString Create(const QString &) { return u"b"_s; }
};

class TstTasks : public QObject
{
    Q_OBJECT
    std::unique_ptr<Tasks> tasks;

    static QDBusConnection other() // another program, like the window of Vitro Tasks
    {
        static const QDBusConnection one = QDBusConnection::connectToBus(qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"), u"other"_s);
        return one;
    }
    static QString say(const QString &method, const QVariantList &arguments = {})
    {
        auto call = QDBusMessage::createMethodCall(Name, Path, Name, method);
        call.setArguments(arguments);
        return other().call(call).arguments().value(0).toString();
    }
    static QString put(const QJsonObject &fields) { return say(u"Create"_s, {QString::fromUtf8(QJsonDocument(fields).toJson())}); }
    static pid_t pid() { return pid_t(QDBusConnection::sessionBus().interface()->servicePid(Name).value()); }
    static bool runs() { return QDBusConnection::sessionBus().interface()->isServiceRegistered(Name); }
    static void end(int sign = SIGKILL)
    {
        if (runs())
            ::kill(pid(), sign);
        QTRY_VERIFY(!runs());
    }
    static void install(bool there)
    {
        QFile::remove(service);
        if (there) {
            QFile file(service);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("[D-BUS Service]\nName=" + Name.toLatin1() + "\nExec=" + qgetenv("VITRO_TASKSD") + "\n");
        }
        other().call(QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s, u"ReloadConfig"_s));
    }
    static QJsonObject kept(const QString &id) // on the disk
    {
        QFile file(home + u"/data/vitro-tasks/tasks.json"_s);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const auto all = QJsonDocument::fromJson(file.readAll())["tasks"_L1].toArray();
        for (const auto &one : all)
            if (one["id"_L1].toString() == id)
                return one.toObject();
        return {};
    }
    QVariantMap shown(const QString &title) const
    {
        for (const QVariantList &all : {tasks->dated(day(0)), tasks->undated()})
            for (const QVariant &one : all)
                if (one.toMap()[u"title"_s] == title)
                    return one.toMap();
        return {};
    }
    QString wait(const std::function<void(const Tasks::Then &)> &what) // the problem
    {
        QString out = u"no answer"_s;
        bool done = false;
        what([&](const QString &problem) { out = problem; done = true; });
        (void)QTest::qWaitFor([&] { return done; }, 20'000);
        return out;
    }

private Q_SLOTS:
    void init()
    {
        end();
        QDir(home + u"/data"_s).removeRecursively();
        QDir().mkpath(home + u"/data"_s);
        install(true);
        tasks = std::make_unique<Tasks>();
        tasks->start();
        QTRY_VERIFY(tasks->fine());
    }

    void installedOrNot()
    {
        end();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->state(), u"stopped"_s, Tasks::Grace + 3000); // it is said, and nothing old is shown
        Tasks later;
        later.refresh();
        QCOMPARE(later.state(), u"stopped"_s);
        QVERIFY(!runs()); // only looking doesn't start it
        install(false);
        Tasks without;
        without.refresh();
        QCOMPARE(without.state(), QString());
        QVERIFY(!without.fine() && without.dated(day(0)).isEmpty() && without.undated().isEmpty() && without.lists().isEmpty());
        install(true);
        later.start();
        QTRY_COMPARE(later.state(), u"fine"_s);
        QTRY_COMPARE(tasks->state(), u"fine"_s); // the other window too
    }

    void bothWays()
    {
        // from there to here, told and not asked for
        const QString list = say(u"AddList"_s, {u"Home"_s, u"red"_s}), id = put({{u"text"_s, u"Water the plants"_s}, {u"date"_s, day(1)}, {u"time"_s, u"18:30"_s}, {u"project"_s, list}});
        QTRY_VERIFY(!shown(u"Water the plants"_s).isEmpty());
        QVariantMap one = shown(u"Water the plants"_s);
        QCOMPARE(one[u"start"_s], day(1) + u"T18:30"_s);
        QCOMPARE(one[u"end"_s], day(1) + u"T19:00"_s);
        QCOMPARE(one[u"color"_s], u"#dc4c3e"_s);
        QCOMPARE(one[u"listName"_s], u"Home"_s);
        QCOMPARE(one[u"allDay"_s], false);
        // from here to there, and on its disk when it is said
        QCOMPARE(wait([&](auto then) { tasks->change(id, {{u"date"_s, day(3)}, {u"time"_s, u"23:45"_s}, {u"text"_s, u" Water  all plants "_s}}, then); }), QString());
        QCOMPARE(kept(id)["date"_L1], day(3));
        QCOMPARE(kept(id)["time"_L1], u"23:45"_s);
        QCOMPARE(kept(id)["project"_L1], list);
        one = shown(u"Water all plants"_s);
        QCOMPARE(one[u"end"_s], day(3) + u"T23:59"_s); // it stays on its day
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QCOMPARE(kept(id)["date"_L1], day(1));
        QCOMPARE(kept(id)["time"_L1], u"18:30"_s);
        QCOMPARE(kept(id)["text"_L1], u"Water the plants"_s);

        QCOMPARE(wait([&](auto then) { tasks->finish(id, true, then); }), QString());
        QCOMPARE(kept(id)["done"_L1], true);
        QCOMPARE(shown(u"Water the plants"_s)[u"done"_s], true); // it can be taken back today
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QCOMPARE(kept(id)["done"_L1], false);

        QCOMPARE(wait([&](auto then) { tasks->drop(id, then); }), QString());
        QVERIFY(shown(u"Water the plants"_s).isEmpty());
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QVERIFY(!shown(u"Water the plants"_s).isEmpty());
        QCOMPARE(kept(id)["gone"_L1].toBool(), false);

        QCOMPARE(wait([&](auto then) { tasks->make({{u"text"_s, u"Buy bread"_s}}, then); }), QString());
        QCOMPARE(tasks->undated().size(), 1);
        const QString bread = shown(u"Buy bread"_s)[u"task"_s].toString();
        QVERIFY(!kept(bread).isEmpty());
        QCOMPARE(wait([&](auto then) { tasks->change(bread, {{u"date"_s, day(2)}}, then); }), QString());
        QVERIFY(tasks->undated().isEmpty());
        QCOMPARE(shown(u"Buy bread"_s)[u"allDay"_s], true);
        QCOMPARE(wait([&](auto then) { tasks->change(bread, {{u"date"_s, QString()}, {u"time"_s, QString()}}, then); }), QString());
        QCOMPARE(tasks->undated().size(), 1);

        say(u"Remove"_s, {bread});
        QTRY_VERIFY(tasks->undated().isEmpty());
        tasks->setShown(false);
        QVERIFY(tasks->dated(day(0)).isEmpty() && !tasks->fine());
    }

    void undoKeepsWhatOthersDid()
    {
        const QString id = put({{u"text"_s, u"Letter"_s}, {u"date"_s, day(1)}});
        QTRY_VERIFY(!shown(u"Letter"_s).isEmpty());
        QCOMPARE(wait([&](auto then) { tasks->change(id, {{u"date"_s, day(4)}}, then); }), QString());
        say(u"Edit"_s, {id, u"{\"text\":\"Long letter\",\"priority\":4}"_s});
        QTRY_VERIFY(!shown(u"Long letter"_s).isEmpty());
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QCOMPARE(kept(id)["date"_L1], day(1));
        QCOMPARE(kept(id)["text"_L1], u"Long letter"_s);
        QCOMPARE(kept(id)["priority"_L1], 4);
    }

    void repeating()
    {
        const QString id = put({{u"text"_s, u"Vitamins"_s}, {u"date"_s, day(0)}, {u"time"_s, u"08:00"_s}, {u"repeat"_s, u"every 2 days"_s}});
        QTRY_VERIFY(!shown(u"Vitamins"_s).isEmpty());
        QCOMPARE(shown(u"Vitamins"_s)[u"repeats"_s], true);
        QCOMPARE(tasks->dated(day(0)).size(), 1); // the other days aren't known before they are there
        QCOMPARE(wait([&](auto then) {
            tasks->finish(id, true, then);
            tasks->finish(id, true, [](const QString &) { QFAIL("the second click counts"); });
        }), QString());
        QCOMPARE(kept(id)["date"_L1], day(2));
        QCOMPARE(kept(id)["done"_L1], false);
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QCOMPARE(kept(id)["date"_L1], day(0));
        QVERIFY(!kept(id)["repeat"_L1].toString().isEmpty());
        // without a day it doesn't repeat, and undo brings both back
        QCOMPARE(wait([&](auto then) { tasks->change(id, {{u"date"_s, QString()}, {u"time"_s, QString()}}, then); }), QString());
        QVERIFY(kept(id)["repeat"_L1].toString().isEmpty());
        QCOMPARE(wait([&](auto then) { tasks->back(then); }), QString());
        QCOMPARE(kept(id)["time"_L1], u"08:00"_s);
        QVERIFY(!kept(id)["repeat"_L1].toString().isEmpty());
    }

    void lateAndDone()
    {
        const QString late = put({{u"text"_s, u"Tax"_s}, {u"date"_s, day(-9)}, {u"time"_s, u"10:00"_s}}), sub = put({{u"text"_s, u"Paper"_s}, {u"parent"_s, late}});
        QTRY_VERIFY(!shown(u"Tax"_s).isEmpty());
        QVariantMap one = shown(u"Tax"_s);
        QCOMPARE(one[u"overdue"_s], true);
        QCOMPARE(one[u"start"_s], day(0)); // it waits today
        QCOMPARE(one[u"date"_s], day(-9));
        QCOMPARE(one[u"allDay"_s], true);
        QVERIFY(tasks->undated().isEmpty()); // a part of another isn't one by itself
        QCOMPARE(tasks->dated(day(-9)).first().toMap()[u"overdue"_s], false); // on its own day it wasn't late
        QCOMPARE(tasks->find(u"TÁX"_s, day(0)).size(), 1);
        QCOMPARE(tasks->find(u" "_s, day(0)).size(), 0);
        say(u"SetDone"_s, {late, true});
        QTRY_COMPARE(shown(u"Tax"_s)[u"done"_s], true);
        QVERIFY(tasks->dated(day(1)).isEmpty()); // tomorrow it is history
        QCOMPARE(tasks->find(u"tax"_s, day(0)).size(), 0);
        QVERIFY(!sub.isEmpty());
    }

    void killed()
    {
        const QString id = put({{u"text"_s, u"Shoes"_s}, {u"date"_s, day(1)}});
        QTRY_VERIFY(!shown(u"Shoes"_s).isEmpty());
        for (int i = 2; i < 8; ++i) { // what was said is there after the worst end, and the next change starts it again
            QCOMPARE(wait([&](auto then) { tasks->change(id, {{u"date"_s, day(i)}}, then); }), QString());
            end();
            QCOMPARE(kept(id)["date"_L1], day(i));
            QVERIFY(!shown(u"Shoes"_s).isEmpty()); // it comes back in a moment: nothing flickers
        }
        // in the middle of a change: it stands still, is asked, and ends without an answer
        tasks->start();
        QTRY_VERIFY(runs());
        QTRY_VERIFY(tasks->fine());
        QCOMPARE(wait([&](auto then) { tasks->change(id, {{u"date"_s, day(1)}}, then); }), QString());
        const pid_t it = pid();
        ::kill(it, SIGSTOP);
        const QString problem = wait([&](auto then) {
            tasks->change(id, {{u"date"_s, day(20)}}, then);
            QTimer::singleShot(300, this, [it] { ::kill(it, SIGKILL); });
        });
        QVERIFY(!problem.isEmpty() && problem != "no answer"_L1);
        tasks->start();
        QTRY_VERIFY(runs());
        QTest::qWait(300);
        QCOMPARE(shown(u"Shoes"_s)[u"date"_s].toString(), kept(id)["date"_L1].toString()); // what is shown is what it has
        QCOMPARE(kept(id)["date"_L1], day(1));
    }

    void theOtherSideWasFaster()
    {
        const QString id = put({{u"text"_s, u"Cake"_s}, {u"date"_s, day(1)}});
        QTRY_VERIFY(!shown(u"Cake"_s).isEmpty());
        say(u"Remove"_s, {id}); // the news isn't read yet
        QVERIFY(!shown(u"Cake"_s).isEmpty());
        QVERIFY(!wait([&](auto then) { tasks->change(id, {{u"date"_s, day(2)}}, then); }).isEmpty());
        QVERIFY(shown(u"Cake"_s).isEmpty());
        // and nothing is left to undo
        bool said = false;
        tasks->back([&](const QString &) { said = true; });
        QTest::qWait(100);
        QVERIFY(!said);
    }

    void itsDiskIsFull()
    {
        const QString id = put({{u"text"_s, u"Stamps"_s}, {u"date"_s, day(1)}});
        QTRY_VERIFY(!shown(u"Stamps"_s).isEmpty());
        const QString folder = home + u"/data/vitro-tasks"_s;
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
        const QString problem = wait([&](auto then) { tasks->change(id, {{u"date"_s, day(5)}}, then); });
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY2(!problem.isEmpty(), "it wasn't saved, and nobody was told");
        QCOMPARE(kept(id)["date"_L1], day(1));
    }

    void misbehaving()
    {
        end();
        install(false);
        QTRY_COMPARE_WITH_TIMEOUT(tasks->state(), QString(), Tasks::Grace + 3000);
        Bad bad;
        QVERIFY(other().registerObject(Path, &bad, QDBusConnection::ExportScriptableContents));
        QVERIFY(other().registerService(Name));
        QTRY_VERIFY(tasks->fine());
        QCOMPARE(tasks->undated().size(), 1);
        // it says yes and does nothing
        QVERIFY(!wait([&](auto then) { tasks->change(u"a"_s, {{u"text"_s, u"Milk"_s}}, then); }).isEmpty());
        QVERIFY(!wait([&](auto then) { tasks->finish(u"a"_s, true, then); }).isEmpty());
        QVERIFY(!wait([&](auto then) { tasks->drop(u"a"_s, then); }).isEmpty());
        QVERIFY(!wait([&](auto then) { tasks->make({{u"text"_s, u"Milk"_s}}, then); }).isEmpty());
        QCOMPARE(shown(u"Bread"_s)[u"title"_s], u"Bread"_s);
        for (const QString &garbage : {u""_s, u"[]"_s, u"{"_s, u"{\"tasks\":7}"_s, u"null"_s}) {
            bad.state = garbage;
            tasks->refresh();
            QTRY_COMPARE(tasks->state(), u"silent"_s);
        }
        bad.state = u"{\"tasks\":[1,null,{},{\"id\":5,\"date\":\"2026-02-31\"},{\"id\":\"c\",\"text\":\"x\",\"date\":\"2026-02-28\",\"time\":\"25:99\"},{\"id\":\"d\",\"text\":\"Good\",\"date\":\"2026-02-28\"}],\"projects\":\"no\"}"_s;
        tasks->refresh();
        QTRY_VERIFY(tasks->fine());
        QCOMPARE(tasks->dated(u"2026-02-28"_s).size(), 1);
        const int before = bad.asked;
        QTest::qWait(2500);
        QCOMPARE(bad.asked, before); // nobody asks without a reason
        bad.quiet = true;
        tasks->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->state(), u"silent"_s, 12'000);
        other().unregisterService(Name);
        other().unregisterObject(Path);
    }

    void thousands()
    {
        QJsonArray all;
        for (int i = 0; i < 5000; ++i)
            all << QJsonObject{{u"id"_s, QString::number(i)}, {u"text"_s, u"Task %1"_s.arg(i)}, {u"project"_s, u"inbox"_s}, {u"date"_s, i % 3 ? day(i % 400) : QString()}};
        end();
        QFile file(home + u"/data/vitro-tasks/tasks.json"_s);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{{u"tasks"_s, all}, {u"projects"_s, QJsonArray()}}).toJson());
        file.close();
        tasks->start();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->dated(day(0)).size() + tasks->undated().size(), 5000, 10'000);
        QElapsedTimer time;
        time.start();
        QCOMPARE(wait([&](auto then) { tasks->change(u"7"_s, {{u"date"_s, day(1)}}, then); }), QString());
        QVERIFY2(time.elapsed() < 2000 * qMax(1, qEnvironmentVariableIntValue("SLOWER")), qPrintable(QString::number(time.elapsed())));
        qInfo("one change among 5000: %lld ms", time.elapsed());
    }

    void cleanupTestCase() { end(); }
};

int main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsEmpty("VITRO_TASKSD")) {
        qInfo("VITRO_TASKSD isn't set: there is no service to test with");
        return 77;
    }
    // never the bus or the folders of the person: those have their real tasks
    QTemporaryDir own;
    home = own.path();
    QDir().mkpath(home + u"/services"_s);
    service = home + u"/services/tasks.service"_s;
    QFile config(home + u"/bus.conf"_s);
    if (!config.open(QIODevice::WriteOnly))
        return 1;
    config.write("<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd\"><busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth><servicedir>"
                 + home.toLocal8Bit() + "/services</servicedir><policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/><allow own=\"*\"/></policy></busconfig>");
    config.close();
    qputenv("HOME", home.toLocal8Bit());
    qputenv("XDG_DATA_HOME", home.toLocal8Bit() + "/data");
    qputenv("XDG_CONFIG_HOME", home.toLocal8Bit() + "/config");
    qputenv("VITRO_TASKS_SERVER", "http://127.0.0.1:1/");
    QProcess bus;
    bus.start(u"dbus-daemon"_s, {u"--config-file="_s + config.fileName(), u"--print-address"_s, u"--nofork"_s});
    if (!bus.waitForReadyRead(5000))
        return 1;
    qputenv("DBUS_SESSION_BUS_ADDRESS", bus.readLine().trimmed());
    int out;
    {
        QCoreApplication app(argc, argv);
        TstTasks test;
        out = QTest::qExec(&test, argc, argv);
    }
    bus.kill();
    bus.waitForFinished();
    return out;
}
#include "tst_tasks.moc"
