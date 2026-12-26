// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "deb.h"
#include <QCoreApplication>
#include <QProcess>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList a = app.arguments();
    if (a.size() < 4 || a[1] != QLatin1String("launch"))
        return 2;
    if (Deb::launch(a[2], a[3].toInt(), a.mid(4)))
        return 0;
    QProcess::startDetached(QCoreApplication::applicationDirPath() + QStringLiteral("/leven-downloads"), {QStringLiteral("--unavailable"), QStringLiteral("deb:") + a[2]});
    return 1;
}
