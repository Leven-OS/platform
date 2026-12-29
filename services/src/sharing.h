// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QUrl>
#include <QVariantMap>

class Sharing : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool is_on READ is_on NOTIFY changed)
    Q_PROPERTY(bool somebody READ paired NOTIFY changed)
    Q_PROPERTY(QVariantMap household READ household NOTIFY changed)
    // [{ id, name, platform, household = via server, mine, person }]
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QVariantList targets READ targets NOTIFY changed)
    // off, mine, everyone
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    // The question about a stranger's file: { id, name, files: [{name, size}], size, is_text }
    Q_PROPERTY(QVariantMap offer READ offer NOTIFY changed)
    // Failure code: start, is_off, service
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(QVariantMap code READ code NOTIFY codeEdited)
public:
    explicit Sharing(QObject *parent = nullptr);
    bool loaded() const { return m_loaded; }
    bool is_on() const { return m_status.value(QStringLiteral("is_on"), true).toBool(); }
    QVariantList devices() const { return m_status.value(QStringLiteral("devices")).toList(); }
    QVariantMap household() const { return m_status.value(QStringLiteral("household")).toMap(); }
    QVariantList targets() const { return is_on() ? devices() + m_status.value(QStringLiteral("nearby")).toList() : QVariantList(); }
    QString mode() const { return m_status.value(QStringLiteral("everyone")).toBool() ? QStringLiteral("everyone") : is_on() ? QStringLiteral("mine") : QStringLiteral("off"); }
    QVariantMap offer() const { return m_status.value(QStringLiteral("offer")).toMap(); }
    QVariantList outgoing() const { return m_status.value(QStringLiteral("outgoing")).toList(); }
    QVariantList things() const { return m_status.value(QStringLiteral("things")).toList(); }
    QVariantList ports() const { return m_status.value(QStringLiteral("ports")).toList(); }
    QString problem() const { return m_problem; }
    QVariantMap code() const { return m_code; }
    static bool paired();
    // A phone is added or "Everyone" is on, else the service is not woken
    static bool needed();
    void wake();
    Q_INVOKABLE void setMode(const QString &mode);
    Q_INVOKABLE void answer(const QString &id, bool yes);
    Q_INVOKABLE void restore();
    Q_INVOKABLE void send(const QString &id, const QList<QUrl> &co);
    Q_INVOKABLE void sendText(const QString &id, const QString &text);
    Q_INVOKABLE void turn_on(bool yes);
    Q_INVOKABLE void requestCode();
    Q_INVOKABLE void copyCode() const;
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void attachCode(const QString &code);
    Q_INVOKABLE void leave_now();
    void is_handled(qulonglong id);
Q_SIGNALS:
    void changed();
    void codeEdited();
    void is_attached(const QString &name);
    void codeAccepted(const QString &name);
    void codeRejected(const QString &proc);
    void arrived(const QVariantMap &vec);
    void sending(const QVariantMap &vec);
private Q_SLOTS:
    void onAttach(const QString &json);
    void onArrival(const QString &json);
    void onSending(const QString &json);
    void refreshLater();
private:
    void proved(const QString &method_name, const QVariantList &values);
    void enqueue(const QString &method_name, const QVariantList &values);
    QVariantMap m_status, m_code;
    QString m_problem;
    bool m_loaded = false, m_waiting = false;
};
