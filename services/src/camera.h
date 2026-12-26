// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QStringList>
#include <QTimer>

// Who has the camera open; processes are scanned only on kernel open/close events
class Camera : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool je READ je NOTIFY changed)
    Q_PROPERTY(QStringList who READ who NOTIFY changed)
public:
    // A folder other than /dev is only for tests
    explicit Camera(QObject *parent = nullptr, const QString &devices = qEnvironmentVariable("TEST_CAMERA", QStringLiteral("/dev")));
    ~Camera() override;
    bool je() const { return m_je; }
    QStringList who() const { return m_who; }
    // Programs holding a file starting with the prefix, e.g. /dev/video; the user's own only
    static QStringList holds(const QString &process, const QString &file);
Q_SIGNALS:
    void changed();
private:
    void cti();
    QString m_devices;
    QTimer m_delay;
    QStringList m_who;
    int m_watcher = -1;
    bool m_je = false;
};
