// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// NetworkManager; signatures from https://networkmanager.dev/docs/api/latest/
#include "base.h"
#include <QDBusMetaType>
#include <QTimer>

using namespace Qt::StringLiterals;

static const QString NM = u"org.freedesktop.NetworkManager"_s, C = u"/org/freedesktop/NetworkManager"_s;
static const QString Dev = NM + u".Device"_s, Wifi = Dev + u".Wireless"_s, Ap = NM + u".AccessPoint"_s, Act = NM + u".Connection.Active"_s, Stored = NM + u".Settings.Connection"_s, Ip4 = NM + u".IP4Config"_s;

struct Reason { uint status = 0, reason = 0; };
Q_DECLARE_METATYPE(Reason)
QDBusArgument &operator<<(QDBusArgument &a, const Reason &d) { a.beginStructure(); a << d.status << d.reason; a.endStructure(); return a; }
const QDBusArgument &operator>>(const QDBusArgument &a, Reason &d) { a.beginStructure(); a >> d.status >> d.reason; a.endStructure(); return a; }

class FakeNetwork : public Replacement
{
public:
    FakeNetwork() : Replacement(NM)
    {
        qDBusRegisterMetaType<Reason>();
        root = u"/org/freedesktop"_s;
        permissionError = NM + u".PermissionDenied"_s;
        objects[C][NM] = {{u"WirelessEnabled"_s, true}, {u"WirelessHardwareEnabled"_s, true}, {u"RadioFlags"_s, 1u}, {u"PrimaryConnection"_s, link(u"/"_s)}, {u"Connectivity"_s, 4u}, {u"State"_s, 70u}};
        objects[C + u"/Devices/1"_s][Dev] = {{u"DeviceType"_s, 1u}, {u"Interface"_s, u"enp3s0"_s}, {u"State"_s, 30u}, {u"HwAddress"_s, u"3C:7C:3F:1A:22:01"_s}, {u"ActiveConnection"_s, link(u"/"_s)}, {u"Metered"_s, 4u}, {u"AvailableConnections"_s, links({C + u"/Settings/2"_s})}};
        objects[C + u"/Devices/2"_s][Dev] = {{u"DeviceType"_s, 2u}, {u"Interface"_s, u"wlp2s0"_s}, {u"State"_s, 100u}, {u"HwAddress"_s, u"3C:7C:3F:1A:22:02"_s}, {u"ActiveConnection"_s, link(u"/"_s)}, {u"Metered"_s, 4u}, {u"AvailableConnections"_s, links({})}, {u"StateReason"_s, QVariant::fromValue(Reason{100, 0})}};
        objects[C + u"/Devices/2"_s][Wifi] = {{u"ActiveAccessPoint"_s, link(C + u"/AccessPoint/1"_s)}};
        // Loopback lo must not be listed
        objects[C + u"/Devices/3"_s][Dev] = {{u"DeviceType"_s, 32u}, {u"Interface"_s, u"lo"_s}, {u"State"_s, 100u}};
        struct { const char *ssid; int strength; uint wpa, rsn, flags; } site[] = {{"Domov", 84, 0, 0x188, 1}, {"Kavárna U Mostu", 58, 0, 0, 0}, {"Soused", 47, 0x144, 0x188, 1}, {"Nova WPA3", 66, 0, 0x488, 1}, {"Firma", 35, 0, 0x288, 1}, {"Tiskarna", 22, 0, 0, 1}, {"Soused", 20, 0, 0x188, 1}, {"", 60, 0, 0x188, 1}};
        int i = 0;
        for (const auto &a : site)
            objects[C + u"/AccessPoint/%1"_s.arg(++i)][Ap] = {{u"Ssid"_s, QByteArray(a.ssid)}, {u"Strength"_s, QVariant::fromValue(uchar(a.strength))}, {u"WpaFlags"_s, a.wpa}, {u"RsnFlags"_s, a.rsn}, {u"Flags"_s, a.flags}, {u"Frequency"_s, 5180u}};
        save({{u"connection"_s, {{u"id"_s, u"Domov"_s}, {u"type"_s, u"802-11-wireless"_s}, {u"uuid"_s, u"a1"_s}}}, {u"802-11-wireless"_s, {{u"ssid"_s, QByteArray("Domov")}}}, {u"802-11-wireless-security"_s, {{u"key-mgmt"_s, u"wpa-psk"_s}}},
              {u"ipv4"_s, {{u"method"_s, u"auto"_s}, {u"address-data"_s, QVariant::fromValue(QList<QVariantMap>())}, {u"dns-search"_s, QStringList()}}}, {u"ipv6"_s, {{u"method"_s, u"auto"_s}}}});
        save({{u"connection"_s, {{u"id"_s, u"Kabel doma"_s}, {u"type"_s, u"802-3-ethernet"_s}, {u"uuid"_s, u"a2"_s}}}, {u"ipv4"_s, {{u"method"_s, u"auto"_s}}}});
        save({{u"connection"_s, {{u"id"_s, u"Práce"_s}, {u"type"_s, u"vpn"_s}, {u"uuid"_s, u"a3"_s}}}, {u"vpn"_s, {{u"service-type"_s, NM + u".openvpn"_s}}}, {u"ipv4"_s, {{u"method"_s, u"auto"_s}}}});
        save({{u"connection"_s, {{u"id"_s, u"Chata"_s}, {u"type"_s, u"802-11-wireless"_s}, {u"uuid"_s, u"a4"_s}}}, {u"802-11-wireless"_s, {{u"ssid"_s, QByteArray("Chata")}}}, {u"ipv4"_s, {{u"method"_s, u"auto"_s}}}});
        turnOnConnection(C + u"/Settings/1"_s, C + u"/Devices/2"_s, 0);

        method_name(Wifi + u".RequestScan"_s, u"a{sv}"_s, false, [this](const auto &m) { respond(m); });
        method_name(Stored + u".GetSettings"_s, {}, false, [this](const auto &m) { respond(m, {QVariant::fromValue(m_savedData[m.path()])}); });
        method_name(Stored + u".GetSecrets"_s, u"s"_s, false, [this](const auto &m) {
            const Partitions secrets{{u"802-11-wireless-security"_s, {{u"psk"_s, m_passwords.value(m.path(), u"spravneheslo"_s)}}}};
            respond(m, {QVariant::fromValue(secrets)});
        });
        method_name(Stored + u".Update"_s, u"a{sa{sv}}"_s, true, [this](const auto &m) {
            auto n = qdbus_cast<Partitions>(m.arguments().at(0));
            // Like the real service: the old address format wins over the new
            if (n[u"ipv4"_s].contains(u"addresses"_s))
                n[u"ipv4"_s].remove(u"address-data"_s);
            if (n[u"ipv4"_s][u"method"_s] == u"manual"_s && qdbus_cast<QList<QVariantMap>>(n[u"ipv4"_s][u"address-data"_s]).isEmpty())
                return error(m, NM + u".Settings.Connection.InvalidProperty"_s, u"ipv4.addresses: this property cannot be empty for 'method=manual'"_s);
            if (n[u"802-11-wireless-security"_s].contains(u"psk"_s))
                m_passwords[m.path()] = n[u"802-11-wireless-security"_s].take(u"psk"_s).toString();
            m_savedData[m.path()] = n;
            respond(m);
            signal(m.path(), Stored, u"Updated"_s, {});
        });
        method_name(Stored + u".Delete"_s, {}, true, [this](const auto &m) {
            for (const auto &a : objects.keys())
                if (objects[a].contains(Act) && objects[a][Act][u"Connection"_s].template value<QDBusObjectPath>().path() == m.path())
                    turnOffConnection(a, 11);
            m_savedData.remove(m.path());
            respond(m);
            remove(m.path());
        });
        method_name(NM + u".ActivateConnection"_s, u"ooo"_s, true, [this](const auto &m) {
            QString p = path(m, 0), z = path(m, 1);
            if (p == u"/"_s)
                p = C + u"/Settings/2"_s;
            const QString kind = m_savedData.value(p)[u"connection"_s][u"type"_s].toString();
            if (!m_savedData.contains(p))
                return error(m, NM + u".UnknownConnection"_s, p);
            if (z == u"/"_s)
                z = kind.startsWith("802-11"_L1) ? C + u"/Devices/2"_s : kind.startsWith("802-3"_L1) ? C + u"/Devices/1"_s : QString();
            // An address the network cannot connect with
            const auto addresses = qdbus_cast<QList<QVariantMap>>(m_savedData[p][u"ipv4"_s][u"address-data"_s]);
            const bool success = m_passwords.value(p, u"spravneheslo"_s) == u"spravneheslo"_s && !(addresses.value(0)[u"address"_s].toString().endsWith(".66"_L1));
            respond(m, {link(turnOnConnection(p, z, 500, success ? 0 : addresses.isEmpty() ? 9 : 5))});
        });
        method_name(NM + u".AddAndActivateConnection"_s, u"a{sa{sv}}oo"_s, true, [this](const auto &m) {
            auto n = qdbus_cast<Partitions>(m.arguments().at(0));
            const bool withPassword = n.contains(u"802-11-wireless-security"_s);
            const QString secret = n[u"802-11-wireless-security"_s].take(u"psk"_s).toString();
            n[u"ipv4"_s] = {{u"method"_s, u"auto"_s}};
            const QString p = save(n);
            m_passwords[p] = withPassword ? secret : u"spravneheslo"_s;
            respond(m, {link(p), link(turnOnConnection(p, path(m, 1), 700, m_passwords[p] == u"spravneheslo"_s ? 0 : 9))});
        });
        method_name(NM + u".DeactivateConnection"_s, u"o"_s, true, [this](const auto &m) { respond(m); turnOffConnection(path(m, 0), 2); });
        method_name(u"org.levenos.Import.add"_s, u"ss"_s, false, [this](const auto &m) {
            const QString kind = m.arguments().at(1).toString();
            respond(m, {link(save({{u"connection"_s, {{u"id"_s, m.arguments().at(0)}, {u"type"_s, kind == u"wireguard"_s ? kind : u"vpn"_s}}}, {u"vpn"_s, {{u"service-type"_s, NM + u'.' + kind}}}, {u"ipv4"_s, {{u"method"_s, u"auto"_s}}}}))});
        });
    }
protected:
    bool maySet(const QString &, const QString &j, const QVariant &h) override { return j == u"WirelessEnabled"_s && h.typeId() == QMetaType::Bool; }
    void assignedAt(const QString &, const QString &, const QVariant &h) override
    {
        if (!h.toBool() && objects.contains(m_onDevice.value(C + u"/Devices/2"_s)))
            turnOffConnection(m_onDevice[C + u"/Devices/2"_s], 3);
    }
private:
    static QString path(const QDBusMessage &m, int i) { return m.arguments().at(i).value<QDBusObjectPath>().path(); }
    QString save(const Partitions &n)
    {
        const QString p = C + u"/Settings/%1"_s.arg(++m_number);
        m_savedData[p] = n;
        add(p, {{Stored, {{u"Unsaved"_s, false}, {u"Flags"_s, 0u}}}});
        return p;
    }
    QString turnOnConnection(const QString &profile, const QString &devices, int afterHowLong, uint fails = 0)
    {
        if (!devices.isEmpty() && objects.contains(m_onDevice.value(devices)))
            turnOffConnection(m_onDevice[devices], 3);
        const QString a = C + u"/ActiveConnection/%1"_s.arg(++m_activeNumber);
        const bool vpn = devices.isEmpty();
        add(a, {{Act, {{u"Connection"_s, link(profile)}, {u"State"_s, 1u}, {u"Vpn"_s, vpn}, {u"Devices"_s, links(vpn ? QStringList() : QStringList{devices})}, {u"Ip4Config"_s, link(u"/"_s)}, {u"Ip6Config"_s, link(u"/"_s)}}}});
        if (!vpn) {
            m_onDevice[devices] = a;
            alter(devices, Dev, {{u"ActiveConnection"_s, link(a)}, {u"State"_s, 50u}});
        }
        const auto complete = [=, this] {
            if (!objects.contains(a))
                return;
            if (fails) {
                if (!vpn)
                    alter(devices, Dev, {{u"StateReason"_s, QVariant::fromValue(Reason{120, fails == 9 ? 7u : 5u})}});
                return turnOffConnection(a, fails);
            }
            const auto ip = m_savedData[profile][u"ipv4"_s];
            const auto manual = qdbus_cast<QList<QVariantMap>>(ip[u"address-data"_s]);
            const QString c = C + u"/IP4Config/%1"_s.arg(m_activeNumber);
            QList<QVariantMap> dns;
            for (const auto &d : ip[u"dns-data"_s].toStringList())
                dns << QVariantMap{{u"address"_s, d}};
            if (dns.isEmpty())
                dns << QVariantMap{{u"address"_s, u"192.168.1.1"_s}};
            add(c, {{Ip4, {{u"AddressData"_s, QVariant::fromValue(manual.isEmpty() ? QList<QVariantMap>{{{u"address"_s, u"192.168.1.57"_s}, {u"prefix"_s, 24u}}} : manual)},
                              {u"Gateway"_s, manual.isEmpty() ? u"192.168.1.1"_s : ip[u"gateway"_s].toString()}, {u"NameserverData"_s, QVariant::fromValue(dns)}}}});
            alter(a, Act, {{u"State"_s, 2u}, {u"Ip4Config"_s, link(c)}});
            signal(a, Act, u"StateChanged"_s, {2u, 1u});
            if (!vpn) {
                alter(devices, Dev, {{u"State"_s, 100u}, {u"StateReason"_s, QVariant::fromValue(Reason{100, 0})}});
                alter(C, NM, {{u"PrimaryConnection"_s, link(a)}});
            }
        };
        if (afterHowLong)
            QTimer::singleShot(afterHowLong, this, complete);
        else
            complete();
        return a;
    }
    void turnOffConnection(const QString &a, uint reason)
    {
        alter(a, Act, {{u"State"_s, 4u}});
        signal(a, Act, u"StateChanged"_s, {4u, reason});
        for (const auto &z : m_onDevice.keys(a)) {
            m_onDevice.remove(z);
            alter(z, Dev, {{u"ActiveConnection"_s, link(u"/"_s)}, {u"State"_s, 30u}});
        }
        if (objects[C][NM][u"PrimaryConnection"_s].value<QDBusObjectPath>().path() == a)
            alter(C, NM, {{u"PrimaryConnection"_s, link(u"/"_s)}});
        remove(a);
    }
    QMap<QString, Partitions> m_savedData;
    QMap<QString, QString> m_passwords, m_onDevice;
    int m_number = 0, m_activeNumber = 0;
};

QList<Replacement *> network() { return {new FakeNetwork}; }
