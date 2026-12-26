// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QLocale>
#include <QRegularExpression>
#include <QStringList>

namespace Launcher {
struct Details {
    // Reads a foreign .desktop file: only name, description and category
    QString label;
    QStringList lines;
    QString version, icon, command;
    QString code;
    bool concealed = false;
};
inline Details parse(const QString &text)
{
    using namespace Qt::StringLiterals;
    Details u;
    static const QRegularExpression line(u"^([A-Za-z-]+)(\\[[A-Za-z0-9_@.-]+\\])?\\s*=\\s*(.*)$"_s), end(u"\\r?\\n"_s), code(u"%[uUfF]"_s);
    static const QStringList wantedKeys{u"Name"_s, u"GenericName"_s, u"Comment"_s, u"Keywords"_s, u"Categories"_s, u"MimeType"_s, u"StartupWMClass"_s};
    const QString language = QLocale().name().section(u'_', 0, 0);
    QString inLanguage;
    bool ours = false;
    for (const auto &r : text.split(end)) {
        if (r.startsWith(u'[')) {
            ours = r.trimmed() == u"[Desktop Entry]"_s;
            continue;
        }
        const auto m = line.match(r);
        if (!ours || !m.hasMatch())
            continue;
        const QString k = m.captured(1), j = m.captured(2), v = m.captured(3).trimmed();
        if (wantedKeys.contains(k))
            u.lines << k + j + u'=' + v;
        if (k == u"Name"_s && j == u'[' + language + u']')
            inLanguage = v;
        if (!j.isEmpty())
            continue;
        if (k == u"Name"_s)
            u.label = v;
        else if (k == u"X-AppImage-Version"_s)
            u.version = v.left(40);
        else if (k == u"Icon"_s)
            u.icon = v;
        else if (k == u"NoDisplay"_s || k == u"Terminal"_s || k == u"Hidden"_s)
            u.concealed = u.concealed || v == u"true"_s;
        else if (k == u"Exec"_s) {
            u.command = v;
            u.code = code.match(v).captured();
        }
    }
    if (!u.label.isEmpty() && !inLanguage.isEmpty())
        u.label = inLanguage;
    u.label = u.label.simplified().left(60);
    return u;
}
}
