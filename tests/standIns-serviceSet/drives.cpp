// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Fake UDisks with a stick and internal disk; mounting only makes a folder in $DISKS_FAKE
#include "base.h"
#include <QDir>
#include <QTimer>

using namespace Qt::StringLiterals;

static const QString S = u"org.freedesktop.UDisks2"_s, K = u"/org/freedesktop/UDisks2"_s, Disk = K + u"/drives/Kingston"_s, Volume = K + u"/block_devices/sdb1"_s, Entire = K + u"/block_devices/sdb"_s;

class FakeUdisks : public Replacement
{
public:
    FakeUdisks() : Replacement(S)
    {
        root = K;
        objects[K + u"/drives/Vnitrni"_s][S + u".Drive"_s] = {{u"Removable"_s, false}, {u"CanPowerOff"_s, false}};
        block(K + u"/block_devices/sda1"_s, K + u"/drives/Vnitrni"_s, u"Windows"_s, true, true);
        method_name(u"org.levenos.Drives.plugIn"_s, {}, false, [this](const auto &m) { respond(m); plugIn(); });
        method_name(u"org.levenos.Drives.pullOut"_s, {}, false, [this](const auto &m) { respond(m); pullOut(); });
        method_name(u"org.levenos.Drives.status"_s, u"s"_s, false, [this](const auto &m) { m_status = m.arguments().at(0).toString(); respond(m); });
        const QString F = S + u".Filesystem"_s;
        method_name(F + u".Mount"_s, u"a{sv}"_s, true, [this, F](const auto &m) {
            if (m_status == u"broken_one"_s)
                return error(m, S + u".Error.Failed"_s, u"wrong fs type, bad option, bad superblock"_s);
            const QString destination = qEnvironmentVariable("DISKS_FAKE") + u"/PHOTOS 2026"_s;
            QDir().mkpath(destination);
            alter(m.path(), F, {{u"MountPoints"_s, QVariant::fromValue(QByteArrayList{destination.toUtf8() + '\0'})}});
            respond(m, {destination});
        });
        method_name(F + u".Unmount"_s, u"a{sv}"_s, true, [this, F](const auto &m) {
            if (m_status == u"holds"_s)
                return error(m, S + u".Error.DeviceBusy"_s, u"target is busy"_s);
            m.setDelayedReply(true);
            QTimer::singleShot(m_status == u"slowly"_s ? 9000 : 100, this, [this, F, m] { alter(m.path(), F, {{u"MountPoints"_s, QVariant::fromValue(QByteArrayList())}}); respond(m); });
        });
        method_name(S + u".Drive.PowerOff"_s, u"a{sv}"_s, true, [this](const auto &m) { respond(m); pullOut(); });
    }
private:
    void block(const QString &path, const QString &disk, const QString &volumeLabel, bool system, bool volume)
    {
        Partitions o{{S + u".Block"_s, {{u"Drive"_s, link(disk)}, {u"IdLabel"_s, volumeLabel}, {u"IdUUID"_s, volume && !system ? u"64A5-F009"_s : QString()}, {u"IdType"_s, m_status == u"fat"_s ? u"vfat"_s : u"exfat"_s}, {u"Size"_s, qulonglong(15600000000)}, {u"HintSystem"_s, system}, {u"HintIgnore"_s, false}}}};
        if (volume)
            o[S + u".Filesystem"_s] = {{u"MountPoints"_s, QVariant::fromValue(QByteArrayList())}};
        add(path, o);
    }
    void plugIn()
    {
        add(Disk, {{S + u".Drive"_s, {{u"Removable"_s, true}, {u"MediaRemovable"_s, true}, {u"Ejectable"_s, true}, {u"CanPowerOff"_s, true}, {u"Optical"_s, false}, {u"ConnectionBus"_s, u"usb"_s}, {u"Media"_s, u"thumb"_s}}}});
        // The whole device has no filesystem, only the partition may be shown
        block(Entire, Disk, {}, false, false);
        block(Volume, Disk, u"PHOTOS 2026"_s, false, true);
    }
    void pullOut() { for (const auto &c : {Volume, Entire, Disk}) if (objects.contains(c)) remove(c); }
    QString m_status = u"ok"_s;
};

QList<Replacement *> drives() { return {new FakeUdisks}; }
