// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>

// Windows programs run by Flathub Wine, each sandboxed to its own and a documents folder
namespace Windows {
inline const QString ENGINE = QStringLiteral("org.winehq.Wine"), ENGINE_REF = QStringLiteral("app/org.winehq.Wine/x86_64/stable");
bool hasEngine();

struct Details {
    QString error;
    QString kind, label, vendor, version, installer;
    // Original file name without extension, e.g. "PuTTY" while the metadata say "PuTTY suite"
    QString original;
    bool window = true;
    QByteArray icon;
};
// leven-exe-details reads the file in bwrap, nothing is executed
Details read(const QString &file);

struct Entry { QString label, goal, proxy, icon, launcher; };
struct Program {
    QString id, label, version, vendor;
    QString docs;
    // internet, sound, devices, docs, pictures, music, videos, downloads
    QStringList permissions;
    QList<Entry> entries;
    qint64 extent = 0;
    QString icon() const { return entries.isEmpty() ? QString() : entries[0].icon; }
};
inline const QStringList DEFAULT_PERMISSIONS{QStringLiteral("internet"), QStringLiteral("sound")};

QString folder();
QString idFromTitle(const QString &label);
QList<Program> list(bool sizes = false);
Program find(const QString &id);
bool is_running(const QString &id);
bool setPermissions(const QString &id, const QStringList &permissions);
// Takes minutes, call off the main thread; returns spot, cancelled, nothing, or empty
QString install(const QString &file, const Details &u, const std::function<void(const QString &)> &phase, const std::atomic_bool &cancel);
bool remove(const QString &id);
bool open_up(const QString &id);
bool launch(const QString &id, int number);
}
