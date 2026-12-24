// SPDX-License-Identifier: GPL-3.0-or-later
#include "disk.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

// Not QSaveFile: it says yes when fsync failed, and doesn't sync the folder.
bool Disk::write(const QString &path, const QByteArray &bytes, QString *problem)
{
    const QString folder = QFileInfo(path).absolutePath();
    QDir().mkpath(folder);
    const QByteArray to = QFile::encodeName(path), part = to + ".new";
    const int file = open(part.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    bool ok = file >= 0;
    for (qsizetype done = 0; ok && done < bytes.size();) {
        const ssize_t n = ::write(file, bytes.constData() + done, bytes.size() - done);
        if (n < 0 && errno == EINTR)
            continue;
        ok = n > 0;
        done += n;
    }
    ok = ok && fsync(file) == 0;
    int error = errno;
    if (file >= 0 && close(file) != 0 && ok) {
        ok = false;
        error = errno;
    }
    if (ok && rename(part.constData(), to.constData()) != 0) {
        ok = false;
        error = errno;
    }
    if (!ok) {
        if (file >= 0)
            unlink(part.constData());
        if (problem)
            *problem = QString::fromLocal8Bit(std::strerror(error));
        return false;
    }
    if (const int dir = open(QFile::encodeName(folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); dir >= 0) {
        fsync(dir); // so that the new name survives a power cut too; the file is whole either way
        close(dir);
    }
    return true;
}
