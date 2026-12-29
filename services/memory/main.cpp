// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Turns compressed memory on or off, run as administrator through pkexec
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {
enum { Done = 0, Unavailable = 1, BadRequest = 2, NotEnoughMemory = 3 };

const QString CONFIG = u"/etc/systemd/zram-generator.conf"_s, OFF = u"/etc/systemd/zram-generator.conf.d/99-leven-off.conf"_s;

bool systemctl(const QStringList &arguments)
{
    QProcess p;
    p.start(u"/usr/bin/systemctl"_s, arguments);
    return p.waitForFinished(120'000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}
bool write(const QString &destination, const QByteArray &contents)
{
    QSaveFile f(destination);
    if (!QDir().mkpath(QFileInfo(destination).path()) || !f.open(QIODevice::WriteOnly) || f.write(contents) != contents.size())
        return false;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
    return f.commit();
}

int turnOff()
{
    // Swapping off moves the data back to memory and fails when it does not fit
    if (!systemctl({u"stop"_s, u"dev-zram0.swap"_s}))
        return NotEnoughMemory;
    systemctl({u"stop"_s, u"systemd-zram-setup@zram0.service"_s});
    // A device of zero size is not created
    if (!write(OFF, "[zram0]\nzram-size = 0\n"))
        return Unavailable;
    return systemctl({u"daemon-reload"_s}) ? Done : Unavailable;
}

int turnOn()
{
    if (QFile::exists(OFF) && !QFile::remove(OFF))
        return Unavailable;
    // The same setting as the system image ships
    if (!QFile::exists(CONFIG) && !write(CONFIG, "[zram0]\nzram-size = min(ram / 2, 4096)\ncompression-algorithm = zstd\n"))
        return Unavailable;
    return systemctl({u"daemon-reload"_s}) && systemctl({u"start"_s, u"dev-zram0.swap"_s}) ? Done : Unavailable;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (geteuid() != 0)
        return BadRequest;
    umask(022);
    const QStringList a = app.arguments().mid(1);
    if (a == QStringList{u"on"_s})
        return turnOn();
    if (a == QStringList{u"off"_s})
        return turnOff();
    return BadRequest;
}
