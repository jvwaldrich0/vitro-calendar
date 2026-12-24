// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "bell.h"

// Shows them as notifications of the desktop. Dynamic Island shows those too.
class Notifier : public Teller
{
    Q_OBJECT

public:
    explicit Notifier(QObject *parent = nullptr);
    void show(const QString &id, const Note &note, const std::function<void(bool)> &then) override;
    void close(const QString &id) override;

Q_SIGNALS:
    void wanted(qint64 item, const QString &key); // the window, at this event

private Q_SLOTS:
    void acted(uint number, const QString &action);
    void closed(uint number, uint reason);

private:
    struct Shown { uint number; Note note; };
    QHash<QString, Shown> m_shown;
};
