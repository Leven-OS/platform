// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// firewalld; signatures from https://firewalld.org/documentation/man-pages/firewalld.dbus.html
#include "base.h"
#include <QDBusMetaType>

using namespace Qt::StringLiterals;

static const QString FW = u"org.fedoraproject.FirewallD1"_s, C = u"/org/fedoraproject/FirewallD1"_s;

struct Port { QString number, protocol; bool operator==(const Port &) const = default; };
Q_DECLARE_METATYPE(Port)
QDBusArgument &operator<<(QDBusArgument &a, const Port &p) { a.beginStructure(); a << p.number << p.protocol; a.endStructure(); return a; }
const QDBusArgument &operator>>(const QDBusArgument &a, Port &p) { a.beginStructure(); a >> p.number >> p.protocol; a.endStructure(); return a; }

class FakeFirewall : public Replacement
{
public:
    FakeFirewall() : Replacement(FW)
    {
        qDBusRegisterMetaType<Port>();
        qDBusRegisterMetaType<QList<Port>>();
        permissionError = FW + u".NotAuthorizedException"_s;
        const QString Z = FW + u".zone."_s, T = FW + u".config.zone."_s;
        for (auto *kde : {&m_now, &m_persistent}) {
            (*kde)[u"public"_s] = {{u"ssh"_s, u"dhcpv6-client"_s}, {}};
            (*kde)[u"home"_s] = {{u"ssh"_s, u"mdns"_s, u"samba-client"_s, u"dhcpv6-client"_s}, {}};
        }
        method_name(FW + u".getDefaultZone"_s, {}, false, [this](const auto &m) { respond(m, {m_defaults}); });
        method_name(FW + u".setDefaultZone"_s, u"s"_s, true, [this](const auto &m) { m_defaults = m.arguments().at(0).toString(); respond(m); signal(C, FW, u"DefaultZoneChanged"_s, {m_defaults}); });
        method_name(FW + u".listServices"_s, {}, false, [this](const auto &m) { respond(m, {QStringList{u"dhcpv6-client"_s, u"http"_s, u"https"_s, u"ipp"_s, u"kdeconnect"_s, u"mdns"_s, u"rdp"_s, u"samba"_s, u"samba-client"_s, u"ssh"_s, u"steam-streaming"_s}}); });
        method_name(Z + u"getServices"_s, u"s"_s, false, [this](const auto &m) { respond(m, {m_now[m.arguments().at(0).toString()].services}); });
        method_name(Z + u"getPorts"_s, u"s"_s, false, [this](const auto &m) {
            QList<QStringList> l;
            for (const auto &p : m_now[m.arguments().at(0).toString()].ports)
                l << QStringList{p.number, p.protocol};
            respond(m, {QVariant::fromValue(l)});
        });
        method_name(Z + u"addService"_s, u"ssi"_s, true, [this](const auto &m) { service(m, m_now[text(m, 0)], text(m, 1), true, [&] { signal(C, FW + u".zone"_s, u"ServiceAdded"_s, m.arguments()); }, text(m, 0)); });
        method_name(Z + u"removeService"_s, u"ss"_s, true, [this](const auto &m) { service(m, m_now[text(m, 0)], text(m, 1), false, [&] { signal(C, FW + u".zone"_s, u"ServiceRemoved"_s, m.arguments()); }, text(m, 0)); });
        method_name(Z + u"addPort"_s, u"sssi"_s, true, [this](const auto &m) { port(m, m_now[text(m, 0)], {text(m, 1), text(m, 2)}, true, [&] { signal(C, FW + u".zone"_s, u"PortAdded"_s, m.arguments()); }, text(m, 0)); });
        method_name(Z + u"removePort"_s, u"sss"_s, true, [this](const auto &m) { port(m, m_now[text(m, 0)], {text(m, 1), text(m, 2)}, false, [&] { signal(C, FW + u".zone"_s, u"PortRemoved"_s, m.arguments()); }, text(m, 0)); });
        method_name(FW + u".config.getZoneByName"_s, u"s"_s, false, [this](const auto &m) { respond(m, {link(C + u"/config/zone/"_s + (text(m, 0) == u"home"_s ? u"0"_s : u"1"_s))}); });
        method_name(T + u"getServices"_s, {}, false, [this](const auto &m) { respond(m, {permanent(m).services}); });
        method_name(T + u"getPorts"_s, {}, false, [this](const auto &m) { respond(m, {QVariant::fromValue(permanent(m).ports)}); });
        method_name(T + u"addService"_s, u"s"_s, true, [this](const auto &m) {
            if (text(m, 0) == u"kdeconnect"_s)
                return error(m, FW + u".Exception"_s, u"INVALID_ZONE: write to disk"_s);
            service(m, permanent(m), text(m, 0), true, [&] { signal(m.path(), FW + u".config.zone"_s, u"Updated"_s, {u"x"_s}); }, u"persistent"_s);
        });
        method_name(T + u"removeService"_s, u"s"_s, true, [this](const auto &m) { service(m, permanent(m), text(m, 0), false, [&] { signal(m.path(), FW + u".config.zone"_s, u"Updated"_s, {u"x"_s}); }, u"persistent"_s); });
        method_name(T + u"addPort"_s, u"ss"_s, true, [this](const auto &m) { port(m, permanent(m), {text(m, 0), text(m, 1)}, true, [&] { signal(m.path(), FW + u".config.zone"_s, u"Updated"_s, {u"x"_s}); }, u"persistent"_s); });
        method_name(T + u"removePort"_s, u"ss"_s, true, [this](const auto &m) { port(m, permanent(m), {text(m, 0), text(m, 1)}, false, [&] { signal(m.path(), FW + u".config.zone"_s, u"Updated"_s, {u"x"_s}); }, u"persistent"_s); });
    }
private:
    struct Zone { QStringList services; QList<Port> ports; };
    static QString text(const QDBusMessage &m, int i) { return m.arguments().at(i).toString(); }
    Zone &permanent(const QDBusMessage &m) { return m_persistent[m.path().endsWith(u'0') ? u"home"_s : u"public"_s]; }
    void done(const QDBusMessage &m, const QString &zone) { zone == u"persistent"_s ? respond(m) : respond(m, {zone}); }
    template<typename S> void service(const QDBusMessage &m, Zone &z, const QString &s, bool addButton, S report, const QString &zone)
    {
        if (z.services.contains(s) == addButton)
            return error(m, FW + u".Exception"_s, (addButton ? u"ALREADY_ENABLED: "_s : u"NOT_ENABLED: "_s) + s);
        if (addButton)
            z.services << s;
        else
            z.services.removeAll(s);
        done(m, zone);
        report();
    }
    template<typename S> void port(const QDBusMessage &m, Zone &z, const Port &p, bool addButton, S report, const QString &zone)
    {
        if (z.ports.contains(p) == addButton)
            return error(m, FW + u".Exception"_s, (addButton ? u"ALREADY_ENABLED: "_s : u"NOT_ENABLED: "_s) + p.number);
        if (addButton)
            z.ports << p;
        else
            z.ports.removeAll(p);
        done(m, zone);
        report();
    }
    QString m_defaults = u"public"_s;
    QMap<QString, Zone> m_now, m_persistent;
};

QList<Replacement *> firewall() { return {new FakeFirewall}; }
