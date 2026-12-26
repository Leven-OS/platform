// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

// Alarms and timer: alarms.json written by the Clock app, ringing.json by the shell
namespace Alarms {
struct Alarm {
    enum Recurrence { Once, Weekdays, Daily };
    QString id;
    int time = 7 * 60; // minutes from midnight
    Recurrence recurrence = Once;
    bool turnedOn = true;
    QDateTime assignedAt; // UTC, last enabled or changed by the user
};
struct Countdown {
    static constexpr int MaxRinging = 10 * 60;
    QDateTime end;
    int len = 0; // seconds, original full length
    int remaining = 0;
    bool is_running() const { return end.isValid(); }
    QString id() const { return QStringLiteral("countdown-") + end.toString(Qt::ISODateWithMs); }
};
struct Assignment { QList<Alarm> alarms; Countdown countdown; };

struct Status {
    QDateTime dismissed;
    QDateTime stashed;
    QDateTime ringing;
    QDateTime dueTime;
};
using Statuses = QHash<QString, Status>;

QString requestPath();
QString statusPath();
Assignment loadRequest(const QString &path);
bool saveRequest(const QString &path, const Assignment &z);
Statuses loadStatuses(const QString &path);
bool saveStatuses(const QString &path, const Statuses &s);

// First occurrence after the given time; a one-off has one, counted from setting
QDateTime following(const Alarm &b, const QDateTime &po);
QDateTime upcoming(const Alarm &b, const Status &s, const QDateTime &ted);
}
