// SPDX-License-Identifier: GPL-3.0-or-later
#include "dav.h"

#include <QAuthenticator>
#include <QDateTime>
#include <QHostAddress>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QTimer>
#include <QXmlStreamReader>
#include <libpsl.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr qint64 MostBytes = 60'000'000;
constexpr std::chrono::seconds Quiet(30), Whole(180); // without a byte, and in all

QString siteOf(const QString &host) // "example.co.uk" of "mail.example.co.uk"
{
    const QByteArray name = host.toUtf8(); // the answer points into it
    const char *site = psl_registrable_domain(psl_builtin(), name.constData());
    return site ? QString::fromUtf8(site) : QString();
}

QByteArray quote(const QString &text)
{
    return text.toHtmlEscaped().toUtf8();
}
}

const Dav::Kind Dav::Calendars{"caldav", "urn:ietf:params:xml:ns:caldav", "calendar-home-set", "calendar", "calendar-data", "calendar-multiget", "VEVENT"};

Dav::Dav(const Kind &kind, QObject *parent)
    : QObject(parent)
    , m_kind(kind)
{
    m_net.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy); // the password goes nowhere by itself
    connect(&m_net, &QNetworkAccessManager::authenticationRequired, this, [this](QNetworkReply *reply, QAuthenticator *who) {
        if (!m_token.isEmpty() || reply->property("asked").toBool() || !allowed(reply->url()))
            return; // it was wrong, or it is for somebody else
        reply->setProperty("asked", true);
        who->setUser(m_user);
        who->setPassword(m_password);
    });
}

QUrl Dav::address(const QString &typed)
{
    QString text = typed.trimmed();
    if (text.startsWith("webcal://"_L1, Qt::CaseInsensitive) || text.startsWith("webcals://"_L1, Qt::CaseInsensitive))
        text = u"https"_s + text.mid(text.indexOf(u':'));
    if (!text.contains("://"_L1))
        text.prepend(u"https://"_s);
    QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https"_L1 && url.scheme() != "http"_L1))
        return {};
    if (url.path().isEmpty())
        url.setPath(u"/"_s);
    return url;
}

bool Dav::safe(const QUrl &url)
{
    return url.scheme() == "https"_L1 || (url.scheme() == "http"_L1 && (url.host() == "localhost"_L1 || QHostAddress(url.host()).isLoopback()));
}

bool Dav::allowed(const QUrl &url) const
{
    if (!safe(url) && !(m_plain && url.scheme() == "http"_L1))
        return false;
    if (url.scheme() != "https"_L1 && m_url.scheme() == "https"_L1)
        return false;
    if (!m_token.isEmpty())
        return url.scheme() == m_url.scheme() && url.host() == m_url.host() && url.port() == m_url.port();
    if (url.host() == m_url.host())
        return true;
    // some have their files on another machine of the same house
    const QString site = siteOf(url.host());
    return !site.isEmpty() && site == siteOf(m_url.host());
}

void Dav::setServer(const QUrl &url, const QString &user, const QString &password, bool plain)
{
    cancel();
    m_url = url;
    m_url.setUserInfo({});
    m_user = user;
    m_password = password;
    m_plain = plain;
    m_token.clear();
    m_judge = {};
    m_net.clearAccessCache();
}

void Dav::setToken(const QUrl &url, const QString &token, const std::function<void(Answer &)> &judge)
{
    setServer(url, {}, {}, false);
    m_token = token.toLatin1();
    m_judge = judge;
}

void Dav::cancel()
{
    ++m_round;
    const auto running = m_net.findChildren<QNetworkReply *>();
    for (QNetworkReply *reply : running)
        reply->abort();
}

QString Dav::cleanTag(const QByteArray &header)
{
    return QString::fromLatin1(header.trimmed().left(500));
}

void Dav::send(const QByteArray &method, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, const QByteArray &body, const Then &then)
{
    go(method, url, headers, body, then, 5);
}

void Dav::go(const QByteArray &method, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, const QByteArray &body, const Then &then, int moves)
{
    const int round = m_round;
    if (!allowed(url)) {
        Answer no;
        no.url = url;
        no.problem = safe(url) || m_plain ? tr("The server points to another one, %1. The password wasn't sent there.").arg(url.host()) : tr("The connection to %1 isn't encrypted.").arg(url.host());
        QMetaObject::invokeMethod(this, [this, round, no, then] { if (round == m_round) then(no); }, Qt::QueuedConnection);
        return;
    }
    QNetworkRequest request(url);
    request.setTransferTimeout(Quiet);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"VitroCalendar/" APP_VERSION ""_s);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    for (const auto &[name, value] : headers)
        request.setRawHeader(name, value);
    if (!m_token.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + m_token);
    QNetworkReply *reply = m_net.sendCustomRequest(request, method, body);
    reply->setParent(&m_net);
    auto *limit = new QTimer(reply);
    limit->setSingleShot(true);
    connect(limit, &QTimer::timeout, reply, &QNetworkReply::abort);
    limit->start(Whole);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got) {
        if (got > MostBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (round != m_round)
            return;
        Answer answer;
        answer.url = url;
        answer.code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (answer.code >= 300 && answer.code < 400 && answer.code != 304) {
            const QUrl to = url.resolved(QUrl::fromEncoded(reply->rawHeader("Location")));
            if (moves > 0 && answer.code != 303 && reply->hasRawHeader("Location") && to != url)
                return go(method, to, headers, body, then, moves - 1);
            answer.problem = tr("The server sends this from one address to another.");
            answer.code = 0;
            return then(answer);
        }
        const bool cut = reply->error() == QNetworkReply::OperationCanceledError || reply->error() == QNetworkReply::TimeoutError || reply->error() == QNetworkReply::RemoteHostClosedError || (answer.ok() && reply->error() != QNetworkReply::NoError);
        if (cut)
            answer.code = 0; // what came of it isn't whole
        answer.body = reply->readAll();
        answer.tag = cleanTag(reply->rawHeader("ETag"));
        answer.modified = reply->rawHeader("Last-Modified");
        const QByteArray later = reply->rawHeader("Retry-After");
        answer.wait = qBound(0, later.toInt(), 86400);
        if (answer.code == 401)
            answer.problem = tr("The server doesn't accept this name and password.");
        else if (answer.code == 0 && reply->error() == QNetworkReply::SslHandshakeFailedError)
            answer.problem = tr("The certificate of %1 isn't right: %2").arg(url.host(), reply->errorString());
        else if (answer.code == 0)
            answer.problem = tr("%1 can't be reached.").arg(url.host());
        else if (!answer.ok() && answer.code != 304)
            answer.problem = tr("%1 answered with the error %2.").arg(url.host()).arg(answer.code);
        if (m_judge)
            m_judge(answer);
        then(answer);
    });
}

QList<Dav::File> Dav::read(const Kind &kind, const QByteArray &body, bool *ok, QString *token)
{
    QList<File> out;
    QXmlStreamReader xml(body);
    const QString dav = u"DAV:"_s, own = QString::fromLatin1(kind.space);
    bool isAnswer = false, components = false, takes = false, canWrite = false, saysRights = false;
    QStringList path;
    File one;
    int code = 0; // of the properties
    File props; // only those that were found
    const auto inside = [&](const char *name) { return path.contains(QLatin1StringView(name)); };
    while (!xml.atEnd()) {
        const auto type = xml.readNext();
        if (type == QXmlStreamReader::DTD) { // no answer needs one
            xml.raiseError();
            break;
        }
        if (type == QXmlStreamReader::StartElement) {
            const QString name = xml.name().toString(), space = xml.namespaceUri().toString();
            if (path.isEmpty())
                isAnswer = name == "multistatus"_L1 && space == dav;
            path << name;
            const auto text = [&] {
                path.removeLast();
                return xml.readElementText(QXmlStreamReader::IncludeChildElements);
            };
            if (name == "response"_L1 && space == dav) {
                one = props = {};
                code = 0;
                components = takes = canWrite = saysRights = false;
            } else if (name == "propstat"_L1) {
                props = {};
                code = 0;
            } else if (name == "href"_L1) {
                const QString value = text().trimmed();
                if (inside("current-user-principal"))
                    props.principal = value;
                else if (path.contains(QString::fromLatin1(kind.home)))
                    props.home = props.home.isEmpty() ? value : props.home;
                else if (!inside("propstat") && one.href.isEmpty())
                    one.href = value;
            } else if (name == "status"_L1) {
                const int value = text().section(u' ', 1, 1).toInt();
                (inside("propstat") ? code : one.code) = value;
            } else if (name == "getetag"_L1) {
                props.tag = cleanTag(text().toUtf8());
            } else if (name == "displayname"_L1) {
                props.name = text().simplified();
            } else if (name == "calendar-color"_L1) {
                props.color = text().trimmed();
            } else if (name == "sync-token"_L1 && space == dav) {
                const QString value = text().trimmed();
                if (inside("response"))
                    props.syncToken = value;
                else if (token)
                    *token = value;
            } else if (name == "getctag"_L1) {
                props.changeTag = text().trimmed();
            } else if (name.toLatin1() == kind.data && space == own) {
                props.data = text().toUtf8();
            } else if (inside("resourcetype")) {
                props.folder = props.folder || name == "collection"_L1;
                props.matches = props.matches || (name.toLatin1() == kind.type && space == own);
            } else if (name == "comp"_L1 && inside("supported-calendar-component-set")) {
                components = true;
                takes = takes || xml.attributes().value("name"_L1).toUtf8() == kind.component;
            } else if (inside("current-user-privilege-set")) {
                saysRights = true;
                canWrite = canWrite || ((name == "write"_L1 || name == "write-content"_L1 || name == "all"_L1) && space == dav);
            }
        } else if (type == QXmlStreamReader::EndElement) {
            if (!path.isEmpty())
                path.removeLast();
            if (xml.name() == "propstat"_L1 && (code == 0 || code == 200)) {
                const auto take = [](QString &to, const QString &from) { to = from.isEmpty() ? to : from; };
                take(one.tag, props.tag);
                take(one.name, props.name);
                take(one.color, props.color);
                take(one.syncToken, props.syncToken);
                take(one.changeTag, props.changeTag);
                take(one.principal, props.principal);
                take(one.home, props.home);
                if (!props.data.isEmpty())
                    one.data = props.data;
                one.folder = one.folder || props.folder;
                one.matches = one.matches || props.matches;
            } else if (xml.name() == "response"_L1 && !one.href.isEmpty()) {
                one.code = one.code ? one.code : 200;
                one.writable = !saysRights || canWrite;
                one.matches = one.matches && (kind.component.isEmpty() || !components || takes);
                out << one;
            }
        }
    }
    *ok = isAnswer && !xml.hasError();
    return *ok ? out : QList<File>();
}

void Dav::files(const QByteArray &method, const QUrl &url, const QByteArray &depth, const QByteArray &body, const std::function<void(const QList<File> &, const QString &, const Answer &)> &then)
{
    send(method, url, {{"Depth", depth}, {"Content-Type", "application/xml; charset=utf-8"}, {"Prefer", "return=minimal"}}, "<?xml version=\"1.0\" encoding=\"utf-8\"?>" + body, [this, then](const Answer &got) {
        Answer answer = got;
        QList<File> files;
        QString token;
        if (answer.ok()) {
            bool ok = false;
            files = read(m_kind, answer.body, &ok, &token);
            if (!ok || answer.code != 207) {
                files.clear();
                answer.code = 0; // the page of a hotel, or half of an answer
                answer.problem = tr("%1 didn't answer as a calendar server does.").arg(answer.url.host());
            }
        }
        then(files, token, answer);
    });
}

void Dav::discover(const std::function<void(const QString &, const QList<File> &, const Answer &)> &then)
{
    const QByteArray ask = "<d:propfind xmlns:d=\"DAV:\" xmlns:c=\"" + m_kind.space + "\"><d:prop><d:current-user-principal/><d:resourcetype/><c:" + m_kind.home + "/></d:prop></d:propfind>";
    QUrl known = m_url;
    known.setPath(u"/.well-known/"_s + QString::fromLatin1(m_kind.wellKnown));
    known.setQuery(QString());
    QUrl root = m_url;
    root.setPath(u"/"_s);
    root.setQuery(QString());
    auto places = std::make_shared<QList<QUrl>>(m_url.path().size() > 1 ? QList<QUrl>{m_url, known, root} : QList<QUrl>{known, m_url});
    auto next = std::make_shared<std::function<void(const Answer &)>>();
    const auto open = [this, then](const QUrl &home) {
        folders(home.toString(), [then, home](const QList<File> &all, const Answer &answer) { then(home.toString(), all, answer); });
    };
    *next = [=, this](const Answer &last) {
        if (places->isEmpty()) {
            Answer answer = last;
            if (answer.ok() || answer.code == 404 || answer.code == 405)
                answer.problem = tr("There are no calendars at this address.");
            answer.code = answer.ok() ? 0 : answer.code;
            const auto done = then;
            QMetaObject::invokeMethod(this, [next] { *next = {}; }, Qt::QueuedConnection); // it holds itself
            return done({}, {}, answer);
        }
        const QUrl here = places->takeFirst();
        files("PROPFIND", here, "0", ask, [=, this](const QList<File> &all, const QString &, const Answer &answer) {
            if (answer.code == 401 || (answer.code == 0 && places->isEmpty())) {
                places->clear();
                return (*next)(answer);
            }
            for (const File &one : all) {
                if (!one.home.isEmpty())
                    return open(resolve(one.home, answer.url));
                if (one.principal.isEmpty())
                    continue;
                return files("PROPFIND", resolve(one.principal, answer.url), "0", ask, [=, this](const QList<File> &his, const QString &, const Answer &reply) {
                    for (const File &two : his)
                        if (!two.home.isEmpty())
                            return open(resolve(two.home, reply.url));
                    (*next)(reply);
                });
            }
            // an address of one calendar, on a server that doesn't say more
            for (const File &one : all)
                if (one.matches)
                    return open(answer.url);
            (*next)(answer);
        });
    };
    (*next)({});
}

QByteArray Dav::describe() const
{
    return "<d:propfind xmlns:d=\"DAV:\" xmlns:c=\"" + m_kind.space + "\" xmlns:s=\"http://calendarserver.org/ns/\" xmlns:a=\"http://apple.com/ns/ical/\"><d:prop><d:resourcetype/><d:displayname/><d:current-user-privilege-set/><d:sync-token/><s:getctag/>"
        "<a:calendar-color/><c:supported-calendar-component-set/></d:prop></d:propfind>";
}

void Dav::folders(const QString &home, const std::function<void(const QList<File> &, const Answer &)> &then)
{
    files("PROPFIND", QUrl(home), "1", describe(), [this, then](const QList<File> &all, const QString &, const Answer &answer) {
        QList<File> out;
        for (File one : all)
            if (one.matches && one.code == 200) {
                one.href = resolve(one.href, answer.url).toString();
                out << one;
            }
        then(out, answer);
    });
}

void Dav::folder(const QUrl &url, const std::function<void(const File &, const Answer &)> &then)
{
    files("PROPFIND", url, "0", describe(), [then](const QList<File> &all, const QString &, const Answer &answer) { then(all.value(0), answer); });
}

namespace
{
QList<Dav::File> members(QList<Dav::File> files, const QUrl &folder) // without the folder itself, and others in it
{
    files.removeIf([&](const Dav::File &one) {
        const auto path = [](const QUrl &url) { return url.path(QUrl::FullyDecoded); };
        return one.folder || path(folder.resolved(QUrl(one.href))) == path(folder) || one.href.endsWith(u'/');
    });
    return files;
}
}

void Dav::list(const QUrl &folder, const std::function<void(const QList<File> &, const Answer &)> &then)
{
    files("PROPFIND", folder, "1", "<d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/><d:resourcetype/></d:prop></d:propfind>", [then, folder](const QList<File> &all, const QString &, const Answer &answer) { then(members(all, folder), answer); });
}

void Dav::changes(const QUrl &folder, const QString &token, const std::function<void(const QList<File> &, const QString &, const Answer &)> &then)
{
    const QByteArray ask = "<d:sync-collection xmlns:d=\"DAV:\"><d:sync-token>" + quote(token) + "</d:sync-token><d:sync-level>1</d:sync-level><d:prop><d:getetag/></d:prop></d:sync-collection>";
    files("REPORT", folder, "0", ask, [=, this](const QList<File> &all, const QString &next, const Answer &answer) {
        // the folder itself with 507: there is more
        const bool more = std::any_of(all.begin(), all.end(), [](const File &one) { return one.code == 507; });
        QList<File> some = members(all, folder);
        some.removeIf([](const File &one) { return one.code == 507; });
        if (!answer.ok() || !more || next.isEmpty() || next == token)
            return then(some, next, answer);
        changes(folder, next, [then, some](const QList<File> &rest, const QString &last, const Answer &reply) { then(some + rest, last, reply); });
    });
}

void Dav::fetch(const QUrl &folder, const QStringList &hrefs, const std::function<void(const QList<File> &, const Answer &)> &then)
{
    QByteArray ask = "<c:" + m_kind.multiget + " xmlns:d=\"DAV:\" xmlns:c=\"" + m_kind.space + "\"><d:prop><d:getetag/><c:" + m_kind.data + "/></d:prop>";
    for (const QString &href : hrefs)
        ask += "<d:href>" + quote(href) + "</d:href>";
    files("REPORT", folder, "1", ask + "</c:" + m_kind.multiget + '>', [then](const QList<File> &all, const QString &, const Answer &answer) { then(all, answer); });
}
