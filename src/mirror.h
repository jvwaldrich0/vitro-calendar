// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "birthdays.h"
#include "board.h"
#include "tasks.h"

#include <QDate>
#include <QJSValue>
#include <QJsonObject>
#include <QLocale>
#include <QObject>
#include <QUrl>
#include <QVariantMap>
#include <functional>

class QDBusMessage;

// What the service has, as the window sees it. It reads here and changes there, and never waits for an answer.
// A day is written as 2026-12-24 everywhere in the window, and only here it is computed with: a day isn't a moment.
class Mirror : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed) // see Service::State()
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(int stamp READ stamp NOTIFY eventsChanged) // another number when the events are others
    Q_PROPERTY(bool cut READ cut NOTIFY eventsChanged) // there were too many
    Q_PROPERTY(QString today READ today NOTIFY dayChanged)
    Q_PROPERTY(int weekStart READ weekStart CONSTANT) // 1 is Monday
    Q_PROPERTY(bool weekNumbers READ weekNumbers CONSTANT) // as the ISO counts them, where weeks start on Monday
    Q_PROPERTY(qreal pace READ pace CONSTANT) // of the animations, as set for the desktop: 0 is none
    Q_PROPERTY(bool holidays MEMBER m_holidays WRITE setHolidays NOTIFY extrasChanged)
    Q_PROPERTY(Tasks *tasks READ tasks CONSTANT)
    Q_PROPERTY(Birthdays *birthdays READ birthdays CONSTANT)
    Q_PROPERTY(QString holidayPlace READ holidayPlace CONSTANT) // empty: nobody knows them here

public:
    explicit Mirror(QObject *parent = nullptr);
    QVariantMap state() const { return m_state; }
    bool ready() const { return !m_state.isEmpty(); }
    int stamp() const { return m_stamp; }
    bool cut() const { return m_cut; }
    QString today() const { return m_today; }
    int weekStart() const { return m_locale.firstDayOfWeek(); }
    bool weekNumbers() const { return weekStart() == Qt::Monday; }
    qreal pace() const;
    QString holidayPlace() const;
    Tasks *tasks() { return &m_tasks; }
    Birthdays *birthdays() { return &m_birthdays; }
    void setHolidays(bool on);

    // Days and hours, written as the locale does.
    Q_INVOKABLE QString shift(const QString &day, int days, int months = 0) const;
    Q_INVOKABLE int apart(const QString &from, const QString &to) const; // days
    Q_INVOKABLE QString weekOf(const QString &day) const; // its first day
    Q_INVOKABLE QString monthOf(const QString &day) const; // its first day
    Q_INVOKABLE int weekday(const QString &day) const; // 1 is Monday
    Q_INVOKABLE int number(const QString &day) const; // of the month
    Q_INVOKABLE int isoWeek(const QString &day) const;
    Q_INVOKABLE QString write(const QString &day, const QString &how) const; // month, monthShort, long, full, short, weekday, weekdayLong, narrow, relative
    Q_INVOKABLE QString span(const QString &first, const QString &last) const; // "21 – 27 December 2026"
    Q_INVOKABLE QString time(const QString &when) const; // of 2026-12-24T09:30
    Q_INVOKABLE QString clock(int minutes, bool brief = false) const; // brief: "9 AM"
    Q_INVOKABLE QString readTime(const QString &typed) const; // "09:30" of "930", "9.30", "9:30 pm"; empty when it isn't one
    Q_INVOKABLE QString readDay(const QString &typed, const QString &near) const;
    Q_INVOKABLE int minutes() const; // now, of this day
    Q_INVOKABLE QString later(const QString &when, int minutes) const; // on the clock on the wall
    Q_INVOKABLE int between(const QString &from, const QString &to) const; // minutes, on the clock on the wall
    Q_INVOKABLE QString moment(double ms) const; // when something was: the hour, with the day if it isn't today
    Q_INVOKABLE QString duration(int minutes) const;
    Q_INVOKABLE QVariantList zones() const; // [{zone, name, symbol}], by name
    Q_INVOKABLE QString zoneName(const QString &zone) const;
    Q_INVOKABLE bool known(const QString &zone) const;
    Q_INVOKABLE QString elsewhere(const QString &when, const QString &zone) const; // when that is here
    Q_INVOKABLE bool sameZone(const QString &zone, const QString &when) const; // the same time as here

    // The events between two days, and how they are placed. The answer is about what was loaded.
    Q_INVOKABLE void load(const QString &from, const QString &to);
    Q_INVOKABLE QVariantMap at(int event) const;
    Q_INVOKABLE int find(double id, const QString &key) const; // -1: it isn't among them
    Q_INVOKABLE QVariantList bars(const QString &first, int days, bool all) const; // [{event, day, days, lane, begins, ends}]
    Q_INVOKABLE QVariantList boxes(const QString &day) const; // [{event, from, to, column, columns, span}]
    Q_INVOKABLE QVariantList on(const QString &day) const; // numbers of the events of a day, in order
    Q_INVOKABLE QVariantList agenda(const QString &from, int days) const; // [{day, event, first}]
    Q_INVOKABLE QString holiday(const QString &day) const;

    Q_INVOKABLE void act(const QString &method, const QVariantList &arguments = {}, const QJSValue &then = {}); // then(answer), when it worked
    Q_INVOKABLE void tell(const QString &method, const QVariantMap &fields, const QJSValue &then = {});
    Q_INVOKABLE QString local(const QUrl &file) const { return file.toLocalFile(); }
    Q_INVOKABLE void visit(const QString &link) const; // only https and http

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void changed();
    void eventsChanged();
    void extrasChanged();
    void dayChanged();
    void failed(const QString &text);

private:
    void ask(const QString &method, const QVariantList &arguments, const std::function<void(const QString &)> &then = {});
    void reload();
    void place();
    void beat();
    void takeTasks();
    void takeBirthdays();
    QDate read(const QString &day) const { return QDate::fromString(day, Qt::ISODate); }
    QLocale m_locale; // of dates and hours
    QVariantMap m_state;
    QString m_text, m_today, m_from, m_to, m_wantedFrom, m_wantedTo, m_eventText;
    QVariantList m_events, m_taskEvents, m_birthdayEvents, m_all;
    QList<Board::Event> m_places;
    QHash<QString, QString> m_holidayNames;
    int m_stamp = 0;
    bool m_cut = false, m_holidays = true;
    Tasks m_tasks;
    Birthdays m_birthdays;
};
