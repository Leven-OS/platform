// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "time.h"
#include "beside.h"
#include <KCountry>
#include <KTimeZone>
#include <QCollator>
#include <QLocale>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <memory>
#include <unicode/locid.h>
#include <unicode/tznames.h>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

static const Bus::Goal Timedate{u"org.freedesktop.timedate1"_s, u"/org/freedesktop/timedate1"_s, u"org.freedesktop.timedate1"_s};

// Europe/Prague -> Praha, America/Argentina/Buenos_Aires -> Buenos Aires
static QString city(const QString &id)
{
    static const std::unique_ptr<const icu::TimeZoneNames> titles = [] {
        UErrorCode error = U_ZERO_ERROR;
        std::unique_ptr<const icu::TimeZoneNames> n(icu::TimeZoneNames::createInstance(icu::Locale(QLocale().name().toLatin1().constData()), error));
        return U_SUCCESS(error) ? std::move(n) : nullptr;
    }();
    icu::UnicodeString city;
    if (titles)
        titles->getExemplarLocationName(icu::UnicodeString(reinterpret_cast<const char16_t *>(id.utf16()), int(id.size())), city);
    return city.isEmpty() || city.isBogus() ? id.section(u'/', -1).replace(u'_', u' ') : QString::fromUtf16(city.getBuffer(), city.length());
}

static QString offset(const QTimeZone &z)
{
    const int s = z.offsetFromUtc(QDateTime::currentDateTimeUtc()), m = qAbs(s) / 60;
    return u"UTC%1%2%3"_s.arg(s < 0 ? u"−"_s : u"+"_s).arg(m / 60).arg(m % 60 ? u":%1"_s.arg(m % 60, 2, 10, QChar(u'0')) : QString());
}

Cas::Cas(QObject *parent) : QObject(parent)
{
    m_query.setInterval(20s);
    connect(&m_query, &QTimer::timeout, this, &Cas::load);
    m_query.start();
    Bus::watch(this, Timedate.service, [this](bool isHere) {
        if (isHere)
            load();
    });
    QDBusConnection::systemBus().connect(Timedate.service, Timedate.path, u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this, SLOT(load()));
    beside(this, [] {
        QVariantList everything;
        for (const auto &id : QTimeZone::availableTimeZoneIds()) {
            const QString s = QString::fromLatin1(id);
            // Only continent/city, abbreviations and old names would confuse
            static const QStringList continents{u"Africa"_s, u"America"_s, u"Antarctica"_s, u"Arctic"_s, u"Asia"_s, u"Atlantic"_s, u"Australia"_s, u"Europe"_s, u"Indian"_s, u"Pacific"_s};
            if (!continents.contains(s.section(u'/', 0, 0)) || !s.contains(u'/'))
                continue;
            const QString country = KTimeZone::country(id.constData()).name();
            if (country.isEmpty())
                continue;
            everything << QVariantMap{{u"id"_s, s}, {u"label"_s, city(s)}, {u"description"_s, u"%1, %2"_s.arg(country, offset(QTimeZone(id)))}};
        }
        QCollator sorting;
        std::sort(everything.begin(), everything.end(), [&](const QVariant &a, const QVariant &b) { return sorting.compare(a.toMap()[u"label"_s].toString(), b.toMap()[u"label"_s].toString()) < 0; });
        return everything;
    }, [this](const QVariantList &everything) {
        m_timezones = everything;
        Q_EMIT changed();
    });
}

void Cas::load()
{
    Bus::read(this, Timedate, [this](const QVariantMap &v, bool success) {
        m_loaded = true;
        m_isRunning = success;
        m_timezone = success ? v[u"Timezone"_s].toString() : QString::fromLatin1(QTimeZone::systemTimeZoneId());
        m_automatic = v[u"NTP"_s].toBool();
        m_canBeAutomatic = v[u"CanNTP"_s].toBool();
        m_aligned = v[u"NTPSynchronized"_s].toBool();
        Q_EMIT changed();
    });
}

QString Cas::timezoneTitle() const
{
    const QTimeZone z(m_timezone.toLatin1());
    if (!z.isValid())
        return m_timezone;
    const QString country = KTimeZone::country(m_timezone.toLatin1().constData()).name();
    return country.isEmpty() ? u"%1, %2"_s.arg(city(m_timezone), offset(z)) : u"%1, %2, %3"_s.arg(city(m_timezone), country, offset(z));
}

static QDateTime ted(const QString &timezone)
{
    const QTimeZone z(timezone.toLatin1());
    return z.isValid() ? QDateTime::currentDateTimeUtc().toTimeZone(z) : QDateTime::currentDateTime();
}

QString Cas::clock() const { return QLocale::system().toString(ted(m_timezone).time(), QLocale::ShortFormat); }
QString Cas::dayDate() const { return QLocale::system().toString(ted(m_timezone).date(), QLocale::LongFormat); }

static QDate readDate(const QString &text)
{
    const QLocale l = QLocale::system();
    const QString without = QString(text).remove(u' ');
    for (const QString &tvar : {l.dateFormat(QLocale::ShortFormat).remove(u' ').replace(u"yyyy"_s, u"yy"_s).replace(u"yy"_s, u"yyyy"_s), u"yyyy-M-d"_s})
        if (const QDate d = QDate::fromString(without, QString(tvar).replace(u"dd"_s, u"d"_s).replace(u"MM"_s, u"M"_s)); d.isValid() && d.year() >= 2000 && d.year() < 2100)
            return d;
    return {};
}

static QTime readTime(const QString &text)
{
    const QString t = text.trimmed();
    for (const auto &tvar : {u"H:mm"_s, u"H.mm"_s, u"h:mm AP"_s, u"H:mm:ss"_s})
        if (const QTime c = QTime::fromString(t, tvar); c.isValid())
            return c;
    return QLocale::system().toTime(t, QLocale::ShortFormat);
}

QString Cas::dateForField()
{
    const QLocale l = QLocale::system();
    return l.toString(QDate::currentDate(), l.dateFormat(QLocale::ShortFormat).replace(u"yyyy"_s, u"yy"_s).replace(u"yy"_s, u"yyyy"_s));
}
QString Cas::timeForField() { return QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat); }
bool Cas::isDateValid(const QString &text) { return readDate(text).isValid(); }
bool Cas::isTimeValid(const QString &text) { return readTime(text).isValid(); }

void Cas::alter(const QString &method_name, const QVariantList &values, const QString &error)
{
    m_error.clear();
    Q_EMIT changed();
    // trailing true = may prompt for the admin password
    Bus::call(this, Timedate, method_name, values + QVariantList{true}, [this, error](const QDBusMessage &o) {
        if (Bus::failed(o))
            m_error = error + u' ' + Bus::proc(o);
        load();
    });
}

void Cas::setTimezone(const QString &id) { alter(u"SetTimezone"_s, {id}, tr("The time zone couldn't be changed.")); }

void Cas::setAutomatic(bool yes) { alter(u"SetNTP"_s, {yes}, tr("Automatic time couldn't be switched.")); }

void Cas::setManually(const QString &dayDate, const QString &time)
{
    const QDate d = readDate(dayDate);
    const QTime c = readTime(time);
    const QTimeZone z(m_timezone.toLatin1());
    if (!d.isValid() || !c.isValid())
        return;
    const QDateTime when(d, c, z.isValid() ? z : QTimeZone::systemTimeZone());
    // Microseconds since 1970, false = absolute time, not an offset
    alter(u"SetTime"_s, {qlonglong(when.toMSecsSinceEpoch() * 1000), false}, tr("The time couldn't be set."));
}
