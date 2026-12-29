// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "installed.h"
#include "appimage.h"
#include "deb.h"
#include "debplan.h"
#include <KIO/ApplicationLauncherJob>
#include <KService>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace Installed {
static QString run(const QStringList &arguments)
{
    QProcess p;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
    p.setProcessEnvironment(environment);
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start(u"dpkg-query"_s, arguments, QIODevice::ReadOnly);
    if (!p.waitForFinished(20'000)) {
        p.kill();
        p.waitForFinished(1000);
    }
    return QString::fromUtf8(p.readAllStandardOutput());
}

// Program of a menu entry without "env" and its variables
static QString program(const QString &exec)
{
    for (const QString &x : QProcess::splitCommand(exec))
        if (x != "env"_L1 && !(x.contains(u'=') && !x.startsWith(u'/')))
            return x;
    return {};
}

static bool isWine(const QString &exec)
{
    static const QRegularExpression wine(u"(^|[ /\"'])wine(64)?([ \"']|$)|\\.(exe|lnk)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    return wine.match(exec).hasMatch();
}

QList<App> collect()
{
    // Downloaded files are listed on their own
    QSet<QString> covered;
    for (const auto &a : AppImage::list())
        covered << a.id;
    for (const auto &p : Deb::list())
        for (const auto &x : p.entries)
            covered << QFileInfo(x.launcher).completeBaseName();
    const QString own = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications/"_s;
    QList<App> v;
    QSet<QString> seen;
    for (const auto &s : KService::allServices()) {
        const QString id = s->desktopEntryName(), file = s->entryPath();
        if (!s->isApplication() || s->noDisplay() || !s->showInCurrentDesktop() || !s->property<QString>(u"X-Flatpak"_s).isEmpty()
            || id.startsWith("windows-"_L1) || covered.contains(id) || seen.contains(id))
            continue;
        // A copy of a system entry in the home folder keeps the system one's package
        const QString system = QStandardPaths::locate(QStandardPaths::GenericDataLocation, u"applications/"_s + QFileInfo(file).fileName());
        QString path = QFileInfo(file).isAbsolute() ? file : system;
        if (path.startsWith(own))
            for (const auto &folder : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
                if (const QString other = folder + u"/applications/"_s + QFileInfo(path).fileName(); !other.startsWith(own) && QFile::exists(other)) {
                    path = other;
                    break;
                }
        seen << id;
        App a{id, s->name(), s->icon(), path, {}, {}, {}, {}, 0, false};
        const QString run = program(s->exec());
        if (run.endsWith(".appimage"_L1, Qt::CaseInsensitive)) {
            a.kind = u"appimage"_s;
            a.program = QFileInfo(run).canonicalFilePath();
        } else if (isWine(s->exec()))
            a.kind = u"wine"_s;
        v << a;
    }
    // Files kept in the usual folders, without a menu entry
    QSet<QString> listed;
    for (const auto &a : std::as_const(v))
        listed << a.program;
    for (const QString &folder : {u"/Applications"_s, u"/AppImages"_s})
        for (const auto &f : QDir(QDir::homePath() + folder).entryInfoList({u"*.appimage"_s}, QDir::Files))
            if (const QString file = f.canonicalFilePath(); !listed.contains(file))
                v << App{file, f.completeBaseName(), u"application-vnd.appimage"_s, file, {}, {}, u"appimage"_s, file, f.size(), false};
    return v;
}

bool isRemovable(const App &a)
{
    return a.package.isEmpty() && !a.program.isEmpty() && a.program.startsWith(QDir(QDir::homePath()).canonicalPath() + u'/') && QFileInfo(QFileInfo(a.program).path()).isWritable();
}

bool remove(const QString &id)
{
    const auto apps = collect();
    const auto it = std::find_if(apps.cbegin(), apps.cend(), [&id](const App &a) { return a.id == id; });
    if (it == apps.cend() || !isRemovable(*it))
        return false;
    const QString gone = it->program;
    if (!QFile::moveToTrash(gone))
        return false;
    // Own entries of that file go too, the system's stay
    const QString own = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications/"_s;
    for (const auto &a : apps)
        if (a.program == gone && a.file.startsWith(own))
            QFile::moveToTrash(a.file);
    QProcess::execute(u"kbuildsycoca6"_s, {});
    return true;
}

void open(const QString &id)
{
    if (id.startsWith(u'/'))
        QProcess::startDetached(id, {});
    else if (const auto s = KService::serviceByDesktopName(id))
        (new KIO::ApplicationLauncherJob(s))->start();
}

void describe(QList<App> &apps)
{
    QStringList files;
    for (const auto &a : std::as_const(apps))
        files << a.file;
    if (files.isEmpty())
        return;
    // "package[:arch][, package]: /path"
    QHash<QString, QString> owners;
    for (const auto &line : run(QStringList{u"-S"_s} + files).split(u'\n')) {
        const int colon = line.indexOf(": "_L1);
        if (colon > 0 && !line.startsWith("diversion "_L1))
            owners.insert(line.mid(colon + 2), line.left(colon).section(u',', 0, 0).section(u':', 0, 0));
    }
    QStringList packages;
    for (auto &a : apps) {
        a.package = owners.value(a.file);
        if (!a.package.isEmpty() && !packages.contains(a.package))
            packages << a.package;
    }
    if (packages.isEmpty())
        return;
    struct Info { QString version; qint64 extent; bool system; };
    QHash<QString, Info> info;
    const QString format = u"${Package}\\t${Version}\\t${Installed-Size}\\t${Essential}\\t${Priority}\\n"_s;
    for (const auto &line : run(QStringList{u"-W"_s, u"-f"_s, format} + packages).split(u'\n')) {
        const QStringList x = line.split(u'\t');
        if (x.size() == 5)
            info.insert(x[0], {x[1], x[2].toLongLong() * 1024, x[3] == "yes"_L1 || x[4] == "required"_L1 || x[4] == "important"_L1});
    }
    for (auto &a : apps) {
        const auto i = info.constFind(a.package);
        if (a.package.isEmpty() || i == info.cend())
            continue;
        a.version = i->version;
        a.extent = i->extent;
        a.system = i->system || Deb::isSystemPart(a.package);
    }
}
}
