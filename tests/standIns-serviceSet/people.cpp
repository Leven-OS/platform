// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// AccountsService, locale1, timedate1, hostname1, language helper; signatures from Ubuntu 26.04
#include "base.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <unistd.h>

using namespace Qt::StringLiterals;

class FakeAccounts : public Replacement
{
    const QString A = u"org.freedesktop.Accounts"_s, C = u"/org/freedesktop/Accounts"_s, U = A + u".User"_s;
public:
    FakeAccounts() : Replacement(u"org.freedesktop.Accounts"_s)
    {
        permissionError = A + u".Error.PermissionDenied"_s;
        objects[C][A] = {{u"DaemonVersion"_s, u"23.13.9"_s}};
        person(getuid(), u"jana"_s, u"Jana Nováková"_s, 1);
        person(getuid() + 1, u"petr"_s, u"Petr Novák"_s, 0);
        method_name(A + u".ListCachedUsers"_s, {}, false, [this](const auto &m) { QStringList l = objects.keys(); l.removeAll(C); respond(m, {links(l)}); });
        method_name(A + u".FindUserById"_s, u"x"_s, false, [this](const auto &m) { respond(m, {link(C + u"/User%1"_s.arg(m.arguments().at(0).toLongLong()))}); });
        method_name(A + u".CreateUser"_s, u"ssi"_s, true, [this](const auto &m) {
            const auto a = m.arguments();
            const QString c = person(getuid() + 2, a.at(0).toString(), a.at(1).toString(), a.at(2).toInt());
            respond(m, {link(c)});
            signal(C, A, u"UserAdded"_s, {link(c)});
        });
        method_name(A + u".DeleteUser"_s, u"xb"_s, true, [this](const auto &m) {
            const QString c = C + u"/User%1"_s.arg(m.arguments().at(0).toLongLong());
            objects.remove(c);
            respond(m);
            signal(C, A, u"UserDeleted"_s, {link(c)});
        });
        const auto propertyValue = [this](const QString &met, const QString &signature, const QString &j) {
            method_name(U + u'.' + met, signature, true, [this, j](const auto &m) { respond(m); alter(m.path(), U, {{j, m.arguments().at(0)}}); signal(m.path(), U, u"Changed"_s, {}); });
        };
        propertyValue(u"SetRealName"_s, u"s"_s, u"RealName"_s);
        propertyValue(u"SetAccountType"_s, u"i"_s, u"AccountType"_s);
        propertyValue(u"SetAutomaticLogin"_s, u"b"_s, u"AutomaticLogin"_s);
        method_name(U + u".SetPassword"_s, u"ss"_s, true, [this](const auto &m) {
            // The real service would store a plain password as a broken hash
            if (!m.arguments().at(0).toString().startsWith(u'$'))
                return error(m, A + u".Error.Failed"_s, u"not encrypted"_s);
            respond(m);
        });
        method_name(U + u".SetIconFile"_s, u"s"_s, true, [this](const auto &m) {
            const QString sourceRef = m.arguments().at(0).toString();
            const QString goal = m_folder.filePath(m.path().section(u'/', -1));
            QFile::remove(goal);
            if (!sourceRef.isEmpty() && !QFile::copy(sourceRef, goal))
                return error(m, A + u".Error.Failed"_s, u"cannot read image"_s);
            respond(m);
            alter(m.path(), U, {{u"IconFile"_s, sourceRef.isEmpty() ? QString() : goal}});
            signal(m.path(), U, u"Changed"_s, {});
        });
    }
private:
    QString person(uint uid, const QString &login, const QString &name, int typ)
    {
        const QString c = C + u"/User%1"_s.arg(uid);
        objects[c][U] = {{u"Uid"_s, qulonglong(uid)}, {u"UserName"_s, login}, {u"RealName"_s, name}, {u"AccountType"_s, typ}, {u"IconFile"_s, QString()}, {u"AutomaticLogin"_s, false}, {u"SystemAccount"_s, false}, {u"LocalAccount"_s, true}, {u"HomeDirectory"_s, u"/home/"_s + login}};
        return c;
    }
    QTemporaryDir m_folder;
};

class FakeSystemd : public Replacement
{
public:
    FakeSystemd(const QString &shortName, const QVariantMap &properties) : Replacement(u"org.freedesktop."_s + shortName), path(u"/org/freedesktop/"_s + shortName) { objects[path][name] = properties; }
    void setter(const QString &met, const QString &signature, const QStringList &vl)
    {
        method_name(name + u'.' + met, signature, true, [this, vl](const auto &m) {
            if (!m.arguments().last().toBool())
                return error(m, u"org.freedesktop.DBus.Error.InteractiveAuthorizationRequired"_s, u"interactive=false"_s);
            QVariantMap n;
            for (int i = 0; i < vl.size(); ++i)
                n[vl[i]] = m.arguments().at(i);
            respond(m);
            alter(path, name, n);
        });
    }
    QString path;
};

class FakeHelper : public Replacement
{
public:
    FakeHelper() : Replacement(u"org.kde.localegenhelper"_s)
    {
        const QString R = u"org.kde.localegenhelper.LocaleGenHelper"_s;
        method_name(R + u".enableLocales"_s, u"as"_s, false, [this, R](const auto &m) {
            respond(m);
            const bool ne = rejecting;
            QTimer::singleShot(900, this, [this, R, ne, c = m.path()] { ne ? signal(c, R, u"error"_s, {u"Unauthorized to edit locale configuration file"_s}) : signal(c, R, u"success"_s, {}); });
        });
    }
};

QList<Replacement *> people()
{
    auto *language = new FakeSystemd(u"locale1"_s, {{u"Locale"_s, QStringList{u"LANG=en_US.UTF-8"_s}}, {u"X11Layout"_s, u"us"_s}, {u"X11Variant"_s, QString()}, {u"X11Model"_s, QString()}, {u"X11Options"_s, QString()}});
    language->setter(u"SetLocale"_s, u"asb"_s, {u"Locale"_s});
    language->setter(u"SetX11Keyboard"_s, u"ssssbb"_s, {u"X11Layout"_s, u"X11Model"_s, u"X11Variant"_s, u"X11Options"_s});
    auto *time = new FakeSystemd(u"timedate1"_s, {{u"Timezone"_s, u"Europe/Prague"_s}, {u"NTP"_s, true}, {u"CanNTP"_s, true}, {u"NTPSynchronized"_s, true}, {u"LocalRTC"_s, false}});
    time->setter(u"SetTimezone"_s, u"sb"_s, {u"Timezone"_s});
    time->setter(u"SetNTP"_s, u"bb"_s, {u"NTP"_s});
    time->setter(u"SetTime"_s, u"xbb"_s, {});
    auto *computer = new FakeSystemd(u"hostname1"_s, {{u"StaticHostname"_s, u"janin-notebook"_s}, {u"PrettyHostname"_s, u"Janin notebook"_s}, {u"HardwareVendor"_s, u"Lenovo"_s}, {u"HardwareModel"_s, u"ThinkPad T14 Gen 5"_s}, {u"Chassis"_s, u"laptop"_s}, {u"OperatingSystemPrettyName"_s, u"Ubuntu 26.04 LTS"_s}});
    computer->setter(u"SetPrettyHostname"_s, u"sb"_s, {u"PrettyHostname"_s});
    computer->setter(u"SetStaticHostname"_s, u"sb"_s, {u"StaticHostname"_s});
    return {new FakeAccounts, language, time, computer, new FakeHelper};
}
