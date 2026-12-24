// SPDX-License-Identifier: GPL-3.0-or-later
// What the tests have in the place of the clock, the keyring, the desktop and a server.
#pragma once

#include "bell.h"
#include "sync.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMap>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QCryptographicHash>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

class FakeClock : public Clock
{
public:
    qint64 now = 1'766'570'400'000; // 2025-12-24 10:00 UTC
    qint64 up = 1'000'000;
    QTimeZone where{"America/Sao_Paulo"};
    qint64 atWall = 0, atBoot = 0;
    qint64 wall() const override { return now; }
    qint64 boot() const override { return up; }
    QString bootId() const override { return u"boot"_s; }
    QTimeZone zone() const override { return where; }
    void wake(qint64 wall, qint64 boot) override
    {
        atWall = wall;
        atBoot = boot;
    }
    void set(const QString &local) { now = QDateTime(QDate::fromString(local.left(10), Qt::ISODate), QTime::fromString(local.mid(11), local.size() > 16 ? u"HH:mm:ss"_s : u"HH:mm"_s), where).toMSecsSinceEpoch(); }
    void go(qint64 ms) // like the real one: it wakes at each moment that was asked for
    {
        const qint64 end = up + ms;
        for (int i = 0; i < 100'000; ++i) {
            qint64 step = end - up;
            if (atWall)
                step = qMin(step, atWall - now);
            if (atBoot)
                step = qMin(step, atBoot - up);
            step = qMax<qint64>(step, 0);
            now += step;
            up += step;
            const bool due = (atWall && now >= atWall) || (atBoot && up >= atBoot);
            if (due) {
                atWall = atBoot = 0;
                Q_EMIT woke();
                QCoreApplication::processEvents();
            }
            if (up >= end && !(atWall && atWall <= now) && !(atBoot && atBoot <= up))
                return;
        }
        qFatal("it never gets quiet");
    }
    void sleep(qint64 ms) // suspended: nothing runs, and then it is told
    {
        now += ms;
        up += ms;
        Q_EMIT woke();
        QCoreApplication::processEvents();
    }
};

class FakeSecrets : public Secrets
{
public:
    QHash<QString, QString> all;
    QString broken;
    void read(const QString &id, const std::function<void(const QString &, const QString &)> &then) override
    {
        QMetaObject::invokeMethod(this, [=, this] { then(all.value(id), broken); }, Qt::QueuedConnection);
    }
    void write(const QString &id, const QString &, const QString &value, const std::function<void(const QString &)> &then) override
    {
        if (broken.isEmpty())
            all[id] = value;
        QMetaObject::invokeMethod(this, [=, this] { then(broken); }, Qt::QueuedConnection);
    }
    void remove(const QString &id) override { all.remove(id); }
};

class FakeTeller : public Teller
{
public:
    QList<QPair<qint64, Note>> told; // when and what
    QStringList ids, closed;
    bool there = true;
    FakeClock *clock = nullptr;
    void show(const QString &id, const Note &note, const std::function<void(bool)> &then) override
    {
        if (there) {
            told.append({clock->now, note});
            ids << id;
        }
        QMetaObject::invokeMethod(this, [then, yes = there] { then(yes); }, Qt::QueuedConnection);
    }
    void close(const QString &id) override { closed << id; }
    QStringList titles() const
    {
        QStringList out;
        for (const auto &[at, note] : told)
            out << note.title;
        return out;
    }
};

// The same tests with the ways of Google: AS_GOOGLE=1
inline const bool AsGoogle = qEnvironmentVariableIsSet("AS_GOOGLE");
inline const QByteArray Work = AsGoogle ? "/caldav/v2/me%40example.org/events/" : "/cal/work/";

inline QByteArray ics(const QByteArray &lines)
{
    QByteArray body = lines.trimmed();
    body.replace("\r\n", "\n").replace('\n', "\r\n");
    return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//test//EN\r\nBEGIN:VEVENT\r\nDTSTAMP:20250101T000000Z\r\n" + body + "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
}

// A small CalDAV server that can be told to misbehave.
class Server : public QTcpServer
{
public:
    struct File { QByteArray tag, data; int since = 0; bool gone = false; };
    QMap<QByteArray, File> files; // of the calendar at Work
    int revision = 1, oldest = 0; // tokens of before `oldest` were forgotten
    bool hasSync = true, hasTags = true, weak = false, tagOnPut = true, rewrites = false, calendar = true, writable = true, multiget = true, wrongPassword = false;
    bool google = AsGoogle; // it takes tokens, forgets about If-None-Match, and says 403 without a word
    int allowed = 0, lasts = 3600, gives = 0; // access tokens: the last one, and for how long; gives: another code instead
    bool revoked = false, rotates = false; // the sign-in isn't good any more; a new one each time
    QByteArray refresh = "refresh-1", scope = "https://www.googleapis.com/auth/calendar", role = "owner", color = "#112233", name = "Work", challenge, form, more; // more: other calendars
    QUrl asks; // what the browser would open
    int page = 0; // so many changes at once
    QByteArray extra; // more calendars, or something else, in the list of the home
    // called before anything else: true when it answered by itself
    std::function<bool(QTcpSocket *, const QByteArray &method, const QByteArray &path, const QByteArray &body)> trick;
    QList<QByteArray> log;
    QHash<QByteArray, QByteArray> last; // headers of the last request

    Server()
    {
        if (!listen(QHostAddress::LocalHost))
            qFatal("no port");
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::readyRead, this, [this, s, buffer] {
                    *buffer += s->readAll();
                    while (one(s, *buffer)) { }
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    void off() // also who is connected already
    {
        close();
        const auto all = findChildren<QTcpSocket *>();
        for (QTcpSocket *one : all)
            one->abort();
    }
    QString url(const QString &path = u"/"_s) const { return u"http://127.0.0.1:%1%2"_s.arg(serverPort()).arg(path); }
    Google::Places places() const { return {url(u"/auth"_s), url(u"/token"_s), url(u"/revoke"_s), url(u"/list"_s), url(u"/caldav/v2/"_s)}; }
    void put(const QByteArray &name, const QByteArray &data)
    {
        File &file = files[Work + name];
        ++revision;
        file = {"\"" + QByteArray::number(revision) + "\"", data, revision, false};
    }
    void drop(const QByteArray &name)
    {
        File &file = files[Work + name];
        file.gone = true;
        file.since = ++revision;
    }
    QByteArray data(const QByteArray &name) const { return files.value(Work + name).gone ? QByteArray() : files.value(Work + name).data; }
    int count() const { return int(std::count_if(files.begin(), files.end(), [](const File &one) { return !one.gone; })); }
    int asked(const QByteArray &method) const { return int(std::count_if(log.begin(), log.end(), [&](const QByteArray &one) { return one.startsWith(method + ' '); })); }

    static void say(QTcpSocket *s, int code, const QByteArray &body = {}, const QByteArray &headers = {}, const QByteArray &type = "application/xml")
    {
        s->write("HTTP/1.1 " + QByteArray::number(code) + " X\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body);
        s->flush();
    }
    static QByteArray multi(const QByteArray &inside) { return "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\" xmlns:s=\"http://calendarserver.org/ns/\" xmlns:a=\"http://apple.com/ns/ical/\">" + inside + "</d:multistatus>"; }

private:
    QByteArray tagOf(const File &file) const { return !hasTags ? QByteArray() : weak ? "W/" + file.tag : file.tag; }
    QByteArray response(const QByteArray &href, const File &file, bool withData) const
    {
        if (file.gone)
            return "<d:response><d:href>" + href + "</d:href><d:status>HTTP/1.1 404 Not Found</d:status></d:response>";
        return "<d:response><d:href>" + href + "</d:href><d:propstat><d:prop>" + (hasTags ? "<d:getetag>" + tagOf(file).replace("\"", "&quot;") + "</d:getetag>" : QByteArray()) + (withData ? "<c:calendar-data>" + QString::fromUtf8(file.data).toHtmlEscaped().toUtf8().replace("\r", "&#13;") + "</c:calendar-data>" : QByteArray())
            + "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
    }
    QByteArray folder() const
    {
        return "<d:response><d:href>" + Work + "</d:href><d:propstat><d:prop><d:resourcetype><d:collection/><c:calendar/></d:resourcetype><d:displayname>Work</d:displayname><a:calendar-color>#112233FF</a:calendar-color>" + (hasSync ? "<d:sync-token>t" + QByteArray::number(revision) + "</d:sync-token>" : QByteArray())
            + "<s:getctag>c" + QByteArray::number(revision) + "</s:getctag><d:current-user-privilege-set><d:privilege><d:read/></d:privilege>" + (writable ? "<d:privilege><d:write/></d:privilege>" : "")
            + "</d:current-user-privilege-set><c:supported-calendar-component-set><c:comp name=\"VEVENT\"/></c:supported-calendar-component-set></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
    }
    bool one(QTcpSocket *s, QByteArray &buffer)
    {
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return false;
        const QList<QByteArray> lines = buffer.left(end).split('\n');
        QHash<QByteArray, QByteArray> headers;
        for (const QByteArray &line : lines.mid(1))
            headers[line.left(line.indexOf(':')).trimmed().toLower()] = line.mid(line.indexOf(':') + 1).trimmed();
        const int size = headers.value("content-length").toInt();
        if (buffer.size() < end + 4 + size)
            return false;
        const QByteArray body = buffer.mid(end + 4, size), method = lines[0].split(' ')[0], path = lines[0].split(' ').value(1).replace("me@", "me%40"); // the same in an address
        buffer = buffer.mid(end + 4 + size);
        last = headers;
        if (google)
            return atGoogle(s, method, path, body, headers);
        const QByteArray who = QByteArray::fromBase64(headers.value("authorization").mid(6));
        if (path.startsWith("/open/") || path.startsWith("/feed")) {
            log << method + ' ' + path;
            if (!trick || !trick(s, method, path, body))
                say(s, 404);
            return true;
        }
        if (who != "me:secret" || wrongPassword) {
            if (!who.isEmpty())
                log << "WRONG " + path;
            say(s, 401, {}, "WWW-Authenticate: Basic realm=\"x\"\r\n");
            return true;
        }
        log << method + ' ' + path;
        if (trick && trick(s, method, path, body))
            return true;
        handle(s, method, path, body, headers);
        return true;
    }
    bool atGoogle(QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &body, const QHash<QByteArray, QByteArray> &headers)
    {
        log << method + ' ' + path;
        const auto json = [&](int code, const QByteArray &what) { say(s, code, what, {}, "application/json"); };
        if (trick && trick(s, method, path, body))
            return true;
        if (path == "/token") {
            form = body;
            const QUrlQuery query(QString::fromLatin1(body));
            const auto value = [&](const char *key) { return query.queryItemValue(QLatin1StringView(key), QUrl::FullyDecoded).toUtf8(); };
            const bool first = value("grant_type") == "authorization_code";
            if (value("client_id") != "77-app.example" || value("client_secret") != "hush")
                json(401, "{\"error\":\"invalid_client\"}");
            else if (first ? value("code") != "4/code" || QCryptographicHash::hash(value("code_verifier"), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) != challenge : revoked || value("refresh_token") != refresh)
                json(400, "{\"error\":\"invalid_grant\"}");
            else {
                if (first)
                    revoked = false;
                if (first || rotates)
                    refresh = "refresh-" + QByteArray::number(++allowed);
                json(200, "{\"access_token\":\"access-" + QByteArray::number(++allowed) + "\",\"expires_in\":" + QByteArray::number(lasts) + ",\"scope\":\"" + scope + "\",\"token_type\":\"Bearer\"" + (first || rotates ? ",\"refresh_token\":\"" + refresh + '"' : QByteArray()) + '}');
            }
            return true;
        }
        if (path.startsWith("/revoke?token=")) {
            revoked = path.mid(14) == refresh || revoked;
            json(revoked ? 200 : 400, "{}");
            return true;
        }
        if (gives || revoked || headers.value("authorization") != "Bearer access-" + QByteArray::number(allowed)) {
            say(s, gives ? gives : 401);
            return true;
        }
        if (path.startsWith("/list?")) {
            const bool next = path.contains("pageToken=2");
            const QByteArray own = !calendar ? QByteArray() : "{\"id\":\"me@example.org\",\"summary\":\"" + name + "\",\"backgroundColor\":\"" + color + "\",\"accessRole\":\"" + (writable ? role : "reader") + "\",\"selected\":true,\"primary\":true}";
            json(200, next ? "{\"items\":[" + more + "]}" : "{\"items\":[" + own + ']' + (more.isEmpty() ? QByteArray() : ",\"nextPageToken\":\"2\"") + '}');
            return true;
        }
        QHash<QByteArray, QByteArray> known = headers;
        known.remove("if-none-match");
        if (!path.startsWith(Work))
            say(s, 404);
        else
            handle(s, method, path, body, known);
        return true;
    }
    void handle(QTcpSocket *s, const QByteArray &method, const QByteArray &path, const QByteArray &body, const QHash<QByteArray, QByteArray> &headers)
    {
        if (method == "PROPFIND" && path == "/.well-known/caldav")
            return say(s, 301, {}, "Location: /dav/\r\n");
        if (method == "PROPFIND" && path == "/dav/")
            return say(s, 207, multi("<d:response><d:href>/dav/</d:href><d:propstat><d:prop><d:current-user-principal><d:href>/me/</d:href></d:current-user-principal></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"));
        if (method == "PROPFIND" && path == "/me/")
            return say(s, 207, multi("<d:response><d:href>/me/</d:href><d:propstat><d:prop><c:calendar-home-set><d:href>/cal/</d:href></c:calendar-home-set></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"));
        if (method == "PROPFIND" && path == "/cal/")
            return say(s, 207, multi("<d:response><d:href>/cal/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>" + (calendar ? folder() : QByteArray()) + extra));
        if (path == Work && !calendar)
            return say(s, 404);
        if (method == "PROPFIND" && path == Work) {
            QByteArray all = folder();
            for (auto it = files.cbegin(); it != files.cend(); ++it)
                if (!it->gone && last.value("depth") != "0")
                    all += response(it.key(), *it, false);
            return say(s, 207, multi(all));
        }
        if (method == "REPORT" && body.contains("sync-collection")) {
            const int from = body.mid(body.indexOf("<d:sync-token>t") + 15).split('<')[0].toInt();
            if (from < oldest)
                return say(s, 403, "<d:error xmlns:d=\"DAV:\"><d:valid-sync-token/></d:error>");
            QList<QPair<int, QByteArray>> all;
            for (auto it = files.cbegin(); it != files.cend(); ++it)
                if (it->since > from)
                    all.append({it->since, response(it.key(), *it, false)});
            std::sort(all.begin(), all.end());
            QByteArray out;
            int upTo = revision;
            for (int i = 0; i < all.size(); ++i) {
                if (page && i == page) {
                    out += "<d:response><d:href>" + Work + "</d:href><d:status>HTTP/1.1 507 Insufficient Storage</d:status></d:response>";
                    upTo = all[i - 1].first;
                    break;
                }
                out += all[i].second;
            }
            return say(s, 207, multi(out + "<d:sync-token>t" + QByteArray::number(upTo) + "</d:sync-token>"));
        }
        if (method == "REPORT") {
            if (!multiget)
                return say(s, google ? 400 : 403);
            QByteArray out;
            static const QRegularExpression href(u"<d:href>([^<]*)</d:href>"_s);
            for (auto it = href.globalMatch(QString::fromUtf8(body)); it.hasNext();) {
                const QByteArray name = it.next().captured(1).toUtf8().replace("me@", "me%40");
                out += response(name, files.value(name, {{}, {}, 0, true}), true);
            }
            return say(s, 207, multi(out));
        }
        const bool there = files.contains(path) && !files[path].gone;
        if (method == "GET")
            return there ? say(s, 200, files[path].data, hasTags ? "ETag: " + tagOf(files[path]) + "\r\n" : QByteArray(), "text/calendar") : say(s, 404);
        const QByteArray match = headers.value("if-match");
        if ((!match.isEmpty() && (!there || match != files[path].tag)) || (there && headers.value("if-none-match") == "*"))
            return say(s, 412);
        if (!writable)
            return say(s, 403);
        if (method == "DELETE") {
            if (!there)
                return say(s, 404);
            drop(path.mid(Work.size()));
            return say(s, 204);
        }
        if (method == "PUT") {
            QByteArray data = body;
            if (rewrites)
                data.replace("END:VEVENT", "X-SERVER:was here\r\nEND:VEVENT");
            put(path.mid(Work.size()), data);
            return say(s, there ? 204 : 201, {}, tagOnPut && hasTags && !rewrites ? "ETag: " + tagOf(files[path]) + "\r\n" : QByteArray());
        }
        say(s, 405);
    }
};
