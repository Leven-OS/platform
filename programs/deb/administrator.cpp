// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "debplan.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <csignal>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {
enum { Done = 0, Unavailable = 1, BadRequest = 2, Differs = 3, Sit = 4, Protected = 5 };

struct Beh { int code; QString listing; };
// System-wide .deb install and removal via pkexec; reads stdin, verifies hash and name
Beh launch(const QString &co, const QStringList &a, bool progress = false)
{
    QProcess p;
    p.setStandardInputFile(QProcess::nullDevice());
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(co, a);
    QString everything;
    const auto cti = [&] {
        while (p.canReadLine()) {
            const QString r = QString::fromUtf8(p.readLine());
            const bool dl = r.startsWith("dlstatus:"_L1), pm = r.startsWith("pmstatus:"_L1);
            if (progress && (dl || pm)) {
                printf("podil %.3f\n", (pm ? 0.5 : 0.0) + r.section(u':', 2, 2).toDouble() / 200);
                fflush(stdout);
            } else {
                everything += r;
            }
        }
    };
    while (!p.waitForFinished(200) && p.state() != QProcess::NotRunning)
        cti();
    cti();
    return {p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1, everything + QString::fromUtf8(p.readAll())};
}
const QStringList APT{u"-y"_s, u"-o"_s, u"DPkg::Lock::Timeout=180"_s, u"-o"_s, u"Dpkg::Options::=--force-confdef"_s, u"-o"_s, u"Dpkg::Options::=--force-confold"_s, u"-o"_s, u"APT::Status-Fd=1"_s};

int end(const Beh &b)
{
    fputs(b.listing.right(4000).toUtf8().constData(), stderr);
    return b.listing.contains("Failed to fetch"_L1) || b.listing.contains("Unable to fetch"_L1) ? Sit : Unavailable;
}
bool write(const QString &destination, const QByteArray &co)
{
    QSaveFile f(destination);
    if (!QDir().mkpath(QFileInfo(destination).path()) || !f.open(QIODevice::WriteOnly) || f.write(co) != co.size())
        return false;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
    return f.commit();
}
QString jot(const QString &name) { return Deb::registry() + u'/' + name + u".json"_s; }
QString rule(const QString &name) { return u"/etc/apt/preferences.d/leven-"_s + QString(name).replace(u'.', u'_') + u".pref"_s; }
QSet<QString> sources()
{
    const auto v = QDir(u"/etc/apt/sources.list.d"_s).entryList(QDir::Files | QDir::System);
    return {v.cbegin(), v.cend()};
}
// apt progress sent as "podil 0.42": download is the first half, install the second
bool smi(const QStringList &willVanish, const QStringList &approved)
{
    return std::all_of(willVanish.cbegin(), willVanish.cend(), [&](const QString &x) { return approved.contains(x); });
}

int install(const QString &fingerprint, const QString &name, const QString &label, bool replace, const QStringList &approved)
{
    QDir().mkpath(u"/var/cache"_s);
    // apt may remove only what the user saw
    QTemporaryDir d(u"/var/cache/leven-bundle-XXXXXX"_s);
    if (!d.isValid() || chmod(QFile::encodeName(d.path()).constData(), 0755) != 0)
        return Unavailable;
    const QString file = d.filePath(u"bundle.deb"_s);
    QFile input, f(file);
    if (!input.open(stdin, QIODevice::ReadOnly) || !f.open(QIODevice::WriteOnly))
        return Unavailable;
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (qint64 n = 0;;) {
        const QByteArray b = input.read(1 << 20);
        if (b.isEmpty())
            break;
        if ((n += b.size()) > (qint64(8) << 30) || f.write(b) != b.size())
            return Unavailable;
        h.addData(b);
    }
    f.close();
    chmod(QFile::encodeName(file).constData(), 0644);
    if (QString::fromLatin1(h.result().toHex()) != fingerprint || launch(u"dpkg-deb"_s, {u"--field"_s, file, u"Package"_s}).listing.trimmed() != name)
        return BadRequest;
    // Admin-only but readable: apt reads the file as another user
    if (!launch(u"dpkg"_s, {u"--audit"_s}).listing.trimmed().isEmpty())
        launch(u"dpkg"_s, {u"--configure"_s, u"-a"_s, u"--force-confdef"_s, u"--force-confold"_s});
    if (QDir(u"/var/lib/apt/lists"_s).entryList({u"*_Packages*"_s}, QDir::Files).isEmpty())
        launch(u"apt-get"_s, {u"update"_s, u"-qq"_s});
    const QStringList co{u"install"_s, u"--no-install-recommends"_s, u"--allow-downgrades"_s, u"--reinstall"_s, file};
    const auto plan = Deb::fromListing(launch(u"apt-get"_s, QStringList{u"-s"_s} + co).listing, name);
    if (!plan.error.isEmpty())
        return Unavailable;
    if (!smi(plan.willVanish, approved) || (plan.replacesSystem && !replace))
        return Differs;
    const auto pred = sources();
    const auto b = launch(u"apt-get"_s, APT + (plan.willVanish.isEmpty() ? QStringList{u"--no-remove"_s} : QStringList()) + co, true);
    if (b.code != 0) {
        launch(u"dpkg"_s, {u"--configure"_s, u"-a"_s, u"--force-confdef"_s, u"--force-confold"_s});
        return end(b);
    }
    // An earlier interrupted install would block this one
    QStringList newer, servers;
    for (const auto &z : sources() - pred) {
        newer << z;
        QFile s(u"/etc/apt/sources.list.d/"_s + z);
        static const QRegularExpression address(u"https?://([A-Za-z0-9.-]+)"_s);
        if (s.open(QIODevice::ReadOnly))
            for (auto i = address.globalMatch(QString::fromUtf8(s.read(1 << 20))); i.hasNext();)
                if (const QString who = i.next().captured(1); !servers.contains(who) && !who.endsWith("ubuntu.com"_L1))
                    servers << who;
    }
    if (!servers.isEmpty()) {
        QString t;
        for (const auto &s : std::as_const(servers))
            t += u"Package: *\nPin: origin %1\nPin-Priority: -1\n\nPackage: %2\nPin: origin %1\nPin-Priority: 500\n\n"_s.arg(s, name);
        write(rule(name), t.toUtf8());
    }
    const QString files = launch(u"dpkg-query"_s, {u"-L"_s, name}).listing;
    static const QRegularExpression launcher(u"^/usr/share/applications/([^/\\n]+)\\.desktop$"_s, QRegularExpression::MultilineOption);
    const auto info = launch(u"dpkg-query"_s, {u"-W"_s, u"-f"_s, u"${Version}\\n${Installed-Size}"_s, name}).listing.split(u'\n');
    // An update source added by the package may update only that package
    auto linesAdded = QJsonDocument::fromJson([&] { QFile s(jot(name)); return s.open(QIODevice::ReadOnly) ? s.readAll() : QByteArray(); }()).object()["linesAdded"_L1].toVariant().toStringList() + plan.newer;
    linesAdded.removeDuplicates();
    const QJsonObject o{{u"label"_s, label}, {u"version"_s, info.value(0)}, {u"extent"_s, info.value(1).toLongLong() * 1024}, {u"launcher"_s, launcher.match(files).captured(1)},
                        {u"linesAdded"_s, QJsonArray::fromStringList(linesAdded)}, {u"sources"_s, QJsonArray::fromStringList(newer)}};
    return write(jot(name), QJsonDocument(o).toJson()) ? Done : Unavailable;
}

// A package that was not installed by us: preinstalled or from the terminal
int removeInstalled(const QString &name, const QStringList &approved)
{
    const auto plan = Deb::fromListing(launch(u"apt-get"_s, {u"-s"_s, u"remove"_s, name}).listing, {});
    if (Deb::isSystemPart(name) || std::any_of(plan.willVanish.cbegin(), plan.willVanish.cend(), Deb::isSystemPart))
        return Protected;
    if (plan.willVanish.isEmpty() || !smi(plan.willVanish, QStringList(approved) << name))
        return Differs;
    const auto b = launch(u"apt-get"_s, APT + QStringList{u"remove"_s, name}, true);
    return b.code == 0 ? Done : end(b);
}

int remove(const QString &name, const QStringList &approved)
{
    QFile z(jot(name));
    if (!z.open(QIODevice::ReadOnly))
        return removeInstalled(name, approved);
    const auto o = QJsonDocument::fromJson(z.readAll()).object();
    const auto plan = Deb::fromListing(launch(u"apt-get"_s, {u"-s"_s, u"purge"_s, name}).listing, {});
    if (!smi(plan.willVanish, QStringList(approved) << name))
        return Differs;
    if (!plan.willVanish.isEmpty())
        if (const auto b = launch(u"apt-get"_s, APT + QStringList{u"purge"_s, name}, true); b.code != 0)
            return end(b);
    // What came with it may leave with it
    if (launch(u"dpkg-query"_s, {u"-W"_s, u"-f"_s, u"${db:Status-Status}"_s, name}).listing.trimmed() == "installed"_L1)
        return Unavailable;
    const auto leftover = Deb::fromListing(launch(u"apt-get"_s, {u"-s"_s, u"autoremove"_s}).listing, {}).willVanish;
    QStringList gone;
    for (const auto &x : o["linesAdded"_L1].toVariant().toStringList())
        if (leftover.contains(x))
            gone << x;
    if (!gone.isEmpty() && smi(Deb::fromListing(launch(u"apt-get"_s, QStringList{u"-s"_s, u"purge"_s} + gone).listing, {}).willVanish, gone))
        launch(u"apt-get"_s, APT + QStringList{u"purge"_s} + gone);
    for (const auto &x : o["sources"_L1].toVariant().toStringList())
        if (!x.contains(u'/'))
            QFile::remove(u"/etc/apt/sources.list.d/"_s + x);
    QFile::remove(rule(name));
    return QFile::remove(jot(name)) ? Done : Unavailable;
}
}

int main(int argc, char **argv)
{
    for (const int s : {SIGHUP, SIGPIPE, SIGINT, SIGTERM})
        signal(s, SIG_IGN);
    QCoreApplication app(argc, argv);
    if (geteuid() != 0)
        return BadRequest;
    umask(022);
    qputenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin");
    qputenv("LC_ALL", "C.UTF-8");
    qputenv("DEBIAN_FRONTEND", "noninteractive");
    const QStringList a = app.arguments().mid(1);
    const auto names = [](const QStringList &v) { return std::all_of(v.cbegin(), v.cend(), [](const QString &x) { return Deb::NAME.match(x).hasMatch(); }); };
    static const QRegularExpression fingerprint(u"^[0-9a-f]{64}$"_s);
    if (a.value(0) == "install"_L1 && a.size() >= 5 && fingerprint.match(a[1]).hasMatch() && names({a[2]}) && a[3].size() <= 80 && (a[4] == "newer"_L1 || a[4] == "replace"_L1) && names(a.mid(5)))
        return install(a[1], a[2], a[3], a[4] == "replace"_L1, a.mid(5));
    if (a.value(0) == "remove"_L1 && a.size() >= 2 && names(a.mid(1)))
        return remove(a[1], a.mid(2));
    return BadRequest;
}
