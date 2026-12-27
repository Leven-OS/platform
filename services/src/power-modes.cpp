// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "power-modes.h"
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>

using namespace Qt::StringLiterals;

namespace {
const QString Service = u"net.hadess.PowerProfiles"_s, Path = u"/net/hadess/PowerProfiles"_s, Properties = u"org.freedesktop.DBus.Properties"_s;
QDBusPendingCall call(const QString &method, const QVariantList &arguments)
{
    auto m = QDBusMessage::createMethodCall(Service, Path, Properties, method);
    m.setArguments(arguments);
    return QDBusConnection::systemBus().asyncCall(m);
}
}

PowerModes::PowerModes(QObject *parent)
    : QObject(parent)
{
    QDBusConnection::systemBus().connect(Service, Path, Properties, u"PropertiesChanged"_s, this, SLOT(load()));
    load();
}

void PowerModes::load()
{
    auto *w = new QDBusPendingCallWatcher(call(u"GetAll"_s, {Service}), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        const QDBusPendingReply<QVariantMap> r = *w;
        w->deleteLater();
        const QVariantMap v = r.isError() ? QVariantMap() : r.value();
        m_profile = v.value(u"ActiveProfile"_s).toString();
        m_choices.clear();
        for (const auto &p : qdbus_cast<QList<QVariantMap>>(v.value(u"Profiles"_s))) {
            const QString id = p.value(u"Profile"_s).toString();
            m_choices << QVariantMap{{u"id"_s, id}, {u"title"_s, titleOf(id)}, {u"icon"_s, iconOf(id)}};
        }
        // A single profile is no choice
        if (m_choices.size() < 2)
            m_choices.clear();
        Q_EMIT changed();
    });
}

void PowerModes::choose(const QString &profile)
{
    // A refused change is shown by reading the real value again
    auto *w = new QDBusPendingCallWatcher(call(u"Set"_s, {Service, u"ActiveProfile"_s, QVariant::fromValue(QDBusVariant(profile))}), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] { w->deleteLater(); load(); });
}

QString PowerModes::titleOf(const QString &profile)
{
    if (profile == u"power-saver")
        return tr("Save energy");
    if (profile == u"performance")
        return tr("Full power");
    return profile == u"balanced" ? tr("Balanced") : profile;
}

QString PowerModes::iconOf(const QString &profile)
{
    return profile == u"power-saver" ? u"leaf"_s : profile == u"performance" ? u"bolt"_s : u"gauge"_s;
}
