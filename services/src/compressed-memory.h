// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>

// Compressed memory (zram) of the computer, changed by an administrator helper
class CompressedMemory : public QObject
{
    Q_OBJECT
    // False where the generator is not installed, the switch is hidden then
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool isOn READ isOn NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // Empty, or memory (in use too much to turn off) or failed
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit CompressedMemory(QObject *parent = nullptr);
    bool available() const;
    bool isOn() const;
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    Q_INVOKABLE void set(bool on);
    Q_INVOKABLE void refresh() { Q_EMIT changed(); }
    Q_INVOKABLE void closeError() { m_error.clear(); Q_EMIT changed(); }
Q_SIGNALS:
    void changed();

private:
    bool m_busy = false;
    QString m_error;
};
