// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QUrl>
#include <functional>

// One server with folders of small files (WebDAV), and how its calendars are found. It knows nothing of events:
// with another Kind it is for address books.
class Dav : public QObject
{
    Q_OBJECT

public:
    struct Kind {
        QByteArray wellKnown, space, home, type, data, multiget;
        QByteArray component; // only folders that take these, empty for all
    };
    static const Kind Calendars;

    struct Answer {
        int code = 0; // 0: there was none, see problem
        QString problem; // in words, for anything that isn't 2xx
        QByteArray body;
        QUrl url; // after what was moved
        QString tag;
        QByteArray modified;
        int wait = 0; // seconds, when the server says so
        bool denied = false, off = false; // now, but perhaps not later; off: until the person switches something on
        bool ok() const { return code >= 200 && code < 300; }
        bool sure() const { return !denied && code >= 400 && code < 500 && code != 401 && code != 407 && code != 408 && code != 421 && code != 423 && code != 425 && code != 429; } // it won't change its mind
    };
    using Then = std::function<void(const Answer &)>;
    struct File { // or folder, of an answer
        QString href;
        int code = 0; // of itself, 200 without one
        QString tag, name, color, syncToken, changeTag;
        QByteArray data;
        bool matches = false, writable = true; // a folder of the kind
        QString principal, home;
        bool folder = false, shown = true;
    };

    explicit Dav(const Kind &kind, QObject *parent = nullptr);
    // Plain: without encryption, which it refuses otherwise, except on this computer
    void setServer(const QUrl &url, const QString &user, const QString &password, bool plain);
    void setToken(const QUrl &url, const QString &token, const std::function<void(Answer &)> &judge); // instead of a password, and only for this very host
    QUrl server() const { return m_url; }
    void cancel(); // no answer comes any more
    static QUrl address(const QString &typed); // "cloud.example.org" too
    static bool safe(const QUrl &url); // encrypted, or this computer
    bool allowed(const QUrl &url) const; // the password may go there

    void send(const QByteArray &method, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, const QByteArray &body, const Then &then);
    QUrl resolve(const QString &href, const QUrl &from) const { return from.resolved(QUrl(href)); }

    void discover(const std::function<void(const QString &home, const QList<File> &folders, const Answer &last)> &then);
    void folders(const QString &home, const std::function<void(const QList<File> &folders, const Answer &answer)> &then);
    void folder(const QUrl &url, const std::function<void(const File &folder, const Answer &answer)> &then); // only this one
    void list(const QUrl &folder, const std::function<void(const QList<File> &files, const Answer &answer)> &then); // href and tag of each
    void changes(const QUrl &folder, const QString &token, const std::function<void(const QList<File> &files, const QString &token, const Answer &answer)> &then); // code 404: it is gone
    void fetch(const QUrl &folder, const QStringList &hrefs, const std::function<void(const QList<File> &files, const Answer &answer)> &then);

    static QList<File> read(const Kind &kind, const QByteArray &body, bool *ok, QString *token = nullptr);
    static QString cleanTag(const QByteArray &header); // one with W/ says if it changed, but can't be used in a condition

private:
    void go(const QByteArray &method, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, const QByteArray &body, const Then &then, int moves);
    QByteArray describe() const;
    void files(const QByteArray &method, const QUrl &url, const QByteArray &depth, const QByteArray &body, const std::function<void(const QList<File> &, const QString &, const Answer &)> &then);
    Kind m_kind;
    QNetworkAccessManager m_net;
    QUrl m_url;
    QString m_user, m_password;
    bool m_plain = false;
    QByteArray m_token;
    std::function<void(Answer &)> m_judge;
    int m_round = 0; // answers of another round are dropped
};
