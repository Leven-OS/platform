// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace Deb {
inline const QRegularExpression NAME(QStringLiteral("^[a-z0-9][a-z0-9+.-]{1,99}$"));
// Shared by the user window and the admin helper: what apt would do
QString registry();
// A package the system cannot work without, its removal is refused
bool isSystemPart(const QString &package);
// Packages installed from downloaded files, written only by the helper
struct Plan {
    QString error;
    // dependencies: something needed is missing, lock, other apt error: apt
    QStringList newer;
    QStringList willVanish;
    bool critical = false;
    // The removed set includes something needed to boot or show the desktop
    bool replacesSystem = false;
};
// A package of this name is installed from elsewhere: it would replace part of the system
Plan fromListing(const QString &listing, const QString &name);
}
