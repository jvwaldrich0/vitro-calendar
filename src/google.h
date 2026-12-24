// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dav.h"

#include <QTcpServer>
#include <QTimer>

// The sign-in is the one of Dynamic Island, with more to ask for.
// What of Google isn't CalDAV: signing in (OAuth 2.0 for desktop apps, with PKCE), and which calendars there are.
class Google : public QObject
{
    Q_OBJECT

public:
    struct Places { // only the tests give others: no setting can send a token elsewhere
        QString auth = QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth"), token = QStringLiteral("https://oauth2.googleapis.com/token"), revoke = QStringLiteral("https://oauth2.googleapis.com/revoke"),
            list = QStringLiteral("https://www.googleapis.com/calendar/v3/users/me/calendarList"), dav = QStringLiteral("https://apidata.googleusercontent.com/caldav/v2/");
    };
    struct Client { // it belongs to the person, as this app has none
        QString id, secret, problem;
        static Client read(const QByteArray &json); // the file that Google gives
    };
    struct Grant {
        QString access, refresh;
        int lasts = 0; // seconds
        bool writes = true; // or it may only look
        Dav::Answer answer; // code 401: only signing in again helps
    };
    using Granted = std::function<void(const Grant &)>;

    explicit Google(const Places &places, QObject *parent = nullptr);
    QUrl begin(const Client &client, const QString &user, bool look, const Granted &then); // to open in the browser; empty when it isn't possible
    void stop(); // nobody waits for the browser any more
    static QUrl enable(const QString &client); // the page of its project with the switch
    void refresh(const Client &client, const QString &token, const Granted &then);
    void calendars(const QString &access, const std::function<void(const QList<Dav::File> &all, const QString &user, const Dav::Answer &answer)> &then);
    void revoke(const QString &token, const std::function<void(bool ok)> &then);
    static void judge(Dav::Answer &answer); // what an error of Google means
    QUrl home() const { return QUrl(m_places.dav); }

private:
    void grant(const QList<QPair<QString, QString>> &fields, bool first, bool look, const Granted &then);
    void page(const QString &access, const QString &next, int left, QList<Dav::File> some, const QString &user, const std::function<void(const QList<Dav::File> &, const QString &, const Dav::Answer &)> &then);
    void visit(QTcpSocket *socket, const QByteArray &line);
    const Places m_places;
    Dav m_door, m_list;
    std::unique_ptr<QTcpServer> m_waiting;
    QTimer m_patience;
    Client m_client;
    bool m_look = false;
    QString m_state, m_verifier, m_back;
    Granted m_then;
};
