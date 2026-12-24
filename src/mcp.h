// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <functional>

// The Model Context Protocol over stdin and stdout: an assistant can read the calendars, and nothing else.
namespace Mcp
{
// Asks the service: a method with two texts, which some don't use. An empty object when it doesn't answer.
using Ask = std::function<QJsonObject(const QString &method, const QString &a, const QString &b)>;
QJsonObject answer(const QJsonObject &message, const Ask &ask); // empty when nothing is to be said
int serve();
}
