// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QMap>
#include <QVariantMap>
#include <functional>

// a{sa{sv}}: property groups or NetworkManager settings sections
using Partitions = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Partitions>;
Q_DECLARE_METATYPE(Partitions)
Q_DECLARE_METATYPE(Objects)

// System service calls, asynchronous with callbacks
namespace Bus
{
struct Goal { QString service, path, iface; };
using Answer = std::function<void(const QDBusMessage &)>;

// May ask for the admin password, so long timeout; reply dropped if the receiver is gone
void call(QObject *who, const Goal &goal, const QString &method_name, const QVariantList &values = {}, const Answer &done = {},
             const QDBusConnection &bus = QDBusConnection::systemBus());
// All properties of one interface, empty and false on error
void read(QObject *who, const Goal &goal, const std::function<void(const QVariantMap &, bool)> &done);
void watch(QObject *who, const QString &service, const std::function<void(bool)> &change);

bool failed(const QDBusMessage &answer);
bool notAllowed(const QDBusMessage &answer);
bool serviceMissing(const QDBusMessage &answer);
QString proc(const QDBusMessage &answer);
}
