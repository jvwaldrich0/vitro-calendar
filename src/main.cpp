// SPDX-License-Identifier: GPL-3.0-or-later
#include "mirror.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTranslator>

using namespace Qt::StringLiterals;

// There is one window. The service and a second start ask it to show itself.
class Door : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroCalendar.Window")

public:
    using QObject::QObject;

public Q_SLOTS:
    Q_SCRIPTABLE void Show(qlonglong id, const QString &key) { Q_EMIT asked(double(id), key); }

Q_SIGNALS:
    void asked(double id, const QString &key);
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv); // the file dialog of KDE is only for programs with widgets
    app.setOrganizationName(u"vitro-calendar"_s);
    app.setApplicationName(u"vitro-calendar"_s);
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    app.setDesktopFileName(QStringLiteral(APP_ID));
    app.setApplicationDisplayName(u"Vitro Calendar"_s);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral(APP_ID), QIcon(u":/icon.svg"_s)));

    QTranslator plurals, translator;
    if (plurals.load(u":/i18n/vitro-calendar_en.qm"_s)) // "1 event", "2 events"
        app.installTranslator(&plurals);
    if (translator.load(QLocale(), u"vitro-calendar"_s, u"_"_s, u":/i18n"_s))
        app.installTranslator(&translator);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.process(app);

    const QString name = QStringLiteral(APP_ID) + u".Window"_s;
    Door door;
    auto bus = QDBusConnection::sessionBus();
    bus.registerObject(u"/Window"_s, &door, QDBusConnection::ExportScriptableContents);
    if (bus.isConnected() && !bus.registerService(name)) {
        bus.call(QDBusMessage::createMethodCall(name, u"/Window"_s, name, u"Show"_s) << 0LL << QString());
        return 0;
    }
    Mirror mirror;
    mirror.refresh(); // it is asked while the window is made

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{u"mirror"_s, QVariant::fromValue(&mirror)}});
    engine.loadFromModule("VitroCalendar", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    QObject::connect(&door, &Door::asked, &app, [&](double id, const QString &key) { QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "come", QVariant(id), QVariant(key)); });
    return app.exec();
}

#include "main.moc"
