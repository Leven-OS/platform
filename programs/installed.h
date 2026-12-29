// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QString>

// Apps with a menu entry that no other list here covers: preinstalled, installed in the terminal or added by hand
namespace Installed {
struct App {
    // Desktop entry name; the rest is filled by describe()
    QString id, label, icon, file;
    QString package, version;
    // Added by hand: "appimage", "wine" or empty, and the AppImage file
    QString kind, program;
    qint64 extent = 0;
    // Part of the system, removing it is not recommended
    bool system = false;
};
// Menu entries, main thread only
QList<App> collect();
// A hand-added AppImage in the home folder can go to the trash
bool isRemovable(const App &a);
bool remove(const QString &id);
// id is a desktop entry name, or the AppImage file of one without an entry
void open(const QString &id);
// Asks dpkg which package each app is from, any thread
void describe(QList<App> &apps);
}
