// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJSValue>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class QDBusMessage;

// The tasks of Vitro Tasks. Its service is the only one that keeps them: here is only what it said last, and every
// change is asked of it and then compared with what it has. Nothing counts as done because it was asked.
class Tasks : public QObject
{
    Q_OBJECT
    // empty: Vitro Tasks isn't installed; fine; stopped: it is, but doesn't run; silent: it runs, and doesn't answer
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY changed)
    Q_PROPERTY(bool fine READ fine NOTIFY changed) // there and shown
    Q_PROPERTY(QVariantList lists READ lists NOTIFY changed) // [{id, name, color}]
    Q_PROPERTY(QVariantList undated READ undated NOTIFY changed) // the ones without a day, as in all()

public:
    using Then = std::function<void(const QString &problem)>; // empty: it is done, and on the disk
    static constexpr int Grace = 3000; // ms in which it can come back before its tasks go away
    explicit Tasks(QObject *parent = nullptr);

    QString state() const { return m_state; }
    bool shown() const { return m_shown; }
    bool fine() const { return m_shown && m_state == QLatin1String("fine"); }
    void setShown(bool on);
    QVariantList lists() const { return m_lists; }
    QVariantList undated() const;
    // [{task, title, allDay, start, end, calendar: "tasks", color, list, listName, date, time, done, overdue, repeats, repeat}] of the ones with a day, like events
    QVariantList dated(const QString &today) const;

    void make(const QVariantMap &fields, const Then &then);
    void change(const QString &id, const QVariantMap &fields, const Then &then); // text, date, time, project
    void finish(const QString &id, bool done, const Then &then);
    void drop(const QString &id, const Then &then);
    void back(const Then &then); // the last change of these
    // the same for the window: then({problem})
    Q_INVOKABLE void create(const QVariantMap &fields, const QJSValue &then) { make(fields, call(then)); }
    Q_INVOKABLE void edit(const QString &id, const QVariantMap &fields, const QJSValue &then) { change(id, fields, call(then)); }
    Q_INVOKABLE void setDone(const QString &id, bool done, const QJSValue &then) { finish(id, done, call(then)); }
    Q_INVOKABLE void remove(const QString &id, const QJSValue &then) { drop(id, call(then)); }
    Q_INVOKABLE void undo(const QJSValue &then) { back(call(then)); }
    Q_INVOKABLE void open(const QString &id); // in Vitro Tasks
    Q_INVOKABLE void start();
    Q_INVOKABLE QVariantList find(const QString &words, const QString &today) const;

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void changed();
    void failed(const QString &text);

private Q_SLOTS:
    void trouble(const QString &text) { m_trouble = text; }
    void owner();

private:
    using Check = std::function<bool(const QString &answer)>;
    void ask(const QString &method, const QVariantList &arguments, bool starts, const std::function<void(const QDBusMessage &)> &then);
    void read(const std::function<void(bool)> &then); // what it has now
    void send(const QString &id, const QString &method, const QVariantList &arguments, const Check &check, const Then &then);
    void set(const QString &state);
    QJsonObject task(const QString &id) const;
    QVariantMap show(const QJsonObject &task, const QString &today) const;
    static Then call(const QJSValue &then);

    QString m_state, m_text, m_trouble;
    QJsonArray m_all;
    QVariantList m_lists;
    QSet<QString> m_busy; // a second click on a repeating one would take it two days further
    std::function<void(const Then &)> m_back;
    QTimer m_grace;
    bool m_shown = true;
};
