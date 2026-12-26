// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "links.h"
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace Calendar {
namespace {
QString path(const QString &folder, const QString &id, const char *suffix) { return linkFolder(folder) + u'/' + id + QLatin1String(suffix); }
QString time(const QDateTime &t) { return t.toUTC().toString(Qt::ISODate); }
QDateTime time(const QJsonValue &v) { return QDateTime::fromString(v.toString(), Qt::ISODate); }
bool write(const QString &destination, const QByteArray &co)
{
    QSaveFile f(destination);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    return f.write(co) == co.size() && f.commit();
}
std::optional<LinkItem> read(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const auto o = QJsonDocument::fromJson(f.readAll()).object();
    LinkItem v{QFileInfo(file).completeBaseName(), o["label"_L1].toString(), o["address"_L1].toString(), o["tint"_L1].toString(), o["concealed"_L1].toBool(), time(o["remindFrom"_L1]),
            time(o["downloaded"_L1]), time(o["attempted"_L1]), o["error"_L1].toString(), o["etag"_L1].toString().toLatin1(), o["changed"_L1].toString().toLatin1()};
    return v.address.isEmpty() ? std::nullopt : std::optional(v);
}
bool writeDescription(const QString &folder, const LinkItem &o)
{
    return write(path(folder, o.id, ".json"), QJsonDocument(QJsonObject{{u"label"_s, o.label}, {u"address"_s, o.address}, {u"tint"_s, o.tint}, {u"concealed"_s, o.concealed}, {u"remindFrom"_s, time(o.remindFrom)},
        {u"downloaded"_s, time(o.downloaded)}, {u"attempted"_s, time(o.attempted)}, {u"error"_s, o.error}, {u"etag"_s, QString::fromLatin1(o.etag)}, {u"changed"_s, QString::fromLatin1(o.changed)}}).toJson());
}
}

QString linkFolder(const QString &folder) { return folder + u"/links"_s; }

QList<LinkItem> links(const QString &folder)
{
    QList<LinkItem> v;
    for (const auto &i : QDir(linkFolder(folder)).entryInfoList({u"*.json"_s}, QDir::Files))
        if (const auto o = read(i.filePath()))
            v << *o;
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return std::pair(a.label.toLower(), a.id) < std::pair(b.label.toLower(), b.id); });
    return v;
}

bool saveLink(const QString &folder, const LinkItem &o) { return QDir().mkpath(linkFolder(folder)) && writeDescription(folder, o); }

bool editLink(const QString &folder, const QString &id, const std::function<void(LinkItem &)> &modify, const QByteArray &ics)
{
    // Both the app and the background download change the description
    QLockFile lockscreen(linkFolder(folder) + u"/.lockscreen"_s);
    if (!lockscreen.tryLock(3000))
        return false;
    auto o = read(path(folder, id, ".json"));
    if (!o || (!ics.isEmpty() && !write(path(folder, id, ".ics"), ics)))
        return false;
    modify(*o);
    return writeDescription(folder, *o);
}

bool eraseLink(const QString &folder, const QString &id)
{
    QLockFile lockscreen(linkFolder(folder) + u"/.lockscreen"_s);
    if (!lockscreen.tryLock(3000) || !QFile::remove(path(folder, id, ".json")))
        return false;
    QFile::remove(path(folder, id, ".ics"));
    return true;
}

QUrl calendarAddress(const QString &text)
{
    QString t = text.trimmed();
    if (t.contains(QRegularExpression(u"\\s"_s)))
        return {};
    static const QRegularExpression withScheme(u"^([a-z][a-z0-9+.-]*)://"_s, QRegularExpression::CaseInsensitiveOption);
    const auto m = withScheme.match(t);
    if (!m.hasMatch())
        t.prepend(u"https://"_s);
    else if (const auto s = m.captured(1).toLower(); s == u"webcal"_s || s == u"webcals"_s)
        t.replace(0, m.capturedLength(), t.contains(QRegularExpression(u"://(localhost|127\\.0\\.0\\.1)[:/]"_s)) ? u"http://"_s : u"https://"_s);
    else if (s != u"http"_s && s != u"https"_s)
        return {};
    QUrl u(t, QUrl::StrictMode);
    const QString h = u.host();
    const bool here = h == u"localhost"_s || h == u"127.0.0.1"_s;
    if (!u.isValid() || !(here || h.contains(u'.')) || (u.path().size() < 2 && !u.hasQuery()))
        return {};
    // A secret link must not go over the network unencrypted
    if (u.scheme() == u"http"_s && !here) {
        u.setScheme(u"https"_s);
        if (u.port() == 80)
            u.setPort(-1);
    }
    return u;
}

bool isCalendar(const QByteArray &ics)
{
    const auto t = ics.trimmed();
    return (t.startsWith("BEGIN:VCALENDAR") || t.startsWith("\xEF\xBB\xBF" "BEGIN:VCALENDAR")) && t.endsWith("END:VCALENDAR");
}

QString calendarTitle(const QByteArray &ics)
{
    // The name is in the header, long lines continue after a space
    QString head = QString::fromUtf8(ics.first(qMin(ics.size(), qsizetype(16384))));
    head.remove(QRegularExpression(u"\\r?\\n[ \\t]"_s));
    static const QRegularExpression name(u"^(?:X-WR-CALNAME|NAME)(?:;[^:\\r\\n]*)?:([^\\r\\n]+)"_s, QRegularExpression::MultilineOption);
    QString v = name.match(head).captured(1);
    v.replace(u"\\n"_s, u" "_s, Qt::CaseInsensitive);
    v.replace(QRegularExpression(u"\\\\(.)"_s), u"\\1"_s);
    return v.simplified().left(80);
}
}
