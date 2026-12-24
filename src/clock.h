// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QTimeZone>

// What time it is, and when to look again. The tests have one of their own.
class Clock : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    virtual qint64 wall() const = 0; // ms since 1970: people and NTP change it
    virtual qint64 boot() const = 0; // ms since the computer started, sleep included: nobody changes it
    virtual QString bootId() const = 0;
    virtual QTimeZone zone() const = 0;
    virtual void wake(qint64 wall, qint64 boot) = 0; // emit woke() at the first of the two; 0 is never

Q_SIGNALS:
    void woke(); // it is time, or the clock was changed, the time zone is another, or the computer comes from sleep
};

// The kernel wakes it at the moment, so nothing runs in between.
class SystemClock : public Clock
{
    Q_OBJECT

public:
    explicit SystemClock(QObject *parent = nullptr);
    ~SystemClock() override;
    static qint64 read(int clock); // ms
    qint64 wall() const override;
    qint64 boot() const override;
    QString bootId() const override { return m_bootId; }
    QTimeZone zone() const override { return m_zone; }
    void wake(qint64 wall, qint64 boot) override;

private:
    void ring(int timer);
    void readZone();
    int m_wall, m_boot;
    QString m_bootId;
    QTimeZone m_zone;
    QFileSystemWatcher m_etc;
};
