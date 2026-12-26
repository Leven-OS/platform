// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "links.h"
#include <QNetworkAccessManager>

// Downloads a calendar from a link; on failure the last copy stays
namespace Calendar {
class Downloading : public QObject
{
public:
    Downloading(const QString &folder, QObject *parent = nullptr);
    using Done = std::function<void(const QString &error, const LinkItem &o)>;
    void add(const QUrl &address, const QString &tint, const Done &done);
    void restore(const LinkItem &o, const Done &done);
    bool is_running() const { return m_isRunning > 0; }
private:
    void download(const LinkItem &o, bool fresh, const Done &done);
    const QString m_folder;
    QNetworkAccessManager m_network;
    int m_isRunning = 0;
};
}
