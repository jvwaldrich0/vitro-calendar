// SPDX-License-Identifier: GPL-3.0-or-later
// The service that keeps the calendars, the same as on their servers, and reminds: it is there from login on, with or without the window.
#include "mcp.h"
#include "notifier.h"
#include "service.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QLockFile>
#include <QStandardPaths>
#include <QTranslator>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setOrganizationName(u"vitro-calendar"_s);
    app.setApplicationName(u"vitro-calendar"_s);
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    QTranslator plurals, translator;
    if (plurals.load(u":/i18n/vitro-calendar_en.qm"_s)) // "1 event", "2 events"
        app.installTranslator(&plurals);
    if (translator.load(QLocale(), u"vitro-calendar"_s, u"_"_s, u":/i18n"_s))
        app.installTranslator(&translator);

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Keeps the calendars of Vitro Calendar"_s);
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption mcp(u"mcp"_s, u"Let an assistant read them, over the Model Context Protocol"_s);
    parser.addOption(mcp);
    parser.process(app);
    if (parser.isSet(mcp))
        return Mcp::serve();

    const QString folder = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/vitro-calendar"_s;
    QDir().mkpath(folder);
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QLockFile lock(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/vitro-calendar.lock"_s); // two of them would write the same files and remind twice
    lock.setStaleLockTime(0); // only the end of the one that has it lets it go
    if (!lock.tryLock(3000)) {
        qWarning("The service is already running");
        return 1;
    }
    SystemClock clock;
    Store store(folder);
    const Store::Opened how = store.open(QDateTime::currentDateTime().date(), clock.wall());
    if (how == Store::Failed) {
        qWarning("The calendars can't be opened: %s", qPrintable(store.problem()));
        return 1;
    }
    Keyring keyring;
    Notifier notifier;
#ifdef FAKE_GOOGLE // only in the program of the tests, which isn't installed
    const QString at = QStringLiteral(FAKE_GOOGLE);
    Service service(&store, &clock, &keyring, &notifier, {at + u"/auth"_s, at + u"/token"_s, at + u"/revoke"_s, at + u"/list"_s, at + u"/caldav/v2/"_s});
#else
    Service service(&store, &clock, &keyring, &notifier);
#endif
    if (!service.claim()) {
        qWarning("There is no session bus, or another program has the name " APP_ID);
        return 1;
    }
    service.start(how);
    // everything that was answered is on the disk already, so there is nothing to do when it is told to end
    return app.exec();
}
