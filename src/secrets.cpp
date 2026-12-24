// SPDX-License-Identifier: GPL-3.0-or-later
#include "secrets.h"

#undef signals
#include <libsecret/secret.h>

namespace
{
const SecretSchema Schema{APP_ID, SECRET_SCHEMA_NONE, {{"account", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}}, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

QString take(GError *error)
{
    if (!error)
        return {};
    const QString text = QString::fromUtf8(error->message);
    g_error_free(error);
    return Keyring::tr("The keyring of the desktop doesn't open: %1").arg(text);
}
}

Keyring::Keyring(QObject *parent)
    : Secrets(parent)
    , m_stop(g_cancellable_new())
{
    m_pool.setMaxThreadCount(1); // it asks once
}

Keyring::~Keyring()
{
    g_cancellable_cancel(m_stop);
    m_pool.clear();
    m_pool.waitForDone();
    g_object_unref(m_stop);
}

void Keyring::read(const QString &id, const std::function<void(const QString &, const QString &)> &then)
{
    m_pool.start([=, this] {
        GError *error = nullptr;
        gchar *value = secret_password_lookup_sync(&Schema, m_stop, &error, "account", id.toUtf8().constData(), nullptr);
        const QString text = QString::fromUtf8(value), problem = take(error);
        if (value)
            secret_password_free(value);
        QMetaObject::invokeMethod(this, [=] { then(text, problem); }, Qt::QueuedConnection);
    });
}

void Keyring::write(const QString &id, const QString &label, const QString &value, const std::function<void(const QString &)> &then)
{
    m_pool.start([=, this] {
        GError *error = nullptr;
        const bool ok = secret_password_store_sync(&Schema, SECRET_COLLECTION_DEFAULT, label.toUtf8().constData(), value.toUtf8().constData(), m_stop, &error, "account", id.toUtf8().constData(), nullptr);
        QString problem = take(error);
        if (!ok && problem.isEmpty())
            problem = tr("The keyring of the desktop didn't keep it.");
        QMetaObject::invokeMethod(this, [=] { then(problem); }, Qt::QueuedConnection);
    });
}

void Keyring::remove(const QString &id)
{
    m_pool.start([=, this] {
        GError *error = nullptr;
        secret_password_clear_sync(&Schema, m_stop, &error, "account", id.toUtf8().constData(), nullptr);
        if (const QString problem = take(error); !problem.isEmpty())
            qWarning("%s", qPrintable(problem));
    });
}
