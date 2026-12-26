// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "downloading.h"
#include "events.h"
#include <QCoreApplication>
#include <QTimer>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString folder = app.arguments().value(1, Calendar::Events::defaultFolder());
    Calendar::Downloading s(folder);
    const auto ted = QDateTime::currentDateTimeUtc();
    for (const auto &o : Calendar::links(folder))
        // A time in the future means the clock was changed
        if (!o.downloaded.isValid() || o.downloaded > ted || o.downloaded.secsTo(ted) > 3500)
            s.restore(o, [&](const QString &, const Calendar::LinkItem &) { if (!s.is_running()) app.quit(); });
    if (!s.is_running())
        return 0;
    QTimer::singleShot(120'000, &app, &QCoreApplication::quit);
    return app.exec();
}
