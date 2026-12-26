// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "events.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <cstdio>

// Prepares events and reminders for the shell; separate so a bad file cannot crash the panel
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QByteArray v = QJsonDocument(Calendar::Events(app.arguments().value(1, Calendar::Events::defaultFolder())).overview(QDate::currentDate())).toJson(QJsonDocument::Compact);
    return std::fwrite(v.constData(), 1, size_t(v.size()), stdout) == size_t(v.size()) ? 0 : 1;
}
