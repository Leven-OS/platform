// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "base.h"
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDebug>

using namespace Qt::StringLiterals;

class Controls : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.levenos.StandIns")
public:
    QList<Replacement *> everything;
public Q_SLOTS:
    void setRejecting(bool yes) { Replacement::rejecting = yes; }
    void turn_on(const QString &j) { for (auto *n : everything) if (n->name.contains(j)) n->turn_on(); }
    void turnOff(const QString &j) { for (auto *n : everything) if (n->name.contains(j)) n->turnOff(); }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariable("DBUS_SYSTEM_BUS_ADDRESS").isEmpty()) {
        qWarning("Missing DBUS_SYSTEM_BUS_ADDRESS, stubs are not run on the real bus");
        return 1;
    }
    qDBusRegisterMetaType<Partitions>();
    qDBusRegisterMetaType<Objects>();
    qDBusRegisterMetaType<QList<QVariantMap>>();
    qDBusRegisterMetaType<QList<QStringList>>();
    qDBusRegisterMetaType<QByteArrayList>();
    Controls o;
    o.everything = network() + firewall() + people() + bluez() + computer() + drives();
    const auto wanted = app.arguments().mid(1);
    for (auto *n : std::as_const(o.everything))
        if (wanted.isEmpty() || std::any_of(wanted.cbegin(), wanted.cend(), [n](const QString &j) { return n->name.contains(j); }))
            n->turn_on();
    auto s = QDBusConnection::systemBus();
    s.registerObject(u"/"_s, &o, QDBusConnection::ExportAllSlots);
    s.registerService(u"org.levenos.StandIns"_s);
    return app.exec();
}
#include "main.moc"
