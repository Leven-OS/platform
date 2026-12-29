// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Opens the firewall for our service's ports, via passwordless pkexec, takes no input
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QSaveFile>
#include <QSet>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

static QString link(const QString &path)
{
    char b[4096];
    const auto n = readlink(QFile::encodeName(path).constData(), b, sizeof b);
    return n > 0 ? QFile::decodeName(QByteArray(b, n)) : QString();
}

static QSet<QString> ports(uint uid, const QString &program)
{
    QSet<QByteArray> numbersShown;
    const auto processes = QDir(u"/proc"_s).entryList(QDir::Dirs);
    for (const auto &p : processes) {
        const QString d = u"/proc/"_s + p;
        struct stat s;
        if (!p[0].isDigit() || stat(QFile::encodeName(d).constData(), &s) != 0 || s.st_uid != uid || link(d + u"/exe"_s) != program)
            continue;
        const auto fd = QDir(d + u"/fd"_s).entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
        for (const auto &f : fd)
            if (const auto o = link(d + u"/fd/"_s + f); o.startsWith("socket:["_L1))
                numbersShown << o.mid(8, o.size() - 9).toLatin1();
    }
    QSet<QString> v;
    for (const auto &table : {u"/proc/net/udp"_s, u"/proc/net/udp6"_s, u"/proc/net/tcp"_s, u"/proc/net/tcp6"_s}) {
        const bool tcp = table.contains("tcp"_L1);
        QFile f(table);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const auto lines = f.readAll().split('\n').mid(1);
        for (const auto &r : lines) {
            const auto s = r.simplified().split(' ');
            // Of TCP only listening sockets, not our own connections out
            if (s.size() < 10 || !numbersShown.contains(s[9]) || (tcp && s[3] != "0A"))
                continue;
            // 5353 is network discovery, allowed as a service below
            const int port = s[1].split(':').value(1).toInt(nullptr, 16);
            if (port >= 1024 && port != 5353)
                v << QString::number(port) + (tcp ? u"/tcp"_s : u""_s);
        }
    }
    return v;
}

// "53317" is UDP, "53317/tcp" is TCP
static QVariantList rule(const QString &zone, const QString &port)
{
    return {zone, port.section(u'/', 0, 0), port.endsWith("/tcp"_L1) ? u"tcp"_s : u"udp"_s};
}

static QDBusMessage protection(const QString &cast, const QString &method_name, const QVariantList &co)
{
    auto z = QDBusMessage::createMethodCall(u"org.fedoraproject.FirewallD1"_s, u"/org/fedoraproject/FirewallD1"_s, u"org.fedoraproject.FirewallD1"_s + cast, method_name);
    z.setArguments(co);
    z.setAutoStartService(false);
    return QDBusConnection::systemBus().call(z, QDBus::Block, 10000);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc > 1)
        return printf("%s\n", QStringList(ports(getuid(), QString::fromLocal8Bit(argv[1])).values()).join(u' ').toLatin1().constData()), 0;
    bool isPossible = false;
    const uint uid = qEnvironmentVariable("PKEXEC_UID").toUInt(&isPossible);
    if (geteuid() != 0 || !isPossible || uid == 0)
        return 2;
    const QString folder = u"/run/" PROJECT_ID ""_s, write = folder + u"/phone-"_s + QString::number(uid);
    QDir().mkpath(folder);
    QSet<QString> prior;
    if (QFile f(write); f.open(QIODevice::ReadOnly))
        for (const auto &r : QString::fromLatin1(f.readAll()).split(u'\n', Qt::SkipEmptyParts))
            prior << r;
    const auto defaults = protection({}, u"getDefaultZone"_s, {});
    if (defaults.type() == QDBusMessage::ErrorMessage)
        return 0;
    // Home and public zones, so switching networks does not break the link; also the default
    const QSet<QString> zones{u"home"_s, u"public"_s, defaults.arguments().value(0).toString()};
    QSet<QString> newer;
    const auto openButton = ports(uid, QStringLiteral(SERVICE));
    for (const auto &z : zones)
        for (const auto &p : openButton)
            newer << z + u' ' + p;
    int v = 0;
    const QString searching = u"mdns"_s;
    for (const auto &r : prior - newer)
        if (const QString z = r.section(u' ', 0, 0), co = r.section(u' ', 1); co != searching)
            protection(u".zone"_s, u"removePort"_s, rule(z, co));
        else if (openButton.isEmpty())
            protection(u".zone"_s, u"removeService"_s, {z, searching});
    QSet<QString> added;
    for (const auto &z : zones) {
        const QString r = z + u' ' + searching;
        if (openButton.isEmpty())
            break;
        // Something we allowed that is now gone was turned off by the user, do not re-enable it
        if (prior.contains(r) || protection(u".zone"_s, u"addService"_s, {z, searching, 0}).type() != QDBusMessage::ErrorMessage)
            added << r;
    }
    for (const auto &r : newer) {
        const auto o = protection(u".zone"_s, u"addPort"_s, rule(r.section(u' ', 0, 0), r.section(u' ', 1)) << 0);
        if (o.type() == QDBusMessage::ErrorMessage && !o.errorMessage().startsWith("ALREADY_ENABLED"_L1))
            fprintf(stderr, "%s: %s\n", qPrintable(r), qPrintable(o.errorMessage())), v = 1;
    }
    newer += added;
    QSaveFile f(write);
    if (!f.open(QIODevice::WriteOnly) || f.write(QStringList(newer.values()).join(u'\n').toLatin1()) < 0 || !f.commit())
        v = 1;
    return v;
}
