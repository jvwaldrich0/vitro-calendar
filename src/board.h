// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>

// Where events go in the views. Days are numbers, and times are minutes of the clock on the wall.
namespace Board
{
struct Event {
    qint64 first = 0, last = 0; // days, both included
    int from = 0, to = 1440; // minutes: of the first day, and of the last one
    bool whole = false; // of whole days
    // over the days, and not at an hour: also one that takes a day or more
    bool wide() const { return whole || last - first > 1 || (last > first && to >= from); }
};

struct Bar { // over the days of a row
    int event, day, days; // the first day of it in the row
    int lane;
    bool begins, ends; // else it goes on in the other rows
};
QList<Bar> bars(const QList<Event> &events, qint64 first, int days, bool all); // all: also those with an hour, on the day that they start

struct Box { // on one day, at its hour
    int event, from, to; // minutes; what is short is a bit longer here
    int column, columns, span; // beside others at the same time; span: over free columns
};
constexpr int Shortest = 24;
QList<Box> boxes(const QList<Event> &events, qint64 day);
}
