// SPDX-License-Identifier: GPL-3.0-or-later
#include "board.h"

#include <algorithm>
#include <numeric>

QList<Board::Bar> Board::bars(const QList<Event> &events, qint64 first, int days, bool all)
{
    const qint64 end = first + days - 1;
    QList<int> order;
    for (int i = 0; i < events.size(); ++i) {
        const Event &one = events[i];
        const qint64 last = one.wide() ? one.last : one.first;
        if ((all || one.wide()) && one.first <= end && last >= first)
            order << i;
    }
    const auto length = [&](const Event &one) { return one.wide() ? one.last - one.first : 0; };
    // the long ones above, so that they stay on one line; then by the hour
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const Event &x = events[a], &y = events[b];
        const qint64 xDay = std::max(x.first, first), yDay = std::max(y.first, first);
        if (xDay != yDay)
            return xDay < yDay;
        if (x.wide() != y.wide())
            return x.wide();
        if (x.wide())
            return x.first != y.first ? x.first < y.first : length(x) > length(y);
        return x.from != y.from ? x.from < y.from : x.to < y.to;
    });
    QList<Bar> out;
    QList<qint64> busy; // until which day each lane is
    for (int i : std::as_const(order)) {
        const Event &one = events[i];
        const qint64 from = std::max(one.first, first), to = std::min(one.wide() ? one.last : one.first, end);
        int lane = 0;
        while (lane < busy.size() && busy[lane] >= from)
            ++lane;
        if (lane == busy.size())
            busy << 0;
        busy[lane] = to;
        out << Bar{i, int(from - first), int(to - from + 1), lane, one.first >= first, (one.wide() ? one.last : one.first) <= end};
    }
    return out;
}

QList<Board::Box> Board::boxes(const QList<Event> &events, qint64 day)
{
    QList<Box> out;
    for (int i = 0; i < events.size(); ++i) {
        const Event &one = events[i];
        if (one.wide() || one.first > day || one.last < day)
            continue;
        const int from = std::min(one.first == day ? one.from : 0, 1440 - Shortest);
        const int to = one.last == day ? one.to : 1440;
        if (one.last == day && one.first < day && to <= 0)
            continue; // it ended at midnight
        out << Box{i, from, std::min(1440, std::max(to, from + Shortest)), 0, 1, 1};
    }
    std::stable_sort(out.begin(), out.end(), [](const Box &a, const Box &b) { return a.from != b.from ? a.from < b.from : a.to > b.to; });
    // those that touch each other, directly or through others, share the width
    for (qsizetype begin = 0; begin < out.size();) {
        qsizetype end = begin;
        QList<int> columns; // until when each is busy
        for (int until = 0; end < out.size() && (end == begin || out[end].from < until); ++end) {
            Box &box = out[end];
            int column = 0;
            while (column < columns.size() && columns[column] > box.from)
                ++column;
            if (column == columns.size())
                columns << 0;
            columns[column] = box.to;
            box.column = column;
            until = std::max(until, box.to);
        }
        for (qsizetype i = begin; i < end; ++i) {
            Box &box = out[i];
            box.columns = int(columns.size());
            const auto free = [&](int column) {
                return std::none_of(out.begin() + begin, out.begin() + end, [&](const Box &other) { return other.column == column && other.from < box.to && other.to > box.from; });
            };
            while (box.column + box.span < box.columns && free(box.column + box.span))
                ++box.span;
        }
        begin = end;
    }
    return out;
}
