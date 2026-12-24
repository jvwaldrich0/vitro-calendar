// SPDX-License-Identifier: GPL-3.0-or-later
#include "google.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace
{
// It has the calendars, their colors and their events, read and write. The smaller ones aren't documented for CalDAV.
const QString Scope = u"https://www.googleapis.com/auth/calendar"_s, ScopeLook = Scope + u".readonly"_s; // when a company doesn't allow more
constexpr qsizetype MostLine = 8000;

QString secret() // 43 letters
{
    quint32 bytes[8];
    QRandomGenerator::system()->fillRange(bytes);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(bytes), sizeof bytes).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QByteArray form(const QList<QPair<QString, QString>> &fields)
{
    QByteArray out;
    for (const auto &[name, value] : fields)
        if (!value.isEmpty()) // a client can be without a secret
            out += (out.isEmpty() ? "" : "&") + QUrl::toPercentEncoding(name) + '=' + QUrl::toPercentEncoding(value);
    return out;
}
}

Google::Client Google::Client::read(const QByteArray &json)
{
    const QJsonObject all = QJsonDocument::fromJson(json).object(), own = all.value("installed"_L1).toObject();
    if (all.contains("web"_L1))
        return {{}, {}, tr("This client is for a web site. Create one of the type “Desktop app”.")};
    Client out{own.value("client_id"_L1).toString().trimmed(), own.value("client_secret"_L1).toString().trimmed(), {}};
    if (out.id.isEmpty())
        out.problem = tr("This isn't the file of a client ID from Google.");
    return out;
}

Google::Google(const Places &places, QObject *parent)
    : QObject(parent)
    , m_places(places)
    , m_door(Dav::Calendars)
    , m_list(Dav::Calendars)
{
    m_door.setServer(QUrl(places.token), {}, {}, false);
    m_list.setServer(QUrl(places.list), {}, {}, false);
    m_patience.setSingleShot(true);
    m_patience.setInterval(std::chrono::minutes(10));
    connect(&m_patience, &QTimer::timeout, this, [this] {
        const Granted then = std::exchange(m_then, {});
        stop();
        Grant late;
        late.answer.problem = tr("Nobody signed in within ten minutes.");
        if (then)
            then(late);
    });
}

void Google::judge(Dav::Answer &answer)
{
    if (answer.ok())
        return;
    const auto says = [&](const char *what) { return answer.body.contains(what); };
    if (answer.code == 401 || (answer.code == 403 && (says("insufficientPermissions") || says("ACCESS_TOKEN_SCOPE_INSUFFICIENT")))) {
        answer.code = 401;
        answer.problem = tr("Google doesn't accept the sign-in any more. Sign in again: the changes made here wait.");
    } else if (answer.code == 403 && (says("accessNotConfigured") || says("SERVICE_DISABLED"))) {
        answer.denied = answer.off = true;
        answer.problem = tr("The CalDAV API and the Google Calendar API have to be enabled in your project of Google Cloud.");
    } else if (answer.code == 403 && !says("valid-sync-token")) { // its CalDAV says this without a word when there are too many requests
        answer.denied = true;
        answer.problem = tr("Google doesn't allow this now. It is tried again later.");
    } else if (answer.code == 429) {
        answer.problem = tr("Google asks to wait. It is tried again later.");
    }
}

// ---- Signing in

QUrl Google::begin(const Client &client, const QString &user, bool look, const Granted &then)
{
    stop();
    m_waiting = std::make_unique<QTcpServer>();
    if (!m_waiting->listen(QHostAddress::LocalHost))
        return {};
    connect(m_waiting.get(), &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_waiting->nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(std::chrono::seconds(20), socket, &QTcpSocket::abort);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                const QByteArray got = socket->peek(MostLine);
                const qsizetype end = got.indexOf("\r\n\r\n");
                if (end >= 0 && socket->property("read").isNull()) {
                    socket->setProperty("read", true);
                    visit(socket, got.left(got.indexOf('\r')));
                } else if (got.size() >= MostLine) {
                    socket->abort();
                }
            });
        }
    });
    m_client = client;
    m_then = then;
    m_look = look;
    m_state = secret();
    m_verifier = secret();
    m_back = u"http://127.0.0.1:%1"_s.arg(m_waiting->serverPort());
    m_patience.start();
    QList<QPair<QString, QString>> fields{{u"client_id"_s, client.id}, {u"redirect_uri"_s, m_back}, {u"response_type"_s, u"code"_s}, {u"scope"_s, look ? ScopeLook : Scope}, {u"state"_s, m_state},
        {u"code_challenge"_s, QString::fromLatin1(QCryptographicHash::hash(m_verifier.toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals))}, {u"code_challenge_method"_s, u"S256"_s},
        {u"access_type"_s, u"offline"_s}, {u"prompt"_s, u"consent"_s}}; // both, or it doesn't always give a sign-in that lasts
    if (!user.isEmpty())
        fields.append({u"login_hint"_s, user});
    return QUrl::fromEncoded(m_places.auth.toLatin1() + '?' + form(fields));
}

void Google::stop()
{
    m_patience.stop();
    m_then = {};
    m_state.clear();
    m_verifier.clear();
    if (m_waiting) {
        m_waiting->close();
        m_waiting.release()->deleteLater(); // perhaps it is the one that is calling, and its last page is on the way
    }
}

// Anybody on this computer can knock here, and any page in the browser: only who knows the state is listened to.
void Google::visit(QTcpSocket *socket, const QByteArray &line)
{
    const QList<QByteArray> words = line.split(' ');
    const QUrl url = QUrl::fromEncoded(m_back.toLatin1() + words.value(1));
    const QUrlQuery query(url);
    const auto value = [&](const QString &name) { return query.queryItemValue(name, QUrl::FullyDecoded); };
    const auto say = [&](int code, const QString &text) {
        const QByteArray page = "<!doctype html><meta charset=utf-8><meta name=viewport content=\"width=device-width\"><meta name=color-scheme content=\"light dark\"><title>Vitro Calendar</title><body style=\"font:18px system-ui;display:grid;place-items:center;min-height:90vh;margin:0\"><p>"
            + text.toHtmlEscaped().toUtf8();
        socket->write("HTTP/1.1 " + QByteArray::number(code) + " Vitro\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + QByteArray::number(page.size()) + "\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'\r\n\r\n" + page);
        socket->setParent(this); // the page still goes out when nobody listens any more
        socket->disconnectFromHost();
    };
    if (words.value(0) != "GET" || url.path().size() > 1 || m_state.isEmpty() || value(u"state"_s) != m_state)
        return say(400, tr("This isn't the answer that Vitro Calendar waits for."));
    const QString code = value(u"code"_s), error = value(u"error"_s);
    if (code.isEmpty() && error.isEmpty())
        return say(400, tr("This isn't the answer that Vitro Calendar waits for."));
    say(200, code.isEmpty() ? tr("Nothing was connected. You can close this page.") : tr("You can close this page and go back to Vitro Calendar."));
    const Granted then = std::exchange(m_then, {});
    const QString verifier = m_verifier, back = m_back;
    const Client client = m_client;
    const bool look = m_look;
    stop(); // one answer is enough
    if (!code.isEmpty())
        return grant({{u"client_id"_s, client.id}, {u"client_secret"_s, client.secret}, {u"code"_s, code}, {u"code_verifier"_s, verifier}, {u"grant_type"_s, u"authorization_code"_s}, {u"redirect_uri"_s, back}}, true, look, then);
    Grant no;
    no.answer.problem = error == "admin_policy_enforced"_L1 ? tr("The administrator of this account doesn't allow it.") : error == "access_denied"_L1 ? tr("Access to the calendars wasn't allowed.") : tr("Google answered: %1").arg(error.left(100));
    then(no);
}

void Google::refresh(const Client &client, const QString &token, const Granted &then)
{
    grant({{u"client_id"_s, client.id}, {u"client_secret"_s, client.secret}, {u"grant_type"_s, u"refresh_token"_s}, {u"refresh_token"_s, token}}, false, false, then);
}

void Google::grant(const QList<QPair<QString, QString>> &fields, bool first, bool look, const Granted &then)
{
    m_door.send("POST", QUrl(m_places.token), {{"Content-Type", "application/x-www-form-urlencoded"}}, form(fields), [=](const Dav::Answer &answer) {
        const QJsonObject said = QJsonDocument::fromJson(answer.body).object();
        const QString error = said.value("error"_L1).toString();
        const QStringList may = said.value("scope"_L1).toString(look ? ScopeLook : Scope).split(u' '); // its page lets the person take some out
        Grant out{said.value("access_token"_L1).toString(), said.value("refresh_token"_L1).toString(), said.value("expires_in"_L1).toInt(3600), may.contains(Scope), answer};
        out.answer.body.clear(); // it has the tokens
        if (error == "invalid_grant"_L1 || error == "admin_policy_enforced"_L1) {
            out.answer.code = 401;
            out.answer.problem = tr("Google doesn't accept the sign-in any more. Sign in again: the changes made here wait.");
        } else if (error == "invalid_client"_L1 || error == "deleted_client"_L1 || error == "unauthorized_client"_L1) {
            out.answer.code = 401;
            out.answer.problem = tr("Google doesn't know this client ID with this secret.");
        } else if (!error.isEmpty()) {
            out.answer.problem = tr("Google answered: %1").arg(error.left(100));
        } else if (answer.ok() && (out.access.isEmpty() || (first && out.refresh.isEmpty()))) {
            out.answer.code = 0;
            out.answer.problem = tr("The answer of Google can't be understood.");
        } else if (answer.ok() && !may.contains(Scope) && !may.contains(ScopeLook)) {
            out.answer.code = 401;
            out.answer.problem = tr("Access to the calendars wasn't allowed.");
        }
        then(out);
    });
}

QUrl Google::enable(const QString &client)
{
    QUrl url(u"https://console.cloud.google.com/apis/library/caldav.googleapis.com"_s);
    const QString project = client.section(u'-', 0, 0);
    if (!project.isEmpty() && std::all_of(project.begin(), project.end(), [](QChar c) { return c >= u'0' && c <= u'9'; }))
        url.setQuery(u"project="_s + project);
    return url;
}

void Google::revoke(const QString &token, const std::function<void(bool)> &then)
{
    m_door.send("POST", QUrl::fromEncoded(m_places.revoke.toLatin1() + '?' + form({{u"token"_s, token}})), {{"Content-Type", "application/x-www-form-urlencoded"}}, {}, [then](const Dav::Answer &answer) {
        then(answer.ok() || (answer.code == 400 && answer.body.contains("invalid_token"))); // it was over already
    });
}

// ---- The calendars

void Google::calendars(const QString &access, const std::function<void(const QList<Dav::File> &, const QString &, const Dav::Answer &)> &then)
{
    page(access, {}, 40, {}, {}, then);
}

void Google::page(const QString &access, const QString &next, int left, QList<Dav::File> some, const QString &user, const std::function<void(const QList<Dav::File> &, const QString &, const Dav::Answer &)> &then)
{
    m_list.send("GET", QUrl::fromEncoded(m_places.list.toLatin1() + "?maxResults=250" + (next.isEmpty() ? QByteArray() : "&pageToken=" + QUrl::toPercentEncoding(next))), {{"Authorization", "Bearer " + access.toLatin1()}, {"Accept", "application/json"}}, {}, [=, this](const Dav::Answer &got) mutable {
        Dav::Answer answer = got;
        judge(answer);
        const QJsonObject said = QJsonDocument::fromJson(answer.body).object();
        if (answer.ok() && !said.value("items"_L1).isArray()) {
            answer.code = 0;
            answer.problem = tr("The answer of Google can't be understood.");
        }
        if (!answer.ok())
            return then({}, {}, answer);
        QString who = user;
        const QJsonArray items = said.value("items"_L1).toArray();
        for (const auto &one : items) {
            const QString id = one["id"_L1].toString(), role = one["accessRole"_L1].toString();
            if (one["primary"_L1].toBool())
                who = id;
            if (id.isEmpty() || one["deleted"_L1].toBool() || role == "freeBusyReader"_L1)
                continue;
            Dav::File file;
            file.href = m_places.dav + QString::fromLatin1(QUrl::toPercentEncoding(id)) + u"/events/"_s;
            file.name = one["summaryOverride"_L1].toString(one["summary"_L1].toString()).simplified();
            file.color = one["backgroundColor"_L1].toString();
            file.matches = file.folder = true;
            file.writable = role == "owner"_L1 || role.startsWith("writer"_L1);
            file.shown = one["selected"_L1].toBool();
            some << file;
        }
        const QString more = said.value("nextPageToken"_L1).toString();
        if (more.isEmpty() || more == next || left <= 0)
            return then(some, who, answer);
        page(access, more, left - 1, some, who, then);
    });
}
