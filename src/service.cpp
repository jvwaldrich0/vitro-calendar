// SPDX-License-Identifier: GPL-3.0-or-later
#include "service.h"
#include "notifier.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkInformation>
#include <QPointer>
#include <QThreadPool>

using namespace Qt::StringLiterals;

namespace
{
QJsonObject object(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

template<class T>
QString text(const T &json)
{
    return QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact));
}
}

Service::Service(Store *store, Clock *clock, Secrets *secrets, Teller *teller, const Google::Places &places, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
    , m_keeper(store, clock)
    , m_sync(store, clock, secrets, places)
    , m_bell(store, clock, teller)
{
    connect(clock, &Clock::woke, this, &Service::woke);
    connect(store, &Store::changed, this, &Service::tell);
    connect(&m_sync, &Sync::changed, this, &Service::tell);
    connect(&m_sync, &Sync::changed, this, &Service::network); // perhaps there is an account now
    connect(teller, &Teller::back, this, &Service::tell);
    if (auto *notifier = qobject_cast<Notifier *>(teller))
        connect(notifier, &Notifier::wanted, this, &Service::Show);
}

void Service::start(Store::Opened how)
{
    if (how != Store::Fine) {
        m_store->begin();
        m_store->notice(how == Store::Empty ? u"lost"_s : u"recovered"_s, how == Store::FromCopy ? QJsonObject{{u"day"_s, m_store->copyOf().toString(Qt::ISODate)}} : QJsonObject(), m_clock->wall());
        m_store->commit();
    }
    m_day = Zone().civil(m_clock->wall() / 1000, m_clock->zone()) >= 0 ? QDateTime::fromMSecsSinceEpoch(m_clock->wall(), m_clock->zone()).date() : QDate();
    m_zone = QString::fromUtf8(m_clock->zone().id());
    m_keeper.start();
    m_sync.start();
    network();
    woke();
}

// Only when there is an account: nothing about the network concerns this program without one.
void Service::network()
{
    if (m_watching || m_store->accounts().isEmpty())
        return;
    m_watching = true;
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability))
        connect(QNetworkInformation::instance(), &QNetworkInformation::reachabilityChanged, this, [this](QNetworkInformation::Reachability now) {
            if (now == QNetworkInformation::Reachability::Online)
                m_sync.now();
        });
}

bool Service::claim()
{
    auto bus = QDBusConnection::sessionBus();
    // the object first: who starts it over D-Bus calls it as soon as the name is there
    return bus.registerObject(u"/Calendar"_s, this, QDBusConnection::ExportScriptableContents) && bus.registerService(QStringLiteral(APP_ID));
}

void Service::woke()
{
    const QDate today = QDateTime::fromMSecsSinceEpoch(m_clock->wall(), m_clock->zone()).date();
    const QString zone = QString::fromUtf8(m_clock->zone().id());
    if (today != m_day || zone != m_zone) {
        m_day = today;
        m_zone = zone;
        m_store->backup(today);
        tell(); // another day, or other times
    }
    m_bell.check();
    m_sync.check();
    arm();
}

void Service::arm()
{
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(m_clock->wall(), m_clock->zone());
    const qint64 midnight = now.date().addDays(1).startOfDay(m_clock->zone()).toMSecsSinceEpoch() + 1000;
    m_clock->wake(qMin(midnight, m_bell.next()), m_sync.next());
}

// Many changes together are told once.
void Service::tell()
{
    if (std::exchange(m_telling, true))
        return;
    QMetaObject::invokeMethod(this, [this] {
        m_telling = false;
        m_bell.check();
        arm();
        Q_EMIT Changed();
    }, Qt::QueuedConnection);
}

void Service::answer()
{
    if (const QString problem = m_keeper.problem(); !problem.isEmpty() && calledFromDBus())
        sendErrorReply(QStringLiteral(APP_ID) + u".Error"_s, problem);
}

QString Service::State() const
{
    QJsonArray accounts, notices;
    const QList<Account> all = m_store->accounts();
    for (const Account &one : all) {
        const Sync::Status status = m_sync.status(one.id);
        accounts << QJsonObject{{u"id"_s, one.id}, {u"kind"_s, one.kind}, {u"name"_s, one.name}, {u"user"_s, one.user}, {u"host"_s, one.kind == "ics"_L1 ? one.url : QUrl(one.url).host()}, {u"plain"_s, one.plain}, {u"mark"_s, QString::fromLatin1(one.mark)},
                                {u"state"_s, status.state}, {u"problem"_s, status.problem}, {u"page"_s, status.page}, {u"looks"_s, !m_store->meta(u"look/"_s + one.id).isEmpty()}, {u"last"_s, status.last}, {u"unsent"_s, m_store->unsent(one.id)}};
    }
    const QList<Store::Notice> told = m_store->notices();
    for (const Store::Notice &one : told) {
        QJsonObject row = one.what;
        row.insert(u"id"_s, one.id);
        row.insert(u"kind"_s, one.kind);
        row.insert(u"at"_s, one.at);
        notices << row;
    }
    const Sync::Signing signing = m_sync.signing();
    return text(QJsonObject{{u"calendars"_s, m_keeper.calendars()}, {u"accounts"_s, accounts}, {u"signIn"_s, QJsonObject{{u"state"_s, signing.state}, {u"problem"_s, signing.problem}, {u"account"_s, signing.account}}}, {u"conflicts"_s, m_keeper.conflicts()}, {u"refused"_s, m_keeper.refused()}, {u"notices"_s, notices}, {u"settings"_s, m_keeper.settings()}, {u"zone"_s, QString::fromUtf8(m_clock->zone().id())}, {u"version"_s, QStringLiteral(APP_VERSION)}});
}

QString Service::Events(const QString &from, const QString &to) const
{
    return text(m_keeper.events(QDate::fromString(from, Qt::ISODate), QDate::fromString(to, Qt::ISODate)));
}

QString Service::Event(qlonglong id, const QString &key) const
{
    return text(m_keeper.event(id, key));
}

QString Service::Search(const QString &words) const
{
    return text(m_keeper.search(words));
}

QString Service::Save(const QString &fields)
{
    const QString out = text(m_keeper.save(object(fields)));
    answer();
    return out;
}

QString Service::Remove(qlonglong id, const QString &key, const QString &scope)
{
    const QString out = text(m_keeper.remove(id, key, scope));
    answer();
    return out;
}

void Service::Undo(const QString &token)
{
    m_keeper.undo(token);
    answer();
}

QString Service::SaveCalendar(const QString &fields)
{
    const QString id = m_keeper.saveCalendar(object(fields));
    answer();
    return id;
}

void Service::RemoveCalendar(const QString &id)
{
    m_keeper.removeCalendar(id);
    answer();
}

template<class Work>
QString Service::slow(const Work &work)
{
    if (!calledFromDBus()) {
        work([](const QString &) {});
        return {};
    }
    setDelayedReply(true);
    work([to = message()](const QString &said) { QDBusConnection::sessionBus().send(to.createReply(said)); });
    return {};
}

QString Service::AddAccount(const QString &fields)
{
    return slow([&](const auto &then) {
        m_sync.add(object(fields), [then](const QString &id, const QString &problem, const QString &kind) {
            then(text(QJsonObject{{u"id"_s, id}, {u"problem"_s, problem}, {u"kind"_s, kind}}));
        });
    });
}

QString Service::SetPassword(const QString &account, const QString &password)
{
    return slow([&](const auto &then) { m_sync.setPassword(account, password, [then](const QString &problem) { then(text(QJsonObject{{u"problem"_s, problem}})); }); });
}

QString Service::SignIn(const QString &fields)
{
    return slow([&](const auto &then) { m_sync.signIn(object(fields), [then](const QString &url, const QString &problem) { then(text(QJsonObject{{u"url"_s, url}, {u"problem"_s, problem}})); }); });
}

void Service::StopSignIn()
{
    m_sync.stopSignIn();
}

void Service::RemoveAccount(const QString &id)
{
    if (!m_sync.remove(id) && calledFromDBus())
        sendErrorReply(QStringLiteral(APP_ID) + u".Error"_s, m_store->problem());
}

void Service::SyncNow()
{
    m_sync.now();
}

void Service::Resolve(qlonglong id, const QString &how)
{
    m_sync.resolve(id, how);
}

void Service::Answer(const QString &calendar, bool gone)
{
    m_sync.answer(calendar, gone);
}

void Service::Retry(qlonglong id)
{
    m_keeper.retry(id);
    answer();
}

void Service::read(const QString &path, const std::function<void(const std::shared_ptr<Bundle::Events> &)> &then)
{
    QThreadPool::globalInstance()->start([=, self = QPointer(this)] {
        const auto file = std::make_shared<Bundle::Events>(Keeper::readFile(path));
        QMetaObject::invokeMethod(qApp, [=] {
            if (self)
                then(file);
        }, Qt::QueuedConnection);
    });
}

QString Service::Look(const QString &path, const QString &calendar)
{
    return slow([&](const auto &then) { read(path, [=, this](const auto &file) { then(text(m_keeper.look(*file, calendar))); }); });
}

QString Service::Import(const QString &path, const QString &calendar, bool update)
{
    return slow([&](const auto &then) {
        read(path, [=, this](const auto &file) { m_keeper.take(file, calendar, update, [then](const QJsonObject &out) { then(text(out)); }); });
    });
}

int Service::Export(const QString &path, const QString &calendar)
{
    const int out = m_keeper.write(path, calendar);
    answer();
    return out;
}

void Service::SetSettings(const QString &fields)
{
    m_keeper.setSettings(object(fields));
    answer();
}

void Service::ClearNotice(const QString &id)
{
    m_keeper.clearNotice(id);
    answer();
}

void Service::Show(qlonglong id, const QString &key)
{
    // the bus starts the window when there is none
    const QString window = QStringLiteral(APP_ID) + u".Window"_s;
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(window, u"/Window"_s, window, u"Show"_s) << id << key);
}
