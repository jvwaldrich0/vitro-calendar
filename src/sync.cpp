// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync.h"
#include "bundle.h"
#include "edit.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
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

Sync::Sync(Store *store, Clock *clock, Secrets *secrets, const Google::Places &places, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
    , m_secrets(secrets)
    , m_google(places)
{
    connect(store, &Store::itemsChanged, this, [this](const QList<qint64> &) {
        if (!m_mine)
            later();
    });
}

Sync::~Sync()
{
    m_sign = {};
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
    run.off = false;
    run.problem.clear();
    run.before = run.status;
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
        run.status = {u"fine"_s, {}, m_clock->wall(), {}};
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
    } else if (run.code == 401 && account->kind == "google"_L1 && boot - run.asked > Minute) { // what lets it in lasts an hour, or less
        run.until = 0;
        run.status = run.before;
        run.next = boot + Second;
    } else {
        ++run.failures;
        run.status.state = run.code == 401 ? u"password"_s : run.code == 0 ? u"offline"_s : u"error"_s;
        run.status.problem = run.problem;
        run.status.page = run.off ? run.project : QString();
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
    run.off = answer.off;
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
    const bool google = m_store->account(id)->kind == "google"_L1;
    if (google) {
        if (!co_await enter(id)) {
            finish(id, false);
            co_return false;
        }
    } else if (!run.ready) {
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
    auto [found, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) {
        if (google)
            m_google.calendars(run.access, [then](const QList<Dav::File> &all, const QString &, const Dav::Answer &answer) { then(all, answer); });
        else
            run.dav->folders(m_store->account(id)->home, then);
    });
    if (failed(run, answer)) {
        if (answer.code == 401)
            run.ready = false; // the password is read again the next time
        finish(id, false);
        co_return false;
    }
    bool fine = true;
    QSet<QString> shut; // it is on the list, but its events can't be read
    if (google) // the list doesn't say if something changed in them
        for (Dav::File &one : found) {
            const auto [is, what] = co_await Reply<Dav::File, Dav::Answer>([&](auto then) { run.dav->folder(QUrl(one.href), then); });
            one.syncToken = is.syncToken;
            one.changeTag = is.changeTag;
            if (what.ok())
                continue;
            shut << one.href;
            if (what.sure() && what.code != 401)
                continue; // it has none for other programs
            failed(run, what);
            fine = false;
            if (run.stop()) {
                finish(id, false);
                co_return false;
            }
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
        if (fresh && shut.contains(one.href))
            continue;
        Folder folder = known.take(path(QUrl(one.href)));
        const Folder before = folder;
        if (fresh)
            folder = {QUuid::createUuid().toString(QUuid::Id128).left(12), id, {}, colorOf(one.color, m_store->folders().size()), u"dav"_s, one.href};
        folder.name = one.name.isEmpty() ? QUrl(one.href).path().section(u'/', -1, -1, QString::SectionSkipEmpty) : one.name.left(100);
        folder.readOnly = !one.writable || !run.writes;
        if (fresh)
            folder.hidden = !one.shown;
        if (const QString key = u"color/"_s + folder.id; !one.color.isEmpty() && m_store->meta(key) != one.color) { // it was changed there; until then the one that was chosen here stays
            folder.color = colorOf(one.color, 0);
            m_store->setMeta(key, one.color);
        }
        if (folder.state == "gone"_L1)
            folder.state.clear();
        if (fresh || folder.name != before.name || folder.readOnly != before.readOnly || folder.state != before.state || folder.color != before.color)
            m_store->save(folder);
        if (!shut.contains(one.href))
            work << Work{folder.id, one.syncToken, one.changeTag};
    }
    for (Folder folder : std::as_const(known)) // what we have of it stays: it can be a mistake, and there can be changes that the server never saw
        if (folder.state != "gone"_L1) {
            folder.state = u"gone"_s;
            m_store->save(folder);
            told(u"folder"_s, {{u"name"_s, folder.name}});
        }
    if (!written(run, save())) {
        finish(id, false);
        co_return false;
    }

    for (const Work &one : std::as_const(work)) {
        // first what was changed here, as nothing is lost by it: the server says no when it has another change
        const bool pushed = co_await push(id, one.folder);
        if (!pushed && run.stop()) {
            fine = false;
            break;
        }
        const bool pulled = co_await pull(id, one.folder, one.token, one.tag);
        fine = fine && pushed && pulled;
        if (!pulled && run.stop())
            break; // else only this one has a problem
    }
    finish(id, fine);
    co_return fine;
}

// Lets this program in at Google for an hour, with what the person allowed once.
Task<bool> Sync::enter(QString id)
{
    Run &run = m_runs[id];
    if (!run.access.isEmpty() && m_clock->boot() < run.until)
        co_return true;
    run.asked = m_clock->boot();
    const auto [kept, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(id, then); });
    const QJsonObject all = QJsonDocument::fromJson(kept.toUtf8()).object();
    const QString token = all.value("token"_L1).toString();
    if (!problem.isEmpty() || token.isEmpty()) {
        run.code = 401;
        run.problem = problem.isEmpty() ? tr("The sign-in isn't in the keyring any more. Sign in again.") : problem;
        co_return false;
    }
    const auto [grant] = co_await Reply<Google::Grant>([&](auto then) { m_google.refresh({all.value("client"_L1).toString(), all.value("secret"_L1).toString(), {}}, token, then); });
    if (failed(run, grant.answer))
        co_return false;
    if (!grant.refresh.isEmpty() && grant.refresh != token) { // it gave another one for the next time
        QJsonObject now = all;
        now["token"_L1] = grant.refresh;
        const Account *account = m_store->account(id);
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(id, u"Vitro Calendar: "_s + (account ? account->name : QString()), QString::fromUtf8(QJsonDocument(now).toJson(QJsonDocument::Compact)), then); });
        if (!refused.isEmpty())
            qWarning("The keyring didn't take the new sign-in: %s", qPrintable(refused));
    }
    run.access = grant.access;
    run.writes = grant.writes && !all.value("look"_L1).toBool();
    run.project = Google::enable(all.value("client"_L1).toString()).toString();
    run.until = run.asked + qMax(0, grant.lasts - 60) * Second;
    run.dav = std::make_unique<Dav>(Dav::Calendars);
    run.dav->setToken(m_google.home(), run.access, &Google::judge);
    co_return true;
}

bool Sync::atGoogle(const QString &id) const
{
    const Folder *folder = m_store->folder(id);
    const Account *account = folder ? m_store->account(folder->account) : nullptr;
    return account && account->kind == "google"_L1;
}

Task<bool> Sync::push(QString account, QString folder)
{
    Run &run = m_runs[account];
    bool ok = true;
    const Folder *is = m_store->folder(folder);
    const bool google = atGoogle(folder); // it knows If-Match, but no other condition, and writes events in its own way
    const QList<qint64> waiting = is && !is->readOnly ? m_store->waiting(folder) : QList<qint64>();
    for (const qint64 id : waiting) {
        Item item = m_store->item(id);
        if (!item.id || !item.dirty || !item.theirs.isEmpty())
            continue;
        const QString name = item.href.isEmpty() ? path(server(folder).resolved(QUrl(google ? QString::fromLatin1(QUrl::toPercentEncoding(item.uid)) + u".ics"_s : fileName(item.uid)))) : item.href;
        const QUrl url = server(folder).resolved(QUrl(name));
        QList<QPair<QByteArray, QByteArray>> headers;
        bool strong = !item.tag.isEmpty() && !item.tag.startsWith("W/"_L1);
        if (!strong && (!item.href.isEmpty() || (google && !item.gone))) {
            // a server without tags: look before writing over it
            const bool fresh = item.href.isEmpty();
            if (!co_await look(account, id, name)) {
                ok = false;
                break;
            }
            item = m_store->item(id);
            if (!item.dirty || !item.theirs.isEmpty() || (!fresh && item.href.isEmpty()))
                continue;
            strong = google && !item.tag.isEmpty() && !item.tag.startsWith("W/"_L1);
        }
        if (strong) {
            headers.emplaceBack("If-Match", item.tag.toLatin1());
        } else if (!item.gone && item.href.isEmpty() && !google) {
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
            if ((answer.tag.isEmpty() || google) && !co_await look(account, id, name)) // the server changed something in it, or doesn't say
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
        } else if (answer.sure() || (answer.denied && ++run.denied[id] >= 3)) { // the calendar can be read, so it is about this one
            run.denied.remove(id);
            refuse(id, item.rev, answer.problem);
        } else {
            failed(run, answer);
            ok = false;
        }
        if (!ok && run.stop())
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
        } else if (!answer.sure() && !(answer.denied && run.failures >= 2)) {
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
        if (!item.id && atGoogle(folder))
            for (const Item &one : same)
                item = one; // it has each only once, and gave it another name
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
    const Account *account = m_store->account(id);
    if (!account) // without a name it would take away what is only on this computer
        return true;
    const bool google = account->kind == "google"_L1;
    m_store->begin();
    m_store->dropAccount(id);
    m_store->setMeta(u"synced/"_s + id, {});
    m_store->setMeta(u"look/"_s + id, {});
    if (!m_store->commit())
        return false;
    m_runs.erase(id);
    if (google)
        m_secrets->read(id, [this, id, self = QPointer(this)](const QString &kept, const QString &) {
            if (!self)
                return;
            m_secrets->remove(id);
            const QString token = QJsonDocument::fromJson(kept.toUtf8())["token"_L1].toString();
            const auto done = [this](bool ok) {
                if (ok)
                    return;
                m_store->begin();
                told(u"revoke"_s, {});
                m_store->commit();
            };
            token.isEmpty() ? done(false) : m_google.revoke(token, done);
        });
    else
        m_secrets->remove(id);
    Q_EMIT changed();
    return true;
}

// ---- Signing in at Google

void Sync::stand(const QString &state, const QString &problem, const QString &account)
{
    m_signing = {state, problem, account};
    Q_EMIT changed();
}

void Sync::signIn(const QJsonObject &fields, const std::function<void(const QString &, const QString &)> &then)
{
    stopSignIn();
    m_sign = sign(fields, then);
    m_sign.start();
}

void Sync::stopSignIn()
{
    m_google.stop();
    m_sign = {};
    stand({});
}

Task<bool> Sync::sign(QJsonObject fields, std::function<void(const QString &, const QString &)> then)
{
    const QString again = fields.value("account"_L1).toString();
    Google::Client client{fields.value("client"_L1).toString().trimmed(), fields.value("secret"_L1).toString().trimmed(), {}};
    if (const QString name = fields.value("file"_L1).toString(); !name.isEmpty()) {
        QFile file(name);
        client = file.open(QFile::ReadOnly) ? Google::Client::read(file.read(100'000)) : Google::Client{{}, {}, file.errorString()};
    } else if (client.id.isEmpty() && !again.isEmpty()) {
        const auto [kept, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(again, then); });
        const QJsonDocument all = QJsonDocument::fromJson(kept.toUtf8());
        client = {all["client"_L1].toString(), all["secret"_L1].toString(), problem};
    }
    if (client.problem.isEmpty() && client.id.isEmpty())
        client.problem = tr("The client ID is missing.");
    const Account *known = again.isEmpty() ? nullptr : m_store->account(again);
    const QString user = known ? known->user : QString();
    const bool look = fields.value("look"_L1).toBool();
    if (!client.problem.isEmpty()) {
        then({}, client.problem);
        co_return false;
    }
    const auto [grant] = co_await Reply<Google::Grant>([&](auto got) {
        const QUrl url = m_google.begin(client, user, look, [this, got](const Google::Grant &grant) { got(grant); });
        if (url.isEmpty()) {
            Google::Grant none;
            none.answer.problem = tr("This computer doesn't let the browser answer.");
            QMetaObject::invokeMethod(this, [got, none] { got(none); }, Qt::QueuedConnection);
        }
        stand(u"waiting"_s);
        then(QString::fromLatin1(url.toEncoded()), {});
    });
    if (!grant.answer.ok()) {
        stand(u"failed"_s, grant.answer.problem);
        co_return false;
    }
    stand(u"working"_s);
    const auto [found, who, answer] = co_await Reply<QList<Dav::File>, QString, Dav::Answer>([&](auto then) { m_google.calendars(grant.access, then); });
    QString problem = answer.problem;
    if (answer.ok() && who.isEmpty())
        problem = tr("The answer of Google can't be understood.");
    Account account{QUuid::createUuid().toString(QUuid::Id128).left(12), u"google"_s, who, u"https://calendar.google.com/"_s, who, m_google.home().toString(), false, {}};
    if (problem.isEmpty()) {
        const QList<Account> all = m_store->accounts();
        for (const Account &one : all)
            if (one.kind == "google"_L1 && one.user == who && again.isEmpty())
                account = one; // it is here already: signed in again
        if (!again.isEmpty()) {
            if (const Account *is = m_store->account(again); is && is->user == who)
                account = *is;
            else
                problem = tr("That was another account: %1").arg(who);
        }
    }
    if (problem.isEmpty()) {
        const QString kept = QString::fromUtf8(QJsonDocument(QJsonObject{{u"client"_s, client.id}, {u"secret"_s, client.secret}, {u"token"_s, grant.refresh}, {u"look"_s, !grant.writes}}).toJson(QJsonDocument::Compact));
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(account.id, u"Vitro Calendar: "_s + account.name, kept, then); });
        problem = refused;
    }
    if (problem.isEmpty()) {
        m_store->begin();
        m_store->save(account);
        m_store->setMeta(u"look/"_s + account.id, grant.writes ? QString() : u"1"_s);
        if (!m_store->commit()) {
            problem = m_store->problem();
            if (!m_store->account(account.id))
                m_secrets->remove(account.id);
        }
    }
    if (!problem.isEmpty()) {
        stand(u"failed"_s, problem);
        co_return false;
    }
    Run &run = m_runs[account.id];
    run.task = {};
    run.access.clear();
    run.until = 0;
    stand(u"done"_s, {}, account.id);
    now(account.id);
    co_return true;
}
