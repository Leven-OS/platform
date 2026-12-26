// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "debplan.h"
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>

namespace Deb {
struct Entry {
    QString label, icon, launcher;
    // .deb two ways: per user (no password or scripts) or system-wide via apt and a helper
    QString program;
    QStringList arguments, lines;
    QString code;
};
struct Description {
    // Where the program is in the package and its command
    QString error;
    // Empty = read; unreadable: damaged, differs: other CPU
    QString name, version, label, vendor;
    QByteArray icon;
    QList<Entry> entries;
    QString proc;
    // Why not per user: driver, service, greeter, protection, withoutWindow; empty = possible
    bool directly = false;
    qint64 takesSpace = 0;
};
Description read(const QString &file);

Plan plan(const QString &file, const QString &name);
// Self-contained folder with its own sandbox (Chrome, Electron), run directly
QString whyNot(const QStringList &files, const QStringList &dependencies);

struct Program { QString id, label, version; QList<Entry> entries; bool directly = false; qint64 extent = 0; bool system = false; QString icon() const { return entries.isEmpty() ? QString() : entries[0].icon; } };
QString folder();
QList<Program> list();
Program find(const QString &id);
bool is_running(const QString &id);
QString install(const QString &file, const Description &p, const Plan &plan, const std::atomic_bool &cancel);
bool remove(const QString &id);
bool open_up(const QString &id);
// Empty = done, else spot, network, service, is_running, unreadable, cancelled
bool launch(const QString &id, int number, const QStringList &files);

// Called by the menu entry, waits for exit; false = did not start
QStringList vanishesWithRemoval(const QString &id);

QString administrator(const QStringList &co, const QString &file, const std::function<void(double)> &ratio);
}
