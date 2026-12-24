// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync.h"
#include "bundle.h"
#include "edit.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QPointer>
#include <QRandomGenerator>
#include <QThreadPool>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
constexpr int Batch = 50;
constexpr qint64 Every = 15 * Sync::Minute, EveryFeed = 60 * Sync::Minute, Longest = 60 * Sync::Minute;

// The same file has one name, however a server writes it: %7E and ~, %2f and %2F.
QString path(const QUrl &url)
{
    const QByteArray from = url.path(QUrl::FullyEncoded).toLatin1();
    QByteArray out;
    for (qsizetype i = 0; i < from.size(); ++i) {
        if (from[i] == '%' && i + 2 < from.size()) {
            const char c = char(from.mid(i + 1, 2).toInt(nullptr, 16));
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c && strchr("-._~@:!$&'()*+,;=", c)))
                out += c;
            else
                out += from.mid(i, 3).toUpper();
            i += 2;
        } else {
            out += from[i];
        }
    }
    return QString::fromLatin1(out);
}

QString fileName(const QString &uid)
{
    const bool simple = !uid.isEmpty() && uid.size() < 100 && !uid.startsWith(u'.') && std::all_of(uid.begin(), uid.end(), [](QChar c) { return c.unicode() < 128 && (c.isLetterOrNumber() || c == u'-' || c == u'_' || c == u'.'); });
    return (simple ? uid : QString::fromLatin1(QCryptographicHash::hash(uid.toUtf8(), QCryptographicHash::Sha1).toHex())) + u".ics"_s;
}

QString titleOf(const QByteArray &ics)
{
    const Series series(ics);
    return series.good() ? series.events().first().part->text("SUMMARY").left(200) : QString();
}

QString colorOf(const QString &given, qsizetype place)
{
    static const QStringList colors{u"#3daee9"_s, u"#27ae60"_s, u"#f67400"_s, u"#9b59b6"_s, u"#da4453"_s, u"#1abc9c"_s, u"#e0a800"_s, u"#e377c2"_s};
    const QString color = given.left(7).toLower();
    bool ok = color.size() == 7 && color[0] == u'#';
    if (ok)
        color.mid(1).toInt(&ok, 16);
    return ok ? color : colors[place % colors.size()];
}
}

Sync::Sync(Store *store, Clock *clock, Secrets *secrets, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
    , m_secrets(secrets)
{
    connect(store, &Store::itemsChanged, this, [this](const QList<qint64> &) {
        if (!m_mine)
            later();
    });
}

Sync::~Sync()
{
    m_adding.clear();
    m_runs.clear();
}

void Sync::start()
{
    const QList<Account> accounts = m_store->accounts();
    for (const Account &one : accounts) {
        Run &run = m_runs[one.id];
        run.status.last = m_store->meta(u"synced/"_s + one.id).toLongLong();
        run.next = m_clock->boot() + 3 * Second; // the network comes a little after the session
    }
    Q_EMIT changed();
}

qint64 Sync::next() const
{
    qint64 out = 0;
    for (const auto &[id, run] : m_runs)
        if (run.next && !run.task.running())
            out = out ? qMin(out, run.next) : run.next;
    return out;
}

void Sync::check()
{
    const qint64 now = m_clock->boot();
    QStringList due;
    for (const auto &[id, run] : m_runs)
        if (run.next && run.next <= now && !run.task.running())
            due << id;
    for (const QString &id : std::as_const(due))
        begin(id);
}

void Sync::now(const QString &account)
{
    QStringList all;
    for (auto &[id, run] : m_runs)
        if (account.isEmpty() || id == account) {
            run.failures = 0;
            run.again = run.task.running();
            all << id;
        }
    for (const QString &id : std::as_const(all))
        begin(id);
}

// Something was changed here: tell the servers soon.
void Sync::later()
{
    bool any = false;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &folder : folders) {
        const auto it = m_runs.find(folder.account);
        if (folder.kind != "dav"_L1 || it == m_runs.end() || m_store->waiting(folder.id).isEmpty())
            continue;
        Run &run = it->second;
        any = true;
        if (run.task.running())
            run.again = true;
        else
            run.next = qMin(run.next ? run.next : Rule::Forever, m_clock->boot() + 2 * Second);
    }
    if (any)
        Q_EMIT changed();
}

Sync::Status Sync::status(const QString &account) const
{
    const auto it = m_runs.find(account);
    return it == m_runs.end() ? Status() : it->second.status;
}

bool Sync::save()
{
    m_mine = true;
    const bool ok = m_store->commit();
    m_mine = false;
    if (!ok)
        qWarning("What came from the server couldn't be written: %s", qPrintable(m_store->problem()));
    return ok;
}

void Sync::told(const QString &kind, const QJsonObject &what)
{
    m_store->notice(kind, what, m_clock->wall());
}

void Sync::begin(const QString &id)
{
    Run &run = m_runs[id];
    const Account *account = m_store->account(id);
    if (run.task.running() || !account)
        return;
    run.again = false;
    run.wait = run.code = 0;
    run.problem.clear();
    run.status.state = u"syncing"_s;
    run.task = account->kind == "ics"_L1 ? feed(id) : whole(id);
    run.task.start();
    Q_EMIT changed();
}

void Sync::finish(const QString &id, bool ok)
{
    Run &run = m_runs[id];
    const Account *account = m_store->account(id);
    if (!account)
        return;
    const qint64 boot = m_clock->boot();
    if (ok) {
        run.failures = 0;
        run.status = {u"fine"_s, {}, m_clock->wall()};
        const qint64 every = account->kind == "ics"_L1 ? EveryFeed : Every;
        run.next = boot + every + QRandomGenerator::global()->bounded(every / 10); // not all of them at once
        if (run.again && ++run.laps <= 5) // a server that never agrees isn't asked for ever
            run.next = boot + 2 * Second;
        else
            run.laps = 0;
        if (m_clock->wall() - m_store->meta(u"synced/"_s + id).toLongLong() > 10 * Minute || m_clock->wall() < m_store->meta(u"synced/"_s + id).toLongLong()) { // not a write each time
            m_store->begin();
            m_store->setMeta(u"synced/"_s + id, QString::number(run.status.last));
            save();
        }
    } else {
        ++run.failures;
        run.status.state = run.code == 401 ? u"password"_s : run.code == 0 ? u"offline"_s : u"error"_s;
        run.status.problem = run.problem;
        // an account can be closed after many wrong passwords
        const qint64 wait = run.code == 401 ? Longest : qMin(Longest, Minute << qMin(run.failures - 1, 6));
        run.next = boot + qMax(wait, run.wait * Second);
    }
    QMetaObject::invokeMethod(this, &Sync::changed, Qt::QueuedConnection); // it isn't over until then
}

bool Sync::failed(Run &run, const Dav::Answer &answer)
{
    if (answer.ok())
        return false;
    run.code = answer.code;
    run.problem = answer.problem;
    run.wait = qMax(run.wait, answer.wait);
    return true;
}

bool Sync::written(Run &run, bool ok)
{
    if (!ok) {
        run.code = 1; // not the fault of the server
        run.problem = tr("It couldn't be written to the disk: %1").arg(m_store->problem());
    }
    return ok;
}

QUrl Sync::server(const QString &id) const
{
    const Folder *folder = m_store->folder(id);
    return folder ? QUrl(folder->href) : QUrl();
}

// ---- One round of an account

Task<bool> Sync::whole(QString id)
{
    Run &run = m_runs[id];
    if (!run.ready) {
        const auto [password, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(id, then); });
        const Account *account = m_store->account(id);
        if (!account || !problem.isEmpty() || password.isEmpty()) {
            run.code = 401;
            run.problem = problem.isEmpty() ? tr("There is no password for it in the keyring.") : problem;
            finish(id, false);
            co_return false;
        }
        run.dav = std::make_unique<Dav>(Dav::Calendars);
        run.dav->setServer(QUrl(account->home), account->user, password, account->plain);
        run.ready = true;
    }
    const auto [found, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->folders(m_store->account(id)->home, then); });
    if (failed(run, answer)) {
        if (answer.code == 401)
            run.ready = false; // the password is read again the next time
        finish(id, false);
        co_return false;
    }

    // which calendars there are
    m_store->begin();
    QHash<QString, Folder> known;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (one.account == id)
            known.insert(path(QUrl(one.href)), one);
    struct Work { QString folder, token, tag; };
    QList<Work> work;
    for (const Dav::File &one : found) {
        const bool fresh = !known.contains(path(QUrl(one.href)));
        Folder folder = known.take(path(QUrl(one.href)));
        const Folder before = folder;
        if (fresh)
            folder = {QUuid::createUuid().toString(QUuid::Id128).left(12), id, {}, colorOf(one.color, m_store->folders().size()), u"dav"_s, one.href};
        folder.name = one.name.isEmpty() ? QUrl(one.href).path().section(u'/', -1, -1, QString::SectionSkipEmpty) : one.name.left(100);
        folder.readOnly = !one.writable;
        if (folder.state == "gone"_L1)
            folder.state.clear();
        if (fresh || folder.name != before.name || folder.readOnly != before.readOnly || folder.state != before.state)
            m_store->save(folder);
        work << Work{folder.id, one.syncToken, one.changeTag};
    }
    for (Folder folder : std::as_const(known)) // what we have of it stays: it can be a mistake, and there can be changes that the server never saw
        if (folder.state != "gone"_L1) {
            folder.state = u"gone"_s;
            m_store->save(folder);
            told(u"folder"_s, {{u"name"_s, folder.name}});
        }
    bool ok = written(run, save());

    for (const Work &one : std::as_const(work)) {
        if (!ok)
            break;
        // first what was changed here, as nothing is lost by it: the server says no when it has another change
        const bool pushed = co_await push(id, one.folder);
        if (!pushed && (run.code == 0 || run.code == 401 || run.code == 429 || run.code == 503)) {
            ok = false;
            break;
        }
        const bool pulled = co_await pull(id, one.folder, one.token, one.tag);
        ok = pushed && pulled;
    }
    finish(id, ok);
    co_return ok;
}

Task<bool> Sync::push(QString account, QString folder)
{
    Run &run = m_runs[account];
    bool ok = true;
    const Folder *is = m_store->folder(folder);
    const QList<qint64> waiting = is && !is->readOnly ? m_store->waiting(folder) : QList<qint64>();
    for (const qint64 id : waiting) {
        Item item = m_store->item(id);
        if (!item.id || !item.dirty || !item.theirs.isEmpty())
            continue;
        const QString name = item.href.isEmpty() ? path(server(folder).resolved(QUrl(fileName(item.uid)))) : item.href;
        const QUrl url = server(folder).resolved(QUrl(name));
        QList<QPair<QByteArray, QByteArray>> headers;
        const bool strong = !item.tag.isEmpty() && !item.tag.startsWith("W/"_L1);
        if (!item.href.isEmpty() && !strong) {
            // a server without tags: look before writing over it
            if (!co_await look(account, id, name)) {
                ok = false;
                break;
            }
            item = m_store->item(id);
            if (!item.dirty || !item.theirs.isEmpty() || item.href.isEmpty())
                continue;
        } else if (strong) {
            headers.emplaceBack("If-Match", item.tag.toLatin1());
        } else if (!item.gone) {
            headers.emplaceBack("If-None-Match", "*");
        }
        if (!item.gone)
            headers.emplaceBack("Content-Type", "text/calendar; charset=utf-8; component=VEVENT");
        const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send(item.gone ? "DELETE" : "PUT", url, headers, item.gone ? QByteArray() : item.ics, then); });
        if (item.gone && (answer.ok() || answer.code == 404 || answer.code == 410)) {
            m_store->begin();
            const Item now = m_store->item(id);
            if (now.gone) {
                m_store->drop(id);
            } else if (now.id) { // it was brought back in the meantime
                Item again = now;
                again.href.clear();
                again.tag.clear();
                m_store->change(again);
            }
            ok = written(run, save()) && ok;
        } else if (!item.gone && answer.ok()) {
            sent(id, item.rev, item.ics, name, answer.tag);
            if (answer.tag.isEmpty() && !co_await look(account, id, name)) // the server changed something in it, or doesn't say
                ok = false;
        } else if (answer.code == 412 || (answer.code == 404 && !item.tag.isEmpty()) || answer.code == 409) {
            const bool seen = co_await look(account, id, name);
            const Item now = m_store->item(id);
            if (!seen)
                ok = false;
            else if (answer.code == 409 && now.dirty && now.rev == item.rev)
                refuse(id, item.rev, answer.problem);
            else if (now.dirty && now.theirs.isEmpty())
                run.again = true; // with what it knows now
        } else if (answer.sure()) {
            refuse(id, item.rev, answer.problem);
        } else {
            failed(run, answer);
            ok = false;
        }
        if (!ok && (run.code == 0 || run.code == 401 || run.code == 429 || run.code == 503))
            break;
    }
    co_return ok;
}

Task<bool> Sync::look(QString account, qint64 id, QString href)
{
    Run &run = m_runs[account];
    const QString folder = m_store->item(id).folder;
    const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send("GET", server(folder).resolved(QUrl(href)), {{"Accept", "text/calendar"}, {"Accept-Encoding", "identity"}}, {}, then); });
    if (answer.code == 404 || answer.code == 410) {
        lose(folder, {href});
        co_return true;
    }
    if (failed(run, answer))
        co_return false;
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.href.isEmpty()) { // an answer of before was lost on the way, or somebody has the same name
        item.href = href;
        m_store->change(item);
    }
    take(folder, href, answer.body, answer.tag);
    co_return written(run, save());
}

Task<bool> Sync::pull(QString account, QString id, QString token, QString tag)
{
    Run &run = m_runs[account];
    const Folder folder = m_store->folder(id) ? *m_store->folder(id) : Folder();
    if (folder.id.isEmpty())
        co_return true;
    const bool letGo = m_letGo.contains(id);
    if (!letGo && folder.doubt.isEmpty() && ((!token.isEmpty() && token == folder.token) || (token.isEmpty() && !tag.isEmpty() && tag == folder.tag)))
        co_return true; // nothing happened there
    const QUrl url(folder.href);
    QStringList changed, gone;
    bool all = true;
    if (!folder.token.isEmpty() && !token.isEmpty()) {
        const auto [files, next, answer] = co_await Reply<QList<Dav::File>, QString, Dav::Answer>([&](auto then) { run.dav->changes(url, folder.token, then); });
        if (answer.ok()) {
            all = false;
            const auto tags = m_store->tags(id);
            for (const Dav::File &one : files) {
                const QString href = path(url.resolved(QUrl(one.href)));
                if (one.code == 404 || one.code == 410) {
                    if (tags.contains(href))
                        gone << href;
                } else if (one.tag.isEmpty() || tags.value(href) != one.tag) {
                    changed << href;
                }
            }
            if (!next.isEmpty())
                token = next;
        } else if (!answer.sure()) {
            failed(run, answer);
            co_return false;
        } // else it has forgotten this token: all of it, from the start
    }
    if (all) {
        const auto [files, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->list(url, then); });
        if (failed(run, answer))
            co_return false;
        auto tags = m_store->tags(id);
        for (const Dav::File &one : files) {
            const QString href = path(url.resolved(QUrl(one.href)));
            const bool known = tags.contains(href);
            const QString had = tags.take(href);
            if (!known || one.tag.isEmpty() || had != one.tag)
                changed << href;
        }
        gone = tags.keys();
    }
    changed.removeDuplicates();

    QStringList missing;
    if (!co_await fetch(account, id, changed, &missing))
        co_return false;
    if (!gone.isEmpty()) {
        const bool asked = tooMany(id, gone.size(), m_store->tags(id).size());
        if (asked)
            co_return true; // the token stays, so it is seen again
        if (all) { // it isn't on the list. Is it really gone?
            QStringList sure;
            if (!co_await fetch(account, id, gone, &sure))
                co_return false;
            gone = sure;
        }
        lose(id, gone);
    }
    if (const Folder *now = m_store->folder(id)) {
        Folder done = *now;
        done.token = token;
        done.tag = tag;
        done.doubt = {};
        m_store->begin();
        m_store->save(done);
        m_letGo.remove(id);
        co_return written(run, save());
    }
    co_return true;
}

Task<bool> Sync::fetch(QString account, QString id, QStringList hrefs, QStringList *gone)
{
    Run &run = m_runs[account];
    const QUrl url = server(id);
    bool together = true;
    while (!hrefs.isEmpty()) {
        QStringList some = hrefs.mid(0, Batch);
        hrefs = hrefs.mid(Batch);
        if (together) {
            const auto [files, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->fetch(url, some, then); });
            if (answer.ok()) {
                m_store->begin();
                for (const Dav::File &one : files) {
                    const QString href = path(url.resolved(QUrl(one.href)));
                    if (!some.contains(href))
                        continue;
                    if (one.code == 404 || one.code == 410)
                        *gone << href;
                    else if (one.data.isEmpty())
                        continue;
                    else
                        take(id, href, one.data, one.tag);
                    some.removeOne(href);
                }
                if (!written(run, save()))
                    co_return false;
            } else if (answer.sure()) {
                together = false; // it doesn't know how
            } else {
                failed(run, answer);
                co_return false;
            }
        }
        for (const QString &href : std::as_const(some)) { // what it left out
            const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send("GET", url.resolved(QUrl(href)), {{"Accept", "text/calendar"}, {"Accept-Encoding", "identity"}}, {}, then); });
            if (answer.code == 404 || answer.code == 410) {
                *gone << href;
                continue;
            }
            if (answer.sure())
                continue; // one that nobody can read doesn't stop the others
            if (failed(run, answer))
                co_return false;
            m_store->begin();
            take(id, href, answer.body, answer.tag);
            if (!written(run, save()))
                co_return false;
        }
    }
    co_return true;
}

// ---- What it means for one event. Everything here is inside of a change of the store.

void Sync::take(const QString &folder, const QString &href, const QByteArray &ics, const QString &tag)
{
    const QList<Part> parts = Part::read(ics);
    if (parts.isEmpty() || parts.first().name != "VCALENDAR" || parts.first().parts.isEmpty()) {
        qWarning("The server has something at %s that isn't an event", qPrintable(href));
        return; // what we have of it stays
    }
    const Series series(ics); // a task has none, and is only kept in mind
    Item item = m_store->withHref(folder, href);
    if (!item.id && !series.uid().isEmpty()) {
        const QList<Item> same = m_store->withUid(folder, series.uid());
        for (const Item &one : same)
            if (one.href.isEmpty())
                item = one; // made here, and the answer to it was lost
        item.href = href;
    }
    if (!item.id) {
        m_store->add({0, folder, series.uid(), href, tag, ics});
        return;
    }
    if (!item.dirty) {
        if (!series.good() && m_store->series(item.id))
            return; // it was an event, and now nobody can read it
        if (item.ics == ics && item.tag == tag)
            return;
        item.ics = ics;
        item.tag = tag;
        item.uid = series.uid();
        m_store->change(item);
        return;
    }
    if (!tag.isEmpty() && item.tag == tag)
        return; // the change here is on top of this one
    const QByteArray there = essence(ics);
    if (!item.gone && there == essence(item.ics)) {
        item.ics = ics;
        item.tag = tag;
        item.dirty = false;
        item.base = item.theirs = {};
        item.theirTag.clear();
        item.refused.clear();
    } else if (!item.base.isEmpty() && there == essence(item.base)) {
        item.tag = tag;
        item.base = ics;
        item.theirs = {};
        item.theirTag.clear();
    } else if (item.gone) {
        // deleted here and changed there: the change is newer than what was deleted
        item.ics = ics;
        item.tag = tag;
        item.gone = item.dirty = false;
        item.base = {};
        told(u"back"_s, {{u"title"_s, titleOf(ics)}});
    } else {
        item.theirs = ics;
        item.theirTag = tag;
    }
    m_store->change(item);
}

void Sync::sent(qint64 id, qint64 rev, const QByteArray &ics, const QString &href, const QString &tag)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id) {
        item.href = href;
        item.tag = tag;
        item.dirty = item.rev != rev; // changed again while it was on the way
        item.base = item.dirty ? ics : QByteArray();
        m_store->change(item);
    }
    save();
}

void Sync::refuse(qint64 id, qint64 rev, const QString &problem)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.rev == rev) {
        item.refused = problem;
        m_store->change(item);
        told(u"refused"_s, {{u"title"_s, titleOf(item.ics)}, {u"problem"_s, problem}});
    }
    save();
}

void Sync::lose(const QString &folder, const QStringList &hrefs)
{
    m_store->begin();
    for (const QString &href : hrefs) {
        Item item = m_store->withHref(folder, href);
        if (!item.id)
            continue;
        if (!item.dirty || item.gone) {
            m_store->drop(item.id);
            continue;
        }
        // changed here and deleted there: it is made again
        item.href.clear();
        item.tag.clear();
        item.base = item.theirs = {};
        item.theirTag.clear();
        m_store->change(item);
        told(u"kept"_s, {{u"title"_s, titleOf(item.ics)}});
        for (auto &[id, run] : m_runs)
            if (const Folder *is = m_store->folder(folder); is && is->account == id)
                run.again = true;
    }
    save();
}

bool Sync::tooMany(const QString &id, qsizetype gone, qsizetype all)
{
    if (m_letGo.contains(id) || !((gone >= 3 && gone == all) || (gone > 5 && gone * 2 > all)))
        return false;
    Folder folder = *m_store->folder(id);
    const QJsonObject doubt{{u"gone"_s, gone}, {u"all"_s, all}};
    if (folder.doubt != doubt) {
        m_store->begin();
        folder.doubt = doubt;
        m_store->save(folder);
        save();
    }
    return true;
}

// ---- The answers of the person

void Sync::resolve(qint64 id, const QString &how)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.dirty && !item.theirs.isEmpty()) {
        if (how == "both"_L1) { // the one from here as another event
            const QString uid = Edit::newUid();
            m_store->add({0, item.folder, uid, {}, {}, Edit::withUid(item.ics, uid), {}, true});
        }
        if (how == "mine"_L1) {
            item.base = item.theirs; // on top of theirs
        } else {
            item.ics = item.theirs;
            item.dirty = false;
            item.base = {};
        }
        item.tag = item.theirTag;
        item.theirs = {};
        item.theirTag.clear();
        m_store->change(item);
    }
    m_store->commit(); // not save(): the servers have to know
}

void Sync::answer(const QString &id, bool gone)
{
    const Folder *is = m_store->folder(id);
    if (!is || is->doubt.isEmpty())
        return;
    if (gone) {
        m_letGo << id;
        now(is->account);
        return;
    }
    Folder folder = *is;
    m_store->begin();
    if (folder.kind == "dav"_L1 && !folder.readOnly) {
        // all of them are new for the server; those that it has all the same are found by their name
        const QList<qint64> all = m_store->all(id);
        for (const qint64 one : all) {
            Item item = m_store->item(one);
            if (item.gone || !m_store->series(one))
                continue;
            item.tag.clear();
            item.href.clear();
            item.base = {};
            item.dirty = true;
            m_store->change(item);
        }
        folder.token.clear();
        folder.tag.clear();
    } else {
        folder.token = u"kept"_s; // until it is another one
    }
    folder.doubt = {};
    m_store->save(folder);
    m_store->commit();
}

// ---- A calendar that is only a file somewhere (.ics)

Task<bool> Sync::feed(QString id)
{
    Run &run = m_runs[id];
    if (!run.ready) {
        const auto [address, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(id, then); });
        const Account *account = m_store->account(id);
        if (!account || !problem.isEmpty() || address.isEmpty()) {
            run.code = 401;
            run.problem = problem.isEmpty() ? tr("Its address isn't in the keyring any more.") : problem;
            finish(id, false);
            co_return false;
        }
        run.dav = std::make_unique<Dav>(Dav::Calendars);
        run.dav->setServer(QUrl(address), {}, {}, account->plain);
        run.ready = true;
    }
    QString folderId;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (one.account == id)
            folderId = one.id;
    const Folder folder = m_store->folder(folderId) ? *m_store->folder(folderId) : Folder();
    if (folder.id.isEmpty())
        co_return false;
    const bool letGo = m_letGo.contains(folderId);
    QList<QPair<QByteArray, QByteArray>> headers{{"Accept", "text/calendar, text/plain;q=0.5, */*;q=0.1"}};
    const bool sameAsBefore = folder.doubt.isEmpty() && !letGo;
    if (const QByteArray etag = folder.tag.toLatin1(); sameAsBefore && !etag.isEmpty())
        headers.emplaceBack("If-None-Match", etag);
    const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send("GET", run.dav->server(), headers, {}, then); });
    if (answer.code == 304) {
        finish(id, true);
        co_return true;
    }
    if (failed(run, answer)) {
        finish(id, false);
        co_return false;
    }
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(answer.body, QCryptographicHash::Sha256).toHex());
    if (sameAsBefore && folder.token.section(u' ', -1) == hash) { // without a tag, or with a new one for the same
        finish(id, true);
        co_return true;
    }
    const auto [read] = co_await Reply<std::shared_ptr<Bundle::Events>>([&](auto then) {
        QThreadPool::globalInstance()->start([body = answer.body, then, self = QPointer(this)] {
            const auto events = std::make_shared<Bundle::Events>(Bundle::split(body));
            QMetaObject::invokeMethod(qApp, [=] {
                if (self)
                    then(events);
            }, Qt::QueuedConnection);
        });
    });
    if (!read->problem.isEmpty() && read->all.isEmpty()) {
        run.code = 1;
        run.problem = read->problem;
        finish(id, false);
        co_return false;
    }
    const auto tags = m_store->tags(folderId); // the name of each is its UID, and the tag what was in it
    QHash<QString, QString> left = tags;
    QList<const Bundle::One *> changed;
    for (const Bundle::One &one : std::as_const(read->all)) {
        const bool known = left.contains(one.uid);
        if (!known || left.value(one.uid) != QString::fromLatin1(QCryptographicHash::hash(one.ics, QCryptographicHash::Sha1).toHex()))
            changed << &one;
        left.remove(one.uid);
    }
    const bool cut = !read->problem.isEmpty(); // it ends in the middle: what isn't in it isn't gone
    const bool kept = folder.token == "kept"_L1 || folder.token == "kept "_L1 + hash; // the person said to keep what this one doesn't have
    const bool asked = !cut && !kept && !left.isEmpty() && tooMany(folderId, left.size(), tags.size());
    bool ok = true;
    for (qsizetype i = 0; ok && i < changed.size(); i += 500) { // the others are answered in between
        if (i)
            co_await Reply<int>([&](auto then) { QMetaObject::invokeMethod(this, [then] { then(0); }, Qt::QueuedConnection); });
        if (!m_store->folder(folderId))
            co_return false;
        m_store->begin();
        for (const Bundle::One *one : changed.mid(i, 500)) {
            Item item = m_store->withHref(folderId, one->uid);
            const bool fresh = !item.id;
            item.folder = folderId;
            item.uid = item.href = one->uid;
            item.tag = QString::fromLatin1(QCryptographicHash::hash(one->ics, QCryptographicHash::Sha1).toHex());
            item.ics = one->ics;
            fresh ? void(m_store->add(item)) : m_store->change(item);
        }
        ok = save();
    }
    if (ok && !asked) {
        m_store->begin();
        if (!cut && !kept)
            for (auto it = left.cbegin(); it != left.cend(); ++it)
                m_store->drop(m_store->withHref(folderId, it.key()).id);
        Folder done = *m_store->folder(folderId);
        done.doubt = {};
        done.tag = answer.tag;
        done.token = cut ? QString() : (kept ? u"kept "_s : QString()) + hash;
        m_store->save(done);
        m_letGo.remove(folderId);
        ok = save();
    }
    written(run, ok);
    if (cut) {
        ok = false;
        run.code = 1;
        run.problem = read->problem;
    }
    finish(id, ok);
    co_return ok;
}

// ---- Accounts

void Sync::add(const QJsonObject &fields, const Added &then)
{
    const int number = ++m_number;
    auto dav = std::make_shared<Dav>(Dav::Calendars);
    const auto done = [this, number, then](const QString &id, const QString &problem, const QString &kind) {
        then(id, problem, kind);
        QMetaObject::invokeMethod(this, [this, number] { m_adding.erase(number); }, Qt::QueuedConnection); // it is still running here
    };
    m_adding[number] = adding(fields, done, dav);
    m_adding[number].start();
}

Task<QString> Sync::adding(QJsonObject fields, Added then, std::shared_ptr<Dav> dav)
{
    const QUrl url = Dav::address(fields.value("url"_L1).toString());
    const bool plain = fields.value("plain"_L1).toBool(), ics = fields.value("kind"_L1).toString() == "ics"_L1;
    const QString user = fields.value("user"_L1).toString().trimmed(), password = fields.value("password"_L1).toString(), name = fields.value("name"_L1).toString().simplified().left(100);
    QString problem, kind;
    if (!url.isValid())
        problem = tr("This isn't the address of a calendar.");
    else if (!Dav::safe(url) && !plain) {
        problem = tr("The connection to %1 isn't encrypted: others in the network can read the password and the events.").arg(url.host());
        kind = u"plain"_s;
    } else if (!ics && (user.isEmpty() || password.isEmpty()))
        problem = tr("The name and the password are missing.");
    if (!problem.isEmpty()) {
        then({}, problem, kind);
        co_return {};
    }
    Account account{QUuid::createUuid().toString(QUuid::Id128).left(12), ics ? u"ics"_s : u"dav"_s, name, {}, user, {}, plain};
    QList<Dav::File> found;
    dav->setServer(url, user, password, plain);
    if (ics) {
        const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { dav->send("GET", url, {{"Accept", "text/calendar, */*;q=0.1"}}, {}, then); });
        const QList<Part> parts = Part::read(answer.body.left(200'000));
        if (!answer.ok())
            problem = answer.problem;
        else if (!answer.body.trimmed().startsWith("BEGIN:VCALENDAR") && (parts.isEmpty() || parts.first().name != "VCALENDAR"))
            problem = tr("There is no calendar at this address.");
        account.url = url.host(); // the address itself is as good as a password
        account.mark = QCryptographicHash::hash(url.toString(QUrl::FullyEncoded).toUtf8(), QCryptographicHash::Sha256).toHex();
        if (account.name.isEmpty()) {
            const qsizetype at = answer.body.indexOf("X-WR-CALNAME:");
            account.name = at < 0 ? url.host() : Line::plain(answer.body.mid(at + 13, answer.body.indexOf('\n', at) - at - 13).trimmed()).left(100);
        }
    } else {
        const auto [home, folders, answer] = co_await Reply<QString, QList<Dav::File>, Dav::Answer>([&](auto then) { dav->discover(then); });
        if (!answer.ok())
            problem = answer.problem;
        else if (folders.isEmpty())
            problem = tr("There are no calendars at this address.");
        account.url = url.toString();
        account.home = home;
        account.name = name.isEmpty() ? url.host() : name;
    }
    const QList<Account> others = m_store->accounts();
    for (const Account &one : others)
        if (one.kind == account.kind && (ics ? one.mark == account.mark : one.home == account.home && one.user == account.user))
            problem = tr("It is here already: %1").arg(one.name);
    if (problem.isEmpty()) {
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(account.id, u"Vitro Calendar: "_s + account.name, ics ? url.toString(QUrl::FullyEncoded) : password, then); });
        problem = refused;
    }
    if (problem.isEmpty()) {
        m_store->begin();
        m_store->save(account);
        if (ics)
            m_store->save(Folder{QUuid::createUuid().toString(QUuid::Id128).left(12), account.id, account.name, colorOf({}, m_store->folders().size()), u"ics"_s, {}, true});
        if (!m_store->commit()) {
            problem = m_store->problem();
            m_secrets->remove(account.id);
        }
    }
    if (!problem.isEmpty()) {
        then({}, problem, {});
        co_return {};
    }
    m_runs[account.id];
    begin(account.id);
    then(account.id, {}, {});
    co_return account.id;
}

void Sync::setPassword(const QString &id, const QString &password, const std::function<void(const QString &)> &then)
{
    const Account *account = m_store->account(id);
    if (!account || account->kind != "dav"_L1 || password.isEmpty())
        return then(tr("The name and the password are missing."));
    m_secrets->write(id, u"Vitro Calendar: "_s + account->name, password, [=, this](const QString &problem) {
        if (const auto it = m_runs.find(id); problem.isEmpty() && it != m_runs.end()) {
            it->second.task = {};
            it->second.ready = false;
            now(id);
        }
        then(problem);
    });
}

bool Sync::remove(const QString &id)
{
    m_store->begin();
    m_store->dropAccount(id);
    m_store->setMeta(u"synced/"_s + id, {});
    if (!m_store->commit())
        return false;
    m_runs.erase(id);
    m_secrets->remove(id);
    Q_EMIT changed();
    return true;
}
