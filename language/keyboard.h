// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"
#include <QObject>
#include <QVariantList>

class Keyboard : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList picked READ picked NOTIFY changed)
    Q_PROPERTY(QVariantList allLayouts MEMBER m_allLayouts NOTIFY changed)
    // Switching shortcut as an xkb option (grp:alt_shift_toggle), empty = none
    Q_PROPERTY(QString hotkey MEMBER m_hotkey NOTIFY changed)
    Q_PROPERTY(bool systemRunning MEMBER m_systemRunning NOTIFY changed)
    Q_PROPERTY(bool systemIsSame READ systemIsSame NOTIFY changed)
    Q_PROPERTY(QString error MEMBER m_error NOTIFY changed)
    // repeats, delay, rate, numLock, caps, compose, perWindow
    Q_PROPERTY(QVariantMap typing READ typing NOTIFY changed)
    Q_PROPERTY(int typingChanges READ typingChanges NOTIFY changed)
public:
    explicit Keyboard(QObject *parent = nullptr);
    // xkb cannot hold more
    static constexpr int Most = 4;
    QVariantList picked() const;
    bool systemIsSame() const { return m_system == m_picked; }
    QVariantMap typing() const;
    int typingChanges() const;
    Q_INVOKABLE void setTyping(const QString &name, const QVariant &value);
    Q_INVOKABLE void restoreTyping();
    Q_INVOKABLE void selection(const QString &id);
    Q_INVOKABLE void add(const QString &id);
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void offset(int index, int o);
    Q_INVOKABLE void setShortcut(const QString &hotkey);
    Q_INVOKABLE void setSystem();
    Q_INVOKABLE void closeError() { m_error.clear(); Q_EMIT changed(); }
Q_SIGNALS:
    void changed();
private Q_SLOTS:
    void loadSystem();
private:
    void load();
    void save();
    QString label(const QString &id) const;
    QStringList m_picked, m_system, m_otherOptions;
    QMap<QString, QString> m_titles;
    QVariantList m_allLayouts;
    QString m_hotkey, m_error;
    bool m_systemRunning = false, m_perWindow = false;
};
