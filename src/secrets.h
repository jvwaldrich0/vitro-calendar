// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QThreadPool>
#include <functional>

typedef struct _GCancellable GCancellable;

// Where passwords are: only there, and never on the disk by this program. The tests have one of their own.
class Secrets : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    // the answers come later, never at once
    virtual void read(const QString &id, const std::function<void(const QString &value, const QString &problem)> &then) = 0;
    virtual void write(const QString &id, const QString &label, const QString &value, const std::function<void(const QString &problem)> &then) = 0;
    virtual void remove(const QString &id) = 0;
};

// The keyring of the desktop (Secret Service). It can ask the person to open it, so it is waited for elsewhere.
class Keyring : public Secrets
{
    Q_OBJECT

public:
    explicit Keyring(QObject *parent = nullptr);
    ~Keyring() override;
    void read(const QString &id, const std::function<void(const QString &, const QString &)> &then) override;
    void write(const QString &id, const QString &label, const QString &value, const std::function<void(const QString &)> &then) override;
    void remove(const QString &id) override;

private:
    QThreadPool m_pool;
    GCancellable *m_stop;
};
