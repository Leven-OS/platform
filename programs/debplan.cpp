// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "debplan.h"
#include <QFileInfo>

using namespace Qt::StringLiterals;

namespace Deb {
QString registry() { return u"/var/lib/" PROJECT_ID "/packages"_s; }

bool isSystemPart(const QString &package)
{
    static const QRegularExpression part(u"^(leven-(system|desktop|design|greeter|updates|keyring|store)$|plasma-(desktop|workspace)|kwin|libkf6|qt6-|libqt6|systemd|linux-|grub|shim|init|libc6$|libc-bin$|base-|bash$|dpkg$|apt$|sudo$|pkexec$|polkitd$|login$|passwd$|greetd$|network-manager|pipewire|wireplumber|dbus|udev$|mesa-|xwayland$|ubuntu-|flatpak$|btrfs-progs$|cryptsetup)"_s);
    return part.match(package).hasMatch();
}

Plan fromListing(const QString &listing, const QString &name)
{
    Plan v;
    static const QRegularExpression inst(u"^Inst (\\S+) (\\[[^\\]]*\\] )?\\("_s), remv(u"^(?:Remv|Purg) (\\S+)"_s);
    bool je = false;
    for (const auto &r : listing.split(u'\n')) {
        if (const auto m = inst.match(r); m.hasMatch()) {
            const QString j = m.captured(1).section(u':', 0, 0);
            const bool installedApps = m.capturedLength(2) > 0;
            if (j == name) {
                je = true;
                v.replacesSystem = installedApps && !QFileInfo::exists(registry() + u'/' + name + u".json"_s);
            } else if (!installedApps)
                v.newer << j;
        } else if (const auto o = remv.match(r); o.hasMatch())
            v.willVanish << o.captured(1).section(u':', 0, 0);
    }
    v.willVanish.sort();
    static const QRegularExpression important(u"^(leven-|plasma-|kwin|libkf6|qt6-|libqt6|systemd|linux-|grub|shim|init|libc6$|libc-bin$|base-|bash$|dpkg$|apt$|sudo$|pkexec$|polkitd$|login$|passwd$|greetd$|network-manager|pipewire|wireplumber|dbus|udev$|mesa-|xwayland$|ubuntu-|flatpak$|btrfs-progs$|cryptsetup)"_s);
    v.critical = std::any_of(v.willVanish.cbegin(), v.willVanish.cend(), [](const QString &x) { return important.match(x).hasMatch(); });
    if (!je)
        v.error = listing.contains("Depends:"_L1) ? u"dependencies"_s : u"apt"_s;
    return v;
}
}
