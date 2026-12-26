// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QMap>
#include <QSet>
#include <QVariantMap>
#include <functional>

using Partitions = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Partitions>;
Q_DECLARE_METATYPE(Partitions)
Q_DECLARE_METATYPE(Objects)

inline QVariant link(const QString &c) { return QVariant::fromValue(QDBusObjectPath(c)); }
inline QVariant links(const QStringList &s)
{
    QList<QDBusObjectPath> l;
    for (const auto &c : s)
        l << QDBusObjectPath(c);
    return QVariant::fromValue(l);
}

// One fake service with a checked signature; wrong types are rejected like the real one
class Replacement : public QDBusVirtualObject
{
    Q_OBJECT
public:
    explicit Replacement(const QString &name);
    virtual void turn_on();
    void turnOff();
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &m, const QDBusConnection &) override;
    // Rejects all protected calls, like not entering the admin password
    static inline bool rejecting = false;
    QString name;
protected:
    using MethodName = std::function<void(const QDBusMessage &)>;
    struct Write { QString signature; bool isProtected; MethodName co; };
    void method_name(const QString &interfaceAndName, const QString &signature, bool isProtected, const MethodName &co) { m_methods[interfaceAndName] = {signature, isProtected, co}; }
    void respond(const QDBusMessage &m, const QVariantList &h = {}) { s.send(m.createReply(h)); }
    void error(const QDBusMessage &m, const QString &name, const QString &text) { s.send(m.createErrorReply(name, text)); }
    void signal(const QString &path, const QString &iface, const QString &name, const QVariantList &h);
    void alter(const QString &path, const QString &iface, const QVariantMap &newer);
    void add(const QString &path, const Partitions &o);
    void remove(const QString &path, QStringList iface = {});
    virtual bool maySet(const QString &, const QString &, const QVariant &) { return true; }
    virtual void assignedAt(const QString &, const QString &, const QVariant &) {}
    QDBusConnection s;
    QMap<QString, Partitions> objects;
    QString root, permissionError = QStringLiteral("org.freedesktop.DBus.Error.AccessDenied");
private:
    QMap<QString, Write> m_methods;
};

Replacement *create(const QString &name);
QList<Replacement *> network();
QList<Replacement *> firewall();
QList<Replacement *> people();
QList<Replacement *> bluez();
QList<Replacement *> computer();
QList<Replacement *> drives();
