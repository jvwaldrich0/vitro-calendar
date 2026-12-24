// SPDX-License-Identifier: GPL-3.0-or-later
#include "bundle.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QSet>

using namespace Qt::StringLiterals;

Bundle::Events Bundle::split(const QByteArray &file)
{
    Events out;
    const auto tr = [](const char *text) { return QCoreApplication::translate("Calendar", text); };
    // counted before anything is made of them
    if (file.size() > MostBytes || file.count("BEGIN:VEVENT") > MostEvents) {
        out.problem = tr("The file is too big: at most %1 events and %2 MB.").arg(MostEvents).arg(MostBytes / 1'000'000);
        return out;
    }
    const QList<Part> calendars = Part::read(file, &out.problem);
    QHash<QString, int> index;
    QList<Part> grouped;
    QList<QHash<QByteArray, const Part *>> zonesOf;
    for (const Part &calendar : calendars) {
        if (calendar.name != "VCALENDAR")
            continue;
        if (out.name.isEmpty())
            out.name = calendar.text("X-WR-CALNAME").simplified().left(100);
        QHash<QByteArray, const Part *> zones;
        for (const Part &part : calendar.parts)
            if (part.name == "VTIMEZONE")
                zones.insert(part.value("TZID"), &part);
        for (Part part : calendar.parts) {
            if (part.name != "VEVENT")
                continue;
            QString uid = part.text("UID").trimmed().left(500);
            const auto hash = [&] { // the same event has the same one the next time
                Part plain = part;
                plain.remove("DTSTAMP");
                return QString::fromLatin1(QCryptographicHash::hash(plain.bytes(), QCryptographicHash::Sha1).toHex());
            };
            if (uid.isEmpty())
                uid = hash() + u"@vitro"_s;
            if (const auto it = index.constFind(uid); it != index.constEnd() && !part.line("RECURRENCE-ID")) {
                // two whole events with one name: the same one twice, or a program that doesn't know what a UID is
                const QList<Part> &there = grouped[*it].parts;
                const auto other = std::find_if(there.begin(), there.end(), [](const Part &one) { return one.name == "VEVENT" && !one.line("RECURRENCE-ID"); });
                if (other != there.end()) {
                    if (other->bytes() == part.bytes())
                        continue;
                    uid += u'-' + hash().left(12);
                    if (index.contains(uid))
                        continue;
                }
            }
            part.set(Line::text("UID", uid));
            auto it = index.find(uid);
            if (it == index.end()) {
                it = index.insert(uid, int(grouped.size()));
                Part own{"VCALENDAR", {}, {}};
                for (const Line &line : calendar.lines) // of the calendar and not of the event
                    if (const QByteArray name = line.name(); name != "METHOD" && !name.startsWith("X-WR-") && !name.startsWith("X-PUBLISHED") && name != "NAME" && name != "REFRESH-INTERVAL" && name != "SOURCE" && name != "URL")
                        own.lines << line;
                grouped << own;
                out.all << One{uid, {}};
                zonesOf << zones;
            }
            grouped[*it].parts << part;
        }
    }
    for (qsizetype i = 0; i < grouped.size(); ++i) {
        QSet<QByteArray> used;
        for (const Part &part : std::as_const(grouped[i].parts))
            for (const Line &line : part.lines)
                if (line.raw.contains("TZID"))
                    used << line.parameter("TZID");
        for (const QByteArray &id : std::as_const(used))
            if (const Part *zone = zonesOf[i].value(id))
                grouped[i].parts.prepend(*zone);
        out.all[i].ics = grouped[i].bytes();
        grouped[i] = {}; // a big file is in memory only once
    }
    if (out.all.isEmpty() && out.problem.isEmpty() && (calendars.isEmpty() || calendars.first().name != "VCALENDAR"))
        out.problem = tr("This isn't a calendar file.");
    return out;
}

QByteArray Bundle::join(const QList<QByteArray> &events, const QString &name)
{
    QByteArray head = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Vitro//Vitro Calendar " APP_VERSION "//EN\r\n", zones, body;
    if (!name.isEmpty())
        head += Part{"X", {Line::text("X-WR-CALNAME", name)}, {}}.bytes().sliced(9).chopped(7);
    QHash<QByteArray, QByteArray> known;
    for (const QByteArray &one : events) {
        const QList<Part> all = Part::read(one);
        for (const Part &calendar : all) {
            QHash<QByteArray, QByteArray> renamed;
            for (const Part &part : calendar.parts) {
                if (part.name != "VTIMEZONE")
                    continue;
                const QByteArray id = part.value("TZID"), text = part.bytes();
                if (!known.contains(id)) {
                    known.insert(id, text);
                    zones += text;
                } else if (known.value(id) != text && !Zone::find(id).isValid()) { // two zones with one name, and nobody knows it
                    const QByteArray other = id + ' ' + QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex().left(8);
                    renamed.insert(id, other);
                    if (!known.contains(other)) {
                        Part copy = part;
                        copy.set({"TZID:" + other});
                        known.insert(other, text);
                        zones += copy.bytes();
                    }
                }
            }
            for (Part part : calendar.parts) {
                if (part.name == "VTIMEZONE")
                    continue;
                for (Line &line : part.lines)
                    if (const QByteArray id = renamed.isEmpty() ? QByteArray() : line.parameter("TZID"); renamed.contains(id))
                        line.raw.replace(line.raw.indexOf(id), id.size(), renamed.value(id));
                body += part.bytes();
            }
        }
    }
    return head + zones + body + "END:VCALENDAR\r\n";
}
