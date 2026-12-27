// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QVariantList>

// Power profiles of the computer; no choices where the service is missing
class PowerModes : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    // [{ id, title, icon }]
    Q_PROPERTY(QVariantList choices READ choices NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString icon READ icon NOTIFY changed)
public:
    explicit PowerModes(QObject *parent = nullptr);
    QString profile() const { return m_profile; }
    QVariantList choices() const { return m_choices; }
    QString title() const { return titleOf(m_profile); }
    QString icon() const { return iconOf(m_profile); }
    Q_INVOKABLE void choose(const QString &profile);
Q_SIGNALS:
    void changed();
private Q_SLOTS:
    void load();

private:
    static QString titleOf(const QString &profile);
    static QString iconOf(const QString &profile);
    QString m_profile;
    QVariantList m_choices;
};
