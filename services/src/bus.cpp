// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "bus.h"
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>

using namespace Qt::StringLiterals;

// Typing the admin password may take a while
static constexpr int PersonWaitTime = 10 * 60 * 1000;

static void prepareTypes()
{
    static const bool done = [] {
        qDBusRegisterMetaType<Partitions>();
        qDBusRegisterMetaType<Objects>();
        qDBusRegisterMetaType<QList<QVariantMap>>();
        qDBusRegisterMetaType<QList<QStringList>>();
        return true;
    }();
    Q_UNUSED(done)
}

void Bus::call(QObject *who, const Goal &goal, const QString &method_name, const QVariantList &values, const Answer &done, const QDBusConnection &bus)
{
    prepareTypes();
    auto m = QDBusMessage::createMethodCall(goal.service, goal.path, goal.iface, method_name);
    m.setArguments(values);
    m.setInteractiveAuthorizationAllowed(true);
    auto *waiting = new QDBusPendingCallWatcher(bus.asyncCall(m, PersonWaitTime), who);
    QObject::connect(waiting, &QDBusPendingCallWatcher::finished, who, [waiting, done] {
        waiting->deleteLater();
        if (done)
            done(waiting->reply());
    });
}

void Bus::read(QObject *who, const Goal &goal, const std::function<void(const QVariantMap &, bool)> &done)
{
    call(who, {goal.service, goal.path, u"org.freedesktop.DBus.Properties"_s}, u"GetAll"_s, {goal.iface}, [done](const QDBusMessage &o) {
        if (failed(o))
            done({}, false);
        else
            done(qdbus_cast<QVariantMap>(o.arguments().value(0)), true);
    });
}

void Bus::watch(QObject *who, const QString &service, const std::function<void(bool)> &change)
{
    prepareTypes();
    auto *watcher = new QDBusServiceWatcher(service, QDBusConnection::systemBus(), QDBusServiceWatcher::WatchForOwnerChange, who);
    QObject::connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, who, [change](const QString &, const QString &, const QString &fresh) { change(!fresh.isEmpty()); });
    QMetaObject::invokeMethod(who, [change] { change(true); }, Qt::QueuedConnection);
}

bool Bus::failed(const QDBusMessage &o) { return o.type() != QDBusMessage::ReplyMessage; }

bool Bus::notAllowed(const QDBusMessage &o)
{
    if (!failed(o))
        return false;
    // Services report denial differently: AccessDenied, PermissionDenied
    for (const auto *cast : {"AccessDenied", "PermissionDenied", "NotAuthorized", "InteractiveAuthorizationRequired", "AuthFailed"})
        if (o.errorName().contains(QLatin1StringView(cast)))
            return true;
    return o.errorMessage().contains("NOT_AUTHORIZED"_L1);
}

bool Bus::serviceMissing(const QDBusMessage &o)
{
    if (!failed(o))
        return false;
    const QString j = o.errorName();
    return j.endsWith(".ServiceUnknown"_L1) || j.endsWith(".NameHasNoOwner"_L1) || j.endsWith(".Disconnected"_L1) || j.contains(".Spawn."_L1) || j.endsWith(".NoServer"_L1);
}

QString Bus::proc(const QDBusMessage &o)
{
    if (notAllowed(o))
        return QCoreApplication::translate("Bus", "An administrator has to allow this change.");
    if (serviceMissing(o))
        return QCoreApplication::translate("Bus", "The system service that does this isn't running.");
    if (o.errorName().endsWith(".NoReply"_L1) || o.errorName().endsWith(".Timeout"_L1))
        return QCoreApplication::translate("Bus", "The system didn't answer in time.");
    qInfo("Service refused: %s %s", qUtf8Printable(o.errorName()), qUtf8Printable(o.errorMessage()));
    return QCoreApplication::translate("Bus", "The system refused the change.");
}
