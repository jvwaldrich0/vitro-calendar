// SPDX-License-Identifier: GPL-3.0-or-later
// Repetitions, time zones and changes to a series. Nothing here asks what time it is, or where the computer is.
#include "edit.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QtTest>

using namespace Qt::StringLiterals;

namespace
{
const qint64 Now = 1'766'566'800; // of the stamps

Civil civil(const QByteArray &text) // 20261224T0930, 20261224
{
    const Civil day = Days::from(text.left(4).toInt(), text.mid(4, 2).toInt(), text.mid(6, 2).toInt()) * Day;
    return day + (text.size() > 8 ? text.mid(9, 2).toInt() * 3600 + text.mid(11, 2).toInt() * 60 + text.mid(13, 2).toInt() : 0);
}

QByteArray ics(const QByteArray &event, const QByteArray &more = {})
{
    return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:test\r\n" + more + "BEGIN:VEVENT\r\nUID:1\r\nDTSTAMP:20200101T000000Z\r\nSUMMARY:Run\r\n" + event + "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
}

QByteArray next(const QByteArray &event) // another VEVENT with the same UID, to put in between
{
    return "\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nUID:1\r\nDTSTAMP:20200101T000000Z\r\n" + event;
}

// What is on the wall of somebody in `local`: "20261224T0930-1030", "20261224-20261225" for whole days
QStringList shown(const QByteArray &text, const QByteArray &from, const QByteArray &to, const QByteArray &local = "America/Sao_Paulo", bool title = false)
{
    const Series series(text);
    const QTimeZone zone(local);
    QStringList out;
    const Zone here;
    series.each(Days::of(civil(from)), Days::of(civil(to)), zone, [&](const Occurrence &one) {
        QByteArray line;
        if (one.whole) {
            line = dayKey(one.first * Day) + (one.last != one.first ? '-' + dayKey(one.last * Day) : QByteArray());
        } else {
            const QByteArray start = stamp(here.civil(one.start, zone)), end = stamp(here.civil(one.end, zone));
            line = start.left(13) + '-' + (end.left(8) == start.left(8) ? end.mid(9, 4) : end.left(13));
        }
        out << QString::fromLatin1(line) + (title ? u' ' + series.events()[one.event].part->text("SUMMARY") : QString());
    });
    out.sort();
    return out;
}

QStringList list(const char *text)
{
    return QString::fromUtf8(text).split(u' ', Qt::SkipEmptyParts);
}

Wish wish(const QJsonObject &fields, const QByteArray &local = "America/Sao_Paulo")
{
    QString problem;
    const Wish out = Wish::read(fields, QTimeZone(local), &problem);
    if (!problem.isEmpty())
        qWarning() << problem;
    return out;
}

QJsonObject at(const char *start, const char *end, bool whole = false)
{
    return {{u"start"_s, QString::fromLatin1(start)}, {u"end"_s, QString::fromLatin1(end)}, {u"allDay"_s, whole}};
}
}

class TestDates : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void days()
    {
        for (int year : {1, 4, 100, 1600, 1899, 1900, 1970, 2000, 2024, 2100, 9999})
            for (int month = 1; month <= 12; ++month)
                for (int day : {1, 28, Days::inMonth(year, month)}) {
                    const Civil n = Days::from(year, month, day);
                    QCOMPARE(n, QDate(1970, 1, 1).daysTo(QDate(year, month, day)));
                    const auto back = Days::to(n);
                    QVERIFY(back.year == year && back.month == month && back.day == day);
                    QCOMPARE(Days::weekday(n), QDate(year, month, day).dayOfWeek() - 1);
                    QCOMPARE(Days::of(n * Day), n);
                    QCOMPARE(Days::of(n * Day + Day - 1), n);
                }
    }

    // 2100 rules of every kind, also those that nobody writes, against another program
    void rulesAgainstDateutil()
    {
        QFile file(QFINDTESTDATA("rules.txt"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        int wrong = 0, all = 0;
        while (!file.atEnd()) {
            const auto parts = file.readLine().trimmed().split('|');
            if (parts.size() < 5 || parts[0].startsWith('#'))
                continue;
            ++all;
            const Rule rule = Rule::read(parts[0]);
            const Civil start = civil(parts[1]);
            QVERIFY2(rule.good, parts[0]);
            const auto take = [&](Civil from) {
                QList<Civil> out;
                rule.each(start, false, from, Rule::Forever, [&](Civil time) { out << time; return out.size() < 60; });
                return out;
            };
            const QList<Civil> times = take(start);
            QByteArrayList text;
            for (Civil time : times)
                text << stamp(time);
            const QByteArray sum = QCryptographicHash::hash(text.join(','), QCryptographicHash::Sha1).toHex().left(10);
            if (text.size() != parts[2].toInt() || text.last() != parts[3] || sum != parts[4]) {
                if (++wrong <= 10)
                    qWarning() << parts[0] << parts[1] << "should end" << parts[2] << parts[3] << "gives" << text.size() << text.mid(0, 4) << text.last();
                continue;
            }
            // looking from the middle on gives the same ones
            const qsizetype middle = times.size() / 2;
            const QList<Civil> later = take(times[middle]);
            QCOMPARE(later.mid(0, times.size() - middle), times.mid(middle));
            // and what is written back is the same rule
            QList<Civil> again;
            Rule::read(rule.text()).each(start, false, start, Rule::Forever, [&](Civil time) { again << time; return again.size() < 60; });
            QCOMPARE(again, times);
        }
        QCOMPARE(wrong, 0);
        QVERIFY(all > 2000);
    }

    void examplesOfTheRfc_data()
    {
        QTest::addColumn<QByteArray>("rule");
        QTest::addColumn<QByteArray>("start");
        QTest::addColumn<QByteArray>("to");
        QTest::addColumn<QByteArray>("days");
        const auto row = [](const char *rule, const char *start, const char *to, const char *days) { QTest::newRow(QByteArray(rule + QByteArray(" ") + start)) << QByteArray(rule) << QByteArray(start) << QByteArray(to) << QByteArray(days); };
        row("FREQ=DAILY;COUNT=10", "19970902", "19980101", "0902 0903 0904 0905 0906 0907 0908 0909 0910 0911");
        row("FREQ=DAILY;INTERVAL=10;COUNT=5", "19970902", "19980101", "0902 0912 0922 1002 1012");
        row("FREQ=WEEKLY;INTERVAL=2;COUNT=8;WKST=SU;BYDAY=TU,TH", "19970902", "19980101", "0902 0904 0916 0918 0930 1002 1014 1016");
        row("FREQ=MONTHLY;COUNT=10;BYDAY=1FR", "19970905", "19980301", "0905 1003 1107 1205 0102 0206");
        row("FREQ=MONTHLY;INTERVAL=2;COUNT=10;BYDAY=1SU,-1SU", "19970907", "19980401", "0907 0928 1102 1130 0104 0125 0301 0329");
        row("FREQ=MONTHLY;COUNT=6;BYDAY=-2MO", "19970922", "19980301", "0922 1020 1117 1222 0119 0216");
        row("FREQ=MONTHLY;BYMONTHDAY=-3", "19970928", "19980228", "0928 1029 1128 1229 0129 0226");
        row("FREQ=MONTHLY;INTERVAL=18;COUNT=10;BYMONTHDAY=10,11,12,13,14,15", "19970910", "19990401", "0910 0911 0912 0913 0914 0915 0310 0311 0312 0313");
        row("FREQ=YEARLY;COUNT=10;BYMONTH=6,7", "19970610", "20000101", "0610 0710 0610 0710 0610 0710");
        row("FREQ=YEARLY;INTERVAL=3;COUNT=10;BYYEARDAY=1,100,200", "19970101", "20010101", "0101 0410 0719 0101 0409 0718");
        row("FREQ=YEARLY;BYDAY=20MO", "19970519", "20000101", "0519 0518 0517");
        row("FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", "19970512", "20000101", "0512 0511 0517");
        row("FREQ=YEARLY;BYMONTH=6,7,8;BYDAY=TH;COUNT=4", "19970605", "20000101", "0605 0612 0619 0626");
        row("FREQ=MONTHLY;BYDAY=FR;BYMONTHDAY=13", "19980213", "20001231", "0213 0313 1113 0813 1013");
        row("FREQ=YEARLY;INTERVAL=4;BYMONTH=11;BYDAY=TU;BYMONTHDAY=2,3,4,5,6,7,8", "19961105", "20050101", "1105 1107 1102");
        row("FREQ=MONTHLY;COUNT=3;BYDAY=TU,WE,TH;BYSETPOS=3", "19970904", "19980101", "0904 1007 1106");
        row("FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-2", "19970929", "19980201", "0929 1030 1127 1230 0129");
        row("FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=MO", "19970805", "19980101", "0805 0810 0819 0824");
        row("FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=SU", "19970805", "19980101", "0805 0817 0819 0831");
        row("FREQ=MONTHLY;BYMONTHDAY=15,30;COUNT=5", "20070115", "20080101", "0115 0130 0215 0315 0330");
        // a leap day, and months without a 31st
        row("FREQ=YEARLY", "20240229", "20330101", "0229 0229 0229");
        row("FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=-1", "20240229", "20290101", "0229 0228 0228 0228 0229");
        row("FREQ=YEARLY", "18960229", "19050101", "0229 0229"); // 1900 has none
        row("FREQ=MONTHLY", "20260131", "20260901", "0131 0331 0531 0731 0831");
        // the same week
        row("FREQ=WEEKLY", "00010103", "00010120", "0103 0110 0117");
        row("FREQ=YEARLY", "99970101", "99991231", "0101 0101 0101");
    }
    void examplesOfTheRfc()
    {
        QFETCH(QByteArray, rule);
        QFETCH(QByteArray, start);
        QFETCH(QByteArray, to);
        QFETCH(QByteArray, days);
        QByteArrayList got;
        QVERIFY(Rule::read(rule).each(civil(start), true, civil(start), civil(to), [&](Civil time) { got << dayKey(time).mid(4); return true; }));
        QCOMPARE(got.join(' '), days);
    }

    void rulesThatNeverEnd()
    {
        QElapsedTimer timer;
        timer.start();
        for (const char *text : {"FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=30", "FREQ=SECONDLY;BYMONTH=2;BYMONTHDAY=30", "FREQ=MINUTELY;BYYEARDAY=366;BYMONTH=1", "FREQ=YEARLY;BYWEEKNO=53;BYMONTH=6;COUNT=3", "FREQ=SECONDLY;COUNT=2000000000",
                                 "FREQ=SECONDLY;INTERVAL=2147483647", "FREQ=DAILY;COUNT=10000", "FREQ=SECONDLY;BYSECOND=1,2;BYSETPOS=5"}) {
            const Rule rule = Rule::read(text);
            QVERIFY2(rule.good, text);
            int n = 0;
            rule.each(civil("19700101"), false, civil("20260101"), Rule::Forever, [&](Civil) { return ++n < 1000; });
            rule.last(civil("19700101"), false);
        }
        QVERIFY2(timer.elapsed() < 1500, qPrintable(QString::number(timer.elapsed())));
        for (const char *text : {"", "FREQ=NEVER", "FREQ=DAILY;INTERVAL=0", "FREQ=DAILY;INTERVAL=-1", "FREQ=DAILY;INTERVAL=99999999999", "FREQ=DAILY;COUNT=0", "FREQ=MONTHLY;BYMONTHDAY=32", "FREQ=YEARLY;BYDAY=XX", "FREQ=YEARLY;BYDAY=", "INTERVAL=2",
                                 "RSCALE=HEBREW;FREQ=YEARLY", "FREQ=DAILY;SURPRISE=1"}) {
            const Rule rule = Rule::read(text);
            QVERIFY2(!rule.good, text);
            QList<Civil> got;
            rule.each(5, false, 0, Rule::Forever, [&](Civil time) { got << time; return true; });
            QCOMPARE(got, QList<Civil>{5}); // once, and not lost
        }
    }

    void summerTime()
    {
        // New York changes on 8 March and 1 November 2026: ten o'clock stays ten o'clock there, and moves in São Paulo
        const QByteArray daily = ics("DTSTART;TZID=America/New_York:20260307T100000\r\nDTEND;TZID=America/New_York:20260307T110000\r\nRRULE:FREQ=DAILY;COUNT=3");
        QCOMPARE(shown(daily, "20260301", "20260401", "America/New_York"), list("20260307T1000-1100 20260308T1000-1100 20260309T1000-1100"));
        QCOMPARE(shown(daily, "20260301", "20260401"), list("20260307T1200-1300 20260308T1100-1200 20260309T1100-1200"));
        // an hour that isn't there is one later that day, and one that is there twice is the first one
        const QByteArray night = ics("DTSTART;TZID=America/New_York:20260307T023000\r\nDURATION:PT30M\r\nRRULE:FREQ=DAILY;COUNT=3");
        QCOMPARE(shown(night, "20260301", "20260401", "America/New_York"), list("20260307T0230-0300 20260308T0330-0400 20260309T0230-0300"));
        const QByteArray twice = ics("DTSTART;TZID=America/New_York:20261101T013000\r\nDURATION:PT30M");
        QCOMPARE(shown(twice, "20261031", "20261102", "UTC"), list("20261101T0530-0600"));
        // with an end it lasts as long as it does, with days it is by the calendar
        QCOMPARE(shown(ics("DTSTART;TZID=America/New_York:20260307T220000\r\nDTEND;TZID=America/New_York:20260308T060000"), "20260301", "20260401", "America/New_York"), list("20260307T2200-20260308T0600"));
        QCOMPARE(shown(ics("DTSTART;TZID=America/New_York:20260307T100000\r\nDURATION:P1D"), "20260301", "20260401", "America/New_York"), list("20260307T1000-20260308T1000"));
        QCOMPARE(shown(ics("DTSTART;TZID=America/New_York:20260307T100000\r\nDURATION:PT24H"), "20260301", "20260401", "America/New_York"), list("20260307T1000-20260308T1100"));
        // UNTIL is a moment, and the last one is still in
        const QByteArray until = ics("DTSTART;TZID=America/New_York:20260301T100000\r\nRRULE:FREQ=WEEKLY;UNTIL=20260315T140000Z");
        QCOMPARE(shown(until, "20260301", "20260401", "America/New_York").size(), 3);
        QCOMPARE(shown(ics("DTSTART;TZID=America/New_York:20260301T100000\r\nRRULE:FREQ=WEEKLY;UNTIL=20260315T135959Z"), "20260301", "20260401", "America/New_York").size(), 2);
        QCOMPARE(shown(ics("DTSTART;TZID=America/New_York:20260301T100000\r\nRRULE:FREQ=WEEKLY;UNTIL=20260315"), "20260301", "20260401", "America/New_York").size(), 3);
        // Lord Howe moves by half an hour, and Apia had no 30 December 2011
        QCOMPARE(shown(ics("DTSTART;TZID=Australia/Lord_Howe:20260403T120000\r\nRRULE:FREQ=DAILY;COUNT=3\r\nDURATION:PT1H"), "20260401", "20260410", "UTC"), list("20260403T0100-0200 20260404T0100-0200 20260405T0130-0230"));
        QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20111229\r\nRRULE:FREQ=DAILY;COUNT=3"), "20111201", "20120110", "Pacific/Apia"), list("20111229 20111230 20111231"));
    }

    void wholeDaysAreTheSameEverywhere()
    {
        const QByteArray trip = ics("DTSTART;VALUE=DATE:20261230\r\nDTEND;VALUE=DATE:20270103\r\nRRULE:FREQ=YEARLY;COUNT=2");
        for (const char *zone : {"UTC", "Pacific/Kiritimati", "Pacific/Pago_Pago", "America/Sao_Paulo", "Asia/Kolkata"}) {
            QCOMPARE(shown(trip, "20261201", "20280201", zone), list("20261230-20270102 20271230-20280102"));
            QCOMPARE(shown(trip, "20270101", "20270101", zone), list("20261230-20270102")); // found from any of its days
            QCOMPARE(shown(trip, "20270102", "20270102", zone).size(), 1);
            QCOMPARE(shown(trip, "20270103", "20270103", zone).size(), 0);
            QCOMPARE(shown(trip, "20261229", "20261229", zone).size(), 0);
            // without an end, with one that is the start, and with one before it: a day
            QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20240229"), "20240201", "20240301", zone), list("20240229"));
            QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20240229\r\nDTEND;VALUE=DATE:20240229"), "20240201", "20240301", zone), list("20240229"));
            QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20240229\r\nDTEND;VALUE=DATE:20240220"), "20240201", "20240301", zone), list("20240229"));
            QCOMPARE(shown(ics("DTSTART:20240229"), "20240201", "20240301", zone), list("20240229")); // VALUE=DATE forgotten
        }
    }

    void severalDays()
    {
        const QByteArray party = ics("DTSTART;TZID=America/Sao_Paulo:20261231T220000\r\nDTEND;TZID=America/Sao_Paulo:20270101T040000");
        QCOMPARE(shown(party, "20261231", "20261231").size(), 1);
        QCOMPARE(shown(party, "20270101", "20270101").size(), 1);
        QCOMPARE(shown(party, "20270102", "20270102").size(), 0);
        const QByteArray midnight = ics("DTSTART;TZID=America/Sao_Paulo:20261231T220000\r\nDTEND;TZID=America/Sao_Paulo:20270101T000000");
        QCOMPARE(shown(midnight, "20270101", "20270101").size(), 0); // until midnight isn't the next day
        QCOMPARE(shown(ics("DTSTART:20261224T000000\r\nDURATION:PT0S"), "20261224", "20261224").size(), 1);
        // a long one that repeats, seen from its last day
        const QByteArray expedition = ics("DTSTART;TZID=America/Sao_Paulo:20260101T080000\r\nDURATION:P40D\r\nRRULE:FREQ=YEARLY");
        QCOMPARE(shown(expedition, "20300210", "20300210"), list("20300101T0800-20300210T0800"));
        QCOMPARE(shown(expedition, "20300211", "20300211").size(), 0);
        // a flight ends in another zone
        QCOMPARE(shown(ics("DTSTART;TZID=America/Sao_Paulo:20260710T230000\r\nDTEND;TZID=Europe/Lisbon:20260711T130000"), "20260701", "20260801"), list("20260710T2300-20260711T0900"));
    }

    void zoneNames()
    {
        const auto hour = [](const QByteArray &id, const QByteArray &zone = {}) { return shown(ics("DTSTART;TZID=" + id + ":20260710T120000\r\nDURATION:PT1H", zone), "20260701", "20260801", "UTC").value(0).mid(9, 4); };
        QCOMPARE(hour("Europe/Lisbon"), u"1100"_s);
        QCOMPARE(hour("E. South America Standard Time"), u"1500"_s); // Windows
        QCOMPARE(hour("/freeassociation.sourceforge.net/Europe/Lisbon"), u"1100"_s);
        QCOMPARE(hour("/citadel.org/20250101_1/America/Argentina/Ushuaia"), u"1500"_s);
        QCOMPARE(hour("\"America/New_York\""), u"1600"_s);
        const QByteArray own = "BEGIN:VTIMEZONE\r\nTZID:%1\r\nBEGIN:STANDARD\r\nDTSTART:16011104T020000\r\nRRULE:FREQ=YEARLY;BYDAY=1SU;BYMONTH=11\r\nTZOFFSETFROM:-0400\r\nTZOFFSETTO:-0500\r\nEND:STANDARD\r\n"
                               "BEGIN:DAYLIGHT\r\nDTSTART:16010311T020000\r\nRRULE:FREQ=YEARLY;BYDAY=2SU;BYMONTH=3\r\nTZOFFSETFROM:-0500\r\nTZOFFSETTO:-0400\r\nEND:DAYLIGHT\r\nEND:VTIMEZONE\r\n";
        const auto named = [&](const char *name) { return QByteArray(own).replace("%1", name); };
        QCOMPARE(hour("Customized Time Zone", named("Customized Time Zone")), u"1600"_s);
        QCOMPARE(hour("\"(UTC-05:00) Eastern; here\"", named("(UTC-05:00) Eastern; here")), u"1600"_s);
        QCOMPARE(hour("Europe/Lisbon", named("Europe/Lisbon")), u"1100"_s); // a name that everybody knows wins over an old or wrong copy
        // it gives the same as New York all year round, also in the hours of the changes
        const QByteArray zone = named("Mine");
        for (const char *day : {"20260307", "20260308", "20260309", "20260701", "20261031", "20261101", "20261102"})
            for (const char *time : {"T003000", "T013000", "T020000", "T023000", "T030000", "T120000"}) {
                const QByteArray at = QByteArray(day) + time;
                QCOMPARE(shown(ics("DTSTART;TZID=Mine:" + at, zone), "20260101", "20261231", "UTC"), shown(ics("DTSTART;TZID=America/New_York:" + at), "20260101", "20261231", "UTC"));
            }
        QCOMPARE(shown(ics("DTSTART;TZID=Mine:20260301T100000\r\nRRULE:FREQ=WEEKLY;COUNT=40", zone), "20260101", "20261231", "Asia/Tokyo"), shown(ics("DTSTART;TZID=America/New_York:20260301T100000\r\nRRULE:FREQ=WEEKLY;COUNT=40"), "20260101", "20261231", "Asia/Tokyo"));
        // a zone whose rules ended, as Outlook writes places that gave up summer time
        const QByteArray ended = "BEGIN:VTIMEZONE\r\nTZID:Old\r\nBEGIN:STANDARD\r\nDTSTART:20000101T000000\r\nTZOFFSETFROM:-0200\r\nTZOFFSETTO:-0300\r\nRRULE:FREQ=YEARLY;BYMONTH=2;BYDAY=3SU;UNTIL=20190217T020000Z\r\nEND:STANDARD\r\n"
                                 "BEGIN:DAYLIGHT\r\nDTSTART:20001001T000000\r\nTZOFFSETFROM:-0300\r\nTZOFFSETTO:-0200\r\nRRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU;UNTIL=20181104T030000Z\r\nEND:DAYLIGHT\r\nEND:VTIMEZONE\r\n";
        QCOMPARE(hour("Old", ended), u"1500"_s);
        QCOMPARE(shown(ics("DTSTART;TZID=Old:20181225T120000", ended), "20181201", "20190101", "UTC"), list("20181225T1400-1400"));
        // nobody knows it: the time here, and that is said
        QCOMPARE(hour("Mars/Olympus"), u"1200"_s);
        QVERIFY(Series(ics("DTSTART;TZID=Mars/Olympus:20260710T120000")).events()[0].start.lost);
        QVERIFY(!Series(ics("DTSTART;TZID=Europe/Lisbon:20260710T120000")).events()[0].start.lost);
    }

    void changedOnes()
    {
        const QByteArray weekly = "DTSTART;TZID=America/Sao_Paulo:20260706T100000\r\nDTEND;TZID=America/Sao_Paulo:20260706T110000\r\nRRULE:FREQ=WEEKLY;COUNT=5\r\nEXDATE;TZID=America/Sao_Paulo:20260713T100000";
        const QByteArray moved = ics(weekly + next("SUMMARY:Later\r\nRECURRENCE-ID;TZID=America/Sao_Paulo:20260720T100000\r\nDTSTART;TZID=America/Sao_Paulo:20260722T150000\r\nDTEND;TZID=America/Sao_Paulo:20260722T160000"));
        QCOMPARE(shown(moved, "20260701", "20260831", "America/Sao_Paulo", true), QStringList({u"20260706T1000-1100 Run"_s, u"20260722T1500-1600 Later"_s, u"20260727T1000-1100 Run"_s, u"20260803T1000-1100 Run"_s}));
        // the id in another form: in UTC, in another zone, only the day
        for (const char *id : {"RECURRENCE-ID:20260720T130000Z", "RECURRENCE-ID;TZID=America/New_York:20260720T090000", "RECURRENCE-ID;VALUE=DATE:20260720"})
            QCOMPARE(shown(ics(weekly + next(id + QByteArray("\r\nDTSTART:20260722T180000Z\r\nDTEND:20260722T190000Z"))), "20260701", "20260831").size(), 4);
        for (const char *id : {"EXDATE:20260720T130000Z", "EXDATE;VALUE=DATE:20260720", "EXDATE;TZID=America/New_York:20260720T090000,20260727T090000"})
            QCOMPARE(shown(ics(weekly + "\r\n" + id), "20260701", "20260831").size(), QByteArray(id).contains(',') ? 2 : 3);
        // moved into the time that is looked at, from far away, and out of it
        const QByteArray far = ics(weekly + next("RECURRENCE-ID;TZID=America/Sao_Paulo:20260720T100000\r\nDTSTART;TZID=America/Sao_Paulo:20270315T100000\r\nDURATION:PT1H"));
        QCOMPARE(shown(far, "20270301", "20270401"), list("20270315T1000-1100"));
        QCOMPARE(shown(far, "20260720", "20260720").size(), 0);
        // one that was cancelled is gone
        QCOMPARE(shown(ics(weekly + next("STATUS:CANCELLED\r\nRECURRENCE-ID;TZID=America/Sao_Paulo:20260720T100000\r\nDTSTART;TZID=America/Sao_Paulo:20260720T100000")), "20260701", "20260831").size(), 3);
        // only one of a series, as an invitation brings it
        QCOMPARE(shown(ics("RECURRENCE-ID:20260720T130000Z\r\nDTSTART:20260720T130000Z\r\nDTEND:20260720T140000Z"), "20260701", "20260831"), list("20260720T1000-1100"));
        // this one and all after it
        const QByteArray onwards = ics(weekly + next("SUMMARY:Evening\r\nRECURRENCE-ID;RANGE=THISANDFUTURE;TZID=America/Sao_Paulo:20260727T100000\r\nDTSTART;TZID=America/Sao_Paulo:20260728T190000\r\nDTEND;TZID=America/Sao_Paulo:20260728T193000"));
        QCOMPARE(shown(onwards, "20260701", "20260831", "America/Sao_Paulo", true), QStringList({u"20260706T1000-1100 Run"_s, u"20260720T1000-1100 Run"_s, u"20260728T1900-1930 Evening"_s, u"20260804T1900-1930 Evening"_s}));
        // whole days, with the id written as a time
        QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20260706\r\nRRULE:FREQ=DAILY;COUNT=3\r\nEXDATE:20260707T000000Z"), "20260701", "20260801"), list("20260706 20260708"));
    }

    void addedDates()
    {
        QCOMPARE(shown(ics("DTSTART:20260706T100000\r\nDURATION:PT1H\r\nRRULE:FREQ=WEEKLY;COUNT=2\r\nRDATE:20260713T100000,20260715T120000"), "20260701", "20260801"), list("20260706T1000-1100 20260713T1000-1100 20260715T1200-1300"));
        QCOMPARE(shown(ics("DTSTART:20260706T100000Z\r\nDURATION:PT1H\r\nRDATE;VALUE=PERIOD:20260715T120000Z/PT3H,20260716T120000Z/20260716T123000Z"), "20260701", "20260801", "UTC"), list("20260706T1000-1100 20260715T1200-1500 20260716T1200-1230"));
        QCOMPARE(shown(ics("DTSTART;VALUE=DATE:20260706\r\nRDATE;VALUE=DATE:20260710,20260706"), "20260701", "20260801"), list("20260706 20260710"));
        QCOMPARE(shown(ics("DTSTART:20260706T100000\r\nRRULE:FREQ=WEEKLY;COUNT=3\r\nRRULE:FREQ=DAILY;COUNT=2"), "20260701", "20260801").size(), 4);
    }

    // The same event, seen from everywhere, is at the same moment; and it is found in the span that is kept for searching
    void spans()
    {
        for (const char *event : {"DTSTART;TZID=Pacific/Kiritimati:20260101T000000\r\nDURATION:PT1H\r\nRRULE:FREQ=DAILY;COUNT=400", "DTSTART;VALUE=DATE:20260101\r\nRRULE:FREQ=MONTHLY;UNTIL=20270601", "DTSTART:20260101T235959\r\nDURATION:P3DT4H\r\nRDATE:20280505T000000",
                                  "DTSTART;TZID=Pacific/Pago_Pago:20260101T230000\r\nRRULE:FREQ=WEEKLY;UNTIL=20270101T100000Z"}) {
            const Series series(ics(event));
            const auto [first, last] = series.span();
            for (const char *zone : {"UTC", "Pacific/Kiritimati", "Pacific/Pago_Pago"})
                series.each(Days::of(civil("20250101")), Days::of(civil("20300101")), QTimeZone(zone), [&](const Occurrence &one) {
                    const Zone here;
                    QVERIFY(here.moment(one.first * Day, QTimeZone(zone)) >= first && here.moment((one.last + 1) * Day, QTimeZone(zone)) <= last + Day);
                });
            QVERIFY(last - first < 3 * 366 * Day);
        }
        QCOMPARE(Series(ics("DTSTART:20260101T000000Z\r\nRRULE:FREQ=DAILY")).span().second, Rule::Forever);
    }

    void reminders()
    {
        const auto when = [](const QByteArray &event, const QByteArray &key, const char *zone = "America/Sao_Paulo") {
            const Series series(ics(event));
            Occurrence one;
            QStringList out;
            if (series.find(key, QTimeZone(zone), &one))
                for (qint64 at : series.reminders(one, QTimeZone(zone)))
                    out << QString::fromLatin1(stamp(Zone().civil(at, QTimeZone(zone))).left(13));
            return out;
        };
        const auto alarm = [](const char *trigger, const char *more = "") { return QByteArray("\r\nBEGIN:VALARM\r\nACTION:DISPLAY\r\n") + trigger + more + "\r\nEND:VALARM"; };
        const QByteArray event = "DTSTART;TZID=America/Sao_Paulo:20260706T100000\r\nDTEND;TZID=America/Sao_Paulo:20260706T110000";
        const QByteArray key = "20260706T130000Z";
        QCOMPARE(when(event + alarm("TRIGGER:-PT15M") + alarm("TRIGGER;RELATED=END:PT5M") + alarm("TRIGGER;VALUE=DATE-TIME:20260705T120000Z"), key), list("20260705T0900 20260706T0945 20260706T1105"));
        QCOMPARE(when(event + alarm("TRIGGER:-PT15M", "\r\nREPEAT:2\r\nDURATION:PT5M"), key), list("20260706T0945 20260706T0950 20260706T0955"));
        QCOMPARE(when(event + alarm("TRIGGER:-PT15M", "\r\nACKNOWLEDGED:20260706T124500Z"), key), QStringList());
        QCOMPARE(when(event + "\r\nBEGIN:VALARM\r\nACTION:NONE\r\nTRIGGER;VALUE=DATE-TIME:19760401T005545Z\r\nEND:VALARM" + alarm("TRIGGER:rubbish"), key), QStringList());
        QCOMPARE(when("DTSTART;VALUE=DATE:20260706" + alarm("TRIGGER:-PT15H") + alarm("TRIGGER:PT9H"), "20260706", "Asia/Tokyo"), list("20260705T0900 20260706T0900"));
        QCOMPARE(when("DTSTART;TZID=America/New_York:20260308T100000" + alarm("TRIGGER:-P1D"), "20260308T140000Z", "America/New_York"), list("20260307T1000")); // a day before, on the clock
        const Series series(ics("DTSTART:20260706T100000Z\r\nRRULE:FREQ=DAILY;COUNT=3" + alarm("TRIGGER:-P7D")));
        QVERIFY(series.remindSpan().first <= civil("20260629T10") && series.remindSpan().second >= civil("20260708T10"));
        QCOMPARE(Series(ics("DTSTART:20260706T100000Z")).remindSpan().second, -1);
    }

    // What this program knows nothing about comes back letter by letter
    void nothingIsLost()
    {
        const QByteArray picture(5000, 'A');
        const QByteArray event = "DTSTART;TZID=America/New_York;X-ODD=\"a;b:c\":20260706T100000\r\nDTEND;TZID=America/New_York:20260706T110000\r\nX-APPLE-STRUCTURED-LOCATION;VALUE=URI;X-TITLE=\"Bar; do Zé\":geo:1,2\r\nCOLOR:tomato\r\nATTACH;ENCODING=BASE64;VALUE=BINARY:" + picture
            + "\r\nNEW-THING;P=1:äöü \\n \\; x\r\nATTENDEE;PARTSTAT=TENTATIVE;CN=\"Ana, B\":mailto:ana@example.org\r\nRRULE:FREQ=WEEKLY;X-WHY=1\r\nBEGIN:VALARM\r\nACTION:EMAIL\r\nTRIGGER:-PT1H\r\nX-A:1\r\nEND:VALARM\r\nBEGIN:X-BOX\r\nIN:side\r\nEND:X-BOX";
        const QByteArray zone = "X-WR-CALNAME:Mine\r\nBEGIN:VTIMEZONE\r\nTZID:America/New_York\r\nX-LIC-LOCATION:Somewhere\r\nEND:VTIMEZONE\r\nBEGIN:X-ODD\r\nX:1\r\nEND:X-ODD\r\n";
        const QByteArray before = ics(event, zone);
        const auto unfold = [](QByteArray text) { return text.replace("\r\n ", ""); };
        QCOMPARE(unfold(Part::read(before).first().bytes()), before);
        for (const QByteArray &line : Part::read(before).first().bytes().split('\n'))
            QVERIFY(line.size() <= 76);
        const QTimeZone local("America/Sao_Paulo");
        for (const auto scope : {Edit::One, Edit::Onwards, Edit::All}) {
            QJsonObject fields = at("2026-07-13T12:00", "2026-07-13T13:30");
            fields.insert(u"title"_s, u"New; name, \\o/\nand more"_s);
            fields.insert(u"reminders"_s, QJsonArray{10});
            const auto result = Edit::change(before, "20260713T140000Z", scope, wish(fields), local, Now);
            QCOMPARE(result.problem, QString());
            const QByteArray after = unfold(result.other.isEmpty() ? result.ics : result.other);
            for (const char *line : {"X-APPLE-STRUCTURED-LOCATION;VALUE=URI;X-TITLE=\"Bar; do Zé\":geo:1,2", "COLOR:tomato", "NEW-THING;P=1:äöü \\n \\; x", "ATTENDEE;PARTSTAT=TENTATIVE;CN=\"Ana, B\":mailto:ana@example.org", "ACTION:EMAIL", "X-A:1", "BEGIN:X-BOX\r\nIN:side", "X-WR-CALNAME:Mine",
                                     "X-LIC-LOCATION:Somewhere", "BEGIN:X-ODD", "SUMMARY:New\\; name\\, \\\\o/ and more", "X-WHY=1", "TRIGGER:-PT10M"})
                QVERIFY2(after.contains(line), line);
            QVERIFY(after.contains(picture));
        }
        // folded in the middle of a letter, with bare ends of lines, a mark at the start, and a line that nobody folded
        const auto odd = Part::read("\xEF\xBB\xBF" "BEGIN:VCALENDAR\nBEGIN:VEVENT\nSUMMARY:caf\xC3\n \xA9 da\n\tmanh\xC3\xA3\nDESCRIPTION:one\ntwo\nEND:VEVENT\nEND:VCALENDAR");
        QCOMPARE(odd.size(), 1);
        QCOMPARE(odd[0].parts[0].text("SUMMARY"), u"café damanhã"_s);
        QCOMPARE(odd[0].parts[0].text("DESCRIPTION"), u"one\ntwo"_s);
        QCOMPARE(Part::read("BEGIN:VCALENDAR\nX:caf\xE9\nEND:VCALENDAR")[0].text("X"), u"café"_s); // Latin 1
    }

    void broken()
    {
        for (const char *text : {"", "hello", "<html><body>Sign in</body></html>", "BEGIN:VCALENDAR", "BEGIN:VCALENDAR\nBEGIN:VEVENT\nEND:VCALENDAR", "END:VCALENDAR", "BEGIN:VCALENDAR\nEND:VCALENDAR\n:::", "\0\0\0"}) {
            QString problem;
            const auto parts = Part::read(text, &problem);
            QVERIFY2(parts.isEmpty() ? !problem.isEmpty() : Series(parts[0]).good() == false, text);
        }
        QVERIFY(Part::read(QByteArray("BEGIN:A\n").repeated(100'000)).isEmpty());
        for (const char *event : {"SUMMARY:no start", "DTSTART:20260230T100000", "DTSTART:tomorrow", "DTSTART:20261301", "DTSTART:20260101T250000", "DTSTART:", "DTSTART:-0010101"})
            QVERIFY2(!Series(ics(event)).good(), event);
        QCOMPARE(Series::duration("P999999999999999W"), qint64(1'000'000) * Day);
        bool ok = true;
        for (const char *text : {"", "P", "PT", "15M", "PT15", "P1H", "PTT1H", "P-1D"}) {
            Series::duration(text, nullptr, &ok);
            QVERIFY2(!ok || QByteArray(text) == "P" || QByteArray(text) == "PT", text);
        }
        QVERIFY(shown(ics("DTSTART:20260101T000000Z\r\nRRULE:FREQ=SECONDLY"), "20300101", "20300131").size() == Series::MostEach);
        QCOMPARE(shown(ics("DTSTART:20260101T100000\r\nRRULE:FREQ=SOMETIMES"), "20260101", "20270101").size(), 1);
    }

    // ---- Changes

    void createdOnes()
    {
        const QTimeZone local("America/Sao_Paulo");
        QString problem;
        QJsonObject fields = at("2026-12-24T19:30", "2026-12-25T02:00");
        fields.insert(u"title"_s, u"Ceia"_s);
        fields.insert(u"reminders"_s, QJsonArray{15, 1440, 0});
        const QByteArray one = Edit::create(wish(fields), local, Now, &problem);
        QCOMPARE(problem, QString());
        QCOMPARE(shown(one, "20261201", "20270101"), list("20261224T1930-20261225T0200"));
        QVERIFY(one.contains("TZID=America/Sao_Paulo") && one.contains("BEGIN:VTIMEZONE") && one.contains("TRIGGER:-PT15M") && one.contains("TRIGGER:-P1D") && one.contains("TRIGGER:PT0H"));
        QCOMPARE(Edit::reminders(Series(one).events()[0]), QList<int>({15, 1440, 0}));
        // whole days end with the last one
        const QByteArray days = Edit::create(wish(at("2026-12-24", "2026-12-26", true)), local, Now, &problem);
        QVERIFY(days.contains("DTSTART;VALUE=DATE:20261224") && days.contains("DTEND;VALUE=DATE:20261227") && !days.contains("VTIMEZONE"));
        QCOMPARE(shown(days, "20261201", "20270101"), list("20261224-20261226"));
        // in another place
        fields = at("2026-07-10T09:00", "2026-07-10T10:00");
        fields.insert(u"zone"_s, u"Asia/Tokyo"_s);
        QCOMPARE(shown(Edit::create(wish(fields), local, Now, &problem), "20260701", "20260801"), list("20260709T2100-2200"));
        // the zone that is written along says the same as its name
        for (const char *zone : {"America/New_York", "Europe/Lisbon", "Australia/Lord_Howe", "America/Sao_Paulo", "Asia/Kolkata"}) {
            QJsonObject there = at("2026-03-01T09:00", "2026-03-01T10:00");
            there.insert(u"zone"_s, QString::fromLatin1(zone));
            there.insert(u"repeat"_s, QJsonObject{{u"freq"_s, u"weekly"_s}});
            const QByteArray known = Edit::create(wish(there), local, Now, &problem);
            const QByteArray unknown = QByteArray(known).replace(zone, "Its own name");
            QVERIFY(!Series(unknown).events()[0].start.lost);
            QCOMPARE(shown(unknown, "20260101", "20291231", "UTC"), shown(known, "20260101", "20291231", "UTC"));
        }
        for (const QJsonObject &bad : {QJsonObject(), at("2026-02-30T10:00", "2026-03-01T10:00"), at("2026-02-20T10:00", "2026-02-20T09:00"), at("2026-02-20T25:00", "2026-02-21T09:00")}) {
            problem.clear();
            const Wish w = Wish::read(bad, local, &problem);
            QVERIFY(Edit::create(w, local, Now, &problem).isEmpty());
            QVERIFY(!problem.isEmpty());
        }
    }

    void repetitionsFromTheForm_data()
    {
        QTest::addColumn<QByteArray>("repeat");
        QTest::addColumn<QByteArray>("start");
        QTest::addColumn<QByteArray>("days");
        const auto row = [](const char *repeat, const char *start, const char *days) { QTest::newRow(repeat) << QByteArray(repeat) << QByteArray(start) << QByteArray(days); };
        row(R"({"freq":"daily","interval":2,"count":3})", "2026-12-30", "20261230 20270101 20270103");
        row(R"({"freq":"weekly","days":[0,2],"count":3})", "2026-12-23", "20261223 20261228 20261230");
        row(R"({"freq":"weekly","interval":2,"days":[1,3],"count":4})", "2026-12-24", "20261224 20270105 20270107 20270119"); // the start always is one
        row(R"({"freq":"monthly","by":"day","until":"2026-08-31"})", "2026-05-31", "20260531 20260731 20260831");
        row(R"({"freq":"monthly","by":"last","until":"2026-08-31"})", "2026-05-31", "20260531 20260630 20260731 20260831");
        row(R"({"freq":"monthly","by":"nth","count":3})", "2026-05-12", "20260512 20260609 20260714");
        row(R"({"freq":"monthly","by":"lastNth","count":3})", "2026-05-31", "20260531 20260628 20260726");
        row(R"({"freq":"yearly","count":2})", "2024-02-29", "20240229 20280229");
        row(R"({"freq":"yearly","by":"last","count":3})", "2024-02-29", "20240229 20250228 20260228");
        row(R"({"freq":"yearly","by":"nth","count":3})", "2026-05-10", "20260510 20270509 20280514");
        row(R"({"freq":"daily","until":"2026-05-10"})", "2026-05-10", "20260510");
    }
    void repetitionsFromTheForm()
    {
        QFETCH(QByteArray, repeat);
        QFETCH(QByteArray, start);
        QFETCH(QByteArray, days);
        const QTimeZone local("America/Sao_Paulo");
        const QJsonObject wanted = QJsonDocument::fromJson(repeat).object();
        for (const bool whole : {true, false}) {
            QString problem;
            QJsonObject fields = whole ? at(start, start, true) : at(QByteArray(start + "T22:30"), QByteArray(start + "T23:15"));
            fields.insert(u"repeat"_s, wanted);
            const QByteArray event = Edit::create(wish(fields), local, Now, &problem);
            QCOMPARE(problem, QString());
            QStringList got = shown(event, "20240101", "20301231");
            for (QString &one : got)
                one = one.left(8);
            QCOMPARE(got.join(u' '), QString::fromLatin1(days));
            // and the form shows the same again
            const QJsonObject again = Edit::rule(Series(event).events()[0], local);
            for (const auto &key : {"freq"_L1, "by"_L1, "count"_L1, "until"_L1})
                if (wanted.contains(key))
                    QCOMPARE(again.value(key), wanted.value(key));
            QVERIFY(!again.contains(u"other"_s));
        }
    }

    void oneOfASeries()
    {
        const QTimeZone local("America/Sao_Paulo");
        const QByteArray weekly = ics("DTSTART;TZID=America/Sao_Paulo:20260706T100000\r\nDTEND;TZID=America/Sao_Paulo:20260706T110000\r\nRRULE:FREQ=WEEKLY;COUNT=4\r\nLOCATION:Park");
        const QByteArray key = "20260713T130000Z";
        auto result = Edit::change(weekly, key, Edit::One, wish(at("2026-07-14T18:00", "2026-07-14T18:30")), local, Now);
        QCOMPARE(result.problem, QString());
        QVERIFY(result.other.isEmpty());
        QCOMPARE(shown(result.ics, "20260701", "20260901"), list("20260706T1000-1100 20260714T1800-1830 20260720T1000-1100 20260727T1000-1100"));
        QCOMPARE(result.key, key);
        // again, by the same key: it is changed and not doubled, and the rest of it stays
        result = Edit::change(result.ics, key, Edit::One, wish({{u"title"_s, u"Swim"_s}}), local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901", "America/Sao_Paulo", true).at(1), u"20260714T1800-1830 Swim"_s);
        QCOMPARE(result.ics.count("BEGIN:VEVENT"), 2);
        QCOMPARE(result.ics.count("LOCATION:Park"), 2);
        QVERIFY(!Edit::change(weekly, key, Edit::One, wish({{u"repeat"_s, QJsonObject{{u"freq"_s, u"daily"_s}}}}), local, Now).problem.isEmpty());
        QVERIFY(!Edit::change(weekly, "20260714T130000Z", Edit::One, wish({{u"title"_s, u"x"_s}}), local, Now).problem.isEmpty()); // there is none
        // to a whole day, and to another zone
        QCOMPARE(shown(Edit::change(weekly, key, Edit::One, wish(at("2026-07-15", "2026-07-16", true)), local, Now).ics, "20260701", "20260901"), list("20260706T1000-1100 20260715-20260716 20260720T1000-1100 20260727T1000-1100"));
        QJsonObject tokyo = at("2026-07-15T09:00", "2026-07-15T10:00");
        tokyo.insert(u"zone"_s, u"Asia/Tokyo"_s);
        QCOMPARE(shown(Edit::change(weekly, key, Edit::One, wish(tokyo), local, Now).ics, "20260714", "20260715"), list("20260714T2100-2200"));
        // taken out
        result = Edit::remove(weekly, key, Edit::One, local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901").size(), 3);
        QVERIFY(!shown(result.ics, "20260701", "20260901").contains(u"20260713T1000-1100"_s));
        const auto moved = Edit::change(weekly, key, Edit::One, wish(at("2026-07-14T18:00", "2026-07-14T18:30")), local, Now);
        QCOMPARE(shown(Edit::remove(moved.ics, key, Edit::One, local, Now).ics, "20260701", "20260901").size(), 3); // also when it was changed
        // the last ones: nothing is left
        QByteArray left = weekly;
        for (const char *each : {"20260706T130000Z", "20260713T130000Z", "20260720T130000Z"})
            left = Edit::remove(left, each, Edit::One, local, Now).ics;
        QCOMPARE(shown(left, "20260701", "20260901").size(), 1);
        result = Edit::remove(left, "20260727T130000Z", Edit::One, local, Now);
        QVERIFY(result.problem.isEmpty() && result.ics.isEmpty());
    }

    void thisAndTheNext()
    {
        const QTimeZone local("America/Sao_Paulo");
        const QByteArray event = "DTSTART;TZID=America/New_York:20261020T100000\r\nDTEND;TZID=America/New_York:20261020T110000\r\nEXDATE;TZID=America/New_York:20261027T100000,20261117T100000\r\nRRULE:FREQ=WEEKLY";
        const QByteArray changed = next("SUMMARY:Early\r\nRECURRENCE-ID;TZID=America/New_York:20261124T100000\r\nDTSTART;TZID=America/New_York:20261124T070000\r\nDTEND;TZID=America/New_York:20261124T080000");
        for (const QByteArray &end : {QByteArray(";COUNT=8"), QByteArray(";UNTIL=20261208T150000Z"), QByteArray()}) {
            const QByteArray series = ics(event + end + changed);
            const QStringList before = shown(series, "20261001", "20270201", "UTC", true);
            // only the name: the same times, on both sides of the cut and of the change of the clock
            auto result = Edit::change(series, "20261110T150000Z", Edit::Onwards, wish({{u"title"_s, u"Walk"_s}}), local, Now);
            QCOMPARE(result.problem, QString());
            QVERIFY(!result.other.isEmpty());
            QVERIFY(Series(result.ics).uid() != Series(result.other).uid());
            const QStringList a = shown(result.ics, "20261001", "20270201", "UTC", true), b = shown(result.other, "20261001", "20270201", "UTC", true);
            QCOMPARE(a, before.filter(QRegularExpression(u"^202610|^2026110"_s)));
            QStringList rest = before.filter(QRegularExpression(u"^2026111|^202611[23]|^202612|^2027"_s));
            rest.replaceInStrings(u"Run"_s, u"Walk"_s);
            QCOMPARE(b, rest);
            QVERIFY(b.contains(u"20261124T1200-1300 Early"_s));
            // to another day and time
            result = Edit::change(series, "20261110T150000Z", Edit::Onwards, wish(at("2026-11-11T15:00", "2026-11-11T16:30")), local, Now);
            QCOMPARE(result.problem, QString());
            QCOMPARE(shown(result.ics, "20261001", "20270201", "UTC").size(), 2);
            const QStringList moved = shown(result.other, "20261101", "20261231", "UTC");
            QCOMPARE(moved.first(), u"20261111T1800-1930"_s);
            QVERIFY(!moved.contains(u"20261118T1800-1930"_s)); // the one that was taken out stays out
            QVERIFY(moved.contains(u"20261124T1200-1300"_s)); // and the one that was moved by hand stays where it is
            QCOMPARE(moved.size(), before.filter(QRegularExpression(u"^2026111|^202611[23]|^202612"_s)).size());
            // taken out from there on
            result = Edit::remove(series, "20261110T150000Z", Edit::Onwards, local, Now);
            QCOMPARE(shown(result.ics, "20261001", "20270201", "UTC", true), a);
            // from the first one on is all of it
            result = Edit::change(series, "20261020T140000Z", Edit::Onwards, wish({{u"title"_s, u"Walk"_s}}), local, Now);
            QVERIFY(result.other.isEmpty() && result.problem.isEmpty());
            QVERIFY(Edit::remove(series, "20261020T140000Z", Edit::Onwards, local, Now).ics.isEmpty());
        }
        // whole days
        const QByteArray days = ics("DTSTART;VALUE=DATE:20260130\r\nDTEND;VALUE=DATE:20260201\r\nRRULE:FREQ=MONTHLY;COUNT=5");
        const auto result = Edit::change(days, "20260430", Edit::Onwards, wish(at("2026-05-01", "2026-05-01", true)), local, Now);
        QCOMPARE(shown(result.ics, "20260101", "20261231"), list("20260130-20260131 20260330-20260331"));
        QCOMPARE(shown(result.other, "20260101", "20261231"), list("20260501 20260601 20260701"));
    }

    void allOfThem()
    {
        const QTimeZone local("America/Sao_Paulo");
        const QByteArray series = ics("DTSTART;TZID=America/Sao_Paulo:20260706T100000\r\nDTEND;TZID=America/Sao_Paulo:20260706T110000\r\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE;UNTIL=20260722T130000Z\r\nEXDATE;TZID=America/Sao_Paulo:20260708T100000"
                                      + next("SUMMARY:Late\r\nRECURRENCE-ID;TZID=America/Sao_Paulo:20260713T100000\r\nDTSTART;TZID=America/Sao_Paulo:20260713T200000\r\nDTEND;TZID=America/Sao_Paulo:20260713T210000")
                                      + next("SUMMARY:Other name\r\nRECURRENCE-ID;TZID=America/Sao_Paulo:20260715T100000\r\nDTSTART;TZID=America/Sao_Paulo:20260715T100000\r\nDTEND;TZID=America/Sao_Paulo:20260715T110000"));
        QCOMPARE(shown(series, "20260701", "20260901", "America/Sao_Paulo", true), QStringList({u"20260706T1000-1100 Run"_s, u"20260713T2000-2100 Late"_s, u"20260715T1000-1100 Other name"_s, u"20260720T1000-1100 Run"_s, u"20260722T1000-1100 Run"_s}));
        // one hour later and longer, from the 20th: what was moved by hand stays
        auto result = Edit::change(series, "20260720T130000Z", Edit::All, wish(at("2026-07-20T11:00", "2026-07-20T12:30")), local, Now);
        QCOMPARE(result.problem, QString());
        QCOMPARE(shown(result.ics, "20260701", "20260901", "America/Sao_Paulo", true), QStringList({u"20260706T1100-1230 Run"_s, u"20260713T2000-2100 Late"_s, u"20260715T1100-1230 Other name"_s, u"20260720T1100-1230 Run"_s, u"20260722T1100-1230 Run"_s}));
        // to the day after: the days of the week go along
        result = Edit::change(series, "20260720T130000Z", Edit::All, wish(at("2026-07-21T10:00", "2026-07-21T11:00")), local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901", "America/Sao_Paulo", true), QStringList({u"20260707T1000-1100 Run"_s, u"20260713T2000-2100 Late"_s, u"20260716T1000-1100 Other name"_s, u"20260721T1000-1100 Run"_s, u"20260723T1000-1100 Run"_s}));
        // another zone, the same moment
        QJsonObject tokyo = at("2026-07-20T22:00", "2026-07-20T23:00");
        tokyo.insert(u"zone"_s, u"Asia/Tokyo"_s);
        result = Edit::change(series, "20260720T130000Z", Edit::All, wish(tokyo), local, Now);
        QCOMPARE(result.problem, QString());
        QCOMPARE(shown(result.ics, "20260701", "20260901"), shown(series, "20260701", "20260901"));
        // whole days, and back
        result = Edit::change(series, "20260720T130000Z", Edit::All, wish(at("2026-07-20", "2026-07-20", true)), local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901"), list("20260706 20260713T2000-2100 20260715 20260720 20260722"));
        result = Edit::change(result.ics, "20260720", Edit::All, wish(at("2026-07-20T10:00", "2026-07-20T11:00")), local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901"), shown(series, "20260701", "20260901"));
        // the name goes to those that had the usual one
        result = Edit::change(series, "20260720T130000Z", Edit::All, wish({{u"title"_s, u"Swim"_s}}), local, Now);
        QCOMPARE(shown(result.ics, "20260701", "20260901", "America/Sao_Paulo", true).filter(u"Swim"_s).size(), 3);
        // from one that was moved by hand
        result = Edit::change(series, "20260713T130000Z", Edit::All, wish(at("2026-07-13T21:00", "2026-07-13T22:00")), local, Now);
        QCOMPARE(result.problem, QString());
        // another repetition, in which the changed ones have no place: it asks first
        const Wish daily = wish({{u"repeat"_s, QJsonObject{{u"freq"_s, u"weekly"_s}, {u"days"_s, QJsonArray{0}}, {u"count"_s, 4}}}});
        result = Edit::change(series, "20260720T130000Z", Edit::All, daily, local, Now);
        QCOMPARE(result.lost, 1);
        QVERIFY(result.ics.isEmpty());
        result = Edit::change(series, "20260720T130000Z", Edit::All, daily, local, Now, true);
        QCOMPARE(shown(result.ics, "20260701", "20260901"), list("20260706T1000-1100 20260713T2000-2100 20260720T1000-1100 20260727T1000-1100"));
        // no repetition any more
        result = Edit::change(series, "20260706T130000Z", Edit::All, wish({{u"repeat"_s, QJsonObject()}}), local, Now);
        QCOMPARE(result.lost, 2);
        result = Edit::change(series, "20260706T130000Z", Edit::All, wish({{u"repeat"_s, QJsonObject()}}), local, Now, true);
        QCOMPARE(shown(result.ics, "20260701", "20260901"), list("20260706T1000-1100"));
        QVERIFY(Edit::remove(series, "20260713T130000Z", Edit::All, local, Now).ics.isEmpty());
    }

    void movedRepetitions()
    {
        const QTimeZone local("America/Sao_Paulo");
        const auto move = [&](const char *rule, const char *start, const char *key, const char *to) {
            const auto result = Edit::change(ics("DTSTART;VALUE=DATE:" + QByteArray(start) + "\r\nRRULE:" + rule), key, Edit::All, wish(at(to, to, true)), local, Now);
            return result.problem.isEmpty() ? shown(result.ics, "20260101", "20261231").join(u' ') : u"no"_s;
        };
        QCOMPARE(move("FREQ=MONTHLY;BYDAY=2TU;COUNT=3", "20260113", "20260210", "2026-02-11"), u"20260114 20260211 20260311"_s);
        QCOMPARE(move("FREQ=MONTHLY;BYMONTHDAY=10;COUNT=3", "20260110", "20260210", "2026-02-12"), u"20260112 20260212 20260312"_s);
        QCOMPARE(move("FREQ=MONTHLY;COUNT=3", "20260110", "20260210", "2026-02-12"), u"20260112 20260212 20260312"_s);
        QCOMPARE(move("FREQ=YEARLY;BYMONTH=3;BYMONTHDAY=10", "20250310", "20260310", "2026-04-02"), u"20260402"_s);
        QCOMPARE(move("FREQ=DAILY;INTERVAL=100", "20260110", "20260110", "2026-01-12"), u"20260112 20260422 20260731 20261108"_s);
        QCOMPARE(move("FREQ=MONTHLY;BYMONTHDAY=10,20", "20260110", "20260110", "2026-01-12"), u"no"_s); // nobody can say what is meant
        QCOMPARE(move("FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", "20260511", "20260511", "2026-05-12"), u"no"_s);
    }

    // Whatever is changed in whatever series: the one that was meant is where it was put, and the others are as many as before
    void manyChanges()
    {
        const QTimeZone local("America/Sao_Paulo");
        QRandomGenerator random(7);
        const auto pick = [&](const QByteArrayList &all) { return all[random.bounded(int(all.size()))]; };
        int moved = 0, refused = 0;
        for (int i = 0; i < 1500; ++i) {
            const QByteArray zone = pick({"America/New_York", "America/Sao_Paulo", "Europe/Lisbon", "Asia/Kolkata"});
            const QByteArray rule = pick({"FREQ=DAILY;COUNT=9", "FREQ=WEEKLY;COUNT=9", "FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,TH;COUNT=8", "FREQ=MONTHLY;COUNT=5", "FREQ=MONTHLY;BYDAY=-1FR;COUNT=5", "FREQ=DAILY;INTERVAL=3;UNTIL=20261231T000000Z", "FREQ=YEARLY;COUNT=3"});
            const QByteArray start = QByteArray("2026") + pick({"0227", "0305", "1023", "1030", "0601"}) + pick({"T001500", "T093000", "T231500"});
            const QByteArray series = ics("DTSTART;TZID=" + zone + ':' + start + "\r\nDURATION:PT45M\r\nRRULE:" + rule);
            QList<Occurrence> all;
            Series(series).each(Days::of(civil("20260101")), Days::of(civil("20291231")), local, [&](const Occurrence &one) { all << one; });
            const Occurrence chosen = all[random.bounded(int(all.size()))];
            const qint64 by = QList<int>{0, 3600, -5400, 86400, -86400, 7 * 86400}[random.bounded(6)];
            const Civil from = Zone().civil(chosen.start, local) + by, to = from + 1800;
            const auto text = [](Civil time) { const QByteArray s = stamp(time); return QByteArray(s.left(4) + '-' + s.mid(4, 2) + '-' + s.mid(6, 2) + 'T' + s.mid(9, 2) + ':' + s.mid(11, 2)); };
            const auto scope = Edit::Scope(random.bounded(3));
            const auto result = Edit::change(series, chosen.key, scope, wish(at(text(from), text(to))), local, Now);
            if (!result.problem.isEmpty()) {
                ++refused;
                continue;
            }
            ++moved;
            QList<Occurrence> after;
            for (const QByteArray &part : {result.ics, result.other})
                if (!part.isEmpty())
                    Series(part).each(Days::of(civil("20260101")), Days::of(civil("20291231")), local, [&](const Occurrence &one) { after << one; });
            const QByteArray what = zone + ' ' + start + ' ' + rule + ' ' + chosen.key + " by " + QByteArray::number(by) + " scope " + QByteArray::number(scope);
            const qint64 wanted = Zone().moment(from, local);
            QVERIFY2(std::count_if(after.begin(), after.end(), [&](const Occurrence &one) { return one.start == wanted; }) >= 1, what);
            QSet<qint64> untouched;
            for (const Occurrence &one : std::as_const(after))
                untouched << one.start;
            if (scope == Edit::One || (scope == Edit::Onwards && !result.other.isEmpty()))
                for (const Occurrence &one : std::as_const(all))
                    if (scope == Edit::One ? one.key != chosen.key : one.start < chosen.start)
                        QVERIFY2(untouched.contains(one.start), what);
            if (rule.contains("COUNT") && !rule.contains("MONTHLY") && !rule.contains("YEARLY") && !(by % (7 * 86400) && rule.contains("INTERVAL=2")))
                QVERIFY2(after.size() == all.size(), what + ' ' + QByteArray::number(all.size()) + "->" + QByteArray::number(after.size()));
        }
        QVERIFY2(moved > 1300, qPrintable(u"%1 moved, %2 refused"_s.arg(moved).arg(refused)));
    }
};

QTEST_GUILESS_MAIN(TestDates)
#include "tst_dates.moc"
