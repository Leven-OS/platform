// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "programs.h"
#include <KApplicationTrader>
#include <KIO/ApplicationLauncherJob>
#include <KIO/OpenUrlJob>
#include <KService>

using namespace Qt::StringLiterals;

static KService::Ptr find(const QStringList &names)
{
    for (QString j : names) {
        if (j.startsWith("@."_L1))
            j.replace(0, 1, QStringLiteral(PROJECT_ID));
        if (auto s = KService::serviceByDesktopName(j); s && s->isValid())
            return s;
    }
    return {};
}
bool Programs::hasStore() { return KApplicationTrader::preferredService(u"x-scheme-handler/appstream"_s) != nullptr; }
QString Programs::icon(const QStringList &names) const
{
    const auto s = find(names);
    return s ? s->icon() : QString();
}
bool Programs::je(const QStringList &names) const { return find(names) != nullptr; }
void Programs::open_up(const QStringList &names, const QString &file) const
{
    if (const auto s = find(names)) {
        auto *u = new KIO::ApplicationLauncherJob(s);
        if (!file.isEmpty())
            u->setUrls({QUrl::fromLocalFile(file)});
        u->start();
    }
}
void Programs::inStore(const QString &name) const { (new KIO::OpenUrlJob(QUrl(u"appstream://"_s + name)))->start(); }
