// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "windows.h"
#include <KConfig>
#include <KConfigGroup>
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
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace Windows {
namespace {
// %U, %F and the like if the app opens files
const QString SCRIPT = uR"SH(mkdir -p "$WINEPREFIX" && cd "$WINEPREFIX/.." || exit 97
export WINEDEBUG=-all WINEDLLOVERRIDES="winemenubuilder.exe=d"
how_many() { find -P "$WINEPREFIX/drive_c" -name '*.lnk' 2>/dev/null | wc -l; }
log_step() { echo "$(date +%T) $1" >&2; }
is_running() { ! timeout 1 wineserver -w 2>/dev/null; }
if [ "$1" = prepare ]; then
  # No display, or a Wine window with the file path would pop up
  unset DISPLAY; wineboot -i || exit 1; wine --version >.version; log_step preparation
  wine reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f
  wineserver -w; exit 0
fi
# After a Wine update the same window would show on first launch
if [ "$(wine --version)" != "$(cat .version 2>/dev/null)" ]; then DISPLAY= wineboot -u; wineserver -w; wine --version >.version; fi
# Program documents live in a folder the user can see
u="$WINEPREFIX/drive_c/users/$(id -un)"; mkdir -p "$u"
for x in Documents Downloads Music Pictures Videos; do
  eval "c=\$FOLDER_$x"; [ -L "$u/$x" ] || rmdir "$u/$x" 2>/dev/null
  [ -e "$u/$x" ] && [ ! -L "$u/$x" ] || ln -sfn "${c:-$PROGRAM_FOLDER}" "$u/$x"
done
if [ "$RESOLUTION" != "$(cat .resolution 2>/dev/null)" ]; then
  wine reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d "$RESOLUTION" /f && echo "$RESOLUTION" >.resolution
fi
if [ "$1" = install ]; then
  shift; log_step beginning; wine "$@"; k=$?; log_step "installer $k"; allSame=0; pred=$(how_many)
  # Some installers continue in another process, others launch the program right away
  while is_running; do
    sleep 1; ted=$(how_many); [ "$ted" = "$pred" ] && allSame=$((allSame+1)) || allSame=0; pred=$ted
    [ "$ted" -gt 0 ] && [ $allSame -ge 6 ] && break
  done
  wineserver -k; log_step end; exit $k
fi
rm -f .commands; mkfifo .commands
( exec 3<>.commands; while IFS= read -r c <&3; do wine start "$c" & done ) & h=$!
# Many programs exit with 1 even on normal close. If it ran for a while, the start did not fail.
rm -f .wasRunning; ( n=0; for _ in $(seq 40); do sleep 0.5; ps -eo args | grep -iF -- "\\$2" | grep -qv grep && n=$((n+1)); [ $n -ge 2 ] && : >.wasRunning && break; done ) & b=$!
wine start /wait "$1"; k=$?; kill $b; [ $k = 1 ] && [ -e .wasRunning ] && k=0
wineserver -w; kill $h; exit $k)SH"_s;

QString data() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }
QString menu() { return data() + u"/applications"_s; }
QString kde(const QString &id) { return folder() + u'/' + id; }
QString room(const QString &id) { return kde(id) + u"/room"_s; }
bool writeText(const QString &destination, const QByteArray &co)
{
    QSaveFile f(destination);
    return f.open(QIODevice::WriteOnly) && f.write(co) == co.size() && f.commit();
}
void refreshMenu() { QProcess::startDetached(u"kbuildsycoca6"_s, {}); }

bool isIn(const QString &flatpak) { return QFileInfo::exists(flatpak + u"/app/"_s + ENGINE + u"/x86_64/stable/active"_s); }

QJsonObject fromJson(const QByteArray &b) { return QJsonDocument::fromJson(b).object(); }

QJsonObject readSandboxed(const QString &file)
{
    const QString whole = QFileInfo(file).absoluteFilePath();
    QProcess p;
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start(u"bwrap"_s, {u"--unshare-all"_s, u"--die-with-parent"_s, u"--new-session"_s, u"--clearenv"_s, u"--ro-bind"_s, u"/usr"_s, u"/usr"_s, u"--symlink"_s, u"usr/lib"_s, u"/lib"_s, u"--symlink"_s, u"usr/lib64"_s, u"/lib64"_s,
                         u"--proc"_s, u"/proc"_s, u"--dev"_s, u"/dev"_s, u"--ro-bind"_s, QCoreApplication::applicationDirPath() + u"/leven-exe-details"_s, u"/reading"_s, u"--ro-bind"_s, whole, u"/file"_s, u"/reading"_s, u"/file"_s},
            QIODevice::ReadOnly);
    if (!p.waitForFinished(8000)) {
        p.kill();
        p.waitForFinished(1000);
        return {};
    }
    return fromJson(p.read(4 << 20));
}

// C:\Program Files\… to a disk path, case-insensitive; a link leaving the program is invalid
QString onDisk(const QString &prefix, QString path)
{
    if (!path.startsWith(u"c:\\"_s, Qt::CaseInsensitive))
        return {};
    QString ted = prefix + u"/drive_c"_s;
    for (const auto &cast : path.mid(3).split(u'\\', Qt::SkipEmptyParts)) {
        if (cast == ".."_L1)
            return {};
        QString further;
        for (const auto &j : QDir(ted).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            if (j == cast || (further.isEmpty() && j.compare(cast, Qt::CaseInsensitive) == 0))
                further = j;
        if (further.isEmpty())
            return {};
        ted += u'/' + further;
    }
    const QFileInfo f(ted);
    return f.isFile() && f.canonicalFilePath().startsWith(QFileInfo(prefix).canonicalFilePath() + u"/drive_c/"_s) ? ted : QString();
}

QStringList sandbox(const Program &p, const QString &room)
{
    QString how = u"--user"_s;
    if (!isIn(data() + u"/flatpak"_s))
        how = u"--system"_s;
    // --sandbox drops all of Wine's Flathub permissions; only what is listed is added back
    QStringList a{u"run"_s, how, u"--sandbox"_s, u"--die-with-parent"_s, u"--branch=stable"_s, u"--share=ipc"_s, u"--socket=x11"_s, u"--device=dri"_s, u"--allow=multiarch"_s, u"--unset-env=WAYLAND_DISPLAY"_s,
                  u"--filesystem="_s + room, u"--env=WINEPREFIX="_s + room + u"/prefix"_s, u"--env=HOME="_s + room, u"--env=XDG_DATA_HOME="_s + room + u"/.data"_s, u"--env=XDG_CACHE_HOME="_s + room + u"/.cache"_s,
                  u"--env=XDG_CONFIG_HOME="_s + room + u"/.config"_s};
    if (p.permissions.contains(u"internet"_s))
        a << u"--share=network"_s;
    if (p.permissions.contains(u"sound"_s))
        a << u"--socket=pulseaudio"_s;
    if (p.permissions.contains(u"devices"_s))
        a << u"--device=all"_s;
    if (!p.docs.isEmpty())
        a << u"--filesystem="_s + p.docs << u"--env=PROGRAM_FOLDER="_s + p.docs;
    for (const auto &[permission, spot, name] : {std::tuple{"docs", QStandardPaths::DocumentsLocation, "Documents"}, {"pictures", QStandardPaths::PicturesLocation, "Pictures"}, {"music", QStandardPaths::MusicLocation, "Music"},
             {"videos", QStandardPaths::MoviesLocation, "Videos"}, {"downloads", QStandardPaths::DownloadLocation, "Downloads"}}) {
        const QString s = QStandardPaths::writableLocation(spot);
        // Without that folder the XDG setting points home; the whole home is never granted
        if (p.permissions.contains(QLatin1String(permission)) && !s.isEmpty() && QDir(s) != QDir::home())
            a << u"--filesystem="_s + s << u"--env=FOLDER_%1=%2"_s.arg(QLatin1String(name), s);
    }
    // KWin leaves scaling to X11 apps, Wine needs the factor
    const double scaleFactor = KConfig(u"kwinrc"_s).group(u"Xwayland"_s).readEntry("Scale", 1.0);
    a << u"--env=RESOLUTION="_s + QString::number(qRound(96 * qBound(1.0, scaleFactor, 4.0)));
    return a << u"--command=sh"_s << ENGINE << u"-c"_s << SCRIPT << u"sh"_s;
}

// The lock is held while the program runs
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

// Returns the exit code, -1 = could not start, -2 = cancelled or timed out
int proved(const QStringList &a, int longest, const std::atomic_bool *cancel)
{
    QProcess p;
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(QProcess::nullDevice());
    if (qEnvironmentVariableIsSet("LEVEN_WINDOWS_RECORD"))
        p.setStandardErrorFile(qEnvironmentVariable("LEVEN_WINDOWS_RECORD"), QIODevice::Append);
    else
        p.setStandardErrorFile(QProcess::nullDevice());
    p.start(u"flatpak"_s, a);
    if (!p.waitForStarted())
        return -1;
    QElapsedTimer time;
    time.start();
    while (!p.waitForFinished(300) && p.state() != QProcess::NotRunning) {
        if ((cancel && *cancel) || (longest && time.elapsed() > longest)) {
            p.kill();
            p.waitForFinished(3000);
            return -2;
        }
    }
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
}

QJsonObject toJson(const Program &p)
{
    QJsonArray entries;
    for (const auto &x : p.entries)
        entries << QJsonObject{{u"label"_s, x.label}, {u"goal"_s, x.goal}, {u"proxy"_s, x.proxy}, {u"icon"_s, x.icon}, {u"launcher"_s, x.launcher}};
    return {{u"label"_s, p.label}, {u"version"_s, p.version}, {u"vendor"_s, p.vendor}, {u"docs"_s, p.docs}, {u"permissions"_s, QJsonArray::fromStringList(p.permissions)}, {u"entries"_s, entries}};
}
bool save(const Program &p) { return writeText(kde(p.id) + u"/description.json"_s, QJsonDocument(toJson(p)).toJson()); }

// A shortcut that does not run the program: uninstall, manuals, web links
bool isSecondary(const QString &label, const QString &goal)
{
    static const QRegularExpression v(u"uninst|unins\\d|odinstal|deinstal|readme|read me|help|n[aá]pov[eě]da|licen[cs]e|release notes|website|homepage|crash ?report|documentation"_s, QRegularExpression::CaseInsensitiveOption);
    return !goal.endsWith(u".exe"_s, Qt::CaseInsensitive) || v.match(label).hasMatch() || v.match(goal.section(u'\\', -1)).hasMatch();
}

QList<Entry> findEntries(const Program &p)
{
    const QString prefix = room(p.id) + u"/prefix"_s, c = prefix + u"/drive_c"_s;
    QList<Entry> v;
    QStringList targets;
    const auto windowsPath = [&c](const QString &s) { return u"C:\\"_s + s.mid(c.size() + 1).replace(u'/', u'\\'); };
    const auto add = [&](const QString &label, const QString &goal, const QString &proxy, const QString &key) {
        if (v.size() < 8 && !targets.contains(key, Qt::CaseInsensitive) && !onDisk(prefix, goal).isEmpty()) {
            targets << key;
            v << Entry{label.simplified().left(60), goal, proxy, {}, {}};
        }
    };
    QStringList proxies;
    for (const QString &pattern : {u"Start Menu"_s, u"Desktop"_s}) {
        QDirIterator i(c, {u"*.lnk"_s}, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (i.hasNext())
            if (const QString s = i.next(); s.contains(u'/' + pattern + u'/') && proxies.size() < 60)
                proxies << s;
    }
    proxies.removeDuplicates();
    for (const auto &s : std::as_const(proxies)) {
        const auto o = readSandboxed(s);
        const QString label = QFileInfo(s).completeBaseName(), goal = o["goal"_L1].toString();
        if (!isSecondary(label, goal))
            add(label, goal, windowsPath(s), goal + u' ' + o["arguments"_L1].toString());
    }
    if (v.isEmpty()) {
        QDirIterator i(c, {u"*.exe"_s}, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        QList<QPair<qint64, QString>> programs;
        while (i.hasNext()) {
            const QString s = i.next(), w = windowsPath(s);
            static const QRegularExpression isExternal(u"^C:\\\\(windows|ProgramData)\\\\|\\\\(Windows Media Player|Windows NT|Internet Explorer|Common Files|Temp)\\\\"_s, QRegularExpression::CaseInsensitiveOption);
            if (!isExternal.match(w).hasMatch() && !isSecondary(i.fileInfo().completeBaseName(), w))
                programs << qMakePair(i.fileInfo().size(), w);
        }
        std::sort(programs.begin(), programs.end(), std::greater<>());
        for (const auto &x : programs.mid(0, 12))
            if (const auto u = read(onDisk(prefix, x.second)); u.error.isEmpty() && u.window && v.isEmpty())
                add(u.label.isEmpty() ? x.second.section(u'\\', -1).chopped(4) : u.label, x.second, {}, x.second);
    }
    // The first is the one matching the program name
    const auto matching = [&p](const Entry &x) { return x.label.compare(p.label, Qt::CaseInsensitive) == 0 ? 0 : p.label.contains(x.label, Qt::CaseInsensitive) || x.label.contains(p.label, Qt::CaseInsensitive) ? 1 : 2; };
    std::stable_sort(v.begin(), v.end(), [&](const Entry &a, const Entry &b) { return matching(a) < matching(b); });
    return v;
}

// Icons and menu entries; the command is always ours
bool writeMenu(Program &p, const QByteArray &fallbackIcon = {})
{
    const QString prefix = room(p.id) + u"/prefix"_s;
    QDir().mkpath(menu());
    for (const auto &old : QDir(menu()).entryList({u"windows-"_s + p.id + u"@*.desktop"_s}, QDir::Files))
        QFile::remove(menu() + u'/' + old);
    for (qsizetype i = 0; i < p.entries.size(); ++i) {
        auto &x = p.entries[i];
        QByteArray picture = read(onDisk(prefix, x.goal)).icon;
        if (picture.isEmpty() && i == 0)
            picture = fallbackIcon;
        x.icon = u"application-x-ms-dos-executable"_s;
        if (const QString s = kde(p.id) + u"/icon-%1.png"_s.arg(i); !picture.isEmpty() && writeText(s, picture))
            x.icon = s;
        x.launcher = menu() + u"/windows-%1@%2.desktop"_s.arg(p.id).arg(i);
        // Desktop entry value: backslash is special, newlines cannot occur
        const auto safely = [](QString s) { return s.replace(u'\\', u"\\\\"_s); };
        const QString text = u"[Desktop Entry]\nType=Application\nName=%1\nComment=Program for Windows\nComment[cs]=Program z Windows\nIcon=%2\nExec=\"%3\" launch %4 %5\nStartupWMClass=%6\nStartupNotify=true\nTerminal=false\nKeywords=windows;\n"_s
            .arg(safely(x.label), x.icon, QCoreApplication::applicationDirPath() + u"/leven-windows"_s, p.id).arg(i).arg(safely(x.goal.section(u'\\', -1).toLower()));
        if (!writeText(x.launcher, text.toUtf8()))
            return false;
    }
    refreshMenu();
    const bool ok = save(p);
    writeText(folder() + u"/.change"_s, "1");
    QFile::remove(folder() + u"/.change"_s);
    return ok;
}

bool prepare(const QString &id, const std::atomic_bool &cancel)
{
    const QString patternText = folder() + u"/.patternText"_s;
    if (!QFileInfo::exists(patternText + u"/done"_s)) {
        QDir(patternText).removeRecursively();
        QDir().mkpath(patternText + u"/room"_s);
        Program p;
        if (proved(sandbox(p, patternText + u"/room"_s) << u"prepare"_s, 300'000, &cancel) != 0 || !writeText(patternText + u"/done"_s, "1"))
            return false;
    }
    return !cancel && QDir().mkpath(kde(id)) && QProcess::execute(u"cp"_s, {u"-a"_s, u"--reflink=auto"_s, patternText + u"/room"_s, kde(id) + u'/'}) == 0;
}

// Silent: only our window asks; unknown switches show the vendor wizard
QStringList quiet(const Details &u, const QString &file)
{
    if (u.installer == "msi"_L1)
        return {u"msiexec"_s, u"/i"_s, file, u"/qn"_s, u"/norestart"_s};
    if (u.installer == "inno"_L1)
        return {file, u"/VERYSILENT"_s, u"/SUPPRESSMSGBOXES"_s, u"/NORESTART"_s, u"/SP-"_s};
    if (u.installer == "nsis"_L1)
        return {file, u"/S"_s};
    if (u.installer == "burn"_L1)
        return {file, u"/quiet"_s, u"/norestart"_s};
    return {file};
}
}

QString folder() { return data() + u"/" PROJECT_ID "/windows"_s; }
bool hasEngine() { return isIn(data() + u"/flatpak"_s) || isIn(qEnvironmentVariable("FLATPAK_SYSTEM_DIR", u"/var/lib/flatpak"_s)); }

Details read(const QString &file)
{
    const auto o = file.isEmpty() ? QJsonObject() : readSandboxed(file);
    Details u;
    if (!o.contains("kind"_L1) || o["kind"_L1] == "lnk"_L1) {
        u.error = u"unreadable"_s;
        return u;
    }
    if (const int processor = o["processor"_L1].toInt(332); processor != 332 && processor != 34404) {
        u.error = u"differs"_s;
        return u;
    }
    u.kind = o["kind"_L1].toString();
    u.label = o["label"_L1].toString();
    u.vendor = o["vendor"_L1].toString();
    u.version = o["version"_L1].toString();
    u.installer = o["installer"_L1].toString();
    u.original = u.installer.isEmpty() ? o["original"_L1].toString().section(u'.', 0, 0) : QString();
    u.window = o["window"_L1].toBool(true);
    u.icon = QByteArray::fromHex(o["icon"_L1].toString().toLatin1());
    // "7-Zip 26.00 (x64 edition)", "PuTTY release 0.85 (64-bit)", "Something Setup"
    static const QRegularExpression extra(u"\\s*\\([^)]*\\)|\\s+(version|release|verze|v)?\\s*\\d+(\\.\\d+)+\\S*|\\s+(setup|installer|installation|instal[aá]tor|x64|x86|64-?bit|32-?bit)\\b|[®™©]"_s, QRegularExpression::CaseInsensitiveOption);
    if (const QString shorterSide = QString(u.label).remove(extra).simplified(); !shorterSide.isEmpty())
        u.label = shorterSide;
    return u;
}

QString idFromTitle(const QString &label)
{
    QString s;
    for (const QChar z : label.normalized(QString::NormalizationForm_D).toLower())
        s += (z >= u'a' && z <= u'z') || (z >= u'0' && z <= u'9') ? z : z.isMark() ? QChar() : u'-';
    s.remove(QChar());
    s = s.split(u'-', Qt::SkipEmptyParts).join(u'-').left(40);
    // Notepad and Notepad++ differ
    static const QRegularExpression simple(u"^[A-Za-z0-9 -]+$"_s);
    if (s.isEmpty() || !simple.match(label).hasMatch())
        s += (s.isEmpty() ? u"program-"_s : u"-"_s) + QString::fromLatin1(QCryptographicHash::hash(label.toUtf8(), QCryptographicHash::Sha1).toHex().left(6));
    return s;
}

Program find(const QString &id)
{
    static const QRegularExpression decentName(u"^[a-z0-9][a-z0-9-]{0,60}$"_s);
    QFile f(kde(id) + u"/description.json"_s);
    Program p;
    if (!decentName.match(id).hasMatch() || !f.open(QIODevice::ReadOnly))
        return p;
    const auto o = fromJson(f.readAll());
    p.id = id;
    p.label = o["label"_L1].toString();
    p.version = o["version"_L1].toString();
    p.vendor = o["vendor"_L1].toString();
    p.docs = o["docs"_L1].toString();
    p.permissions = o["permissions"_L1].toVariant().toStringList();
    for (const auto &x : o["entries"_L1].toArray())
        p.entries << Entry{x["label"_L1].toString(), x["goal"_L1].toString(), x["proxy"_L1].toString(), x["icon"_L1].toString(), x["launcher"_L1].toString()};
    return p;
}

QList<Program> list(bool sizes)
{
    QList<Program> v;
    for (const auto &id : QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        auto p = find(id);
        if (p.id.isEmpty())
            continue;
        if (sizes) {
            // Without Windows itself, which is on disk only once
            const QString c = room(id) + u"/prefix/drive_c"_s;
            QDirIterator i(c, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
            while (i.hasNext())
                if (!i.next().startsWith(c + u"/windows/"_s))
                    p.extent += i.fileInfo().size();
        }
        v << p;
    }
    return v;
}

bool is_running(const QString &id) { return !HeldLock(id).installed(); }

bool setPermissions(const QString &id, const QStringList &permissions)
{
    auto p = find(id);
    if (p.id.isEmpty())
        return false;
    p.permissions = permissions;
    return save(p);
}

QString install(const QString &file, const Details &u, const std::function<void(const QString &)> &phase, const std::atomic_bool &cancel)
{
    const QFileInfo f(file);
    Program p;
    p.label = u.label.isEmpty() ? f.completeBaseName() : u.label;
    p.id = idFromTitle(p.label);
    const auto former = find(p.id);
    p.version = u.version;
    p.vendor = u.vendor;
    p.permissions = former.id.isEmpty() ? DEFAULT_PERMISSIONS : former.permissions;
    p.docs = former.docs;
    if (const QStorageInfo disk(data()); disk.isValid() && disk.bytesAvailable() < 1'000'000'000 + 3 * f.size())
        return u"spot"_s;
    // A new version installs over the old one; an unfinished install was not cleaned
    const bool freshOne = former.id.isEmpty();
    if (freshOne) {
        phase(u"preparation"_s);
        QDir(kde(p.id)).removeRecursively();
        if (!prepare(p.id, cancel)) {
            QDir(kde(p.id)).removeRecursively();
            return cancel ? u"cancelled"_s : u"motor"_s;
        }
        QString name = p.label;
        name.replace(QRegularExpression(u"[/\\\\:*?\"<>|]"_s), u" "_s);
        p.docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + u'/' + name.simplified();
    }
    const auto discard = [&](const QString &proc) {
        if (freshOne) {
            QDir(kde(p.id)).removeRecursively();
            QDir().rmdir(p.docs);
        }
        return proc;
    };
    const HeldLock lockscreen(p.id);
    if (!lockscreen.installed())
        return u"is_running"_s;
    QDir().mkpath(p.docs);
    phase(u"installation"_s);
    const QString prefix = room(p.id) + u"/prefix"_s;
    if (u.installer.isEmpty()) {
        const QString goal = prefix + u"/drive_c/Programs"_s;
        // The program can write its folder and could redirect us with a link
        if (!freshOne && QFileInfo(goal).canonicalFilePath() != QFileInfo(kde(p.id)).canonicalFilePath() + u"/room/prefix/drive_c/Programs"_s)
            return u"nothing"_s;
        QFile::remove(goal + u'/' + f.fileName());
        if (!QDir().mkpath(goal) || !QFile::copy(file, goal + u'/' + f.fileName()))
            return discard(u"spot"_s);
        p.entries = {Entry{p.label, u"C:\\Programs\\"_s + f.fileName(), {}, {}, {}}};
    } else {
        // Out of the program's reach, read-only inside
        const QString fromHere = kde(p.id) + u"/installation"_s;
        QDir(fromHere).removeRecursively();
        QDir().mkpath(fromHere);
        // Large installers keep data beside them: hra-setup-1.bin, data1.cab
        const QString base = f.completeBaseName();
        for (const auto &s : f.dir().entryInfoList(QDir::Files))
            if (s == f || (s.completeBaseName().startsWith(base) && QStringList{u"bin"_s, u"cab"_s, u"dat"_s}.contains(s.suffix().toLower())))
                if (!QFile::copy(s.absoluteFilePath(), fromHere + u'/' + s.fileName()))
                    return discard(u"spot"_s);
        const bool silently = u.installer != "differs"_L1;
        QStringList command = quiet(u, u"Z:"_s + QString(fromHere + u'/' + f.fileName()).replace(u'/', u'\\'));
        const auto inSandbox = [&] { auto a = sandbox(p, room(p.id)); a.insert(2, u"--filesystem="_s + fromHere + u":ro"_s); return a << u"install"_s << command; };
        proved(inSandbox(), silently ? 900'000 : 0, &cancel);
        if (!cancel)
            p.entries = findEntries(p);
        // Silent install added nothing: show the vendor wizard
        if (!cancel && p.entries.isEmpty() && silently) {
            command = u.installer == "msi"_L1 ? command.mid(0, 3) : command.mid(0, 1);
            proved(inSandbox(), 0, &cancel);
            p.entries = findEntries(p);
        }
        QDir(fromHere).removeRecursively();
        if (cancel || p.entries.isEmpty())
            return discard(cancel ? u"cancelled"_s : u"nothing"_s);
    }
    return writeMenu(p, u.icon) ? QString() : discard(u"spot"_s);
}

bool remove(const QString &id)
{
    const auto p = find(id);
    if (p.id.isEmpty() || is_running(id))
        return false;
    for (const auto &x : p.entries)
        if (x.launcher.startsWith(menu() + u"/windows-"_s + id + u'@'))
            QFile::remove(x.launcher);
    QDir().rmdir(p.docs);
    const bool ok = QDir(kde(id)).removeRecursively();
    refreshMenu();
    return ok;
}

bool open_up(const QString &id) { return !find(id).id.isEmpty() && QProcess::startDetached(QCoreApplication::applicationDirPath() + u"/leven-windows"_s, {u"launch"_s, id, u"0"_s}); }

bool launch(const QString &id, int number)
{
    auto p = find(id);
    if (number < 0 || number >= p.entries.size() || !hasEngine())
        return false;
    const QString co = p.entries[number].proxy.isEmpty() ? p.entries[number].goal : p.entries[number].proxy;
    const HeldLock lockscreen(id);
    if (!lockscreen.installed()) {
        // Already running: the same sandbox opens another window
        const int fd = open(QFile::encodeName(room(id) + u"/.commands"_s).constData(), O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        const QByteArray r = co.toUtf8() + '\n';
        const bool ok = fd >= 0 && write(fd, r.constData(), size_t(r.size())) == r.size();
        if (fd >= 0)
            close(fd);
        return ok;
    }
    QDir().mkpath(p.docs);
    QElapsedTimer time;
    time.start();
    const int code = proved(sandbox(p, room(id)) << co << p.entries[number].goal.section(u'\\', -1), 0, nullptr);
    if (const auto newer = findEntries(p); !newer.isEmpty() && (newer.size() != p.entries.size() || !std::equal(newer.begin(), newer.end(), p.entries.begin(), [](const Entry &a, const Entry &b) { return a.label == b.label && a.goal == b.goal; }))) {
        p = find(id);
        p.entries = newer;
        writeMenu(p);
        return true;
    }
    return code == 0 || time.elapsed() > 20'000;
}
}
