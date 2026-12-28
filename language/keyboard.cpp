// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "keyboard.h"
#include "beside.h"
#include <KConfigGroup>
#include <KSharedConfig>
#include <QCollator>
#include <QDBusConnection>
#include <QFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <libintl.h>

using namespace Qt::StringLiterals;

static const Bus::Goal Locale1{u"org.freedesktop.locale1"_s, u"/org/freedesktop/locale1"_s, u"org.freedesktop.locale1"_s};

static KSharedConfig::Ptr file() { return KSharedConfig::openConfig(u"kxkbrc"_s, KConfig::NoGlobals); }
static KSharedConfig::Ptr inputFile() { return KSharedConfig::openConfig(u"kcminputrc"_s, KConfig::NoGlobals); }
static const QVariantMap TypingDefaults{{u"repeats"_s, true}, {u"delay"_s, 600}, {u"rate"_s, 25}, {u"numLock"_s, u"2"_s}, {u"caps"_s, QString()}, {u"compose"_s, QString()}, {u"perWindow"_s, false}};
static bool isCaps(const QString &option) { return option.startsWith("caps:"_L1) || option == "ctrl:nocaps"_L1; }
static bool isCompose(const QString &option) { return option.startsWith("compose:"_L1); }
static QString arrangement(const QString &id) { return id.section(u'(', 0, 0); }
static QString variant(const QString &id) { return id.section(u'(', 1).remove(u')'); }

// "cz,us" and "qwerty," -> cz(qwerty), us
static QStringList join(const QString &arrangement, const QString &variants)
{
    QStringList s;
    const auto r = arrangement.split(u',', Qt::SkipEmptyParts), v = variants.split(u',');
    for (qsizetype i = 0; i < r.size(); ++i)
        s << (v.value(i).isEmpty() ? r[i] : u"%1(%2)"_s.arg(r[i], v[i]));
    return s;
}

using Titles = QMap<QString, QString>;

// Layout names and translations shipped by xkeyboard-config
static Titles loadTitles()
{
    Titles n;
    QFile f(u"/usr/share/X11/xkb/rules/evdev.xml"_s);
    if (!f.open(QIODevice::ReadOnly))
        return n;
    bind_textdomain_codeset("xkeyboard-config", "UTF-8");
    QXmlStreamReader x(&f);
    QString main, name;
    bool variant = false;
    while (!x.atEnd()) {
        x.readNext();
        if (x.isEndElement() && x.name() == "variant"_L1)
            variant = false;
        if (x.isEndElement() && x.name() == "layoutList"_L1)
            break;
        if (!x.isStartElement())
            continue;
        if (x.name() == "layout"_L1)
            main.clear();
        else if (x.name() == "variant"_L1)
            variant = true;
        else if (x.name() == "name"_L1) {
            name = x.readElementText();
            if (!variant)
                main = name;
        } else if (x.name() == "description"_L1 && !main.isEmpty()) {
            const QByteArray description = x.readElementText().toUtf8();
            n[variant ? u"%1(%2)"_s.arg(main, name) : main] = QString::fromUtf8(dgettext("xkeyboard-config", description.constData()));
        }
    }
    return n;
}

Keyboard::Keyboard(QObject *parent) : QObject(parent)
{
    load();
    Bus::watch(this, Locale1.service, [this](bool isHere) { if (isHere) loadSystem(); });
    QDBusConnection::systemBus().connect(Locale1.service, Locale1.path, u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this, SLOT(loadSystem()));
    beside(this, loadTitles, [this](const Titles &n) {
        m_titles = n;
        m_allLayouts.clear();
        for (auto it = n.cbegin(); it != n.cend(); ++it)
            m_allLayouts << QVariantMap{{u"id"_s, it.key()}, {u"label"_s, it.value()}};
        QCollator sorting;
        std::sort(m_allLayouts.begin(), m_allLayouts.end(), [&](const QVariant &a, const QVariant &b) { return sorting.compare(a.toMap()[u"label"_s].toString(), b.toMap()[u"label"_s].toString()) < 0; });
        Q_EMIT changed();
    });
}

void Keyboard::load()
{
    const auto g = file()->group(u"Layout"_s);
    m_picked = join(g.readEntry("LayoutList"), g.readEntry("VariantList"));
    m_hotkey.clear();
    m_otherOptions.clear();
    m_perWindow = g.readEntry("SwitchMode", u"Global"_s) == "Window"_L1;
    for (const auto &v : g.readEntry("Options").split(u',', Qt::SkipEmptyParts)) {
        if (v.startsWith("grp:"_L1) && m_hotkey.isEmpty())
            m_hotkey = v;
        else
            m_otherOptions << v;
    }
    Q_EMIT changed();
}

void Keyboard::loadSystem()
{
    Bus::read(this, Locale1, [this](const QVariantMap &v, bool success) {
        m_systemRunning = success;
        m_system = join(v[u"X11Layout"_s].toString(), v[u"X11Variant"_s].toString());
        if (m_picked.isEmpty())
            m_picked = m_system.isEmpty() ? QStringList{u"us"_s} : m_system;
        Q_EMIT changed();
    });
}

QString Keyboard::label(const QString &id) const { return m_titles.value(id, id); }

QVariantList Keyboard::picked() const
{
    QVariantList s;
    for (const auto &id : m_picked)
        s << QVariantMap{{u"id"_s, id}, {u"label"_s, label(id)}};
    return s;
}

void Keyboard::save()
{
    QStringList r, v;
    for (const auto &id : std::as_const(m_picked)) {
        r << arrangement(id);
        v << variant(id);
    }
    auto g = file()->group(u"Layout"_s);
    // The notification is for KConfigWatcher inside KWin
    g.writeEntry("LayoutList", r.join(u','), KConfig::Notify);
    g.writeEntry("VariantList", v.join(u','), KConfig::Notify);
    g.writeEntry("DisplayNames", QString(u","_s).repeated(r.size() - 1), KConfig::Notify);
    g.writeEntry("Use", true, KConfig::Notify);
    g.writeEntry("ResetOldOptions", true, KConfig::Notify);
    g.writeEntry("Options", (m_otherOptions + (m_hotkey.isEmpty() ? QStringList() : QStringList{m_hotkey})).join(u','), KConfig::Notify);
    g.writeEntry("SwitchMode", m_perWindow ? u"Window"_s : u"Global"_s, KConfig::Notify);
    m_error = file()->sync() ? QString() : tr("The settings couldn't be saved to the disk.");
    QDBusConnection::sessionBus().send(QDBusMessage::createSignal(u"/Layouts"_s, u"org.kde.keyboard"_s, u"reloadConfig"_s));
    Q_EMIT changed();
}

QVariantMap Keyboard::typing() const
{
    const auto g = inputFile()->group(u"Keyboard"_s);
    QVariantMap s = TypingDefaults;
    s[u"repeats"_s] = g.readEntry("KeyRepeat", u"repeat"_s) != "nothing"_L1;
    s[u"delay"_s] = g.readEntry("RepeatDelay", 600);
    s[u"rate"_s] = qRound(g.readEntry("RepeatRate", 25.0));
    s[u"numLock"_s] = g.readEntry("NumLock", u"2"_s);
    for (const auto &v : m_otherOptions) {
        if (isCaps(v))
            s[u"caps"_s] = v;
        else if (isCompose(v))
            s[u"compose"_s] = v;
    }
    s[u"perWindow"_s] = m_perWindow;
    return s;
}

int Keyboard::typingChanges() const
{
    const auto now = typing();
    int n = 0;
    for (auto it = now.cbegin(); it != now.cend(); ++it)
        n += it.value().toString() != TypingDefaults[it.key()].toString();
    return n;
}

void Keyboard::setTyping(const QString &name, const QVariant &value)
{
    if (name == "caps"_L1 || name == "compose"_L1) {
        m_otherOptions.removeIf(name == "caps"_L1 ? isCaps : isCompose);
        if (!value.toString().isEmpty())
            m_otherOptions << value.toString();
        save();
        return;
    }
    if (name == "perWindow"_L1) {
        m_perWindow = value.toBool();
        save();
        return;
    }
    auto g = inputFile()->group(u"Keyboard"_s);
    if (name == "repeats"_L1)
        g.writeEntry("KeyRepeat", value.toBool() ? u"repeat"_s : u"nothing"_s, KConfig::Notify);
    else if (name == "delay"_L1)
        g.writeEntry("RepeatDelay", value.toInt(), KConfig::Notify);
    else if (name == "rate"_L1)
        g.writeEntry("RepeatRate", value.toInt(), KConfig::Notify);
    else if (name == "numLock"_L1)
        g.writeEntry("NumLock", value.toString(), KConfig::Notify);
    m_error = inputFile()->sync() ? QString() : tr("The settings couldn't be saved to the disk.");
    Q_EMIT changed();
}

void Keyboard::restoreTyping()
{
    const auto now = typing();
    for (auto it = TypingDefaults.cbegin(); it != TypingDefaults.cend(); ++it)
        if (now[it.key()].toString() != it.value().toString())
            setTyping(it.key(), it.value());
}

void Keyboard::selection(const QString &id)
{
    m_picked = {id};
    save();
}

void Keyboard::add(const QString &id)
{
    if (m_picked.contains(id) || m_picked.size() >= Most)
        return;
    m_picked << id;
    if (m_picked.size() == 2 && m_hotkey.isEmpty())
        m_hotkey = u"grp:alt_shift_toggle"_s;
    save();
}

void Keyboard::remove(int i)
{
    if (i < 0 || i >= m_picked.size() || m_picked.size() < 2)
        return;
    m_picked.removeAt(i);
    save();
}

void Keyboard::offset(int i, int o)
{
    if (i < 0 || i >= m_picked.size() || i + o < 0 || i + o >= m_picked.size())
        return;
    m_picked.move(i, i + o);
    save();
}

void Keyboard::setShortcut(const QString &hotkey)
{
    m_hotkey = hotkey;
    save();
}

void Keyboard::setSystem()
{
    QStringList r, v;
    for (const auto &id : std::as_const(m_picked)) {
        r << arrangement(id);
        v << variant(id);
    }
    m_error.clear();
    // convert = also set the text console
    Bus::call(this, Locale1, u"SetX11Keyboard"_s, {r.join(u','), QString(), v.join(u','), m_hotkey, true, true}, [this](const QDBusMessage &o) {
        if (Bus::failed(o))
            m_error = tr("The keyboard of the sign-in screen couldn't be changed.") + u' ' + Bus::proc(o);
        loadSystem();
    });
}
