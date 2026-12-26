// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// BlueZ; signatures from https://github.com/bluez/bluez/tree/master/doc
#include "base.h"
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QTimer>

using namespace Qt::StringLiterals;

static const QString Ad = u"org.bluez.Adapter1"_s, De = u"org.bluez.Device1"_s, Ba = u"org.bluez.Battery1"_s, C = u"/org/bluez/hci0"_s;

class FakeBluetooth : public Replacement
{
public:
    FakeBluetooth() : Replacement(u"org.bluez"_s)
    {
        root = u"/"_s;
        objects[u"/org/bluez"_s][u"org.bluez.AgentManager1"_s] = {};
        objects[C][Ad] = {{u"Powered"_s, true}, {u"Discovering"_s, false}, {u"Alias"_s, u"Janin notebook"_s}};
        devices(1, u"Sluchátka WH-1000XM5"_s, u"audio-headset"_s, true, true, 80);
        devices(2, u"Myš MX Master 3"_s, u"input-mouse"_s, true, false, 12);
        method_name(u"org.bluez.AgentManager1.RegisterAgent"_s, u"os"_s, false, [this](const auto &m) { m_agent = m.service(); m_agentPath = m.arguments().at(0).template value<QDBusObjectPath>().path(); respond(m); });
        method_name(Ad + u".StartDiscovery"_s, {}, false, [this](const auto &m) {
            respond(m);
            alter(C, Ad, {{u"Discovering"_s, true}});
            QTimer::singleShot(500, this, [this] {
                devices(3, u"Telefon Jana"_s, u"phone"_s, false, false, -1);
                devices(4, u"Klávesnice K380"_s, u"input-keyboard"_s, false, false, -1);
                devices(5, u"Reproduktor JBL"_s, u"audio-card"_s, false, false, -1);
                devices(6, {}, {}, false, false, -1);
            });
        });
        method_name(Ad + u".StopDiscovery"_s, {}, false, [this](const auto &m) { respond(m); alter(C, Ad, {{u"Discovering"_s, false}}); });
        method_name(Ad + u".RemoveDevice"_s, u"o"_s, false, [this](const auto &m) { respond(m); remove(m.arguments().at(0).template value<QDBusObjectPath>().path()); });
        method_name(De + u".Connect"_s, {}, false, [this](const auto &m) {
            m.setDelayedReply(true);
            QTimer::singleShot(500, this, [this, m] { respond(m); alter(m.path(), De, {{u"Connected"_s, true}}); });
        });
        method_name(De + u".Disconnect"_s, {}, false, [this](const auto &m) { respond(m); alter(m.path(), De, {{u"Connected"_s, false}}); });
        method_name(De + u".CancelPairing"_s, {}, false, [this](const auto &m) { respond(m); });
        method_name(De + u".Pair"_s, {}, false, [this](const auto &m) {
            const auto success = [this, m] { respond(m); alter(m.path(), De, {{u"Paired"_s, true}}); };
            if (m.path().endsWith(u'5'))
                return void(QTimer::singleShot(500, this, [this, m] { error(m, u"org.bluez.Error.ConnectionAttemptFailed"_s, u"Page Timeout"_s); }));
            const bool phone = m.path().endsWith(u'3');
            auto query = QDBusMessage::createMethodCall(m_agent, m_agentPath, u"org.bluez.Agent1"_s, phone ? u"RequestConfirmation"_s : u"DisplayPasskey"_s);
            query << link(m.path()) << 42137u;
            if (!phone)
                query << QVariant::fromValue(ushort(0));
            auto *w = new QDBusPendingCallWatcher(s.asyncCall(query, 60000), this);
            connect(w, &QDBusPendingCallWatcher::finished, this, [=, this] {
                w->deleteLater();
                if (w->isError())
                    error(m, u"org.bluez.Error.AuthenticationCanceled"_s, w->error().name());
                else if (phone)
                    success();
                else
                    QTimer::singleShot(2500, this, success);
            });
        });
    }
private:
    void devices(int i, const QString &label, const QString &icon, bool ours, bool is_attached, int battery)
    {
        QVariantMap v{{u"Alias"_s, label.isEmpty() ? u"AA-BB-CC-DD-EE-0%1"_s.arg(i) : label}, {u"Icon"_s, icon}, {u"Paired"_s, ours}, {u"Trusted"_s, ours}, {u"Connected"_s, is_attached}, {u"Adapter"_s, link(C)}};
        if (!label.isEmpty())
            v[u"Name"_s] = label;
        if (!ours)
            v[u"RSSI"_s] = QVariant::fromValue(short(-60));
        Partitions o{{De, v}};
        if (battery >= 0)
            o[Ba] = {{u"Percentage"_s, QVariant::fromValue(uchar(battery))}};
        add(C + u"/dev_%1"_s.arg(i), o);
    }
    QString m_agent, m_agentPath;
};

QList<Replacement *> bluez() { return {new FakeBluetooth}; }
