// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariantList>

// The birthdays of the people in Vitro Contacts, only to look at: its service keeps them.
class Birthdays : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool there READ there NOTIFY changed) // Vitro Contacts answered
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY changed)

public:
    explicit Birthdays(QObject *parent = nullptr);
    bool there() const { return m_there; }
    bool shown() const { return m_shown; }
    void setShown(bool on);
    void load(const QString &from, const QString &to); // days, both included
    QVariantList dated() const; // [{person, title, allDay, start, end, calendar: "birthdays", color, readOnly}], like events
    Q_INVOKABLE void open(double person); // in Vitro Contacts

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void changed();

private:
    QString m_from, m_to, m_text;
    bool m_there = false, m_shown = true;
};
