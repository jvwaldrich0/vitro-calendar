// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock.h"

#include <QFile>
#include <QSocketNotifier>
#include <cerrno>
#include <sys/timerfd.h>
#include <unistd.h>

namespace
{
constexpr qint64 Never = 4'102'444'800'000; // the year 2100: the timer on the wall clock is always set, as it also tells of its changes

itimerspec at(qint64 ms)
{
    itimerspec spec{};
    spec.it_value.tv_sec = ms / 1000;
    spec.it_value.tv_nsec = ms % 1000 * 1'000'000;
    return spec;
}
}

SystemClock::SystemClock(QObject *parent)
    : Clock(parent)
    , m_wall(timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK))
    , m_boot(timerfd_create(CLOCK_BOOTTIME, TFD_CLOEXEC | TFD_NONBLOCK))
{
    if (m_wall < 0 || m_boot < 0)
        qFatal("The kernel gives no timers");
    QFile id(QStringLiteral("/proc/sys/kernel/random/boot_id"));
    if (id.open(QIODevice::ReadOnly))
        m_bootId = QString::fromLatin1(id.readAll()).trimmed();
    for (const int timer : {m_wall, m_boot})
        connect(new QSocketNotifier(timer, QSocketNotifier::Read, this), &QSocketNotifier::activated, this, [this, timer] { ring(timer); });
    // the time zone of the system is a link in this folder, and a change puts another one in its place
    m_etc.addPath(QStringLiteral("/etc"));
    connect(&m_etc, &QFileSystemWatcher::directoryChanged, this, [this] {
        const QTimeZone old = m_zone;
        readZone();
        if (m_zone != old)
            Q_EMIT woke();
    });
    readZone();
}

SystemClock::~SystemClock()
{
    close(m_wall);
    close(m_boot);
}

qint64 SystemClock::read(int clock)
{
    timespec now{};
    clock_gettime(clock, &now);
    return qint64(now.tv_sec) * 1000 + now.tv_nsec / 1'000'000;
}

qint64 SystemClock::wall() const
{
    return read(CLOCK_REALTIME);
}

qint64 SystemClock::boot() const
{
    return read(CLOCK_BOOTTIME);
}

void SystemClock::readZone()
{
    m_zone = QTimeZone::systemTimeZone();
    if (!m_zone.isValid())
        m_zone = QTimeZone(QTimeZone::LocalTime);
}

void SystemClock::ring(int timer)
{
    quint64 times;
    // ECANCELED: the clock was set, or the computer comes from sleep
    if (::read(timer, &times, sizeof times) == sizeof times || errno == ECANCELED)
        Q_EMIT woke();
}

void SystemClock::wake(qint64 wall, qint64 boot)
{
    const itimerspec one = at(wall > 0 ? wall : Never), other = at(boot > 0 ? boot : 0);
    // ECANCELED here: it was set since it was last read. The timer is on all the same.
    if (timerfd_settime(m_wall, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &one, nullptr) != 0 && errno == ECANCELED)
        QMetaObject::invokeMethod(this, &Clock::woke, Qt::QueuedConnection);
    timerfd_settime(m_boot, TFD_TIMER_ABSTIME, &other, nullptr);
}
