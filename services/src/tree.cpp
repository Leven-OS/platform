// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "tree.h"
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

static const QString Administrator = u"org.freedesktop.DBus.ObjectManager"_s;

Tree::Tree(const QString &service, const QString &root, QObject *parent) : QObject(parent), m_service(service), m_root(root)
{
    m_report.setSingleShot(true);
    m_report.setInterval(50ms);
    connect(&m_report, &QTimer::timeout, this, &Tree::changed);
    // Types first, else signals would not connect
    Bus::watch(this, m_service, [this](bool isHere) {
        ++m_roundNumber;
        if (isHere)
            return load();
        m_objects.clear();
        m_isRunning = false;
        m_loaded = true;
        Q_EMIT changed();
    });
    auto s = QDBusConnection::systemBus();
    s.connect(m_service, m_root, Administrator, u"InterfacesAdded"_s, this, SLOT(arrived(QDBusObjectPath,Partitions)));
    s.connect(m_service, m_root, Administrator, u"InterfacesRemoved"_s, this, SLOT(disappeared(QDBusObjectPath,QStringList)));
    s.connect(m_service, QString(), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this, SLOT(properties(QDBusMessage)));
}

void Tree::load()
{
    Bus::call(this, {m_service, m_root, Administrator}, u"GetManagedObjects"_s, {}, [this, roundNumber = m_roundNumber](const QDBusMessage &o) {
        if (roundNumber != m_roundNumber)
            return;
        m_objects.clear();
        m_loaded = true;
        m_isRunning = !Bus::failed(o);
        if (m_isRunning) {
            const auto everything = qdbus_cast<Objects>(o.arguments().value(0));
            for (auto it = everything.cbegin(); it != everything.cend(); ++it)
                m_objects.insert(it.key().path(), it.value());
        }
        Q_EMIT changed();
    });
}

QStringList Tree::paths(const QString &iface) const
{
    QStringList s;
    for (auto it = m_objects.cbegin(); it != m_objects.cend(); ++it)
        if (it.value().contains(iface))
            s << it.key();
    return s;
}

void Tree::arrived(const QDBusObjectPath &path, const Partitions &iface)
{
    auto &o = m_objects[path.path()];
    for (auto it = iface.cbegin(); it != iface.cend(); ++it)
        o.insert(it.key(), it.value());
    Q_EMIT added(path.path(), iface.keys());
    m_report.start();
}

void Tree::disappeared(const QDBusObjectPath &path, const QStringList &iface)
{
    if (const auto o = m_objects.find(path.path()); o != m_objects.end()) {
        for (const auto &r : iface)
            o->remove(r);
        if (o->isEmpty())
            m_objects.erase(o);
    }
    Q_EMIT removed(path.path(), iface);
    m_report.start();
}

void Tree::properties(const QDBusMessage &z)
{
    const auto a = z.arguments();
    if (a.size() < 2 || !m_objects.contains(z.path()))
        return;
    auto &goal = m_objects[z.path()][a.at(0).toString()];
    const auto newer = qdbus_cast<QVariantMap>(a.at(1));
    for (auto it = newer.cbegin(); it != newer.cend(); ++it)
        goal.insert(it.key(), it.value());
    // Invalidated properties without value (BlueZ drops signal strength this way)
    for (const auto &j : a.value(2).toStringList())
        goal.remove(j);
    if (!m_report.isActive())
        m_report.start();
}
