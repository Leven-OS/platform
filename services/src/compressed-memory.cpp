// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "compressed-memory.h"
#include <QFile>
#include <QProcess>

using namespace Qt::StringLiterals;

// Tests read a made-up system instead
static QString path(const char *file) { return qEnvironmentVariable("LEVEN_TRIAL_ROOT") + QLatin1String(file); }

CompressedMemory::CompressedMemory(QObject *parent) : QObject(parent) {}

bool CompressedMemory::available() const
{
    return QFile::exists(path("/usr/lib/systemd/system-generators/zram-generator"));
}

bool CompressedMemory::isOn() const
{
    return available() && !QFile::exists(path("/etc/systemd/zram-generator.conf.d/99-leven-off.conf"));
}

void CompressedMemory::set(bool on)
{
    if (m_busy || on == isOn())
        return;
    m_busy = true;
    m_error.clear();
    Q_EMIT changed();
    auto *p = new QProcess(this);
    const auto end = [this, p](int code) {
        p->deleteLater();
        m_busy = false;
        // 126 and 127: the password was not given, which is not an error
        m_error = code == 0 || code == 126 || code == 127 ? QString() : code == 3 ? u"memory"_s : u"failed"_s;
        Q_EMIT changed();
    };
    connect(p, &QProcess::finished, this, [end](int code, QProcess::ExitStatus how) { end(how == QProcess::NormalExit ? code : -1); });
    connect(p, &QProcess::errorOccurred, this, [end](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) end(-1); });
    p->start(u"pkexec"_s, {QStringLiteral(MEMORY_ADMIN), on ? u"on"_s : u"off"_s});
}
