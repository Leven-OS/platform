// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDBusMessage>
#include <QObject>
#include <QVariantList>

// Brightness of displays that PowerDevil can dim; empty where there are none
class Backlight : public QObject
{
    Q_OBJECT
    // [{ id, label, percent }], the built-in display first
    Q_PROPERTY(QVariantList displays READ displays NOTIFY changed)
public:
    explicit Backlight(QObject *parent = nullptr);
    QVariantList displays() const;
    Q_INVOKABLE void set(const QString &id, int percent);
    // All displays at once
    Q_INVOKABLE void setAll(int percent);
Q_SIGNALS:
    void changed();
private Q_SLOTS:
    void load();
    void follow(const QDBusMessage &signal);

private:
    struct Display { QString id, label; bool internal = false; int value = 0, max = 0; };
    void place(const Display &display);
    QList<Display> m_displays;
    int m_round = 0;
};
