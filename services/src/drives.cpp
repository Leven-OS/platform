// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "drives.h"
#include <QLocale>

using namespace Qt::StringLiterals;

// Names and signatures: https://storaged.org/doc/udisks2-api/latest/
static const QString Service = u"org.freedesktop.UDisks2"_s, Volume = Service + u".Filesystem"_s, Block = Service + u".Block"_s, Devices = Service + u".Drive"_s;
static const Bus::Goal Notification{u"org.freedesktop.Notifications"_s, u"/org/freedesktop/Notifications"_s, u"org.freedesktop.Notifications"_s};

Drives::Drives(bool shouldReport, QObject *parent) : QObject(parent), m_tree(Service, u"/org/freedesktop/UDisks2"_s), m_shouldReport(shouldReport)
{
    connect(&m_tree, &Tree::changed, this, &Drives::build);
    QDBusConnection::sessionBus().connect(Notification.service, Notification.path, Notification.iface, u"ActionInvoked"_s, this, SLOT(action(uint,QString)));
    QDBusConnection::sessionBus().connect(Notification.service, Notification.path, Notification.iface, u"NotificationClosed"_s, this, SLOT(closed(uint,uint)));
}

QByteArray Drives::is_attached(const QString &id) const
{
    // List of paths, each null-terminated
    const auto spots = qdbus_cast<QByteArrayList>(m_tree.value(id, Volume, u"MountPoints"_s));
    return spots.isEmpty() ? QByteArray() : QByteArray(spots.constFirst().constData());
}

QVariantMap Drives::find(const QString &id) const
{
    for (const auto &d : m_list)
        if (d.toMap()[u"id"_s].toString() == id)
            return d.toMap();
    return {};
}

void Drives::build()
{
    QVariantList v;
    QSet<QString> arePresent;
    for (const QString &id : m_tree.paths(Volume)) {
        const auto block = [&](const QString &j) { return m_tree.value(id, Block, j); };
        const QString disk = m_tree.link(id, Block, u"Drive"_s);
        // HintSystem covers everything internal
        if (block(u"HintIgnore"_s).toBool() || block(u"HintSystem"_s).toBool() || disk.isEmpty() || disk == u"/"_s || block(u"Size"_s).toULongLong() == 0)
            continue;
        QString label = block(u"IdLabel"_s).toString().trimmed();
        if (label.isEmpty())
            label = tr("Drive %1").arg(QLocale().formattedDataSize(block(u"Size"_s).toLongLong(), 0, QLocale::DataSizeSIFormat));
        arePresent << id;
        v << QVariantMap{{u"id"_s, id}, {u"disk"_s, disk}, {u"label"_s, label}, {u"path"_s, is_attached(id)}, {u"working"_s, m_working.contains(disk)},
                         {u"uuid"_s, block(u"IdUUID"_s)}, {u"typ"_s, block(u"IdType"_s)}, {u"extent"_s, block(u"Size"_s)}};
    }
    QSet<QString> arrived;
    if (m_tree.is_running()) {
        const auto newer = arePresent - std::exchange(m_known, arePresent);
        if (!std::exchange(m_first, false) && m_shouldReport)
            arrived = newer;
    }
    if (v != m_list) {
        m_list = v;
        Q_EMIT changed();
    }
    for (const auto &d : std::as_const(v)) {
        const auto m = d.toMap();
        const QString id = m[u"id"_s].toString();
        if (!arrived.contains(id))
            continue;
        if (m_arrival == u"open"_s)
            open_up(id);
        else if (m_arrival != u"nothing"_s)
            notify(m[u"disk"_s].toString(), m[u"label"_s].toString(), tr("The drive is connected."), false, id);
    }
}

void Drives::open_up(const QString &id)
{
    const auto d = find(id);
    if (d.isEmpty() || d[u"working"_s].toBool())
        return;
    attach(id, [this, d](const QByteArray &path) {
        if (!path.isEmpty())
            return Q_EMIT ready(path);
        notify(d[u"disk"_s].toString(), tr("%1 can't be opened").arg(d[u"label"_s].toString()), tr("The drive may be damaged or in a format this computer can't read. Unplug it, plug it in again and try once more."), true);
    });
}

void Drives::attach(const QString &id, const std::function<void(const QByteArray &)> &done)
{
    const auto d = find(id);
    if (const auto path = is_attached(id); !path.isEmpty() || d.isEmpty() || d[u"working"_s].toBool())
        return done(d.isEmpty() ? QByteArray() : path);
    const QString disk = d[u"disk"_s].toString();
    m_working << disk;
    build();
    Bus::call(this, {Service, id, Volume}, u"Mount"_s, {QVariantMap()}, [this, disk, done](const QDBusMessage &o) {
        m_working.remove(disk);
        build();
        if (Bus::failed(o))
            qInfo("Cannot mount disk: %s %s", qUtf8Printable(o.errorName()), qUtf8Printable(o.errorMessage()));
        done(Bus::failed(o) ? QByteArray() : o.arguments().value(0).toString().toUtf8());
    });
}

void Drives::eject(const QString &id)
{
    const auto d = find(id);
    const QString disk = d[u"disk"_s].toString();
    if (d.isEmpty() || m_working.contains(disk))
        return;
    QStringList volumes, paths;
    for (const auto &s : std::as_const(m_list))
        if (const auto m = s.toMap(); m[u"disk"_s] == disk && !m[u"path"_s].toByteArray().isEmpty()) {
            volumes << m[u"id"_s].toString();
            paths << QString::fromUtf8(m[u"path"_s].toByteArray());
            Q_EMIT ejecting(m[u"path"_s].toByteArray());
        }
    m_working << disk;
    build();
    QTimer::singleShot(1500, this, [this, disk, label = d[u"label"_s].toString()] {
        if (m_working.contains(disk))
            notify(disk, tr("Don't unplug %1 yet").arg(label), tr("The last files are still being saved to it."), false);
    });
    m_incomplete = false;
    release(paths, 120, [=, this, label = d[u"label"_s].toString()] { disconnect(volumes, disk, label); });
}

void Drives::release(const QStringList &paths, int attempts, const std::function<void()> &done)
{
    if (paths.isEmpty())
        return done();
    Bus::call(this, {QStringLiteral(PROJECT_ID ".Shell"), u"/Backups"_s, QStringLiteral(PROJECT_ID ".Backups")}, u"release"_s, {paths.constFirst()}, [=, this](const QDBusMessage &o) {
        const QString status = Bus::failed(o) ? QString() : o.arguments().value(0).toString();
        if (status == "is_running"_L1 && attempts > 0)
            return QTimer::singleShot(500, this, [=, this] { release(paths, attempts - 1, done); });
        m_incomplete |= status == "incomplete"_L1;
        release(paths.mid(1), attempts, done);
    }, QDBusConnection::sessionBus());
}

void Drives::disconnect(const QStringList &volumes, const QString &disk, const QString &label)
{
    if (!volumes.isEmpty())
        return Bus::call(this, {Service, volumes.constFirst(), Volume}, u"Unmount"_s, {QVariantMap()}, [=, this](const QDBusMessage &o) {
            if (!Bus::failed(o) || o.errorName().endsWith(u".NotMounted"_s))
                return disconnect(volumes.mid(1), disk, label);
            qInfo("Cannot unmount disk: %s %s", qUtf8Printable(o.errorName()), qUtf8Printable(o.errorMessage()));
            complete(disk, tr("%1 is still in use").arg(label), o.errorName().endsWith(u".DeviceBusy"_s) ? tr("Close the files you have open from it and try again.") : tr("Don't unplug it yet. Wait a moment and try again."), true);
        });
    // Unmounted is already safe to unplug; power off is extra, card readers cannot do it
    const auto done = [=, this](const QDBusMessage &) { complete(disk, tr("You can unplug %1").arg(label), m_incomplete ? tr("The backup isn't finished, it will continue next time.") : tr("Everything is saved."), false); };
    const auto supported = [&](const QString &j) { return m_tree.value(disk, Devices, j).toBool(); };
    const bool card = m_tree.value(disk, Devices, u"Media"_s).toString().startsWith(u"flash"_s);
    if (supported(u"CanPowerOff"_s) && !card && !supported(u"Optical"_s))
        Bus::call(this, {Service, disk, Devices}, u"PowerOff"_s, {QVariantMap()}, done);
    else if (supported(u"Ejectable"_s))
        Bus::call(this, {Service, disk, Devices}, u"Eject"_s, {QVariantMap()}, done);
    else
        done({});
}

void Drives::complete(const QString &disk, const QString &text, const QString &body, bool persistent)
{
    m_working.remove(disk);
    build();
    notify(disk, text, body, persistent);
}

void Drives::notify(const QString &key, const QString &text, const QString &body, bool persistent, const QString &openButton)
{
    const QStringList buttonList = openButton.isEmpty() ? QStringList() : QStringList{u"default"_s, tr("Open"), u"openButton"_s, tr("Open")};
    // Belongs to Files, so the user can mute it like other apps
    const QVariantMap specifics{{u"desktop-entry"_s, QStringLiteral(PROJECT_ID ".files")}, {u"transient"_s, !persistent}};
    Bus::call(this, Notification, u"Notify"_s, {tr("Files"), m_notification.value(key), u"drive-removable-media"_s, text, body, buttonList, specifics, -1}, [this, key, openButton](const QDBusMessage &o) {
        if (Bus::failed(o))
            return;
        const uint number = o.arguments().value(0).toUInt();
        m_notification[key] = number;
        if (openButton.isEmpty())
            m_forOpening.remove(number);
        else
            m_forOpening[number] = openButton;
    }, QDBusConnection::sessionBus());
}

void Drives::closed(uint notification, uint)
{
    // m_forOpening stays: the button click arrives after closing
    m_notification.removeIf([notification](const auto &o) { return o.value() == notification; });
}

void Drives::action(uint notification, const QString &)
{
    if (const QString id = m_forOpening.take(notification); !id.isEmpty())
        open_up(id);
}
