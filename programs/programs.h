// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QStringList>

// .flatpakref: only the app name is used, always installed from our Flathub
class Programs : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasStore READ hasStore CONSTANT)
public:
    using QObject::QObject;
    static bool hasStore();
    Q_INVOKABLE QString icon(const QStringList &names) const;
    Q_INVOKABLE bool je(const QStringList &names) const;
    Q_INVOKABLE void open_up(const QStringList &names, const QString &file = {}) const;
    Q_INVOKABLE void inStore(const QString &name) const;
};
