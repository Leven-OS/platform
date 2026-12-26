// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"
#include <QDateTime>
#include <QObject>
#include <QTimer>
#include <QVariantList>

class Cas : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool loaded MEMBER m_loaded NOTIFY changed)
    Q_PROPERTY(bool is_running MEMBER m_isRunning NOTIFY changed)
    Q_PROPERTY(QString timezone MEMBER m_timezone NOTIFY changed)
    Q_PROPERTY(QString timezoneTitle READ timezoneTitle NOTIFY changed)
    Q_PROPERTY(bool automatic MEMBER m_automatic NOTIFY changed)
    Q_PROPERTY(bool canBeAutomatic MEMBER m_canBeAutomatic NOTIFY changed)
    Q_PROPERTY(bool aligned MEMBER m_aligned NOTIFY changed)
    // id, label (city), description (country and offset)
    Q_PROPERTY(QVariantList timezones MEMBER m_timezones NOTIFY changed)
    Q_PROPERTY(QString error MEMBER m_error NOTIFY changed)
public:
    explicit Cas(QObject *parent = nullptr);
    QString timezoneTitle() const;
    Q_INVOKABLE QString clock() const;
    Q_INVOKABLE QString dayDate() const;
    Q_INVOKABLE static QString dateForField();
    Q_INVOKABLE static QString timeForField();
    Q_INVOKABLE static bool isDateValid(const QString &text);
    Q_INVOKABLE static bool isTimeValid(const QString &text);
    Q_INVOKABLE void setTimezone(const QString &id);
    Q_INVOKABLE void setAutomatic(bool yes);
    Q_INVOKABLE void setManually(const QString &dayDate, const QString &time);
    Q_INVOKABLE void closeError() { m_error.clear(); Q_EMIT changed(); }
Q_SIGNALS:
    void changed();
private Q_SLOTS:
    void load();
private:
    void alter(const QString &method_name, const QVariantList &values, const QString &error);
    QString m_timezone, m_error;
    QVariantList m_timezones;
    QTimer m_query;
    bool m_loaded = false, m_isRunning = false, m_automatic = false, m_canBeAutomatic = false, m_aligned = false;
};
