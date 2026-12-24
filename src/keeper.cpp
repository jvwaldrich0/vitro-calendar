// SPDX-License-Identifier: GPL-3.0-or-later
#include "keeper.h"
#include "bell.h"
#include "disk.h"

#include <QUrl>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
constexpr int MostTogether = 20'000, MostUndo = 20;
constexpr qint64 MostTime = 2000; // ms, for one question

QString dayText(Civil day)
{
    const Days::Date d = Days::to(day);
    return u"%1-%2-%3"_s.arg(d.year, 4, 10, u'0').arg(d.month, 2, 10, u'0').arg(d.day, 2, 10, u'0');
}

QString timeText(Civil time)
{
    const Civil day = Days::of(time);
    const int seconds = int(time - day * Day);
    QString out = u"%1T%2:%3"_s.arg(dayText(day)).arg(seconds / 3600, 2, 10, u'0').arg(seconds / 60 % 60, 2, 10, u'0');
    return seconds % 60 ? out + u":%1"_s.arg(seconds % 60, 2, 10, u'0') : out;
}

QString tagOf(const QByteArray &ics)
{
    return QString::fromLatin1(essence(ics));
}

Edit::Scope scopeOf(const QString &text)
{
    return text == "all"_L1 ? Edit::All : text == "following"_L1 ? Edit::Onwards : Edit::One;
}
}

Keeper::Keeper(Store *store, Clock *clock, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
{
}

void Keeper::start()
{
    if (!m_store->folders().isEmpty())
        return;
    m_store->begin();
    m_store->save(Folder{u"local"_s, {}, tr("Personal"), u"#3daee9"_s, u"local"_s});
    m_store->commit();
}

QJsonObject Keeper::fail(const QString &problem)
{
    m_problem = problem.isEmpty() ? tr("It couldn't be saved.") : problem;
    return {};
}

QString Keeper::local(qint64 moment) const
{
    return timeText(Zone().civil(moment, m_clock->zone()));
}

// ---- What there is

QJsonArray Keeper::calendars() const
{
    QJsonArray out;
    const QList<Folder> all = m_store->folders();
    for (const Folder &one : all) {
        QJsonObject row{{u"id"_s, one.id}, {u"name"_s, one.name}, {u"color"_s, one.color}, {u"kind"_s, one.kind}, {u"account"_s, one.account}, {u"readOnly"_s, one.readOnly}, {u"hidden"_s, one.hidden}, {u"events"_s, m_store->count(one.id)}, {u"gone"_s, one.state == "gone"_L1}};
        if (!one.doubt.isEmpty())
            row.insert(u"doubt"_s, one.doubt);
        if (const Account *account = m_store->account(one.account); account && account->kind == "google"_L1) // its name there, for programs that have the same one from elsewhere
            row.insert(u"google"_s, QUrl(one.href).path(QUrl::FullyDecoded).section(u'/', -3, -3));
        out << row;
    }
    return out;
}

QString Keeper::writable(const QString &wanted) const
{
    const auto fits = [](const Folder *one) { return one && !one->readOnly && one->state != "gone"_L1; };
    if (fits(m_store->folder(wanted)))
        return wanted;
    if (const QString usual = m_store->meta(u"calendar"_s); fits(m_store->folder(usual)))
        return usual;
    const QList<Folder> all = m_store->folders();
    for (const Folder &one : all)
        if (fits(&one))
            return one.id;
    return {};
}

QJsonObject Keeper::settings() const
{
    const QString remind = m_store->meta(u"remind"_s);
    return {{u"calendar"_s, writable({})}, {u"remind"_s, remind.isEmpty() ? 10 : remind.toInt()}}; // minutes before a new event, -1 for none
}

void Keeper::setSettings(const QJsonObject &fields)
{
    m_store->begin();
    if (const QString calendar = fields.value("calendar"_L1).toString(); m_store->folder(calendar))
        m_store->setMeta(u"calendar"_s, calendar);
    if (fields.contains("remind"_L1))
        m_store->setMeta(u"remind"_s, QString::number(qBound(-1, fields.value("remind"_L1).toInt(), 40320)));
    if (!m_store->commit())
        fail(m_store->problem());
}

QJsonObject Keeper::brief(const Occurrence &one, const Series &series, qint64 id, const Folder &folder) const
{
    const Event &event = series.events()[one.event];
    const Part &part = *event.part;
    QJsonObject out{{u"id"_s, id}, {u"key"_s, QString::fromLatin1(one.key)}, {u"calendar"_s, folder.id}, {u"title"_s, part.text("SUMMARY").simplified().left(300)}, {u"allDay"_s, one.whole}};
    if (one.whole) {
        out.insert(u"start"_s, dayText(one.first));
        out.insert(u"end"_s, dayText(one.last));
    } else {
        out.insert(u"start"_s, local(one.start));
        out.insert(u"end"_s, local(one.end));
        out.insert(u"at"_s, one.start * 1000);
        out.insert(u"until"_s, one.end * 1000);
    }
    if (const QString place = part.text("LOCATION").simplified().left(300); !place.isEmpty())
        out.insert(u"place"_s, place);
    const auto put = [&](QLatin1StringView name, bool yes) {
        if (yes)
            out.insert(name, true);
    };
    put("repeats"_L1, series.repeats());
    put("reminds"_L1, !event.alarms.isEmpty());
    put("readOnly"_L1, !whyNot(folder, series).isEmpty());
    put("free"_L1, part.value("TRANSP") == "TRANSPARENT");
    put("tentative"_L1, part.value("STATUS").toUpper() == "TENTATIVE");
    put("cancelled"_L1, event.cancelled);
    put("invitation"_L1, part.line("ATTENDEE"));
    if (const QString link = meetingLink(part); !link.isEmpty())
        out.insert(u"link"_s, link);
    return out;
}

QJsonObject Keeper::events(const QDate &from, const QDate &to) const
{
    if (!from.isValid() || !to.isValid() || to < from || from.daysTo(to) > 800)
        return {{u"events"_s, QJsonArray()}, {u"cut"_s, true}};
    const QTimeZone zone = m_clock->zone();
    const Civil first = Days::from(from.year(), from.month(), from.day()), last = Days::from(to.year(), to.month(), to.day());
    struct One { qint64 id; Occurrence when; std::shared_ptr<const Series> series; };
    QList<One> all;
    bool whole = true;
    QElapsedTimer spent;
    spent.start();
    const QList<qint64> ids = m_store->between(first * Day - Day, last * Day + 2 * Day);
    for (const qint64 id : ids) {
        const auto series = m_store->series(id);
        if (!series)
            continue;
        whole = series->each(first, last, zone, [&](const Occurrence &one) { all << One{id, one, series}; }) && whole;
        if (all.size() > MostTogether || spent.elapsed() > MostTime) { // a calendar that is made to stop us
            whole = false;
            break;
        }
    }
    std::sort(all.begin(), all.end(), [](const One &a, const One &b) {
        return std::make_tuple(a.when.first, !a.when.whole, a.when.start, b.when.last, a.id, a.when.key) < std::make_tuple(b.when.first, !b.when.whole, b.when.start, a.when.last, b.id, b.when.key);
    });
    QHash<qint64, const Folder *> folders;
    QJsonArray out;
    for (const One &one : std::as_const(all)) {
        const Folder *&folder = folders[one.id];
        if (!folder)
            folder = m_store->folder(m_store->folderOf(one.id));
        if (folder)
            out << brief(one.when, *one.series, one.id, *folder);
    }
    return {{u"events"_s, out}, {u"cut"_s, !whole}};
}

QString Keeper::whyNot(const Folder &folder, const Series &series) const
{
    if (folder.readOnly)
        return u"readOnly"_s;
    if (folder.kind == "dav"_L1) // the server would write to everybody
        for (const Event &event : series.events())
            if (event.part->line("ATTENDEE"))
                return u"invitation"_s;
    return {};
}

QJsonObject Keeper::event(qint64 id, const QString &key) const
{
    const auto series = m_store->series(id);
    const Item item = m_store->item(id);
    const Folder *folder = m_store->folder(item.folder);
    Occurrence one;
    if (!series || !folder || !series->find(key.toLatin1(), m_clock->zone(), &one))
        return {};
    const Event &event = series->events()[one.event];
    const Part &part = *event.part;
    QJsonObject out = brief(one, *series, id, *folder);
    out.insert(u"notes"_s, part.text("DESCRIPTION"));
    out.insert(u"place"_s, part.text("LOCATION"));
    if (const QString url = part.text("URL").trimmed(); url.startsWith("https://"_L1) || url.startsWith("http://"_L1))
        out.insert(u"url"_s, url);
    if (!event.whole()) {
        const Zone &zone = event.start.zone;
        const QTimeZone here = m_clock->zone();
        out.insert(u"zone"_s, zone.kind() == Zone::Named ? QString::fromUtf8(zone.named().id()) : zone.kind() == Zone::Utc ? u"UTC"_s : zone.kind() == Zone::Own ? QString::fromUtf8(event.start.zoneName) : QString());
        out.insert(u"floating"_s, zone.kind() == Zone::Floating && !event.start.lost);
        out.insert(u"zoneLost"_s, event.start.lost);
        out.insert(u"zoneStart"_s, timeText(zone.civil(one.start, here)));
        out.insert(u"zoneEnd"_s, timeText(zone.civil(one.end, here)));
    }
    const Event *rule = series->master() ? series->master() : &event;
    out.insert(u"repeat"_s, Edit::rule(*rule, m_clock->zone()));
    int others = 0;
    QJsonArray reminders;
    for (const int minutes : Edit::reminders(event, &others))
        reminders << minutes;
    out.insert(u"reminders"_s, reminders);
    out.insert(u"otherReminders"_s, others);
    out.insert(u"exception"_s, bool(part.line("RECURRENCE-ID")));
    out.insert(u"why"_s, whyNot(*folder, *series));
    out.insert(u"conflict"_s, !item.theirs.isEmpty());
    if (!item.refused.isEmpty())
        out.insert(u"refused"_s, item.refused);
    QJsonArray people;
    const auto person = [](const Line &line) {
        QString mail = QString::fromUtf8(line.value());
        mail = mail.startsWith("mailto:"_L1, Qt::CaseInsensitive) ? mail.mid(7) : mail;
        return QJsonObject{{u"name"_s, QString::fromUtf8(line.parameter("CN"))}, {u"mail"_s, mail.left(300)}, {u"answer"_s, QString::fromLatin1(line.parameter("PARTSTAT")).toLower()}};
    };
    for (const Line &line : part.lines) {
        const QByteArray name = line.name();
        if (name == "ORGANIZER")
            out.insert(u"organizer"_s, person(line));
        else if (name == "ATTENDEE" && people.size() < 200)
            people << person(line);
    }
    out.insert(u"people"_s, people);
    return out;
}

QJsonArray Keeper::search(const QString &words) const
{
    const QTimeZone zone = m_clock->zone();
    const Civil today = Days::of(Zone().civil(m_clock->wall() / 1000, zone));
    QList<QPair<Civil, QJsonObject>> found;
    const QList<qint64> ids = m_store->search(words, 200);
    for (const qint64 id : ids) {
        const auto series = m_store->series(id);
        const Folder *folder = m_store->folder(m_store->folderOf(id));
        if (!series || !folder)
            continue;
        // the next time of it, or the last one
        Occurrence best;
        bool any = false;
        const auto look = [&](Civil from, Civil to, bool first) {
            series->each(from, to, zone, [&](const Occurrence &one) {
                if (!any || (first ? one.first < best.first : one.first > best.first))
                    best = one;
                any = true;
            });
        };
        look(today, today + 400, true);
        if (!any)
            look(today - 400, today, false);
        if (!any) {
            const auto [low, high] = series->span();
            if (high < Rule::Forever && high / Day - low / Day < 1500)
                look(low / Day - 1, high / Day + 1, false);
            else
                look(low / Day - 1, low / Day + 800, true);
        }
        if (any)
            found.append({best.first, brief(best, *series, id, *folder)});
    }
    // what comes first, and after it what is over, the newest first
    std::stable_sort(found.begin(), found.end(), [&](const auto &a, const auto &b) {
        const bool x = a.first >= today, y = b.first >= today;
        return x != y ? x : x ? a.first < b.first : a.first > b.first;
    });
    QJsonArray out;
    for (const auto &[day, one] : std::as_const(found))
        out << one;
    return out;
}

QJsonArray Keeper::conflicts() const
{
    QJsonArray out;
    const QList<qint64> ids = m_store->conflicts();
    for (const qint64 id : ids) {
        const Item item = m_store->item(id);
        const auto side = [&](const QByteArray &ics) {
            const Series series(ics);
            if (item.gone && &ics == &item.ics)
                return QJsonObject{{u"gone"_s, true}};
            if (!series.good())
                return QJsonObject();
            const Event &event = series.master() ? *series.master() : series.events().first();
            Occurrence one;
            const Folder *folder = m_store->folder(item.folder);
            if (!folder || !series.find(Series::key(event.start, m_clock->zone()), m_clock->zone(), &one)) {
                // the first time of it was taken away: the time is all the same what is shown
                one.whole = event.whole();
                one.first = one.last = Days::of(event.start.civil);
                one.start = event.start.zone.moment(event.start.civil, m_clock->zone());
                one.end = one.start + event.length;
                one.event = int(&event - series.events().constData());
            }
            QJsonObject row = folder ? brief(one, series, id, *folder) : QJsonObject();
            row.insert(u"repeat"_s, Edit::rule(event, m_clock->zone()));
            row.insert(u"notes"_s, event.part->text("DESCRIPTION").left(1000));
            return row;
        };
        out << QJsonObject{{u"id"_s, id}, {u"calendar"_s, item.folder}, {u"mine"_s, side(item.ics)}, {u"theirs"_s, side(item.theirs)}};
    }
    return out;
}

QJsonArray Keeper::refused() const
{
    QJsonArray out;
    const QList<qint64> ids = m_store->refused();
    for (const qint64 id : ids) {
        const Item item = m_store->item(id);
        const Series series(item.ics);
        out << QJsonObject{{u"id"_s, id}, {u"calendar"_s, item.folder}, {u"title"_s, series.good() ? series.events().first().part->text("SUMMARY").left(300) : QString()}, {u"gone"_s, item.gone}, {u"problem"_s, item.refused}};
    }
    return out;
}

// ---- Changes

// Remember what the server had, for the next synchronization.
void Keeper::touch(Item &item, const QByteArray &ics) const
{
    const Folder *folder = m_store->folder(item.folder);
    if (folder && folder->kind == "dav"_L1) {
        if (!item.dirty && !item.href.isEmpty())
            item.base = item.ics;
        item.dirty = true;
        item.refused.clear();
    }
    item.gone = ics.isEmpty();
    if (!ics.isEmpty())
        item.ics = ics;
}

QString Keeper::finish(const QList<Before> &before)
{
    if (!m_store->commit()) {
        fail(m_store->problem());
        return {};
    }
    const QString token = QUuid::createUuid().toString(QUuid::Id128).left(12);
    m_undo.append({token, before});
    if (m_undo.size() > MostUndo)
        m_undo.removeFirst();
    return token;
}

QJsonObject Keeper::save(const QJsonObject &fields)
{
    const QTimeZone zone = m_clock->zone();
    const qint64 now = m_clock->wall() / 1000;
    QString problem;
    const Wish wish = Wish::read(fields, zone, &problem);
    if (!problem.isEmpty())
        return fail(problem);
    const qint64 id = fields.value("id"_L1).toInteger();
    if (!id) {
        const QString calendar = writable(fields.value("calendar"_L1).toString());
        if (calendar.isEmpty() || (fields.contains("calendar"_L1) && fields.value("calendar"_L1).toString() != calendar && !fields.value("calendar"_L1).toString().isEmpty()))
            return fail(tr("This calendar can't be changed."));
        const QByteArray ics = Edit::create(wish, zone, now, &problem);
        if (ics.isEmpty())
            return fail(problem);
        const Series series(ics);
        if (!series.good())
            return fail({});
        m_store->begin();
        Item item{0, calendar, series.uid()};
        touch(item, ics);
        const qint64 fresh = m_store->add(item);
        const QString undo = finish({{fresh, {}}});
        return undo.isEmpty() ? QJsonObject() : QJsonObject{{u"id"_s, fresh}, {u"key"_s, QString::fromLatin1(Series::key(series.events().first().start, zone))}, {u"undo"_s, undo}};
    }

    Item item = m_store->item(id);
    const auto series = m_store->series(id);
    const Folder *folder = m_store->folder(item.folder);
    if (!series || !folder)
        return fail(tr("This event isn't there any more."));
    if (!whyNot(*folder, *series).isEmpty())
        return fail(tr("This event can't be changed."));
    const Item was = item;
    const Edit::Scope scope = series->repeats() ? scopeOf(fields.value("scope"_L1).toString()) : Edit::All;
    Edit::Result result{{}, 0, item.ics, {}, fields.value("key"_L1).toString().toLatin1()};
    const bool changes = wish.timed || wish.title || wish.place || wish.notes || wish.repeat || wish.reminders;
    if (changes)
        result = Edit::change(item.ics, result.key, scope, wish, zone, now, fields.value("force"_L1).toBool());
    if (!result.problem.isEmpty())
        return fail(result.problem);
    if (result.lost)
        return {{u"lost"_s, result.lost}};
    // never write what can't be read again
    if ((!result.ics.isEmpty() && !Series(result.ics).good()) || (!result.other.isEmpty() && !Series(result.other).good()))
        return fail({});

    const QString to = fields.value("calendar"_L1).toString();
    const bool moves = !to.isEmpty() && to != item.folder;
    if (moves && writable(to) != to)
        return fail(tr("This calendar can't be changed."));
    if (moves && series->repeats() && scope == Edit::One)
        return fail(tr("Only the whole series can go to another calendar."));
    m_store->begin();
    QList<Before> before;
    qint64 shown = id;
    const auto addNew = [&](const QString &where, const QByteArray &ics) {
        Item fresh{0, where, Series(ics).uid()};
        touch(fresh, ics);
        const qint64 number = m_store->add(fresh);
        before << Before{number, {}};
        return number;
    };
    before << Before{id, was};
    if (!result.other.isEmpty()) { // first the new one: if the server only gets one of them, nothing is missing
        shown = addNew(moves ? to : item.folder, result.other);
        touch(item, result.ics);
        m_store->change(item);
    } else if (moves) {
        shown = addNew(to, Edit::withUid(result.ics, Edit::newUid()));
        touch(item, {});
        folder->kind == "dav"_L1 ? m_store->change(item) : m_store->drop(id);
    } else if (changes) {
        touch(item, result.ics);
        m_store->change(item);
    }
    const QString undo = finish(before);
    return undo.isEmpty() ? QJsonObject() : QJsonObject{{u"id"_s, shown}, {u"key"_s, QString::fromLatin1(result.key)}, {u"undo"_s, undo}};
}

QJsonObject Keeper::remove(qint64 id, const QString &key, const QString &scope)
{
    Item item = m_store->item(id);
    const auto series = m_store->series(id);
    const Folder *folder = m_store->folder(item.folder);
    if (!series || !folder)
        return fail(tr("This event isn't there any more."));
    if (!whyNot(*folder, *series).isEmpty())
        return fail(tr("This event can't be changed."));
    const Item was = item;
    const Edit::Result result = series->repeats() || series->events().size() > 1 ? Edit::remove(item.ics, key.toLatin1(), scopeOf(scope), m_clock->zone(), m_clock->wall() / 1000) : Edit::Result();
    if (!result.problem.isEmpty())
        return fail(result.problem);
    if (!result.ics.isEmpty() && !Series(result.ics).good())
        return fail({});
    m_store->begin();
    touch(item, result.ics);
    if (item.gone && folder->kind != "dav"_L1)
        m_store->drop(id);
    else
        m_store->change(item); // also when the server never had it: it can be on the way
    const QString undo = finish({{id, was}});
    return undo.isEmpty() ? QJsonObject() : QJsonObject{{u"undo"_s, undo}};
}

void Keeper::undo(const QString &token)
{
    const auto it = std::find_if(m_undo.begin(), m_undo.end(), [&](const auto &one) { return one.first == token; });
    if (it == m_undo.end()) {
        fail(tr("It is too late to undo this."));
        return;
    }
    const QList<Before> before = it->second;
    m_store->begin();
    for (const Before &one : before) {
        Item now = m_store->item(one.id);
        const Folder *folder = m_store->folder(now.id ? now.folder : one.item.folder);
        if (!folder)
            continue;
        if (!one.item.id) { // it was new
            if (!now.id)
                continue;
            touch(now, {});
            folder->kind == "dav"_L1 ? m_store->change(now) : m_store->drop(now.id);
        } else if (now.id) {
            touch(now, one.item.ics);
            m_store->change(now);
        } else { // the server was told already, or it was only here
            Item again{0, one.item.folder, one.item.uid};
            touch(again, one.item.ics);
            m_store->add(again);
        }
    }
    if (m_store->commit())
        m_undo.erase(it);
    else
        fail(m_store->problem());
}

QString Keeper::saveCalendar(const QJsonObject &fields)
{
    const QString id = fields.value("id"_L1).toString();
    Folder folder;
    if (const Folder *known = m_store->folder(id)) {
        folder = *known;
    } else if (id.isEmpty()) {
        folder.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
        folder.kind = u"local"_s;
        folder.color = u"#3daee9"_s;
    } else {
        fail(tr("This calendar isn't there any more."));
        return {};
    }
    if (const QString name = fields.value("name"_L1).toString().simplified().left(100); !name.isEmpty() && folder.kind != "dav"_L1) // of the server there
        folder.name = name;
    if (folder.name.isEmpty()) {
        fail(tr("A calendar needs a name."));
        return {};
    }
    if (const QString color = fields.value("color"_L1).toString(); color.size() == 7 && color.startsWith(u'#'))
        folder.color = color;
    if (fields.contains("hidden"_L1))
        folder.hidden = fields.value("hidden"_L1).toBool();
    m_store->begin();
    m_store->save(folder);
    if (!m_store->commit()) {
        fail(m_store->problem());
        return {};
    }
    return folder.id;
}

void Keeper::removeCalendar(const QString &id)
{
    const Folder *folder = m_store->folder(id);
    if (!folder)
        return;
    if (folder->kind != "local"_L1 && folder->state != "gone"_L1) {
        fail(tr("This calendar is on a server. Hide it, or remove the account."));
        return;
    }
    if (m_store->count(id) && !m_store->snapshot(u"before-removal"_s)) {
        fail(tr("There is no room for a copy of it, so it wasn't removed."));
        return;
    }
    m_store->begin();
    m_store->dropFolder(id);
    if (!m_store->commit())
        fail(m_store->problem());
    start(); // never without one
}

void Keeper::clearNotice(const QString &id)
{
    m_store->begin();
    const QList<Store::Notice> all = m_store->notices();
    for (const Store::Notice &one : all)
        if (id.isEmpty() || one.id == id)
            m_store->dropNotice(one.id);
    if (!m_store->commit())
        fail(m_store->problem());
}

void Keeper::retry(qint64 id)
{
    m_store->begin();
    if (Item item = m_store->item(id); item.id && !item.refused.isEmpty()) {
        item.refused.clear();
        m_store->change(item);
    }
    if (!m_store->commit())
        fail(m_store->problem());
}

// ---- Files

Bundle::Events Keeper::readFile(const QString &path)
{
    QFile file(path);
    const QFileInfo info(path);
    if (!info.isFile()) // and not a pipe or a device, which never ends
        return {{}, {}, tr("There is no file %1.").arg(path)};
    if (info.size() > Bundle::MostBytes)
        return {{}, {}, tr("The file is too big: at most %1 events and %2 MB.").arg(Bundle::MostEvents).arg(Bundle::MostBytes / 1'000'000)};
    if (!file.open(QIODevice::ReadOnly))
        return {{}, {}, file.errorString()};
    return Bundle::split(file.read(Bundle::MostBytes + 1));
}

QJsonObject Keeper::look(const Bundle::Events &file, const QString &calendar) const
{
    int fresh = 0, same = 0, changed = 0;
    for (const Bundle::One &one : file.all) {
        const QList<Item> there = m_store->withUid(calendar, one.uid);
        const auto it = std::find_if(there.begin(), there.end(), [](const Item &item) { return !item.gone; });
        if (it == there.end())
            ++fresh;
        else
            it->ics == one.ics || tagOf(it->ics) == tagOf(one.ics) ? ++same : ++changed;
    }
    return {{u"name"_s, file.name}, {u"events"_s, file.all.size()}, {u"fresh"_s, fresh}, {u"same"_s, same}, {u"changed"_s, changed}, {u"problem"_s, file.problem}};
}

void Keeper::take(const std::shared_ptr<Bundle::Events> &file, const QString &calendar, bool update, const std::function<void(const QJsonObject &)> &then)
{
    struct Work {
        qsizetype next = 0;
        int added = 0, updated = 0, kept = 0, bad = 0;
        QList<Before> before;
    };
    const auto work = std::make_shared<Work>();
    const auto step = std::make_shared<std::function<void()>>();
    if (writable(calendar) != calendar)
        return then({{u"problem"_s, tr("This calendar can't be changed.")}});
    if (m_store->count({}) && !m_store->snapshot(u"before-import"_s))
        return then({{u"problem"_s, tr("There is no room for a copy of the calendars, so nothing was imported.")}});
    *step = [=, this] {
        const auto done = [&](const QString &problem) {
            QJsonObject out{{u"added"_s, work->added}, {u"updated"_s, work->updated}, {u"kept"_s, work->kept}, {u"bad"_s, work->bad}, {u"problem"_s, problem}};
            if (!work->before.isEmpty()) {
                const QString token = QUuid::createUuid().toString(QUuid::Id128).left(12);
                m_undo.append({token, work->before});
                out.insert(u"undo"_s, token);
            }
            then(out);
            QMetaObject::invokeMethod(this, [step] { *step = {}; }, Qt::QueuedConnection); // it holds itself
        };
        if (writable(calendar) != calendar)
            return done(tr("This calendar isn't there any more."));
        const Work was = *work;
        m_store->begin();
        QElapsedTimer spent;
        spent.start();
        for (; work->next < file->all.size() && spent.elapsed() < 40; ++work->next) {
            const Bundle::One &one = file->all[work->next];
            const QList<Item> there = m_store->withUid(calendar, one.uid);
            if (there.isEmpty()) {
                if (!Series(one.ics).good()) {
                    ++work->bad;
                    continue;
                }
                Item item{0, calendar, one.uid};
                touch(item, one.ics);
                work->before << Before{m_store->add(item), {}};
                ++work->added;
                continue;
            }
            Item item = there.first();
            const bool same = !item.gone && (item.ics == one.ics || tagOf(item.ics) == tagOf(one.ics));
            if (same || (!item.gone && !update)) {
                ++work->kept;
                continue;
            }
            if (!Series(one.ics).good()) {
                ++work->bad;
                continue;
            }
            work->before << Before{item.id, item};
            touch(item, one.ics);
            m_store->change(item);
            ++work->updated;
        }
        if (!m_store->commit()) {
            const QString problem = m_store->problem();
            *work = was;
            return done(problem);
        }
        if (work->next >= file->all.size())
            return done(file->problem);
        QMetaObject::invokeMethod(this, [step] { (*step)(); }, Qt::QueuedConnection);
    };
    (*step)();
}

int Keeper::write(const QString &path, const QString &calendar)
{
    QList<QByteArray> all;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders) {
        if (calendar.isEmpty() ? false : one.id != calendar)
            continue;
        const QList<qint64> ids = m_store->all(one.id);
        for (const qint64 id : ids)
            if (const Item item = m_store->item(id); !item.gone)
                all << item.ics;
    }
    const Folder *one = m_store->folder(calendar);
    QString problem;
    if (!Disk::write(path, Bundle::join(all, one ? one->name : QString()), &problem)) {
        fail(problem);
        return -1;
    }
    return int(all.size());
}
