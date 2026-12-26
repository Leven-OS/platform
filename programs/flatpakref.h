// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QUrl>

namespace FlatpakRef {
struct Description { QString id, origin; bool flathub = false; };
inline bool isFlathub(const QUrl &u) { return u.scheme() == QLatin1String("https") && (u.host() == QLatin1String("dl.flathub.org") || u.host() == QLatin1String("flathub.org")); }
inline Description read(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    Description p;
    bool inside = false;
    for (const QString &r : QString::fromUtf8(f.read(65536)).split(QLatin1Char('\n'))) {
        const QString t = r.trimmed();
        if (t.startsWith(QLatin1Char('[')))
            inside = t == QLatin1String("[Flatpak Ref]");
        else if (inside && t.startsWith(QLatin1String("Name=")))
            p.id = t.mid(5);
        else if (inside && t.startsWith(QLatin1String("Url="))) {
            const QUrl u(t.mid(4));
            p.origin = u.host().left(100);
            p.flathub = isFlathub(u);
        }
    }
    static const QRegularExpression validLength(QStringLiteral("^[A-Za-z_][\\w-]*(\\.[\\w-]+){2,}$"));
    if (p.id.size() > 255 || !validLength.match(p.id).hasMatch())
        return {};
    return p;
}
}
