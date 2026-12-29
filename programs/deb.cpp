// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "deb.h"
#include "launcher.h"
#include <KIO/ApplicationLauncherJob>
#include <KService>
#include <KShell>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace Deb {
namespace {
QString data() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }
QString menu() { return data() + u"/applications"_s; }
QString kde(const QString &id) { return folder() + u'/' + id; }
bool write(const QString &destination, const QByteArray &co)
{
    QSaveFile f(destination);
    return f.open(QIODevice::WriteOnly) && f.write(co) == co.size() && f.commit();
}
QByteArray contents(const QString &s)
{
    QFile f(s);
    return f.open(QIODevice::ReadOnly) ? f.read(8 << 20) : QByteArray();
}

// Copies hundreds of MB, call off the main thread; returns spot or empty
int inSandbox(const QStringList &files, const QString &ven, const QString &script, QByteArray *output, int longest, const std::atomic_bool *cancel = nullptr)
{
    QStringList a{u"--unshare-all"_s, u"--die-with-parent"_s, u"--new-session"_s, u"--clearenv"_s, u"--setenv"_s, u"LC_ALL"_s, u"C.UTF-8"_s, u"--setenv"_s, u"PATH"_s, u"/usr/bin"_s, u"--ro-bind"_s, u"/usr"_s, u"/usr"_s,
                  u"--symlink"_s, u"usr/lib"_s, u"/lib"_s, u"--symlink"_s, u"usr/lib64"_s, u"/lib64"_s, u"--symlink"_s, u"usr/bin"_s, u"/bin"_s, u"--proc"_s, u"/proc"_s, u"--dev"_s, u"/dev"_s, u"--tmpfs"_s, u"/tmp"_s};
    for (qsizetype i = 0; i < files.size(); ++i)
        a << u"--ro-bind"_s << files[i] << u"/bundle/%1.deb"_s.arg(i);
    if (!ven.isEmpty())
        a << u"--bind"_s << ven << u"/ven"_s;
    QProcess p;
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start(u"bwrap"_s, a << u"/bin/sh"_s << u"-c"_s << script, QIODevice::ReadOnly);
    QElapsedTimer time;
    time.start();
    while (!p.waitForFinished(100) && p.state() != QProcess::NotRunning) {
        if (output)
            *output += p.readAllStandardOutput();
        if (time.elapsed() > longest || (cancel && *cancel) || (output && output->size() > (40 << 20))) {
            p.kill();
            p.waitForFinished(2000);
            return -1;
        }
    }
    if (output)
        *output += p.readAllStandardOutput();
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
}

// A foreign package is opened sandboxed, offline, writing only to the output folder
QString onDisk(const QString &root, QString path)
{
    const QString entire = QFileInfo(root).canonicalFilePath();
    for (int i = 0; i < 8; ++i) {
        path = QDir::cleanPath(u'/' + path);
        const QFileInfo f(root + path);
        if (f.isSymLink()) {
            const QString destination = f.readSymLink();
            path = destination.startsWith(u'/') ? destination : path.section(u'/', 0, -2) + u'/' + destination;
            continue;
        }
        return f.isFile() && f.canonicalFilePath().startsWith(entire + u'/') ? root + path : QString();
    }
    return {};
}
QString resolveLink(const QString &root, const QString &path)
{
    const QString d = onDisk(root, path);
    return d.isEmpty() ? path : d.mid(root.size());
}

QJsonObject toJson(const Entry &x)
{
    return {{u"label"_s, x.label}, {u"icon"_s, x.icon}, {u"launcher"_s, x.launcher}, {u"program"_s, x.program}, {u"arguments"_s, QJsonArray::fromStringList(x.arguments)}};
}

// Package path to disk; links resolve inside the package only
bool sandboxDenied()
{
    return contents(u"/proc/sys/kernel/apparmor_restrict_unprivileged_userns"_s).trimmed() == "1" && !QFileInfo::exists(u"/etc/apparmor.d/leven-app"_s);
}

struct HeldLock {
    int fd = -1;
    explicit HeldLock(const QString &id)
    {
        fd = open(QFile::encodeName(kde(id) + u"/lockscreen"_s).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) {
            close(fd);
            fd = -1;
        }
    }
    ~HeldLock() { if (fd >= 0) close(fd); }
    Q_DISABLE_COPY_MOVE(HeldLock)
    bool installed() const { return fd >= 0; }
};
}

QString folder() { return data() + u"/" PROJECT_ID "/packages"_s; }

QString whyNot(const QStringList &files, const QStringList &dependencies)
{
    // Ubuntu forbids own sandboxes without an exception; Electron would exit at once
    static const QList<std::pair<QString, QRegularExpression>> kinds{
        {u"driver"_s, QRegularExpression(u"^/(usr/)?lib/(modules|firmware)/|^/usr/src/[^/]+/dkms\\.conf$|^/(usr/)?lib/udev/rules\\.d/.|^/etc/udev/rules\\.d/.|^/usr/lib/cups/|^/usr/share/ppd/|^/usr/lib/[^/]+/sane/"_s)},
        {u"greeter"_s, QRegularExpression(u"^/etc/pam\\.d/.|/security/pam_[^/]+\\.so$"_s)},
        {u"service"_s, QRegularExpression(u"^/(usr/)?lib/systemd/system/.|^/etc/systemd/system/.|^/etc/init\\.d/.|^/usr/share/dbus-1/system-services/.|^/usr/lib/NetworkManager/"_s)}};
    for (const auto &[proc, pattern] : kinds)
        if (std::any_of(files.cbegin(), files.cend(), [&v = pattern](const QString &s) { return v.match(s).hasMatch(); }))
            return proc;
    static const QRegularExpression driver(u"^(dkms|.*-dkms|linux-(headers|image|modules).*)$"_s), service(u"^(pcscd|cups|openvpn|wireguard|docker.*|containerd.*|libvirt-daemon.*|postgresql.*|mysql-server.*|mariadb-server.*|network-manager-.*|avahi-daemon|bluez|tlp)$"_s);
    for (const auto &z : dependencies)
        if (driver.match(z).hasMatch())
            return u"driver"_s;
    for (const auto &z : dependencies)
        if (service.match(z).hasMatch())
            return u"service"_s;
    return {};
}

Description read(const QString &file)
{
    Description p;
    p.error = u"unreadable"_s;
    const QString whole = QFileInfo(file).absoluteFilePath();
    QTemporaryDir d;
    QByteArray v;
    // Ordered from the most serious
    const QString script = uR"SH(f=/bundle/0.deb
dpkg-deb -f $f Package Version Architecture Installed-Size Depends Maintainer Homepage || exit 1
echo '=== '; mkfifo /tmp/r || exit 1
tar -tv </tmp/r | sed -E 's/^(.)[^ ]* +[^ ]+ +[0-9]+ [^ ]+ [^ ]+ \.?/\1 /; s/ (->|link to) .*//' & t=$!
dpkg-deb --fsys-tarfile $f | tee /tmp/r | (ulimit -f 40000; tar -x -C /ven --no-same-permissions --wildcards './usr/share/applications/*' './usr/local/share/applications/*' './opt/*.desktop' './usr/share/*/*.desktop' './usr/share/icons/*' './usr/share/pixmaps/*' './opt/*logo*.png' './opt/*icon*.png' './usr/share/*/*.png' './usr/bin/*' 2>/dev/null; cat >/dev/null)
wait $t || exit 1
exit 0)SH"_s;
    if (!d.isValid() || inSandbox({whole}, d.path(), script, &v, 60'000) != 0)
        return p;
    const QString everything = QString::fromUtf8(v);
    QHash<QString, QString> pole;
    QStringList files;
    bool listing = false;
    for (const auto &r : everything.split(u'\n')) {
        if (r.startsWith("=== "_L1))
            listing = true;
        else if (!listing)
            pole[r.section(u':', 0, 0)] = r.section(u':', 1).trimmed();
        else if (r.size() > 2 && r[0] != u'd')
            files << r.mid(2);
    }
    p.name = pole[u"Package"_s];
    p.version = pole[u"Version"_s].left(60);
    p.vendor = pole[u"Maintainer"_s].left(200) + u' ' + pole[u"Homepage"_s].left(200);
    p.takesSpace = pole[u"Installed-Size"_s].toLongLong() * 1024;
    if (!NAME.match(p.name).hasMatch() || files.isEmpty())
        return p;
    if (const QString cpu = pole[u"Architecture"_s]; cpu != "all"_L1 && cpu != (QSysInfo::currentCpuArchitecture() == "arm64"_L1 ? "arm64"_L1 : "amd64"_L1)) {
        p.error = u"differs"_s;
        return p;
    }
    p.error.clear();
    QStringList dependencies;
    for (const auto &z : pole[u"Depends"_s].split(u','))
        dependencies << z.section(u'|', 0, 0).section(u'(', 0, 0).section(u':', 0, 0).trimmed();
    p.proc = whyNot(files, dependencies);
    p.directly = std::any_of(files.cbegin(), files.cend(), [](const QString &s) { return s.endsWith("/chrome-sandbox"_L1) || s.endsWith("/chrome_100_percent.pak"_L1) || s.startsWith("/etc/apparmor.d/"_L1); });

    const QString k = d.path();
    // Only metadata, file list, launchers and images; the program is not unpacked
    const auto findIcon = [&](const QString &name) {
        QString best;
        int biggest = -1;
        const auto attempt = [&](const QString &path, int how_many) {
            if (how_many > biggest && !onDisk(k, path).isEmpty()) {
                best = onDisk(k, path);
                biggest = how_many;
            }
        };
        static const QRegularExpression size(u"/(\\d+)x\\d+/|_(\\d+)\\.png$"_s);
        for (const auto &s : files) {
            const QString j = s.section(u'/', -1), without = j.section(u'.', 0, -2);
            if (!j.endsWith(".png"_L1) && !j.endsWith(".svg"_L1))
                continue;
            const auto m = size.match(s);
            const int isLarge = j.endsWith(".svg"_L1) ? 200 : m.hasMatch() ? qMin(512, (m.captured(1) + m.captured(2)).toInt()) : 64;
            if (s == name || (!name.isEmpty() && without == name.section(u'/', -1).section(QRegularExpression(u"\\.(png|svg|xpm)$"_s), 0, 0)))
                attempt(s, isLarge + 10'000);
            else if (s.contains("logo"_L1, Qt::CaseInsensitive) || without.compare("icon"_L1, Qt::CaseInsensitive) == 0)
                attempt(s, isLarge);
        }
        return best.isEmpty() ? QByteArray() : contents(best);
    };
    for (const auto &s : std::as_const(files)) {
        if (!s.endsWith(".desktop"_L1) || !s.contains("/applications/"_L1))
            continue;
        const auto u = Launcher::parse(QString::fromUtf8(contents(onDisk(k, s))));
        QStringList words = KShell::splitArgs(u.command);
        while (!words.isEmpty() && (words[0] == "env"_L1 || words[0].section(u'/', -1) == "env"_L1 || words[0].contains(u'=')))
            words.removeFirst();
        if (u.label.isEmpty() || u.concealed || words.isEmpty() || p.entries.size() >= 8)
            continue;
        QString program = words.takeFirst();
        if (!program.startsWith(u'/') || !files.contains(program)) {
            const QString j = program.section(u'/', -1);
            QStringList candidates{u"/usr/bin/"_s + j, u"/usr/games/"_s + j};
            for (const auto &x : std::as_const(files))
                if (x.section(u'/', -1).compare(j, Qt::CaseInsensitive) == 0 && x.count(u'/') <= 5)
                    candidates << x;
            const auto i = std::find_if(candidates.cbegin(), candidates.cend(), [&](const QString &x) { return files.contains(x); });
            if (i == candidates.cend())
                continue;
            program = *i;
        }
        program = resolveLink(k, program);
        words.removeIf([](const QString &x) { return x.startsWith(u'%') || x == "--no-sandbox"_L1; });
        Entry x{u.label, {}, s.section(u'/', -1).chopped(8), program, words, u.lines, u.code};
        // No path, or a link only the install script would create
        if (std::any_of(p.entries.cbegin(), p.entries.cend(), [&x](const Entry &y) { return y.label == x.label && y.program == x.program; }))
            continue;
        if (p.icon.isEmpty())
            p.icon = findIcon(u.icon);
        p.entries << x;
    }
    p.label = p.entries.isEmpty() ? p.name : p.entries[0].label;
    if (p.proc.isEmpty())
        p.proc = p.entries.isEmpty() ? u"withoutWindow"_s : p.directly && sandboxDenied() ? u"protection"_s : QString();
    return p;
}

static QString ownLists() { return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/" PROJECT_ID "/apt"_s; }
static bool hasLists(const QString &kde) { return !QDir(kde).entryList({u"*_Packages*"_s}, QDir::Files).isEmpty(); }
static QStringList lists()
{
    if (hasLists(u"/var/lib/apt/lists"_s))
        return {};
    const QString s = ownLists();
    const QStringList a{u"-o"_s, u"Dir::State::lists="_s + s, u"-o"_s, u"Dir::Cache="_s + s + u"/cache"_s};
    if (!hasLists(s) || QFileInfo(s).lastModified().daysTo(QDateTime::currentDateTime()) > 3) {
        QDir().mkpath(s + u"/partial"_s);
        QDir().mkpath(s + u"/cache/archives/partial"_s);
        QProcess p;
        p.start(u"apt-get"_s, QStringList(a) << u"update"_s << u"-qq"_s);
        p.waitForFinished(90'000);
    }
    return a;
}

Plan plan(const QString &file, const QString &name)
{
    // A fresh system has no package list; without password it downloads only for the user
    QTemporaryDir d;
    const QString link = d.filePath(u"bundle.deb"_s);
    QFile::link(QFileInfo(file).absoluteFilePath(), link);
    QProcess p;
    auto desktop = QProcessEnvironment::systemEnvironment();
    desktop.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
    p.setProcessEnvironment(desktop);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(u"apt-get"_s, lists() << u"-s"_s << u"install"_s << u"--no-install-recommends"_s << u"--allow-downgrades"_s << u"--reinstall"_s << link, QIODevice::ReadOnly);
    if (!p.waitForFinished(60'000)) {
        p.kill();
        p.waitForFinished(1000);
        Plan v;
        v.error = u"apt"_s;
        return v;
    }
    return fromListing(QString::fromUtf8(p.readAll()), name);
}

Program find(const QString &id)
{
    Program p;
    const bool system = id.startsWith("system:"_L1);
    const QString name = system ? id.mid(7) : id;
    if (!NAME.match(name).hasMatch())
        return p;
    const auto o = QJsonDocument::fromJson(contents(system ? registry() + u'/' + name + u".json"_s : kde(name) + u"/description.json"_s)).object();
    if (o.isEmpty())
        return p;
    p.id = id;
    p.system = system;
    p.label = o["label"_L1].toString();
    p.version = o["version"_L1].toString();
    p.directly = o["directly"_L1].toBool();
    p.extent = o["extent"_L1].toInteger();
    for (const auto &x : o["entries"_L1].toArray())
        p.entries << Entry{x["label"_L1].toString(), x["icon"_L1].toString(), x["launcher"_L1].toString(), x["program"_L1].toString(), x["arguments"_L1].toVariant().toStringList(), {}, {}};
    if (system)
        if (const auto s = KService::serviceByDesktopName(o["launcher"_L1].toString()); s)
            p.entries = {Entry{s->name(), s->icon(), s->entryPath(), {}, {}, {}, {}}};
    return p;
}

QList<Program> list()
{
    QList<Program> v;
    for (const auto &id : QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (const auto p = find(id); !p.id.isEmpty())
            v << p;
    for (const auto &s : QDir(registry()).entryList({u"*.json"_s}, QDir::Files))
        if (const auto p = find(u"system:"_s + s.chopped(5)); !p.id.isEmpty())
            v << p;
    return v;
}

bool is_running(const QString &id) { return !id.startsWith("system:"_L1) && QFileInfo::exists(kde(id)) && !HeldLock(id).installed(); }

QString install(const QString &file, const Description &p, const Plan &plan, const std::atomic_bool &cancel)
{
    const QString goal = kde(p.name), freshOne = folder() + u"/."_s + p.name + u".freshOne"_s, former = folder() + u"/."_s + p.name + u".former"_s;
    if (const QStorageInfo disk(data()); disk.isValid() && disk.bytesAvailable() < 1'000'000'000 + p.takesSpace)
        return u"spot"_s;
    if (is_running(p.name))
        return u"is_running"_s;
    QDir(freshOne).removeRecursively();
    QDir(former).removeRecursively();
    const auto discard = [&](const QString &proc) { QDir(freshOne).removeRecursively(); return cancel ? u"cancelled"_s : proc; };
    if (!QDir().mkpath(freshOne + u"/contents"_s) || !QDir().mkpath(freshOne + u"/base"_s))
        return discard(u"spot"_s);
    // apt recognizes the file by extension
    QStringList bases;
    if (!plan.newer.isEmpty()) {
        const QString destination = freshOne + u"/downloads"_s;
        QDir().mkpath(destination);
        QProcess s;
        s.setWorkingDirectory(destination);
        s.setStandardOutputFile(QProcess::nullDevice());
        s.setStandardErrorFile(QProcess::nullDevice());
        s.start(u"apt-get"_s, lists() << u"download"_s << plan.newer);
        while (!s.waitForFinished(200) && s.state() != QProcess::NotRunning)
            if (cancel) {
                s.kill();
                s.waitForFinished(1000);
            }
        for (const auto &x : QDir(destination).entryInfoList({u"*.deb"_s}, QDir::Files))
            bases << x.absoluteFilePath();
        if (bases.size() < plan.newer.size())
            return discard(u"network"_s);
        QByteArray v;
        if (inSandbox(bases, freshOne + u"/base"_s, u"for f in /bundle/*; do dpkg-deb -c $f | sed -E 's/^(.)[^ ]* +[^ ]+ +[0-9]+ [^ ]+ [^ ]+ \\.?/\\1 /; s/ -> .*//' && dpkg-deb -x $f /ven || exit 1; done"_s, &v, 300'000, &cancel) != 0)
            return discard(u"spot"_s);
        QStringList files;
        for (const auto &r : QString::fromUtf8(v).split(u'\n'))
            if (r.size() > 2 && r[0] != u'd')
                files << r.mid(2);
        // Only missing libraries from the verified archive; apt checks signatures
        if (const QString proc = whyNot(files, {}); proc == "service"_L1 || proc == "greeter"_L1)
            return discard(u"service"_s);
        QDir(destination).removeRecursively();
    }
    // A part that must run as a system service cannot run here
    if (inSandbox({QFileInfo(file).absoluteFilePath()}, freshOne + u"/contents"_s, u"dpkg-deb -x /bundle/0.deb /ven && find /ven -perm /6000 -type f -exec chmod ug-s {} + ; s=/ven/usr/share/glib-2.0/schemas; [ ! -d $s ] || { mkdir -p /ven/.schemes; glib-compile-schemas --targetdir=/ven/.schemes $s; }; find /ven -type d -exec chmod u+rwx {} +; exit 0"_s, nullptr, 600'000, &cancel) != 0)
        return discard(u"spot"_s);

    auto entries = p.entries;
    QJsonArray j;
    QString icon = u"application-vnd.debian.binary-package"_s;
    if (!p.icon.isEmpty()) {
        const QString suffix = p.icon.startsWith("\x89PNG") ? u"png"_s : u"svg"_s;
        icon = goal + u"/icon."_s + suffix;
        if (!write(freshOne + u"/icon."_s + suffix, p.icon))
            return discard(u"spot"_s);
    }
    QStringList texts;
    for (qsizetype i = 0; i < entries.size(); ++i) {
        auto &x = entries[i];
        if (onDisk(freshOne + u"/contents"_s, x.program).isEmpty())
            return discard(u"unreadable"_s);
        x.icon = icon;
        // Setuid bits mean nothing here and the program would treat them as an error
        const QString name = x.launcher;
        const auto s = KService::serviceByDesktopName(name);
        static const QRegularExpression decentName(u"^[A-Za-z0-9][A-Za-z0-9._-]{0,120}$"_s);
        x.launcher = menu() + u'/' + (decentName.match(name).hasMatch() && (!s || s->entryPath().startsWith(menu())) ? name : u"deb-"_s + p.name + u'-' + QString::number(i)) + u".desktop"_s;
        texts << u"[Desktop Entry]\nType=Application\n"_s + x.lines.join(u'\n') + u"\nIcon=%1\nExec=\"%2\" launch %3 %4%5\nTerminal=false\n"_s.arg(icon, QCoreApplication::applicationDirPath() + u"/leven-deb"_s, p.name).arg(i).arg(x.code.isEmpty() ? QString() : u' ' + x.code);
        j << toJson(x);
    }
    qint64 extent = 0;
    for (QDirIterator i(freshOne, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories); i.hasNext();) {
        i.next();
        extent += i.fileInfo().size();
    }
    if (cancel)
        return discard({});
    const auto earlierNames = find(p.name).entries;
    if (!write(freshOne + u"/description.json"_s, QJsonDocument(QJsonObject{{u"label"_s, p.label}, {u"version"_s, p.version}, {u"directly"_s, p.directly}, {u"extent"_s, extent}, {u"entries"_s, j}}).toJson())
        || (QDir(goal).exists() && !QDir().rename(goal, former)))
        return discard(u"spot"_s);
    QDir().mkpath(menu());
    if (!QDir().rename(freshOne, goal)) {
        QDir().rename(former, goal);
        return discard(u"spot"_s);
    }
    for (const auto &x : earlierNames)
        QFile::remove(x.launcher);
    for (qsizetype i = 0; i < entries.size(); ++i)
        write(entries[i].launcher, texts[i].toUtf8());
    QDir(former).removeRecursively();
    QProcess::startDetached(u"kbuildsycoca6"_s, {});
    return {};
}

bool remove(const QString &id)
{
    const auto p = find(id);
    if (p.id.isEmpty() || p.system || is_running(id))
        return false;
    for (const auto &x : p.entries)
        if (QFile f(x.launcher); x.launcher.startsWith(menu() + u'/') && f.open(QIODevice::ReadOnly) && f.readAll().contains("/leven-deb\" launch "))
            f.remove();
    const bool ok = QDir(kde(id)).removeRecursively();
    QProcess::startDetached(u"kbuildsycoca6"_s, {});
    return ok;
}

bool open_up(const QString &id)
{
    const auto p = find(id);
    if (p.entries.isEmpty() || !QFile::exists(p.entries[0].launcher))
        return false;
    (new KIO::ApplicationLauncherJob(KService::Ptr(new KService(p.entries[0].launcher))))->start();
    return true;
}

namespace {
// The file name pairs the window with its icon; must not shadow an installed program
void overlay(QStringList &a, const QString &path, const QString &contents, const QString &base, const QStringList &attachedOne)
{
    const bool inContents = QFileInfo(contents + path).isDir(), inBase = QFileInfo(base + path).isDir();
    if ((!inContents && !inBase) || !QFileInfo(path).isDir() || QFileInfo(path).isSymLink())
        return;
    if (std::any_of(attachedOne.cbegin(), attachedOne.cend(), [&path](const QString &x) { return x.startsWith(path + u'/'); })) {
        QSet<QString> kids;
        for (const auto &k : {contents, base})
            for (const auto &d : QDir(k + path).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                kids << d;
        for (const auto &d : std::as_const(kids))
            overlay(a, path + u'/' + d, contents, base, attachedOne);
        return;
    }
    if (inBase)
        a << u"--overlay-src"_s << base + path;
    a << u"--overlay-src"_s << path;
    if (inContents)
        a << u"--overlay-src"_s << contents + path;
    a << u"--ro-overlay"_s << path;
}
}

bool launch(const QString &id, int number, const QStringList &files)
{
    const auto p = find(id);
    if (p.id.isEmpty() || p.system || number < 0 || number >= p.entries.size())
        return false;
    // Package folders overlay the system ones for this program only; system libraries win
    const HeldLock lockscreen(id);
    const QString contents = kde(id) + u"/contents"_s, base = kde(id) + u"/base"_s;
    const auto &x = p.entries[number];
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    auto env = QProcessEnvironment::systemEnvironment();
    if (QFileInfo::exists(contents + u"/.schemes"_s))
        env.insert(u"GSETTINGS_SCHEMA_DIR"_s, contents + u"/.schemes"_s);
    if (p.directly) {
        QStringList libraries;
        for (const auto &s : {u"/usr/lib/x86_64-linux-gnu"_s, u"/usr/lib"_s})
            if (QFileInfo(base + s).isDir())
                libraries << base + s;
        if (!libraries.isEmpty())
            env.insert(u"LD_LIBRARY_PATH"_s, (libraries << env.value(u"LD_LIBRARY_PATH"_s)).join(u':'));
        env.insert(u"XDG_DATA_DIRS"_s, env.value(u"XDG_DATA_DIRS"_s, u"/usr/local/share:/usr/share"_s) + u':' + contents + u"/usr/share"_s);
        process.setProgram(onDisk(contents, x.program));
        process.setArguments(x.arguments + files);
    } else {
        QStringList attachedOne, a{u"--dev-bind"_s, u"/"_s, u"/"_s};
        for (const auto &r : QString::fromUtf8(Deb::contents(u"/proc/self/mounts"_s)).split(u'\n'))
            attachedOne << r.section(u' ', 1, 1);
        for (const auto &c : {u"/usr"_s, u"/opt"_s, u"/etc"_s})
            overlay(a, c, contents, base, attachedOne);
        process.setProgram(u"bwrap"_s);
        process.setArguments(a << u"--die-with-parent"_s << u"--"_s << x.program << x.arguments << files);
    }
    process.setProcessEnvironment(env);
    QElapsedTimer time;
    time.start();
    process.start();
    if (!process.waitForStarted(10'000))
        return false;
    process.waitForFinished(-1);
    return (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) || time.elapsed() > 8000;
}

QStringList vanishesWithRemoval(const QString &id)
{
    // "system:name" from a downloaded file, "apt:name" preinstalled or from the terminal
    const bool ours = id.startsWith("system:"_L1);
    const QString name = id.mid(ours ? 7 : 4);
    if ((!ours && !id.startsWith("apt:"_L1)) || !NAME.match(name).hasMatch())
        return {};
    QProcess p;
    auto desktop = QProcessEnvironment::systemEnvironment();
    desktop.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
    p.setProcessEnvironment(desktop);
    p.start(u"apt-get"_s, {u"-s"_s, ours ? u"purge"_s : u"remove"_s, name}, QIODevice::ReadOnly);
    p.waitForFinished(30'000);
    auto v = fromListing(QString::fromUtf8(p.readAllStandardOutput()), {}).willVanish;
    v.removeAll(name);
    return v;
}

QString administrator(const QStringList &co, const QString &file, const std::function<void(double)> &ratio)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    if (!file.isEmpty())
        p.setStandardInputFile(file);
    p.start(u"pkexec"_s, QStringList{QStringLiteral(DEB_ADMIN)} + co);
    if (!p.waitForStarted())
        return u"error"_s;
    while (!p.waitForFinished(150) && p.state() != QProcess::NotRunning)
        while (p.canReadLine())
            if (const auto r = p.readLine().trimmed(); r.startsWith("podil "))
                ratio(r.mid(6).toDouble());
    switch (p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1) {
    case 0: return {};
    case 3: return u"differs"_s;
    case 5: return u"protected"_s;
    case 4: return u"network"_s;
    case 126: case 127: return u"secret"_s;
    default: return u"error"_s;
    }
}
}
