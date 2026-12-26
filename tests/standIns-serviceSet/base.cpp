// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "base.h"
#include <QDebug>
#include <cstdio>

using namespace Qt::StringLiterals;

static const QString Properties = u"org.freedesktop.DBus.Properties"_s, Administrator = u"org.freedesktop.DBus.ObjectManager"_s;

Replacement::Replacement(const QString &j) : name(j), s(QDBusConnection::connectToBus(qEnvironmentVariable("DBUS_SYSTEM_BUS_ADDRESS"), j)) {}

void Replacement::turn_on()
{
    s.registerVirtualObject(u"/"_s, this, QDBusConnection::SubPath);
    if (!s.registerService(name))
        qWarning() << "name" << name << "cannot be claimed";
}

void Replacement::turnOff() { s.unregisterService(name); s.unregisterObject(u"/"_s, QDBusConnection::UnregisterTree); }

bool Replacement::handleMessage(const QDBusMessage &m, const QDBusConnection &)
{
    const auto a = m.arguments();
    if (m.interface() == Properties) {
        const QString iface = a.value(0).toString();
        if (!objects.contains(m.path()) || !objects[m.path()].contains(iface)) {
            error(m, u"org.freedesktop.DBus.Error.UnknownObject"_s, m.path() + u' ' + iface);
        } else if (m.member() == u"GetAll"_s) {
            respond(m, {objects[m.path()][iface]});
        } else if (m.member() == u"Get"_s) {
            respond(m, {QVariant::fromValue(QDBusVariant(objects[m.path()][iface][a.value(1).toString()]))});
        } else {
            const QVariant h = a.value(2).value<QDBusVariant>().variant();
            printf("%s Set %s = %s\n", qPrintable(m.path()), qPrintable(a.value(1).toString()), qPrintable(h.toString()));
            fflush(stdout);
            if (rejecting)
                error(m, permissionError, u"Not authorized"_s);
            else if (maySet(m.path(), a.value(1).toString(), h)) {
                respond(m);
                alter(m.path(), iface, {{a.value(1).toString(), h}});
                assignedAt(m.path(), a.value(1).toString(), h);
            } else
                error(m, u"org.freedesktop.DBus.Error.PropertyReadOnly"_s, a.value(1).toString());
        }
        return true;
    }
    if (m.interface() == Administrator && m.member() == u"GetManagedObjects"_s && m.path() == root) {
        Objects o;
        for (auto it = objects.cbegin(); it != objects.cend(); ++it)
            o.insert(QDBusObjectPath(it.key()), it.value());
        respond(m, {QVariant::fromValue(o)});
        return true;
    }
    const QString key = m.interface() + u'.' + m.member();
    // Log for checks: what the service received
    QString description;
    QDebug(&description).noquote().nospace() << a;
    printf("%s %s(%s) %s\n", qPrintable(m.path()), qPrintable(m.member()), qPrintable(m.signature()), qPrintable(description));
    fflush(stdout);
    if (!m_methods.contains(key))
        error(m, u"org.freedesktop.DBus.Error.UnknownMethod"_s, key);
    else if (const auto &z = m_methods[key]; z.signature != m.signature())
        error(m, u"org.freedesktop.DBus.Error.InvalidArgs"_s, u"%1: expected (%2), got (%3)"_s.arg(key, z.signature, m.signature()));
    else if (z.isProtected && !m.isInteractiveAuthorizationAllowed())
        error(m, u"org.freedesktop.DBus.Error.InteractiveAuthorizationRequired"_s, key);
    else if (z.isProtected && rejecting)
        error(m, permissionError, u"Not authorized"_s);
    else
        z.co(m);
    return true;
}

void Replacement::signal(const QString &path, const QString &iface, const QString &jm, const QVariantList &h)
{
    auto m = QDBusMessage::createSignal(path, iface, jm);
    m.setArguments(h);
    s.send(m);
}

void Replacement::alter(const QString &path, const QString &iface, const QVariantMap &newer)
{
    for (auto it = newer.cbegin(); it != newer.cend(); ++it)
        objects[path][iface][it.key()] = it.value();
    signal(path, Properties, u"PropertiesChanged"_s, {iface, newer, QStringList()});
}

void Replacement::add(const QString &path, const Partitions &o)
{
    for (auto it = o.cbegin(); it != o.cend(); ++it)
        objects[path][it.key()] = it.value();
    if (!root.isEmpty())
        signal(root, Administrator, u"InterfacesAdded"_s, {link(path), QVariant::fromValue(o)});
}

void Replacement::remove(const QString &path, QStringList r)
{
    if (r.isEmpty())
        r = objects.value(path).keys();
    for (const auto &j : r)
        objects[path].remove(j);
    if (objects[path].isEmpty())
        objects.remove(path);
    signal(root, Administrator, u"InterfacesRemoved"_s, {link(path), r});
}
