// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "appimage.h"
#include "launcher.h"
#include <KIO/ApplicationLauncherJob>
#include <KService>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtEndian>

using namespace Qt::StringLiterals;

namespace AppImage {
namespace {
constexpr qint64 MaxPart = 5 << 20;

struct Head { bool je = false; quint16 processor = 0; qint64 data = 0; };
Head head(const QString &file)
{
    Head h;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return h;
    const QByteArray b = f.read(64);
    if (b.size() < 64 || !b.startsWith("\x7f" "ELF") || b.mid(8, 2) != "AI")
        return h;
    h.je = true;
    // Menu launchers, reading downloaded .exe and the .deb admin helper
    if (b[10] != 2 || b[4] != 2 || b[5] != 1)
        return h;
    h.processor = qFromLittleEndian<quint16>(b.constData() + 18);
    const quint64 kde = qFromLittleEndian<quint64>(b.constData() + 40) + quint64(qFromLittleEndian<quint16>(b.constData() + 58)) * qFromLittleEndian<quint16>(b.constData() + 60);
    if (kde < 64 || kde >= quint64(f.size()) || !f.seek(qint64(kde)))
        return h;
    // Type 2, 64-bit: a packed folder follows the program
    const QByteArray s = f.read(96);
    if (s.size() == 96 && s.startsWith("hsqs") && qFromLittleEndian<quint64>(s.constData() + 40) <= quint64(f.size()) - kde)
        h.data = qint64(kde);
    return h;
}

// The packed folder states its size, so an incomplete download is detected early
QByteArray takeOut(const QString &file, qint64 od, const QStringList &options, const QStringList &co)
{
    QStringList a{u"--unshare-all"_s, u"--die-with-parent"_s, u"--new-session"_s, u"--clearenv"_s, u"--setenv"_s, u"LC_ALL"_s, u"C.UTF-8"_s, u"--ro-bind"_s, u"/usr"_s, u"/usr"_s, u"--symlink"_s, u"usr/lib"_s, u"/lib"_s,
                  u"--symlink"_s, u"usr/lib64"_s, u"/lib64"_s, u"--symlink"_s, u"usr/bin"_s, u"/bin"_s, u"--proc"_s, u"/proc"_s, u"--dev"_s, u"/dev"_s, u"--ro-bind"_s, file, u"/file"_s, u"/usr/bin/unsquashfs"_s,
                  u"-processors"_s, u"1"_s};
    a << options << u"-offset"_s << QString::number(od) << u"/file"_s << co;
    QProcess p;
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start(u"bwrap"_s, a, QIODevice::ReadOnly);
    QByteArray v;
    for (int i = 0; i < 100 && v.size() <= MaxPart; ++i) {
        const bool end = p.waitForFinished(100) || p.state() == QProcess::NotRunning;
        v += p.readAllStandardOutput();
        if (end)
            return v.size() <= MaxPart ? v : QByteArray();
    }
    p.kill();
    p.waitForFinished(1000);
    return {};
}

struct Line { QString path, destination; bool ordinary = false; };
QList<Line> listing(const QString &file, qint64 od, const QStringList &co, bool isExact)
{
    static const QRegularExpression tvar(u"^([-l])[rwxsStT-]{9} \\S+\\s+\\d+ \\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d squashfs-root/(.+)$"_s);
    QStringList options{u"-lln"_s};
    if (isExact)
        options << u"-no-wildcards"_s;
    QList<Line> v;
    for (const auto &r : QString::fromUtf8(takeOut(file, od, options, co)).split(u'\n')) {
        const auto m = tvar.match(r);
        if (!m.hasMatch())
            continue;
        const bool link = m.captured(1) == u"l"_s;
        const QString c = m.captured(2);
        const auto arrow = link ? c.indexOf(u" -> "_s) : -1;
        v << Line{arrow < 0 ? c : c.left(arrow), arrow < 0 ? QString() : c.mid(arrow + 4), !link};
    }
    return v;
}
// Foreign data is read by unsquashfs sandboxed without network or write access
QByteArray contents(const QString &file, qint64 od, QString path)
{
    for (int i = 0; i < 6; ++i) {
        path = QDir::cleanPath(path);
        if (path.startsWith(u'/') || path.startsWith(u".."_s) || path.startsWith(u'-'))
            return {};
        const auto r = listing(file, od, {path}, true);
        if (r.size() != 1)
            return {};
        if (r[0].ordinary)
            return takeOut(file, od, {u"-no-wildcards"_s, u"-cat"_s}, {path});
        path = (path.contains(u'/') ? path.section(u'/', 0, -2) + u'/' : QString()) + r[0].destination;
    }
    return {};
}

QString menu() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications"_s; }
bool write(const QString &destination, const QByteArray &co)
{
    QSaveFile f(destination);
    return f.open(QIODevice::WriteOnly) && f.write(co) == co.size() && f.commit();
}
QJsonObject details(const QString &id)
{
    QFile f(folder() + u'/' + id + u"/description.json"_s);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
void refreshMenu() { QProcess::startDetached(u"kbuildsycoca6"_s, {}); }
}

QString folder() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/" PROJECT_ID "/app"_s; }
bool isAppImage(const QString &file) { return head(file).je; }

Description read(const QString &file)
{
    Description p;
    const auto h = head(file);
    const quint16 nas = QSysInfo::currentCpuArchitecture() == u"arm64"_s ? 183 : 62;
    if (!h.je || !h.data || h.processor != nas) {
        p.error = !h.je ? u"missing"_s : h.processor && h.processor != nas ? u"differs"_s : u"unreadable"_s;
        return p;
    }
    p.error = u"unreadable"_s;
    const QString whole = QFileInfo(file).absoluteFilePath();
    const auto root = listing(whole, h.data, {u"*.desktop"_s, u".DirIcon"_s}, false);
    QString launcher;
    for (const auto &r : root)
        if (r.path.endsWith(u".desktop"_s) && !r.path.contains(u'/') && launcher.isEmpty())
            launcher = r.path;
    const QString text = QString::fromUtf8(contents(whole, h.data, launcher));
    const auto sp = Launcher::parse(text);
    if (sp.label.isEmpty())
        return p;
    p.lines = sp.lines;
    p.label = sp.label;
    p.version = sp.version;
    p.code = sp.code;
    p.id = launcher.chopped(8);
    if (static const QRegularExpression safely(u"^[A-Za-z0-9][A-Za-z0-9._-]{0,120}$"_s); !safely.match(p.id).hasMatch())
        p.id = u"appimage-"_s + QString::fromLatin1(QCryptographicHash::hash(p.id.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    p.icon = contents(whole, h.data, u".DirIcon"_s);
    p.iconExtension = p.icon.startsWith("\x89PNG") ? u"png"_s : p.icon.left(4096).contains("<svg") ? u"svg"_s : QString();
    if (p.iconExtension.isEmpty())
        p.icon.clear();
    p.error.clear();
    return p;
}

QList<IsInstalled> list()
{
    QList<IsInstalled> v;
    for (const auto &j : QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (const auto o = details(j); !o.isEmpty())
            v << IsInstalled{j, o["label"_L1].toString(), o["version"_L1].toString(), o["icon"_L1].toString(), QFileInfo(folder() + u'/' + j + u"/app.AppImage"_s).size()};
    return v;
}

QString install(const QString &file, const Description &p)
{
    const QString goal = folder() + u'/' + p.id, freshOne = folder() + u"/."_s + p.id + u".freshOne"_s, former = folder() + u"/."_s + p.id + u".former"_s;
    QDir(freshOne).removeRecursively();
    QDir(former).removeRecursively();
    const auto discard = [&] { QDir(freshOne).removeRecursively(); return u"spot"_s; };
    if (!QDir().mkpath(freshOne) || !QFile::copy(file, freshOne + u"/app.AppImage"_s) || QFileInfo(file).size() != QFileInfo(freshOne + u"/app.AppImage"_s).size()
        || !QFile::setPermissions(freshOne + u"/app.AppImage"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return discard();
    QString icon = u"application-vnd.appimage"_s;
    if (!p.icon.isEmpty()) {
        icon = goal + u"/icon."_s + p.iconExtension;
        if (!write(freshOne + u"/icon."_s + p.iconExtension, p.icon))
            return discard();
    }
    // Follows links inside the file, cannot escape
    QString launcher = menu() + u'/' + p.id + u".desktop"_s;
    const QString installed = details(p.id)["launcher"_L1].toString();
    if (!installed.isEmpty()) {
        launcher = installed;
    } else {
        QFile f(launcher);
        // Window matches its entry by this name; it must not shadow an installed program
        const bool isOwn = f.open(QIODevice::ReadOnly) && f.readAll().contains(".AppImage");
        if (!isOwn && (f.exists() || KService::serviceByDesktopName(p.id)))
            launcher = menu() + u"/appimage-"_s + p.id + u".desktop"_s;
    }
    QString path = goal + u"/app.AppImage"_s;
    path.replace(u'%', u"%%"_s).replace(QRegularExpression(u"([\"`$\\\\])"_s), u"\\\\\\1"_s);
    // Some AppImages add their own menu entry on first run
    const QString text = u"[Desktop Entry]\nType=Application\n"_s + p.lines.join(u'\n') + u"\nIcon="_s + icon + u"\nExec=\""_s + path + u"\""_s + (p.code.isEmpty() ? QString() : u' ' + p.code) + u"\nTerminal=false\n"_s;
    const QJsonObject o{{u"label"_s, p.label}, {u"version"_s, p.version}, {u"icon"_s, icon}, {u"launcher"_s, launcher}};
    if (!write(freshOne + u"/description.json"_s, QJsonDocument(o).toJson()) || (QDir(goal).exists() && !QDir().rename(goal, former)))
        return discard();
    QDir().mkpath(menu());
    if (!QDir().rename(freshOne, goal) || !write(launcher, text.toUtf8())) {
        QDir(goal).removeRecursively();
        QDir().rename(former, goal);
        return discard();
    }
    QDir(former).removeRecursively();
    refreshMenu();
    return {};
}

bool remove(const QString &id)
{
    const auto o = details(id);
    if (o.isEmpty() || id.contains(u'/'))
        return false;
    const QString goal = folder() + u'/' + id, launcher = o["launcher"_L1].toString();
    if (QFile f(launcher); f.open(QIODevice::ReadOnly) && f.readAll().contains(goal.toUtf8()))
        f.remove();
    const bool ok = QDir(goal).removeRecursively();
    refreshMenu();
    return ok;
}

bool open_up(const QString &id)
{
    const QString launcher = details(id)["launcher"_L1].toString();
    if (!QFile::exists(launcher))
        return false;
    (new KIO::ApplicationLauncherJob(KService::Ptr(new KService(launcher))))->start();
    return true;
}
}
