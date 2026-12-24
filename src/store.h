// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ical.h"

#include <QCache>
#include <QJsonObject>
#include <QObject>
#include <QSqlDatabase>
#include <QVariantList>
#include <memory>

class QSqlQuery;

struct Folder { // a calendar
    QString id, account, name, color, kind; // local, dav, ics
    QString href; // of dav
    bool readOnly = false, hidden = false;
    QString token, tag; // of the server: what we have seen of it
    QString state; // of the last synchronization: empty, or what is wrong
    QJsonObject doubt; // the server says that most of it is gone, and nobody confirmed that yet
};

struct Account {
    QString id, kind, name, url, user, home; // the password, and the address of an .ics, are in the keyring
    bool plain = false; // without encryption, because the person said so
    QByteArray mark; // SHA-256 of the address of an .ics
};

struct Item { // an event with its repetitions
    qint64 id = 0;
    QString folder, uid, href, tag;
    QByteArray ics;
    QByteArray base; // what the server had when it was changed here
    bool dirty = false, gone = false; // changed here, or deleted here: the server doesn't know yet
    qint64 rev = 0; // another one with each change
    QString refused; // why the server doesn't take it
    QByteArray theirs; // it was changed there too, and the person has to choose
    QString theirTag;
};

// The calendars, on the disk: a database, a twin of it, and a copy of each day.
// A change is whole and on the disk when commit() is true; else everything is as it was before begin().
class Store : public QObject
{
    Q_OBJECT

public:
    static constexpr int Copies = 14; // days
    explicit Store(const QString &folder, QObject *parent = nullptr);
    ~Store() override;
    enum Opened { Failed, Fine, FromTwin, FromCopy, Empty }; // Empty: it was damaged and there was nothing to go back to
    Opened open(const QDate &today, qint64 now);
    QString problem() const { return m_problem; }
    QDate copyOf() const { return m_copyOf; } // with FromCopy

    void begin();
    bool commit(); // tells what changed
    void rollback();
    void backup(const QDate &today);
    bool snapshot(const QString &name); // before something big

    QList<Folder> folders() const { return m_small.folders; }
    const Folder *folder(const QString &id) const;
    void save(const Folder &folder);
    void dropFolder(const QString &id); // with everything in it
    QList<Account> accounts() const { return m_small.accounts; }
    const Account *account(const QString &id) const;
    void save(const Account &account);
    void dropAccount(const QString &id);

    Item item(qint64 id) const; // id 0 when there is none
    QList<Item> withUid(const QString &folder, const QString &uid) const; // also the ones that are gone
    QHash<QString, QString> tags(const QString &folder) const; // href to tag
    Item withHref(const QString &folder, const QString &href) const;
    QList<qint64> waiting(const QString &folder) const; // dirty, without those that wait for the person or were refused
    QList<qint64> conflicts() const;
    QList<qint64> refused() const;
    QString folderOf(qint64 id) const;
    int count(const QString &folder) const;
    int unsent(const QString &account) const;
    qint64 add(Item item); // these compute what the search needs
    void change(Item item);
    void drop(qint64 id);

    // Everything that can touch these moments, in calendars that are shown.
    QList<qint64> between(qint64 from, qint64 to) const;
    QList<qint64> remindingBetween(qint64 from, qint64 to) const;
    QList<qint64> search(const QString &words, int most) const;
    QList<qint64> all(const QString &folder) const;
    std::shared_ptr<const Series> series(qint64 id) const; // null when there is none

    QString meta(const QString &key) const { return m_small.meta.value(key); }
    void setMeta(const QString &key, const QString &value);

    struct Reminder {
        qint64 item = 0;
        QString key;
        qint64 at = 0;
        bool told = false;
        qint64 later = 0; // when to say it again
    };
    QList<Reminder> reminders() const; // that were due
    void save(const Reminder &reminder);
    void forget(qint64 before);

    struct Notice {
        QString id, kind;
        QJsonObject what;
        qint64 at = 0;
    };
    QList<Notice> notices() const { return m_small.notices; }
    void notice(const QString &kind, const QJsonObject &what, qint64 at); // one of each kind and name
    void dropNotice(QString id); // not a reference: it can be the one of the list that it is taken from

Q_SIGNALS:
    void itemsChanged(const QList<qint64> &ids);
    void changed();

private:
    bool run(const QString &sql, const QVariantList &values = {});
    static bool runOn(QSqlDatabase &db, const QString &sql, const QVariantList &values, QString *problem);
    QSqlQuery ask(const QString &sql, const QVariantList &values = {}) const;
    static bool connect(const QString &path, const QString &name, QString *problem);
    static bool good(const QString &path, const QString &name);
    static void close(const QString &name);
    bool copyTo(const QString &path);
    void readSmall();
    void write(const Item &item);
    void makeTwin();

    QString m_dir, m_file, m_name, m_twin, m_problem;
    QDate m_copyOf;
    int m_depth = 0;
    bool m_failed = false, m_hasTwin = false;
    QList<QPair<QString, QVariantList>> m_done; // of this change, for the twin
    QList<qint64> m_touched;
    struct Small { // what is always in memory
        QList<Folder> folders;
        QList<Account> accounts;
        QList<Notice> notices;
        QHash<QString, QString> meta;
    } m_small, m_before; // before the change that is being made
    mutable QHash<qint64, QString> m_folderOf; // an event stays in its calendar
    mutable QCache<qint64, std::shared_ptr<const Series>> m_series;
};

// The text of it without what changes by itself, to see if two are the same event.
QByteArray essence(const QByteArray &ics);
