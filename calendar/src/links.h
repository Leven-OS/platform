// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>
#include <functional>
#include <optional>

// Read-only link calendars in odkazy/<id>.json and .ics; the URL is secret, never log it
namespace Calendar {
struct LinkItem {
    QString id, label, address, tint;
    bool concealed = false;
    // Remind from this time, invalid = no reminders
    QDateTime remindFrom;
    QDateTime downloaded, attempted;
    // Why the last download failed: network, invalid, notCalendar, big, spot
    QString error;
    QByteArray etag, changed;
};
constexpr qint64 MaxCalendar = 20 << 20;

QString linkFolder(const QString &folder);
QList<LinkItem> links(const QString &folder);
bool saveLink(const QString &folder, const LinkItem &o);
bool editLink(const QString &folder, const QString &id, const std::function<void(LinkItem &)> &modify, const QByteArray &ics = {});
bool eraseLink(const QString &folder, const QString &id);

// From pasted text: webcal:// or no https; invalid = not a link
QUrl calendarAddress(const QString &text);
bool isCalendar(const QByteArray &ics);
QString calendarTitle(const QByteArray &ics);
}
