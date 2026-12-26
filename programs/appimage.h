// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// Author's switches are dropped, they may disable the sandbox (--no-sandbox)
namespace AppImage {
struct Description {
    // App from a downloaded AppImage, read without running it
    QString error;
    QString id, label, version;
    // Empty = read; missing: not AppImage, differs: other CPU, unreadable: damaged or unsupported
    QStringList lines;
    QString code;
    QByteArray icon;
    QString iconExtension;
};
struct IsInstalled { QString id, label, version, icon; qint64 extent = 0; };

bool isAppImage(const QString &file);
Description read(const QString &file);
QList<IsInstalled> list();
QString folder();
// %U, %F and the like if the app opens files
QString install(const QString &file, const Description &p);
bool remove(const QString &id);
bool open_up(const QString &id);
}
