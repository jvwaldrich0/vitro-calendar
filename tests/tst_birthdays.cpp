// SPDX-License-Identifier: GPL-3.0-or-later
// The birthdays of Vitro Contacts in the calendar, with an imitation of its service on a bus of their own.
#include "mirror.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QProcess>
#include <QTemporaryFile>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = u"io.github.jvwaldrich0.VitroContacts"_s, Path = u"/Contacts"_s;
}

class Contacts : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroContacts")
public:
    QString says = uR"([{"id":7,"name":"Ana %1","date":"2026-12-27","age":35},{"id":8,"name":"Clara","date":"2027-02-03"},{"id":9,"name":"Nobody","date":"soon"}])"_s;
    QStringList asked;
    qlonglong opened = 0;
public Q_SLOTS:
    Q_SCRIPTABLE QString Birthdays(const QString &from, const QString &to) { asked << from + u' ' + to; return says; }
    Q_SCRIPTABLE void Show(qlonglong id) { opened = id; }
Q_SIGNALS:
    Q_SCRIPTABLE void Changed();
};

class TestBirthdays : public QObject
{
    Q_OBJECT
    static QStringList titles(const Mirror &m, const QString &day)
    {
        QStringList out;
        for (const auto on = m.on(day); const QVariant &one : on)
            out << m.at(one.toInt())[u"title"_s].toString();
        return out;
    }

private Q_SLOTS:
    void comesAndGoes()
    {
        const QString ana = u"Ana %1 turns 35"_s, day = u"2026-12-27"_s;
        Mirror m;
        m.load(u"2026-12-01"_s, u"2026-12-31"_s);
        QTest::qWait(300);
        QVERIFY(!m.birthdays()->there()); // without Vitro Contacts there is nothing of it
        QVERIFY(titles(m, day).isEmpty());

        auto other = QDBusConnection::connectToBus(qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"), u"other"_s);
        Contacts contacts;
        QVERIFY(other.registerObject(Path, &contacts, QDBusConnection::ExportScriptableContents));
        QVERIFY(other.registerService(Name));
        QTRY_COMPARE(titles(m, day), QStringList{ana}); // it is seen when it starts
        QVERIFY(m.birthdays()->there());
        QCOMPARE(titles(m, u"2027-02-03"_s), QStringList{u"Birthday of Clara"_s});
        const QVariantMap one = m.at(m.on(day).first().toInt());
        QVERIFY(one[u"readOnly"_s].toBool() && one[u"allDay"_s].toBool());
        m.birthdays()->open(one[u"person"_s].toDouble());
        QTRY_COMPARE(contacts.opened, 7);

        const auto asked = contacts.asked.size();
        m.load(u"2026-12-02"_s, u"2026-12-30"_s);
        QTest::qWait(200);
        QCOMPARE(contacts.asked.size(), asked); // it has those already

        m.birthdays()->setShown(false);
        QVERIFY(titles(m, day).isEmpty() && m.birthdays()->there());
        m.birthdays()->setShown(true);
        QCOMPARE(titles(m, day), QStringList{ana});

        contacts.says = u"[]"_s; // deleted there
        Q_EMIT contacts.Changed();
        QTRY_VERIFY(titles(m, day).isEmpty());
        contacts.says = u"garbage"_s;
        Q_EMIT contacts.Changed();
        QTRY_VERIFY(!m.birthdays()->there());
        QVERIFY(titles(m, day).isEmpty());
    }
};

int main(int argc, char *argv[])
{
    // never the bus of the person, and one that can't start any of the installed services: those have the real events and contacts
    QTemporaryFile config;
    if (!config.open())
        return 1;
    config.write("<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd\"><busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>"
                 "<policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/><allow own=\"*\"/></policy></busconfig>");
    config.close();
    QProcess bus;
    bus.start(u"dbus-daemon"_s, {u"--config-file="_s + config.fileName(), u"--print-address"_s, u"--nofork"_s});
    if (!bus.waitForReadyRead(5000))
        return 1;
    qputenv("DBUS_SESSION_BUS_ADDRESS", bus.readLine().trimmed());
    int out;
    {
        QCoreApplication app(argc, argv);
        TestBirthdays test;
        out = QTest::qExec(&test, argc, argv);
    }
    bus.kill();
    bus.waitForFinished();
    return out;
}
#include "tst_birthdays.moc"
