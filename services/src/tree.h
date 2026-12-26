// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"
#include <QObject>
#include <QTimer>

// Live view of all objects of an ObjectManager service
class Tree : public QObject
{
    Q_OBJECT
public:
    Tree(const QString &service, const QString &root, QObject *parent = nullptr);
    bool is_running() const { return m_isRunning; }
    bool loaded() const { return m_loaded; }
    bool ma(const QString &path, const QString &iface) const { return m_objects.value(path).contains(iface); }
    QVariant value(const QString &path, const QString &iface, const QString &name) const { return m_objects.value(path).value(iface).value(name); }
    QString link(const QString &path, const QString &iface, const QString &name) const { return value(path, iface, name).value<QDBusObjectPath>().path(); }
    QStringList paths(const QString &iface) const;
Q_SIGNALS:
    void changed();
    void added(const QString &path, const QStringList &iface);
    void removed(const QString &path, const QStringList &iface);
private Q_SLOTS:
    void arrived(const QDBusObjectPath &path, const Partitions &iface);
    void disappeared(const QDBusObjectPath &path, const QStringList &iface);
    void properties(const QDBusMessage &message);
private:
    void load();
    QString m_service, m_root;
    QMap<QString, Partitions> m_objects;
    QTimer m_report;
    int m_roundNumber = 0;
    bool m_isRunning = false, m_loaded = false;
};
