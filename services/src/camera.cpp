// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camera.h"
#include <KService>
#include <QDir>
#include <QFile>
#include <QSocketNotifier>
#include <algorithm>
#include <sys/inotify.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

Camera::Camera(QObject *parent, const QString &devices) : QObject(parent), m_devices(devices)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(500);
    connect(&m_delay, &QTimer::timeout, this, &Camera::cti);
    m_watcher = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_watcher >= 0) {
        // Watch the folder only for plug events; open events there would include /dev/null
        inotify_add_watch(m_watcher, QFile::encodeName(m_devices).constData(), IN_CREATE | IN_DELETE);
        connect(new QSocketNotifier(m_watcher, QSocketNotifier::Read, this), &QSocketNotifier::activated, this, [this] {
            alignas(inotify_event) char b[4096];
            bool nas = false;
            for (ssize_t n; (n = read(m_watcher, b, sizeof b)) > 0;)
                for (ssize_t i = 0; i < n;) {
                    const auto *u = reinterpret_cast<const inotify_event *>(b + i);
                    nas |= u->len == 0 || QByteArrayView(u->name).startsWith("video");
                    i += ssize_t(sizeof *u) + u->len;
                }
            if (nas && !m_delay.isActive())
                m_delay.start();
        });
    }
    cti();
}

Camera::~Camera()
{
    if (m_watcher >= 0)
        close(m_watcher);
}

void Camera::cti()
{
    const auto cameras = QDir(m_devices).entryList({u"video*"_s}, QDir::System | QDir::Files);
    for (const auto &k : cameras)
        if (m_watcher >= 0)
            inotify_add_watch(m_watcher, QFile::encodeName(m_devices + u'/' + k).constData(), IN_OPEN | IN_CLOSE);
    QStringList who;
    if (!cameras.isEmpty())
        for (const QString &j : holds(u"/proc"_s, m_devices + u"/video"_s)) {
            const auto s = KService::serviceByDesktopName(j);
            // Apps that asked get the video through PipeWire
            who << (s ? s->name() : j == u"pipewire"_s || j == u"wireplumber"_s ? tr("an app you allowed") : j);
        }
    who.removeDuplicates();
    if (!cameras.isEmpty() == m_je && who == m_who)
        return;
    m_je = !cameras.isEmpty();
    m_who = who;
    Q_EMIT changed();
}

QStringList Camera::holds(const QString &process, const QString &file)
{
    QStringList v;
    for (const QString &pid : QDir(process).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!pid.at(0).isDigit())
            continue;
        const QString path = process + u'/' + pid;
        const auto opened = QDir(path + u"/fd"_s).entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
        if (std::none_of(opened.cbegin(), opened.cend(), [&](const QFileInfo &f) { return f.symLinkTarget().startsWith(file); }))
            continue;
        QFile name(path + u"/comm"_s);
        if (name.open(QIODevice::ReadOnly))
            v << QString::fromUtf8(name.readAll()).trimmed();
    }
    v.sort();
    v.removeDuplicates();
    return v;
}
