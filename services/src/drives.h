// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tree.h"
#include <functional>
#include <QSet>
#include <QVariantList>

// USB sticks, cards and external disks via UDisks; mounted only when opened
class Drives : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList list MEMBER m_list NOTIFY changed)
public:
    explicit Drives(bool shouldReport, QObject *parent = nullptr);
    QVariantList list() const { return m_list; }
    // "ask" shows a notification, "open" opens a newly plugged drive, "nothing" stays quiet
    void setArrival(const QString &arrival) { m_arrival = arrival; }
    Q_INVOKABLE void open_up(const QString &id);
    void attach(const QString &id, const std::function<void(const QByteArray &path)> &done);
    Q_INVOKABLE void eject(const QString &id);
Q_SIGNALS:
    void changed();
    void ready(const QByteArray &path);
    void ejecting(const QByteArray &path);
private Q_SLOTS:
    void action(uint notification, const QString &key);
    void closed(uint notification, uint proc);
private:
    void build();
    // Waits for the backup to finish its current file
    void release(const QStringList &paths, int attempts, const std::function<void()> &done);
    void disconnect(const QStringList &volumes, const QString &disk, const QString &label);
    void complete(const QString &disk, const QString &text, const QString &body, bool persistent);
    void notify(const QString &key, const QString &text, const QString &body, bool persistent, const QString &openButton = {});
    QByteArray is_attached(const QString &id) const;
    QVariantMap find(const QString &id) const;
    Tree m_tree;
    QVariantList m_list;
    QSet<QString> m_known, m_working;
    bool m_incomplete = false;
    QMap<QString, uint> m_notification;
    QMap<uint, QString> m_forOpening;
    bool m_shouldReport, m_first = true;
    QString m_arrival = QStringLiteral("ask");
};
