// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.h"
#include "disk.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr int MostNotices = 100;
const QString DayName = u"[0-9]*-[0-9]*-[0-9]*.db"_s;

const QStringList Tables{
    u"CREATE TABLE folders(id TEXT PRIMARY KEY, account TEXT, name TEXT, color TEXT, kind TEXT, href TEXT, readonly INTEGER, hidden INTEGER, token TEXT, tag TEXT, state TEXT, doubt TEXT, place INTEGER)"_s,
    u"CREATE TABLE accounts(id TEXT PRIMARY KEY, kind TEXT, name TEXT, url TEXT, user TEXT, home TEXT, plain INTEGER, mark BLOB, place INTEGER)"_s,
    // first and last: the moments it can touch; early and late: those at which it can remind
    u"CREATE TABLE items(id INTEGER PRIMARY KEY, folder TEXT, uid TEXT, href TEXT, tag TEXT, ics BLOB, base BLOB, dirty INTEGER, gone INTEGER, rev INTEGER, refused TEXT, theirs BLOB, theirtag TEXT, sum BLOB, "
    "first INTEGER, last INTEGER, early INTEGER, late INTEGER, words TEXT)"_s,
    u"CREATE INDEX items_uid ON items(folder, uid)"_s,
    u"CREATE INDEX items_href ON items(folder, href)"_s,
    u"CREATE INDEX items_last ON items(last, first)"_s,
    u"CREATE INDEX items_late ON items(late, early) WHERE late IS NOT NULL"_s,
    u"CREATE INDEX items_dirty ON items(folder) WHERE dirty = 1"_s,
    u"CREATE TABLE reminders(item INTEGER, key TEXT, at INTEGER, told INTEGER, later INTEGER, PRIMARY KEY(item, key, at))"_s,
    u"CREATE TABLE notices(id TEXT PRIMARY KEY, kind TEXT, what TEXT, at INTEGER)"_s,
    u"CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT)"_s,
    u"INSERT INTO meta VALUES('version', '1')"_s,
};

QByteArray sum(const QByteArray &ics, const QByteArray &base, const QByteArray &theirs)
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    for (const QByteArray &one : {ics, base, theirs}) {
        hash.addData(one);
        hash.addData("|");
    }
    return hash.result().left(8);
}

QString plain(const QString &text) // for the search: without accents and capitals
{
    QString out;
    const QString split = text.normalized(QString::NormalizationForm_D);
    for (QChar c : split)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}

bool synced(const QString &path)
{
    const int file = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    const bool ok = file >= 0 && fsync(file) == 0;
    if (file >= 0)
        ::close(file);
    return ok;
}
}

QByteArray essence(const QByteArray &ics)
{
    const QList<Part> all = Part::read(ics);
    if (all.isEmpty())
        return ics;
    const std::function<QByteArray(const Part &)> flat = [&](const Part &part) {
        QByteArrayList lines, parts;
        for (const Line &line : part.lines) {
            const QByteArray name = line.name();
            static const QByteArrayList own{"DTSTAMP", "LAST-MODIFIED", "SEQUENCE", "CREATED", "PRODID", "CALSCALE", "VERSION", "METHOD", "X-LIC-LOCATION"};
            if (!own.contains(name))
                lines << line.raw;
        }
        for (const Part &one : part.parts)
            if (one.name != "VTIMEZONE") // servers write them their own way
                parts << flat(one);
        std::sort(lines.begin(), lines.end());
        std::sort(parts.begin(), parts.end());
        return QByteArray(part.name + '{' + lines.join('\n') + '|' + parts.join('\n') + '}');
    };
    return flat(all.first());
}

Store::Store(const QString &folder, QObject *parent)
    : QObject(parent)
    , m_dir(folder)
    , m_file(folder + u"/calendar.db"_s)
    , m_name(QUuid::createUuid().toString(QUuid::Id128))
    , m_twin(m_name + u"-twin"_s)
    , m_series(1'500'000) // bytes of their text
{
}

Store::~Store()
{
    close(m_name);
    close(m_twin);
}

void Store::close(const QString &name)
{
    if (!QSqlDatabase::contains(name))
        return;
    QSqlDatabase::database(name, false).close();
    QSqlDatabase::removeDatabase(name);
}

bool Store::connect(const QString &path, const QString &name, QString *problem)
{
    close(name);
    QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, name);
    db.setDatabaseName(path);
    db.setConnectOptions(u"QSQLITE_BUSY_TIMEOUT=2000"_s);
    // EXTRA: also the name of the journal is on the disk before it says yes
    const bool ok = db.open() && runOn(db, u"PRAGMA journal_mode=DELETE"_s, {}, problem) && runOn(db, u"PRAGMA synchronous=EXTRA"_s, {}, problem) && runOn(db, u"PRAGMA trusted_schema=OFF"_s, {}, problem)
        && runOn(db, u"PRAGMA cell_size_check=ON"_s, {}, problem);
    if (!ok && problem->isEmpty())
        *problem = db.lastError().text();
    return ok;
}

// Whole, with every event as it was written.
bool Store::good(const QString &path, const QString &name)
{
    QString problem;
    bool ok = QFileInfo(path).size() > 0 && connect(path, name, &problem);
    if (ok) {
        QSqlDatabase db = QSqlDatabase::database(name);
        QSqlQuery query(db);
        query.setForwardOnly(true);
        ok = query.exec(u"PRAGMA quick_check(1)"_s) && query.next() && query.value(0).toString() == "ok"_L1 && query.exec(u"SELECT value FROM meta WHERE key = 'version'"_s) && query.next() && query.value(0).toInt() == 1
            && query.exec(u"SELECT ics, base, theirs, sum FROM items"_s);
        while (ok && query.next())
            ok = sum(query.value(0).toByteArray(), query.value(1).toByteArray(), query.value(2).toByteArray()) == query.value(3).toByteArray();
        ok = ok && !query.lastError().isValid();
    }
    if (!ok)
        close(name);
    return ok;
}

Store::Opened Store::open(const QDate &today, qint64 now)
{
    QDir().mkpath(m_dir);
    const QString twin = m_file + u".twin"_s;
    const QDir copies(m_dir + u"/backups"_s);
    const auto aside = [&](const QString &path) { // never write over what can't be read
        const QString to = path + u".broken-"_s + QString::number(now);
        qWarning("%s can't be read, it is now %s", qPrintable(path), qPrintable(to));
        for (const QString &tail : {QString(), u"-journal"_s})
            if (QFile::exists(path + tail))
                QFile::rename(path + tail, to + tail);
    };
    const auto bring = [&](const QString &from) { // over a new name, so that it is whole or not there
        const QString part = m_file + u".new"_s;
        QFile::remove(part);
        return QFile::copy(from, part) && QFile::setPermissions(part, QFile::ReadOwner | QFile::WriteOwner) && synced(part) && ::rename(QFile::encodeName(part).constData(), QFile::encodeName(m_file).constData()) == 0;
    };
    Opened out = Fine;
    if (!good(m_file, m_name)) {
        const bool had = QFile::exists(m_file);
        if (had && !QFileInfo(m_file).isReadable()) {
            m_problem = u"%1 can't be opened"_s.arg(m_file);
            return Failed;
        }
        if (had && QFileInfo(m_file).size() > 0)
            aside(m_file);
        else
            QFile::remove(m_file); // it was never finished
        out = had && QFile::exists(twin) ? Empty : Fine;
        if (good(twin, m_twin)) {
            close(m_twin);
            if (!bring(twin) || !good(m_file, m_name)) {
                m_problem = u"There is no room to bring back %1"_s.arg(twin);
                return Failed;
            }
            out = FromTwin;
        } else {
            const bool hadTwin = QFile::exists(twin);
            if (hadTwin)
                aside(twin);
            const QStringList names = copies.entryList({DayName}, QDir::Files, QDir::Name | QDir::Reversed);
            for (const QString &name : names) {
                const QString path = copies.filePath(name);
                if (!good(path, m_name))
                    continue;
                close(m_name);
                if (!bring(path) || !good(m_file, m_name)) {
                    m_problem = u"There is no room to bring back %1"_s.arg(path);
                    return Failed;
                }
                out = FromCopy;
                m_copyOf = QDate::fromString(name.left(10), Qt::ISODate);
                break;
            }
            if (out != FromCopy) {
                out = had || hadTwin || !names.isEmpty() ? Empty : Fine;
                if (!connect(m_file, m_name, &m_problem))
                    return Failed;
                QSqlDatabase db = QSqlDatabase::database(m_name);
                bool ok = db.transaction();
                for (const QString &table : Tables)
                    ok = ok && runOn(db, table, {}, &m_problem);
                if (!ok || !db.commit())
                    return Failed;
            }
        }
    }
    QFile::setPermissions(m_file, QFile::ReadOwner | QFile::WriteOwner);
    for (const QString &path : {m_file, twin}) // one that was only begun when the service was killed. It was read already, so nothing in it is needed
        QFile::remove(path + u"-journal"_s);
    readSmall();
    // the twin is a change behind when it ended in between
    m_hasTwin = good(twin, m_twin);
    if (m_hasTwin) {
        QSqlQuery query(QSqlDatabase::database(m_twin));
        m_hasTwin = query.exec(u"SELECT value FROM meta WHERE key = 'count'"_s) && query.next() && query.value(0).toString() == meta(u"count"_s);
    }
    if (!m_hasTwin)
        makeTwin();
    backup(today);
    return out;
}

void Store::makeTwin()
{
    const QString twin = m_file + u".twin"_s;
    close(m_twin);
    QFile::remove(twin + u"-journal"_s);
    QString problem;
    m_hasTwin = copyTo(twin) && connect(twin, m_twin, &problem);
    if (!m_hasTwin)
        qWarning("%s couldn't be written", qPrintable(twin));
}

bool Store::copyTo(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString part = path + u".new"_s;
    QFile::remove(part);
    QSqlQuery query(QSqlDatabase::database(m_name));
    query.prepare(u"VACUUM INTO ?"_s);
    query.addBindValue(part);
    const bool ok = query.exec() && QFile::setPermissions(part, QFile::ReadOwner | QFile::WriteOwner) && synced(part) && ::rename(QFile::encodeName(part).constData(), QFile::encodeName(path).constData()) == 0;
    if (!ok)
        QFile::remove(part);
    return ok;
}

void Store::backup(const QDate &today)
{
    QDir folder(m_dir + u"/backups"_s);
    const QString path = folder.filePath(today.toString(Qt::ISODate) + u".db"_s);
    if (m_depth || QFile::exists(path) || (m_small.accounts.isEmpty() && count({}) == 0) || !copyTo(path))
        return;
    const QStringList names = folder.entryList({DayName}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QString &old : names.mid(Copies))
        folder.remove(old);
}

bool Store::snapshot(const QString &name)
{
    return copyTo(m_dir + u"/backups/"_s + name + u".db"_s);
}

// ---- Changes

bool Store::runOn(QSqlDatabase &db, const QString &sql, const QVariantList &values, QString *problem)
{
    QSqlQuery query(db);
    bool ok = query.prepare(sql);
    for (const QVariant &value : values)
        query.addBindValue(value);
    ok = ok && query.exec();
    if (!ok && problem->isEmpty())
        *problem = query.lastError().databaseText();
    return ok;
}

QSqlQuery Store::ask(const QString &sql, const QVariantList &values) const
{
    QSqlQuery query(QSqlDatabase::database(m_name));
    query.setForwardOnly(true);
    query.prepare(sql);
    for (const QVariant &value : values)
        query.addBindValue(value);
    if (!query.exec()) {
        // nothing may be decided with what couldn't be read: the next start looks at the files and their copies
        qWarning("The calendar couldn't be read: %s", qPrintable(query.lastError().databaseText()));
        std::_Exit(1);
    }
    return query;
}

bool Store::run(const QString &sql, const QVariantList &values)
{
    Q_ASSERT(m_depth);
    if (m_failed)
        return false;
    QSqlDatabase db = QSqlDatabase::database(m_name);
    if (!runOn(db, sql, values, &m_problem)) {
        m_failed = true;
        return false;
    }
    m_done.append({sql, values});
    return true;
}

void Store::begin()
{
    if (m_depth++)
        return;
    m_before = m_small;
    m_problem.clear();
    m_done.clear();
    m_touched.clear();
    QSqlDatabase db = QSqlDatabase::database(m_name);
    m_failed = !db.transaction();
    if (m_failed)
        m_problem = db.lastError().databaseText();
}

bool Store::commit()
{
    if (m_depth > 1) {
        --m_depth;
        return !m_failed;
    }
    m_small.meta.insert(u"count"_s, QString::number(meta(u"count"_s).toLongLong() + 1));
    for (const QString &key : {u"count"_s, u"rev"_s, u"lastItem"_s})
        run(u"INSERT OR REPLACE INTO meta VALUES(?,?)"_s, {key, meta(key)});
    QSqlDatabase db = QSqlDatabase::database(m_name);
    if (m_failed || !db.commit()) {
        if (m_problem.isEmpty())
            m_problem = db.lastError().databaseText();
        rollback();
        return false;
    }
    m_depth = 0;
    if (m_hasTwin) { // a loss here costs nothing: it is made anew at the next start, or now
        QSqlDatabase twin = QSqlDatabase::database(m_twin);
        QString problem;
        bool ok = twin.transaction();
        for (const auto &[sql, values] : std::as_const(m_done))
            ok = ok && runOn(twin, sql, values, &problem);
        if (!ok || !twin.commit()) {
            twin.rollback();
            m_hasTwin = false;
        }
    } else {
        makeTwin();
    }
    m_done.clear();
    if (!m_touched.isEmpty())
        Q_EMIT itemsChanged(std::exchange(m_touched, {}));
    Q_EMIT changed();
    return true;
}

void Store::rollback()
{
    if (!m_depth)
        return;
    m_depth = 0;
    m_failed = false;
    QSqlDatabase db = QSqlDatabase::database(m_name);
    db.rollback();
    for (qint64 id : std::as_const(m_touched))
        m_series.remove(id);
    m_touched.clear();
    m_done.clear();
    m_small = m_before; // and not from the file, which may be what fails
}

void Store::readSmall()
{
    m_small = {};
    const auto object = [](const QVariant &json) { return QJsonDocument::fromJson(json.toString().toUtf8()).object(); };
    for (QSqlQuery q = ask(u"SELECT id, account, name, color, kind, href, readonly, hidden, token, tag, state, doubt FROM folders ORDER BY place, rowid"_s); q.next();)
        m_small.folders << Folder{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toString(), q.value(6).toBool(), q.value(7).toBool(), q.value(8).toString(), q.value(9).toString(), q.value(10).toString(), object(q.value(11))};
    for (QSqlQuery q = ask(u"SELECT id, kind, name, url, user, home, plain, mark FROM accounts ORDER BY place, rowid"_s); q.next();)
        m_small.accounts << Account{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toString(), q.value(6).toBool(), q.value(7).toByteArray()};
    for (QSqlQuery q = ask(u"SELECT id, kind, what, at FROM notices ORDER BY at DESC, rowid DESC"_s); q.next();)
        m_small.notices << Notice{q.value(0).toString(), q.value(1).toString(), object(q.value(2)), q.value(3).toLongLong()};
    for (QSqlQuery q = ask(u"SELECT key, value FROM meta"_s); q.next();)
        m_small.meta.insert(q.value(0).toString(), q.value(1).toString());
}

const Folder *Store::folder(const QString &id) const
{
    const auto it = std::find_if(m_small.folders.begin(), m_small.folders.end(), [&](const Folder &one) { return one.id == id; });
    return it == m_small.folders.end() ? nullptr : &*it;
}

void Store::save(const Folder &f)
{
    const auto it = std::find_if(m_small.folders.begin(), m_small.folders.end(), [&](const Folder &one) { return one.id == f.id; });
    const int place = int(it - m_small.folders.begin());
    if (it != m_small.folders.end() && it->hidden != f.hidden)
        for (QSqlQuery q = ask(u"SELECT id FROM items WHERE folder = ? AND late IS NOT NULL"_s, {f.id}); q.next();)
            m_touched << q.value(0).toLongLong(); // its reminders come or go
    it != m_small.folders.end() ? void(*it = f) : void(m_small.folders << f);
    run(u"INSERT OR REPLACE INTO folders VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)"_s, {f.id, f.account, f.name, f.color, f.kind, f.href, f.readOnly, f.hidden, f.token, f.tag, f.state, f.doubt.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(f.doubt).toJson(QJsonDocument::Compact)), place});
}

void Store::dropFolder(const QString &id)
{
    const QList<qint64> ids = all(id);
    for (qint64 one : ids)
        m_series.remove(one);
    m_touched << ids;
    run(u"DELETE FROM reminders WHERE item IN (SELECT id FROM items WHERE folder = ?)"_s, {id});
    run(u"DELETE FROM items WHERE folder = ?"_s, {id});
    run(u"DELETE FROM folders WHERE id = ?"_s, {id});
    m_small.folders.removeIf([&](const Folder &one) { return one.id == id; });
}

const Account *Store::account(const QString &id) const
{
    const auto it = std::find_if(m_small.accounts.begin(), m_small.accounts.end(), [&](const Account &one) { return one.id == id; });
    return it == m_small.accounts.end() ? nullptr : &*it;
}

void Store::save(const Account &a)
{
    const auto it = std::find_if(m_small.accounts.begin(), m_small.accounts.end(), [&](const Account &one) { return one.id == a.id; });
    const int place = int(it - m_small.accounts.begin());
    it != m_small.accounts.end() ? void(*it = a) : void(m_small.accounts << a);
    run(u"INSERT OR REPLACE INTO accounts VALUES(?,?,?,?,?,?,?,?,?)"_s, {a.id, a.kind, a.name, a.url, a.user, a.home, a.plain, a.mark, place});
}

void Store::dropAccount(const QString &id)
{
    const QList<Folder> folders = m_small.folders;
    for (const Folder &one : folders)
        if (one.account == id)
            dropFolder(one.id);
    run(u"DELETE FROM accounts WHERE id = ?"_s, {id});
    m_small.accounts.removeIf([&](const Account &one) { return one.id == id; });
}

// ---- Events

namespace
{
const QString Columns = u"SELECT id, folder, uid, href, tag, ics, base, dirty, gone, rev, refused, theirs, theirtag FROM items "_s;

Item readItem(const QSqlQuery &q)
{
    return {q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toByteArray(), q.value(6).toByteArray(),
            q.value(7).toBool(), q.value(8).toBool(), q.value(9).toLongLong(), q.value(10).toString(), q.value(11).toByteArray(), q.value(12).toString()};
}

QList<qint64> ids(QSqlQuery query)
{
    QList<qint64> out;
    while (query.next())
        out << query.value(0).toLongLong();
    return out;
}
}

Item Store::item(qint64 id) const
{
    QSqlQuery q = ask(Columns + u"WHERE id = ?"_s, {id});
    return q.next() ? readItem(q) : Item();
}

QList<Item> Store::withUid(const QString &folder, const QString &uid) const
{
    QList<Item> out;
    for (QSqlQuery q = folder.isEmpty() ? ask(Columns + u"WHERE uid = ?"_s, {uid}) : ask(Columns + u"WHERE folder = ? AND uid = ?"_s, {folder, uid}); q.next();)
        out << readItem(q);
    return out;
}

Item Store::withHref(const QString &folder, const QString &href) const
{
    QSqlQuery q = ask(Columns + u"WHERE folder = ? AND href = ?"_s, {folder, href});
    return q.next() ? readItem(q) : Item();
}

QHash<QString, QString> Store::tags(const QString &folder) const
{
    QHash<QString, QString> out;
    for (QSqlQuery q = ask(u"SELECT href, tag FROM items WHERE folder = ? AND href != ''"_s, {folder}); q.next();)
        out.insert(q.value(0).toString(), q.value(1).toString());
    return out;
}

QList<qint64> Store::waiting(const QString &folder) const
{
    return ids(ask(u"SELECT id FROM items WHERE folder = ? AND dirty = 1 AND refused = '' AND theirs = x'' ORDER BY gone, rev"_s, {folder})); // new ones first: what is cut in two is never missing
}

QList<qint64> Store::conflicts() const
{
    return ids(ask(u"SELECT id FROM items WHERE dirty = 1 AND theirs != x''"_s));
}

QList<qint64> Store::refused() const
{
    return ids(ask(u"SELECT id FROM items WHERE refused != ''"_s));
}

QString Store::folderOf(qint64 id) const
{
    if (const auto it = m_folderOf.constFind(id); it != m_folderOf.cend())
        return *it;
    QSqlQuery q = ask(u"SELECT folder FROM items WHERE id = ?"_s, {id});
    return q.next() ? *m_folderOf.insert(id, q.value(0).toString()) : QString();
}

int Store::count(const QString &folder) const
{
    QSqlQuery q = folder.isEmpty() ? ask(u"SELECT count(*) FROM items"_s) : ask(u"SELECT count(*) FROM items WHERE folder = ? AND last IS NOT NULL"_s, {folder});
    return q.next() ? q.value(0).toInt() : 0;
}

int Store::unsent(const QString &account) const
{
    QSqlQuery q = ask(u"SELECT count(*) FROM items WHERE dirty = 1 AND folder IN (SELECT id FROM folders WHERE account = ?)"_s, {account});
    return q.next() ? q.value(0).toInt() : 0;
}

qint64 Store::add(Item item)
{
    QSqlQuery q = ask(u"SELECT max(id) FROM items"_s);
    item.id = qMax(q.next() ? q.value(0).toLongLong() : 0, meta(u"lastItem"_s).toLongLong()) + 1; // never again the number of one that is gone
    m_small.meta.insert(u"lastItem"_s, QString::number(item.id)); // written with the rest
    write(item);
    return item.id;
}

void Store::change(Item item)
{
    write(item);
}

void Store::write(const Item &item)
{
    const auto series = std::make_shared<const Series>(item.ics);
    QVariant first, last, early, late;
    QString words;
    if (series->good() && !item.gone) {
        const auto span = series->span();
        first = span.first;
        last = span.second;
        if (const auto remind = series->remindSpan(); remind.second >= remind.first) {
            early = remind.first;
            late = remind.second;
        }
        for (const Event &event : series->events())
            for (const char *name : {"SUMMARY", "LOCATION", "DESCRIPTION"})
                if (const QString text = plain(event.part->text(name).left(2000)); !words.contains(text))
                    words += text + u'\n';
        m_series.insert(item.id, new std::shared_ptr<const Series>(series), item.ics.size());
    } else {
        m_series.remove(item.id);
    }
    const qint64 rev = meta(u"rev"_s).toLongLong() + 1;
    m_small.meta.insert(u"rev"_s, QString::number(rev));
    // an empty QByteArray would be NULL
    const auto blob = [](const QByteArray &bytes) { return bytes.isNull() ? QByteArray("") : bytes; };
    const auto text = [](const QString &value) { return value.isNull() ? u""_s : value; };
    run(u"INSERT OR REPLACE INTO items VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"_s,
        {item.id, item.folder, item.uid, text(item.href), text(item.tag), blob(item.ics), blob(item.base), item.dirty, item.gone, rev, text(item.refused), blob(item.theirs), text(item.theirTag), sum(item.ics, item.base, item.theirs), first, last, early, late, words});
    m_touched << item.id;
}

void Store::drop(qint64 id)
{
    m_series.remove(id);
    run(u"DELETE FROM items WHERE id = ?"_s, {id});
    run(u"DELETE FROM reminders WHERE item = ?"_s, {id});
    m_touched << id;
}

QList<qint64> Store::between(qint64 from, qint64 to) const
{
    QList<qint64> out;
    for (QSqlQuery q = ask(u"SELECT id, folder FROM items WHERE last >= ? AND first <= ? AND folder IN (SELECT id FROM folders WHERE hidden = 0) ORDER BY id"_s, {from, to}); q.next();) {
        out << q.value(0).toLongLong();
        m_folderOf.insert(out.last(), q.value(1).toString());
    }
    return out;
}

QList<qint64> Store::remindingBetween(qint64 from, qint64 to) const
{
    return ids(ask(u"SELECT id FROM items WHERE late >= ? AND early <= ? AND folder IN (SELECT id FROM folders WHERE hidden = 0)"_s, {from, to}));
}

QList<qint64> Store::search(const QString &words, int most) const
{
    QString sql = u"SELECT id FROM items WHERE last IS NOT NULL AND folder IN (SELECT id FROM folders WHERE hidden = 0)"_s;
    QVariantList values;
    for (const QString &word : plain(words).split(u' ', Qt::SkipEmptyParts).mid(0, 8)) {
        sql += u" AND instr(words, ?)"_s;
        values << word;
    }
    if (values.isEmpty())
        return {};
    values << most;
    return ids(ask(sql + u" ORDER BY last DESC, first DESC LIMIT ?"_s, values));
}

QList<qint64> Store::all(const QString &folder) const
{
    return ids(ask(u"SELECT id FROM items WHERE folder = ?"_s, {folder}));
}

std::shared_ptr<const Series> Store::series(qint64 id) const
{
    if (const auto *known = m_series.object(id))
        return *known;
    QSqlQuery q = ask(u"SELECT ics FROM items WHERE id = ? AND gone = 0"_s, {id});
    if (!q.next())
        return {};
    auto series = std::make_shared<const Series>(q.value(0).toByteArray());
    if (!series->good())
        return {};
    m_series.insert(id, new std::shared_ptr<const Series>(series), q.value(0).toByteArray().size());
    return series;
}

// ---- The rest

void Store::setMeta(const QString &key, const QString &value)
{
    if (m_small.meta.value(key) == value)
        return;
    m_small.meta.insert(key, value);
    run(u"INSERT OR REPLACE INTO meta VALUES(?,?)"_s, {key, value});
}

QList<Store::Reminder> Store::reminders() const
{
    QList<Reminder> out;
    for (QSqlQuery q = ask(u"SELECT item, key, at, told, later FROM reminders ORDER BY at"_s); q.next();)
        out << Reminder{q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toLongLong(), q.value(3).toBool(), q.value(4).toLongLong()};
    return out;
}

void Store::save(const Reminder &r)
{
    run(u"INSERT OR REPLACE INTO reminders VALUES(?,?,?,?,?)"_s, {r.item, r.key, r.at, r.told, r.later});
}

void Store::forget(qint64 before)
{
    run(u"DELETE FROM reminders WHERE at < ? AND later = 0"_s, {before});
}

void Store::notice(const QString &kind, const QJsonObject &what, qint64 at)
{
    const Notice one{QUuid::createUuid().toString(QUuid::Id128).left(12), kind, what, at};
    const QList<Notice> old = m_small.notices;
    for (const Notice &other : old)
        if (other.kind == kind && other.what == what)
            dropNotice(other.id);
    while (m_small.notices.size() >= MostNotices)
        dropNotice(m_small.notices.last().id);
    m_small.notices.prepend(one);
    run(u"INSERT INTO notices VALUES(?,?,?,?)"_s, {one.id, kind, QString::fromUtf8(QJsonDocument(what).toJson(QJsonDocument::Compact)), at});
}

void Store::dropNotice(QString id)
{
    m_small.notices.removeIf([&](const Notice &one) { return one.id == id; });
    run(u"DELETE FROM notices WHERE id = ?"_s, {id});
}
