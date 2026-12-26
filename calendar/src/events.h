// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "links.h"
#include <KCalendarCore/MemoryCalendar>
#include <QDateTime>
#include <QSet>
#include <QHash>
#include <QJsonObject>
#include <QStringList>
#include <climits>
#include <map>
#include <optional>

// Calendar events, one .ics file each (series with exceptions); only the Calendar app writes
namespace Calendar {
constexpr int NoReminder = INT_MIN;
// All-day events start at midnight, remind at a sensible hour
constexpr int DayAhead = 6 * 60, WeekDayCount = -9 * 60;

struct Occurrence {
    QString uid, label, spot, note;
    bool allDay = false, repeatIcon = false;
    // Where the rule would put the occurrence, identifies moved ones
    QDateTime original;
    // All-day: to_ is the last day, inclusive
    QDateTime od, to_;
    // Which link calendar, empty = own; link ones are read-only
    QString link;
};

struct Assignment {
    enum Recurrence { Never, Daily, Weekly, Fortnightly, Monthly, Yearly, Custom };
    QString uid;
    QDateTime original;
    QString label, spot, note;
    bool allDay = true;
    QDateTime od, to_;
    Recurrence recurrence = Never;
    QDate repeatUntil;
    int remind = NoReminder;
};

struct Upload {
    enum Kind { Nothing, FreshOne, Change, Cancellation, AlreadyIs, Bulk };
    struct Single { QString uid, label; QByteArray ics; };
    Kind kind = Nothing;
    QList<Single> events;
    int newCount = 0, changedCount = 0;
    Occurrence demo;
    QStringList unknownTimezones;
};

class Events
{
public:
    enum Failure { Ok, CannotSave, ChangedElsewhere, NotThere };
    explicit Events(const QString &folder);
    static QString defaultFolder();
    void load();
    bool restore();
    int count() const { return int(m_files.size()); }
    // Unreadable files, never overwritten or deleted
    QStringList brokenNotice() const { return m_brokenNotice; }
    QList<LinkItem> links() const { return m_links; }

    QList<Occurrence> occurrences(const QDate &od, const QDate &to_) const;
    QList<Occurrence> search(const QString &text, const QDate &today) const;
    Assignment assignment(const QString &uid, const QDateTime &original) const;
    Failure save(const Assignment &z, bool onlyThis);
    Failure erase(const QString &uid, const QDateTime &original, bool onlyThis);
    bool canUndo() const { return !m_back.isEmpty(); }
    Failure undo();

    Upload read(const QByteArray &ics) const;
    Failure receive(const Upload &n);

    QJsonObject overview(const QDate &today) const;
private:
    struct FileEntry {
        QString name;
        QByteArray contents;
        KCalendarCore::MemoryCalendar::Ptr cal;
        QDate first, latest;
        QString link;
    };
    using Fingerprint = std::pair<QDateTime, qint64>;
    struct Foreign { Fingerprint fingerprint; QList<FileEntry> events; };
    struct Change { QString name; std::optional<QByteArray> pred, po; };
    QList<const FileEntry *> allItems() const;
    bool loadLinks();
    static bool supplementSpan(FileEntry &s);
    static void addOccurrences(const FileEntry &s, const QDate &od, const QDate &to_, QList<Occurrence> &v);
    std::optional<FileEntry> parse(const QString &name, const QByteArray &contents) const;
    Failure write(QList<Change> changes, bool toHistory = true);
    Failure writeCalendar(const QString &uid, const KCalendarCore::MemoryCalendar::Ptr &cal);
    void loadOne(const QString &name);
    QString nameFor(const QString &uid) const;
    const QString m_folder;
    QHash<QString, FileEntry> m_files;
    QStringList m_brokenNotice;
    QHash<QString, Fingerprint> m_fingerprints;
    QList<LinkItem> m_links;
    QHash<QString, Fingerprint> m_linkFingerprints;
    QHash<QString, Foreign> m_foreign;
    QList<QList<Change>> m_back;
};

struct Quick { QString label; QTime od, to_; };
Quick quick(const QString &text);
}
