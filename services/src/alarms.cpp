// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "alarms.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace Alarms {
static QString folder() { return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u'/' + QStringLiteral(PROJECT_ID); }
QString requestPath() { return folder() + u"/alarms.json"_s; }
QString statusPath() { return folder() + u"/ringing.json"_s; }

static QJsonValue ven(const QDateTime &t) { return t.isValid() ? QJsonValue(t.toUTC().toString(Qt::ISODateWithMs)) : QJsonValue(); }
static QDateTime inward(const QJsonValue &v) { return QDateTime::fromString(v.toString(), Qt::ISODateWithMs).toUTC(); }

static QJsonObject read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
static bool write(const QString &path, const QJsonObject &o)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

Assignment loadRequest(const QString &path)
{
    const QJsonObject o = read(path);
    Assignment z;
    const auto list = o.value(u"alarms"_s).toArray();
    for (const auto &v : list) {
        const QJsonObject b = v.toObject();
        const int time = b.value(u"time"_s).toInt(-1), recurrence = b.value(u"recurrence"_s).toInt();
        const QString id = b.value(u"id"_s).toString();
        if (id.isEmpty() || time < 0 || time >= 1440 || recurrence < Alarm::Once || recurrence > Alarm::Daily)
            continue;
        z.alarms << Alarm{id, time, Alarm::Recurrence(recurrence), b.value(u"turnedOn"_s).toBool(), inward(b.value(u"assignedAt"_s))};
    }
    const QJsonObject m = o.value(u"countdown"_s).toObject();
    z.countdown = {inward(m.value(u"end"_s)), qMax(0, m.value(u"len"_s).toInt()), qMax(0, m.value(u"remaining"_s).toInt())};
    return z;
}

bool saveRequest(const QString &path, const Assignment &z)
{
    QJsonArray list;
    for (const auto &b : z.alarms)
        list << QJsonObject{{u"id"_s, b.id}, {u"time"_s, b.time}, {u"recurrence"_s, int(b.recurrence)}, {u"turnedOn"_s, b.turnedOn}, {u"assignedAt"_s, ven(b.assignedAt)}};
    return write(path, {{u"version"_s, 1}, {u"alarms"_s, list}, {u"countdown"_s, QJsonObject{{u"end"_s, ven(z.countdown.end)}, {u"len"_s, z.countdown.len}, {u"remaining"_s, z.countdown.remaining}}}});
}

Statuses loadStatuses(const QString &path)
{
    Statuses v;
    const QJsonObject o = read(path).value(u"statuses"_s).toObject();
    for (auto i = o.begin(); i != o.end(); ++i) {
        const QJsonObject s = i.value().toObject();
        v.insert(i.key(), {inward(s.value(u"dismissed"_s)), inward(s.value(u"stashed"_s)), inward(s.value(u"ringing"_s)), inward(s.value(u"dueTime"_s))});
    }
    return v;
}

bool saveStatuses(const QString &path, const Statuses &statuses)
{
    QJsonObject o;
    for (auto i = statuses.begin(); i != statuses.end(); ++i)
        o.insert(i.key(), QJsonObject{{u"dismissed"_s, ven(i->dismissed)}, {u"stashed"_s, ven(i->stashed)}, {u"ringing"_s, ven(i->ringing)}, {u"dueTime"_s, ven(i->dueTime)}});
    return write(path, {{u"version"_s, 1}, {u"statuses"_s, o}});
}

QDateTime following(const Alarm &b, const QDateTime &po)
{
    const QDateTime here = po.toLocalTime();
    // Each day has one occurrence, so a time repeated at the autumn change rings once
    for (int i = 0; i <= 8; ++i) {
        const QDate den = here.date().addDays(i);
        if (b.recurrence == Alarm::Weekdays && den.dayOfWeek() > 5)
            continue;
        const QDateTime when(den, QTime(b.time / 60, b.time % 60));
        if (when > po)
            return when.toUTC();
    }
    return {};
}

QDateTime upcoming(const Alarm &b, const Status &s, const QDateTime &ted)
{
    if (!b.turnedOn)
        return {};
    if (s.stashed.isValid())
        return s.stashed;
    if (b.recurrence != Alarm::Once) {
        const QDateTime d = following(b, ted);
        // The clock went back a bit and this occurrence is done
        return s.dismissed.isValid() && d == s.dismissed ? following(b, d) : d;
    }
    if (!b.assignedAt.isValid() || (s.dismissed.isValid() && s.dismissed > b.assignedAt))
        return {};
    return following(b, b.assignedAt);
}
}
