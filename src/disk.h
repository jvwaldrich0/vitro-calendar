// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

namespace Disk
{
// The file is whole and on the disk when this is true. If not, the old one is as it was.
bool write(const QString &path, const QByteArray &bytes, QString *problem = nullptr);
}
