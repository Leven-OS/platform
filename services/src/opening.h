// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <KApplicationTrader>
#include <KIO/ApplicationLauncherJob>
#include <KIO/OpenUrlJob>
#include <QMimeDatabase>
#include <QStandardPaths>

inline bool isInstaller(const QString &kind)
{
    static const QStringList v{QStringLiteral("application/vnd.microsoft.portable-executable"), QStringLiteral("application/x-msdownload"), QStringLiteral("application/x-msi"),
                               QStringLiteral("application/vnd.appimage"), QStringLiteral("application/x-iso9660-appimage")};
    return v.contains(kind);
}
inline QString fileKind(const QUrl &file) { return file.isLocalFile() ? QMimeDatabase().mimeTypeForFile(file.toLocalFile()).name() : QString(); }

// Icon of a program right on the desktop, only such may be run by double click
inline bool isDesktopShortcut(const QUrl &file, const QString &kind)
{
    return kind == QLatin1String("application/x-desktop")
        && file.adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash) == QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
}

// Opens a file like a double click, never runs it except a desktop shortcut
inline KJob *opening(const QUrl &file, QString kind = {}, QObject *who = nullptr)
{
    if (kind.isEmpty())
        kind = fileKind(file);
    if (isInstaller(kind))
        if (const auto s = KApplicationTrader::preferredService(kind)) {
            auto *u = new KIO::ApplicationLauncherJob(s, who);
            u->setUrls({file});
            return u;
        }
    auto *u = new KIO::OpenUrlJob(file, kind == QLatin1String("application/octet-stream") ? QString() : kind, who);
    u->setRunExecutables(isDesktopShortcut(file, kind));
    return u;
}
