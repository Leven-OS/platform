// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backlight.h"
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {
const QString Service = u"org.kde.ScreenBrightness"_s, Path = u"/org/kde/ScreenBrightness"_s, Properties = u"org.freedesktop.DBus.Properties"_s;

QDBusPendingCallWatcher *readAll(const QString &path, const QString &iface, QObject *parent)
{
    auto m = QDBusMessage::createMethodCall(Service, path, Properties, u"GetAll"_s);
    m << iface;
    return new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), parent);
}
}

Backlight::Backlight(QObject *parent)
    : QObject(parent)
{
    auto bus = QDBusConnection::sessionBus();
    for (const auto &name : {u"DisplayAdded"_s, u"DisplayRemoved"_s, u"BrightnessRangeChanged"_s})
        bus.connect(Service, Path, Service, name, this, SLOT(load()));
    bus.connect(Service, Path, Service, u"BrightnessChanged"_s, this, SLOT(follow(QDBusMessage)));
    // PowerDevil may start after us
    bus.connect(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s, u"NameOwnerChanged"_s, {Service}, {}, this, SLOT(load()));
    load();
}

QVariantList Backlight::displays() const
{
    QVariantList list;
    for (const auto &d : m_displays)
        list << QVariantMap{{u"id"_s, d.id}, {u"label"_s, d.label}, {u"percent"_s, qRound(d.value * 100.0 / d.max)}};
    return list;
}

void Backlight::load()
{
    const int round = ++m_round;
    auto *w = readAll(Path, Service, this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, round] {
        const QDBusPendingReply<QVariantMap> r = *w;
        w->deleteLater();
        if (round != m_round)
            return;
        const QStringList ids = r.isError() ? QStringList() : r.value().value(u"DisplaysDBusNames"_s).toStringList();
        if (m_displays.removeIf([&](const Display &d) { return !ids.contains(d.id); }))
            Q_EMIT changed();
        for (const QString &id : ids) {
            auto *one = readAll(Path + u'/' + id, Service + u".Display"_s, this);
            connect(one, &QDBusPendingCallWatcher::finished, this, [this, one, id, round] {
                const QDBusPendingReply<QVariantMap> v = *one;
                one->deleteLater();
                if (round != m_round || v.isError())
                    return;
                const QVariantMap p = v.value();
                place({id, p.value(u"Label"_s).toString(), p.value(u"IsInternal"_s).toBool(), p.value(u"Brightness"_s).toInt(), p.value(u"MaxBrightness"_s).toInt()});
            });
        }
    });
}

void Backlight::place(const Display &display)
{
    if (display.max <= 0)
        return;
    m_displays.removeIf([&](const Display &d) { return d.id == display.id; });
    m_displays << display;
    std::sort(m_displays.begin(), m_displays.end(), [](const Display &a, const Display &b) { return a.internal != b.internal ? a.internal : a.id < b.id; });
    Q_EMIT changed();
}

void Backlight::follow(const QDBusMessage &signal)
{
    const auto a = signal.arguments();
    for (auto &d : m_displays)
        if (d.id == a.value(0).toString() && d.value != a.value(1).toInt()) {
            d.value = a.value(1).toInt();
            Q_EMIT changed();
        }
}

void Backlight::set(const QString &id, int percent)
{
    for (auto &d : m_displays)
        if (d.id == id) {
            d.value = qRound(std::clamp(percent, 0, 100) * d.max / 100.0);
            auto m = QDBusMessage::createMethodCall(Service, Path + u'/' + id, Service + u".Display"_s, u"SetBrightness"_s);
            // 1: without the on-screen indicator, the slider shows the value
            m << d.value << uint(1);
            QDBusConnection::sessionBus().asyncCall(m);
            Q_EMIT changed();
        }
}

void Backlight::setAll(int percent)
{
    for (const auto &d : std::as_const(m_displays))
        set(d.id, percent);
}
