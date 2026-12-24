// SPDX-License-Identifier: GPL-3.0-or-later
#include "board.h"
#include "mirror.h"

#include <QRandomGenerator>
#include <QTest>

using namespace Qt::StringLiterals;
using Board::Event;

// Where events are drawn, and days and hours as they are typed and written.
class TestBoard : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void rows()
    {
        // days 10 to 16
        const QList<Event> all{{9, 11, 0, 1440, true}, {10, 10, 540, 600}, {11, 13, 0, 1440, true}, {12, 13, 1320, 400}, {13, 15, 1320, 60}, {17, 17, 0, 1440, true}, {2, 9, 0, 1440, true}, {16, 30, 0, 1440, true}};
        const auto bars = Board::bars(all, 10, 7, true);
        const auto of = [&](int event) { for (const auto &one : bars) if (one.event == event) return one; return Board::Bar{-1, 0, 0, 0, false, false}; };
        QCOMPARE(bars.size(), 6);
        QCOMPARE(of(5).event, -1);
        QCOMPARE(of(6).event, -1);
        QCOMPARE(of(0).day, 0); QCOMPARE(of(0).days, 2); QCOMPARE(of(0).lane, 0); QVERIFY(!of(0).begins); QVERIFY(of(0).ends);
        QCOMPARE(of(1).lane, 1); QCOMPARE(of(1).days, 1);
        QCOMPARE(of(2).day, 1); QCOMPARE(of(2).days, 3); QCOMPARE(of(2).lane, 1);
        QCOMPARE(of(3).day, 2); QCOMPARE(of(3).days, 1); QVERIFY(of(3).ends); // of a night: on the day that it starts
        QCOMPARE(of(4).day, 3); QCOMPARE(of(4).days, 3); // more than a day
        QCOMPARE(of(7).days, 1); QVERIFY(!of(7).ends);
        const auto wide = Board::bars(all, 10, 7, false);
        QCOMPARE(wide.size(), 4); // those with an hour are in the grid
    }
    void columns()
    {
        const QList<Event> all{{5, 5, 540, 660}, {5, 5, 600, 720}, {5, 5, 660, 700}, {5, 5, 800, 860}, {4, 5, 1380, 60}, {5, 6, 1380, 0}, {5, 5, 900, 900}, {5, 5, 1435, 1440}, {5, 5, 0, 1440, true}};
        const auto boxes = Board::boxes(all, 5);
        const auto of = [&](int event) { for (const auto &one : boxes) if (one.event == event) return one; return Board::Box{-1, 0, 0, 0, 0, 0}; };
        QCOMPARE(boxes.size(), 8);
        QCOMPARE(of(0).columns, 2); QCOMPARE(of(1).column, 1); QCOMPARE(of(2).column, 0); // where the first one ended
        QCOMPARE(of(3).columns, 1);
        QCOMPARE(of(4).from, 0); QCOMPARE(of(4).to, 60);
        QCOMPARE(of(5).from, 1380); QCOMPARE(of(5).to, 1440);
        QCOMPARE(of(6).to - of(6).from, Board::Shortest); // without a length
        QCOMPARE(of(7).to, 1440); QVERIFY(of(7).from <= 1440 - Board::Shortest);
        QVERIFY(Board::boxes(all, 6).isEmpty()); // until midnight isn't the next day
    }
    void neverOver_data()
    {
        QTest::addColumn<int>("seed");
        for (int i = 0; i < 40; ++i)
            QTest::addRow("%d", i) << i;
    }
    void neverOver() // nothing hides anything, and nothing is missing
    {
        QFETCH(int, seed);
        QRandomGenerator dice(seed);
        QList<Event> all;
        for (int i = 0, n = 1 + dice.bounded(60); i < n; ++i) {
            const qint64 first = dice.bounded(20);
            const bool whole = dice.bounded(3) == 0;
            const int days = whole ? dice.bounded(6) : dice.bounded(4) == 0 ? dice.bounded(3) : 0, from = dice.bounded(96) * 15;
            all << Event{first, first + days, whole ? 0 : from, whole ? 1440 : days ? dice.bounded(96) * 15 : std::min(1440, from + dice.bounded(12) * 15), whole};
        }
        const auto bars = Board::bars(all, 5, 7, true);
        QSet<int> seen;
        for (const auto &a : bars) {
            QVERIFY(a.day >= 0 && a.days >= 1 && a.day + a.days <= 7);
            QVERIFY(!seen.contains(a.event));
            seen << a.event;
            for (const auto &b : bars)
                QVERIFY(a.event == b.event || a.lane != b.lane || a.day + a.days <= b.day || b.day + b.days <= a.day);
        }
        for (int i = 0; i < all.size(); ++i)
            QCOMPARE(seen.contains(i), all[i].first < 12 && (all[i].wide() ? all[i].last : all[i].first) >= 5);
        for (int day = 0; day < 20; ++day) {
            const auto boxes = Board::boxes(all, day);
            for (const auto &a : boxes) {
                QVERIFY(a.from >= 0 && a.to <= 1440 && a.to - a.from >= Board::Shortest && a.column + a.span <= a.columns);
                for (const auto &b : boxes)
                    if (a.event != b.event && a.from < b.to && b.from < a.to)
                        QVERIFY(a.columns == b.columns && (a.column + a.span <= b.column || b.column + b.span <= a.column));
            }
        }
    }
    void days()
    {
        const Mirror m;
        QCOMPARE(m.shift(u"2026-12-31"_s, 1), u"2027-01-01"_s);
        QCOMPARE(m.shift(u"2027-01-31"_s, 0, 1), u"2027-02-28"_s);
        QCOMPARE(m.shift(u"2028-02-29"_s, 0, 12), u"2029-02-28"_s);
        QCOMPARE(m.apart(u"2018-11-03"_s, u"2018-11-05"_s), 2); // a midnight that didn't exist in São Paulo
        QCOMPARE(m.weekOf(u"2018-11-04"_s), m.weekStart() == Qt::Sunday ? u"2018-11-04"_s : u"2018-10-29"_s);
        QCOMPARE(m.weekday(u"2026-12-24"_s), 4);
        QCOMPARE(m.isoWeek(u"2027-01-01"_s), 53);
        QCOMPARE(m.later(u"2026-12-31T23:30"_s, 45), u"2027-01-01T00:15"_s);
        QCOMPARE(m.later(u"2018-11-03T23:30"_s, 60), u"2018-11-04T00:30"_s);
        QCOMPARE(m.between(u"2026-03-29T00:00"_s, u"2026-03-30T00:00"_s), 1440);
        QVERIFY(m.span(u"2026-12-28"_s, u"2027-01-03"_s).contains(u"2026"_s));
        QVERIFY(m.span(u"2026-12-28"_s, u"2027-01-03"_s).contains(u"2027"_s));
    }
    void typed_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("time");
        const auto row = [](const char *text, const char *time) { QTest::newRow(text) << QString::fromUtf8(text) << QString::fromUtf8(time); };
        row("9", "09:00"); row("9:5", "09:05"); row("930", "09:30"); row("0930", "09:30"); row("1745", "17:45"); row("17h45", "17:45"); row("17h", "17:00"); row("9.30", "09:30");
        row("9:30 pm", "21:30"); row("12 am", "00:00"); row("12 pm", "12:00"); row("9 p.m.", "21:00"); row(" 7:05 ", "07:05"); row("0:00", "00:00"); row("23:59", "23:59");
        row("24:00", ""); row("9:60", ""); row("", ""); row("abc", ""); row("13 pm", ""); row("9 x", ""); row("99999", "");
    }
    void typed()
    {
        QFETCH(QString, text);
        QFETCH(QString, time);
        QCOMPARE(Mirror().readTime(text), time);
    }
    void writtenIsRead() // what the window writes, in this language, is understood when it is typed
    {
        const Mirror m;
        for (int minutes = 0; minutes < 1440; minutes += 7)
            QCOMPARE(m.readTime(m.clock(minutes)), QTime(0, 0).addSecs(minutes * 60).toString(u"HH:mm"_s));
        for (int i = 0; i < 400; i += 3) {
            const QString day = m.shift(u"2026-12-24"_s, i);
            QCOMPARE(m.readDay(m.write(day, u"short"_s), u"2020-01-01"_s), day);
        }
        QCOMPARE(m.readDay(u"2027-03-05"_s, u"2020-01-01"_s), u"2027-03-05"_s);
        QCOMPARE(m.readDay(u"17"_s, u"2026-12-24"_s), u"2026-12-17"_s);
        QCOMPARE(m.readDay(u"31"_s, u"2026-11-24"_s), QString());
        QCOMPARE(m.readDay(u"soon"_s, u"2026-11-24"_s), QString());
    }
    void ofThePlace()
    {
        const QString name = qEnvironmentVariable("LC_ALL");
        const Mirror m;
        if (name.startsWith("en_US"_L1)) {
            QCOMPARE(m.weekStart(), 7);
            QVERIFY(m.clock(13 * 60 + 5).startsWith(u"1:05"_s));
        } else if (name.startsWith("pt_BR"_L1)) {
            QCOMPARE(m.weekStart(), 7);
            QCOMPARE(m.clock(13 * 60 + 5), u"13:05"_s);
            QCOMPARE(m.write(u"2026-12-24"_s, u"month"_s), u"Dezembro 2026"_s);
            QVERIFY(!m.holidayPlace().isEmpty());
        } else {
            QCOMPARE(m.weekStart(), 1);
            QVERIFY(m.clock(13 * 60 + 5).startsWith(u"13:05"_s));
            QVERIFY(m.holidayPlace().isEmpty());
        }
        QVERIFY(m.known(u"Asia/Tokyo"_s));
        QVERIFY(!m.known(u"My office"_s) && !m.known({}));
        QVERIFY(m.zones().size() > 300);
    }
};

QTEST_GUILESS_MAIN(TestBoard)
#include "tst_board.moc"
