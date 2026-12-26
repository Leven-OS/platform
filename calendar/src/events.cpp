// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "events.h"
#include <KCalendarCore/ICalFormat>
#include <KCalendarCore/OccurrenceIterator>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace KCalendarCore;

namespace Calendar {
namespace {
constexpr int MaxUndo = 50;
constexpr qint64 MaxFile = 20 << 20;

MemoryCalendar::Ptr newCalendar() { return MemoryCalendar::Ptr(new MemoryCalendar(QTimeZone::systemTimeZone())); }
Event::Ptr duplicate(const Event::Ptr &e) { return Event::Ptr(static_cast<Event *>(e->clone())); }
QByteArray text(const MemoryCalendar::Ptr &k)
{
    ICalFormat f;
    return f.toString(k.staticCast<KCalendarCore::Calendar>()).toUtf8();
}
bool load(const MemoryCalendar::Ptr &k, const QByteArray &ics)
{
    ICalFormat f;
    return f.fromRawString(k.staticCast<KCalendarCore::Calendar>(), ics);
}
Event::Ptr series(const MemoryCalendar::Ptr &k)
{
    const auto everything = k->rawEvents();
    for (const auto &e : everything)
        if (!e->hasRecurrenceId())
            return e;
    return everything.isEmpty() ? Event::Ptr() : everything.first();
}
QDateTime localTime(const QDateTime &t, bool allDay) { return allDay ? t.date().startOfDay() : t.toLocalTime(); }
QDateTime end(const Event::Ptr &e) { return e->hasEndDate() ? e->dtEnd() : e->dtStart(); }

// A day missing in some months becomes the last one there
QList<int> monthDays(int den)
{
    QList<int> v;
    for (int d = qMin(den, 28); d <= den; ++d)
        v << d;
    return v;
}
void setRecurrence(const Event::Ptr &e, Assignment::Recurrence o, const QDate &end)
{
    e->clearRecurrence();
    if (o == Assignment::Never)
        return;
    auto *r = e->recurrence();
    const QDate d = e->dtStart().date();
    const auto byDay = [&] {
        if (d.day() <= 28)
            return;
        auto *p = r->defaultRRule(true);
        p->setByMonthDays(monthDays(d.day()));
        p->setBySetPos({-1});
    };
    switch (o) {
    case Assignment::Daily: r->setDaily(1); break;
    case Assignment::Weekly: r->setWeekly(1); break;
    case Assignment::Fortnightly: r->setWeekly(2); break;
    case Assignment::Monthly: r->setMonthly(1); byDay(); break;
    case Assignment::Yearly:
        r->setYearly(1);
        if (d.month() == 2 && d.day() == 29) {
            r->defaultRRule(true)->setByMonths({2});
            byDay();
        }
        break;
    default: break;
    }
    if (end.isValid())
        r->setEndDate(end);
}
Assignment::Recurrence recurrence(const Event::Ptr &e)
{
    if (!e->recurs())
        return Assignment::Never;
    const auto *r = e->recurrence();
    const auto rules = r->rRules();
    if (rules.size() != 1 || !r->rDates().isEmpty() || !r->rDateTimes().isEmpty() || !r->exRules().isEmpty())
        return Assignment::Custom;
    const auto *p = rules.first();
    const QDate d = e->dtStart().date();
    if (!p->byHours().isEmpty() || !p->byMinutes().isEmpty() || !p->byYearDays().isEmpty() || !p->byWeekNumbers().isEmpty())
        return Assignment::Custom;
    const bool replacement = p->bySetPos() == QList<int>{-1} && p->byMonthDays() == monthDays(d.day());
    const bool den = replacement || (p->bySetPos().isEmpty() && (p->byMonthDays().isEmpty() || p->byMonthDays() == QList<int>{d.day()}));
    const auto days = p->byDays();
    const bool likeBegin = days.isEmpty() || (days.size() == 1 && days[0].pos() == 0 && days[0].day() == d.dayOfWeek());
    const bool month = p->byMonths().isEmpty() || p->byMonths() == QList<int>{d.month()};
    const auto f = p->frequency();
    switch (p->recurrenceType()) {
    case RecurrenceRule::rDaily: return f == 1 && days.isEmpty() && p->byMonthDays().isEmpty() && p->byMonths().isEmpty() ? Assignment::Daily : Assignment::Custom;
    case RecurrenceRule::rWeekly: return f <= 2 && likeBegin && p->byMonths().isEmpty() ? (f == 1 ? Assignment::Weekly : Assignment::Fortnightly) : Assignment::Custom;
    case RecurrenceRule::rMonthly: return f == 1 && days.isEmpty() && den && p->byMonths().isEmpty() ? Assignment::Monthly : Assignment::Custom;
    case RecurrenceRule::rYearly: return f == 1 && days.isEmpty() && den && month ? Assignment::Yearly : Assignment::Custom;
    default: return Assignment::Custom;
    }
}
QDate repeatUntil(const Event::Ptr &e)
{
    const auto p = e->recurs() ? e->recurrence()->rRules() : RecurrenceRule::List();
    return p.size() == 1 && p.first()->duration() != -1 ? e->recurrence()->endDate() : QDate();
}

// Seconds from start; all-day alarms shift by whole days
qint64 alarmOffset(const Alarm::Ptr &a, bool allDay)
{
    const qint64 s = a->startOffset().asSeconds();
    if (!allDay || s % 86400 != 0)
        return s;
    return s == 0 ? -WeekDayCount * 60 : s + 18 * 3600;
}
int reminder(const Event::Ptr &e)
{
    for (const auto &a : e->alarms())
        if (a->enabled() && a->type() != Alarm::Email && !a->hasTime() && !a->hasEndOffset())
            return int(-alarmOffset(a, e->allDay()) / 60);
    return NoReminder;
}
void setReminder(const Event::Ptr &e, int minutes)
{
    e->clearAlarms();
    if (minutes == NoReminder)
        return;
    const auto a = e->newAlarm();
    a->setDisplayAlarm(e->summary());
    a->setStartOffset(Duration(-minutes * 60));
    a->setEnabled(true);
}
// Keep a foreign zone; ours and UTC get a zone name so DST does not shift them
QDateTime toTimezone(const QDateTime &t, const QDateTime &pattern)
{
    const QTimeZone here = QTimeZone::systemTimeZone();
    const QTimeZone p = pattern.isValid() && pattern.timeSpec() == Qt::TimeZone && pattern.timeZone() != QTimeZone::utc() ? pattern.timeZone() : here;
    return p == here ? QDateTime(t.date(), t.time(), here) : t.toTimeZone(p);
}
void setTime(const Event::Ptr &e, const Assignment &z)
{
    const auto pattern = e->allDay() ? QDateTime() : e->dtStart();
    e->setAllDay(z.allDay);
    if (z.allDay) {
        e->setDtStart(z.od.date().startOfDay());
        e->setDtEnd(qMax(z.od.date(), z.to_.date()).startOfDay());
    } else {
        e->setDtStart(toTimezone(z.od, pattern));
        e->setDtEnd(toTimezone(qMax(z.od, z.to_), pattern));
    }
}
void setTexts(const Event::Ptr &e, const Assignment &z)
{
    if (e->summary() != z.label)
        e->setSummary(z.label);
    if (e->location() != z.spot)
        e->setLocation(z.spot);
    if (e->description() != z.note)
        e->setDescription(z.note);
    if (reminder(e) != z.remind)
        setReminder(e, z.remind);
}
void markChange(const Event::Ptr &e)
{
    e->setLastModified(QDateTime::currentDateTimeUtc());
    e->setRevision(e->revision() + 1);
}
// Occurrence comes in local time, the file needs the series zone
QDateTime inSeriesTimezone(const QDateTime &t, const Event::Ptr &r)
{
    if (!t.isValid())
        return t;
    if (r->allDay())
        return t.date().startOfDay();
    const auto z = r->dtStart();
    return z.timeSpec() == Qt::TimeZone ? t.toTimeZone(z.timeZone()) : z.timeSpec() == Qt::UTC ? t.toUTC() : t.toLocalTime();
}
Event::Ptr exception(const MemoryCalendar::Ptr &k, const QDateTime &original)
{
    for (const auto &e : k->rawEvents())
        if (e->hasRecurrenceId() && (e->recurrenceId() == original || (e->allDay() && e->recurrenceId().date() == original.date())))
            return e;
    return {};
}
// Splits a calendar as stored: a series with its exceptions
std::map<QString, MemoryCalendar::Ptr> byUid(const MemoryCalendar::Ptr &k)
{
    std::map<QString, MemoryCalendar::Ptr> v;
    for (const auto &e : k->rawEvents()) {
        if (!e->dtStart().isValid())
            continue;
        auto &x = v[e->uid()];
        if (!x)
            x = newCalendar();
        x->addEvent(duplicate(e));
    }
    return v;
}
QString withoutDiacritics(const QString &t)
{
    QString v;
    for (const QChar z : t.normalized(QString::NormalizationForm_D))
        if (z.category() != QChar::Mark_NonSpacing)
            v += z.toLower();
    return v;
}
}

QString Events::defaultFolder() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/" PROJECT_ID "/calendar"_s; }

Events::Events(const QString &folder) : m_folder(folder)
{
    CalFormat::setApplication(u"Calendar"_s, u"-//" PROJECT_ID "//Calendar//CS"_s);
    load();
}

void Events::load()
{
    m_files.clear();
    m_brokenNotice.clear();
    m_fingerprints.clear();
    const auto names = QDir(m_folder).entryList({u"*.ics"_s}, QDir::Files, QDir::Name);
    for (const auto &j : names)
        loadOne(j);
    loadLinks();
}

// Link descriptions are always read, a large calendar only when changed
bool Events::loadLinks()
{
    QHash<QString, Fingerprint> fingerprints;
    for (const auto &i : QDir(linkFolder(m_folder)).entryInfoList({u"*.json"_s, u"*.ics"_s}, QDir::Files))
        fingerprints.insert(i.fileName(), {i.lastModified(), i.size()});
    if (fingerprints == m_linkFingerprints)
        return false;
    m_linkFingerprints = fingerprints;
    m_links = Calendar::links(m_folder);
    QHash<QString, Foreign> newer;
    for (const auto &o : std::as_const(m_links)) {
        const auto fingerprint = fingerprints.value(o.id + u".ics"_s);
        if (const auto i = m_foreign.constFind(o.id); i != m_foreign.cend() && i->fingerprint == fingerprint) {
            newer.insert(o.id, *i);
            continue;
        }
        Foreign c{fingerprint, {}};
        QFile f(linkFolder(m_folder) + u'/' + o.id + u".ics"_s);
        const auto k = newCalendar();
        if (f.size() <= MaxCalendar && f.open(QIODevice::ReadOnly) && Calendar::load(k, f.readAll()))
            for (const auto &[uid, cal] : byUid(k))
                if (FileEntry s{{}, {}, cal, {}, {}, o.id}; supplementSpan(s))
                    c.events << s;
        newer.insert(o.id, c);
    }
    m_foreign = newer;
    return true;
}

QList<const Events::FileEntry *> Events::allItems() const
{
    const auto age = [](const FileEntry &s) { const auto e = series(s.cal); return std::pair(e->revision(), e->lastModified()); };
    QList<const FileEntry *> v;
    // The same meeting in several calendars or imported earlier: the newer wins
    QSet<QString> installed;
    for (const auto &o : m_links) {
        if (o.concealed)
            continue;
        const auto c = m_foreign.constFind(o.id);
        if (c == m_foreign.cend())
            continue;
        for (const auto &s : c->events) {
            const QString uid = series(s.cal)->uid();
            const auto mine = m_files.constFind(uid);
            if (installed.contains(uid) || (mine != m_files.cend() && age(*mine) >= age(s)))
                continue;
            installed.insert(uid);
            v << &s;
        }
    }
    for (auto i = m_files.cbegin(); i != m_files.cend(); ++i)
        if (!installed.contains(i.key()))
            v << &*i;
    return v;
}

bool Events::restore()
{
    const bool links = loadLinks();
    const auto info = QDir(m_folder).entryInfoList({u"*.ics"_s}, QDir::Files, QDir::Name);
    QStringList changedOnes;
    for (const auto &i : info)
        if (m_fingerprints.value(i.fileName()) != std::pair(i.lastModified(), i.size()))
            changedOnes << i.fileName();
    if (info.size() < m_fingerprints.size() + std::count_if(changedOnes.cbegin(), changedOnes.cend(), [&](const auto &j) { return !m_fingerprints.contains(j); })) {
        load();
        return true;
    }
    for (const auto &j : std::as_const(changedOnes))
        loadOne(j);
    return links || !changedOnes.isEmpty();
}

void Events::loadOne(const QString &name)
{
    m_brokenNotice.removeAll(name);
    m_files.removeIf([&](auto i) { return i->name == name; });
    QFile f(m_folder + u'/' + name);
    m_fingerprints.remove(name);
    if (!f.exists())
        return;
    if (const QFileInfo i(f); true)
        m_fingerprints.insert(name, {i.lastModified(), i.size()});
    if (f.size() > MaxFile || !f.open(QIODevice::ReadOnly)) {
        m_brokenNotice << name;
        return;
    }
    auto s = parse(name, f.readAll());
    if (!s) {
        m_brokenNotice << name;
        return;
    }
    // Same event in two files (sync copy): the newer wins
    const auto e = series(s->cal);
    if (const auto i = m_files.constFind(e->uid()); i != m_files.cend()) {
        const auto otherFailure = series(i->cal);
        if (std::pair(otherFailure->revision(), otherFailure->lastModified()) >= std::pair(e->revision(), e->lastModified()))
            return;
    }
    m_files.insert(e->uid(), *s);
}

std::optional<Events::FileEntry> Events::parse(const QString &name, const QByteArray &contents) const
{
    FileEntry s{name, contents, newCalendar(), {}, {}, {}};
    if (!Calendar::load(s.cal, contents))
        return {};
    const auto everything = s.cal->rawEvents();
    // The library reads an empty file as success
    if (everything.isEmpty() || std::any_of(everything.cbegin(), everything.cend(), [&](const auto &e) { return e->uid() != everything.first()->uid() || !e->dtStart().isValid(); }))
        return {};
    supplementSpan(s);
    return s;
}

bool Events::supplementSpan(FileEntry &s)
{
    const auto everything = s.cal->rawEvents();
    bool still = false;
    for (const auto &e : everything) {
        const QDate od = localTime(e->dtStart(), e->allDay()).date(), to_ = localTime(end(e), e->allDay()).date();
        s.first = s.first.isValid() ? qMin(s.first, od) : od;
        QDate latest = to_;
        if (e->recurs()) {
            const QDate k = e->recurrence()->endDate();
            still |= !k.isValid();
            if (k.isValid())
                latest = k.addDays(od.daysTo(to_) + 1);
        }
        s.latest = s.latest.isValid() ? qMax(s.latest, latest) : latest;
    }
    if (still)
        s.latest = {};
    return !everything.isEmpty();
}

void Events::addOccurrences(const FileEntry &s, const QDate &od, const QDate &to_, QList<Occurrence> &v)
{
    if (s.first > to_.addDays(1) || (s.latest.isValid() && s.latest < od.addDays(-1)))
        return;
    const auto r = series(s.cal);
    OccurrenceIterator i(*s.cal, od.startOfDay().addDays(-1), to_.endOfDay().addDays(1));
    while (i.hasNext()) {
        i.next();
        const auto e = i.incidence().dynamicCast<Event>();
        if (!e || e->status() == Incidence::StatusCanceled)
            continue;
        const auto beginning = i.occurrenceStartDate();
        Occurrence x{e->uid(), e->summary(), e->location(), e->description(), e->allDay(), r->recurs(), e->hasRecurrenceId() ? e->recurrenceId() : beginning,
                 localTime(beginning, e->allDay()), {}, s.link};
        x.to_ = e->allDay() ? x.od.date().addDays(e->dtStart().date().daysTo(end(e).date())).startOfDay() : x.od.addSecs(e->dtStart().secsTo(end(e)));
        // An end at midnight does not belong to the next day
        const QDate latest = !x.allDay && x.to_ > x.od ? x.to_.addMSecs(-1).date() : x.to_.date();
        if (x.od.date() <= to_ && latest >= od)
            v << x;
    }
}

QList<Occurrence> Events::occurrences(const QDate &od, const QDate &to_) const
{
    QList<Occurrence> v;
    for (const auto *s : allItems())
        addOccurrences(*s, od, to_, v);
    std::sort(v.begin(), v.end(), [](const Occurrence &a, const Occurrence &b) {
        return std::tuple(a.od.date(), !a.allDay, a.od, a.label.toLower(), a.uid) < std::tuple(b.od.date(), !b.allDay, b.od, b.label.toLower(), b.uid);
    });
    return v;
}

QList<Occurrence> Events::search(const QString &wanted, const QDate &today) const
{
    const QString h = withoutDiacritics(wanted.trimmed());
    if (h.isEmpty())
        return {};
    const auto matches = [&](const QString &label, const QString &spot, const QString &note) { return withoutDiacritics(label + u'\n' + spot + u'\n' + note).contains(h); };
    // Each event once: next occurrence, else the last past one
    QList<Occurrence> upcoming, lastTime;
    for (const auto *file : allItems()) {
        const auto &s = *file;
        const auto everything = s.cal->rawEvents();
        if (std::none_of(everything.cbegin(), everything.cend(), [&](const auto &e) { return matches(e->summary(), e->location(), e->description()); }))
            continue;
        const auto onlyKind = [&](const QDate &od, const QDate &to_) {
            QList<Occurrence> v;
            addOccurrences(s, od, to_, v);
            v.removeIf([&](const Occurrence &x) { return !matches(x.label, x.spot, x.note); });
            std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.od < b.od; });
            return v;
        };
        if (const auto v = onlyKind(today, today.addYears(5)); !v.isEmpty())
            upcoming << v.first();
        else if (const auto w = onlyKind(today.addYears(-20), today.addDays(-1)); !w.isEmpty())
            lastTime << w.last();
    }
    std::sort(upcoming.begin(), upcoming.end(), [](const auto &a, const auto &b) { return a.od < b.od; });
    std::sort(lastTime.begin(), lastTime.end(), [](const auto &a, const auto &b) { return a.od > b.od; });
    return (upcoming + lastTime).mid(0, 200);
}

Assignment Events::assignment(const QString &uid, const QDateTime &original) const
{
    const auto i = m_files.constFind(uid);
    if (i == m_files.cend())
        return {};
    const auto r = series(i->cal);
    const auto v = exception(i->cal, original);
    const auto e = v ? v : r;
    Assignment z{uid, original, e->summary(), e->location(), e->description(), e->allDay(), {}, {}, recurrence(r), repeatUntil(r), reminder(e)};
    const auto beginning = v || !r->recurs() || !original.isValid() ? e->dtStart() : original;
    z.od = localTime(beginning, z.allDay);
    z.to_ = z.allDay ? z.od.date().addDays(e->dtStart().date().daysTo(end(e).date())).startOfDay() : z.od.addSecs(e->dtStart().secsTo(end(e)));
    return z;
}

Events::Failure Events::save(const Assignment &freshOne, bool onlyThis)
{
    Assignment z = freshOne;
    if (z.uid.isEmpty()) {
        const auto k = newCalendar();
        const Event::Ptr e(new Event);
        e->setUid(QUuid::createUuid().toString(QUuid::WithoutBraces));
        e->setCreated(QDateTime::currentDateTimeUtc());
        setTime(e, z);
        setTexts(e, z);
        setRecurrence(e, z.recurrence, z.repeatUntil);
        k->addEvent(e);
        return writeCalendar(e->uid(), k);
    }
    const auto i = m_files.constFind(z.uid);
    if (i == m_files.cend())
        return NotThere;
    // Modify a copy, so memory matches disk if the write fails
    const auto k = newCalendar();
    Calendar::load(k, i->contents);
    const auto r = series(k);
    z.original = inSeriesTimezone(z.original, r);
    if (onlyThis && r->recurs()) {
        auto v = exception(k, z.original);
        const bool freshOne = !v;
        if (freshOne) {
            v = duplicate(r);
            v->clearRecurrence();
            v->setRecurrenceId(z.original);
        }
        setTime(v, z);
        setTexts(v, z);
        markChange(v);
        if (freshOne)
            k->addEvent(v);
        return writeCalendar(z.uid, k);
    }

    const auto former = assignment(z.uid, r->recurs() ? QDateTime() : z.original);
    const auto oldOccurrence = assignment(z.uid, z.original);
    const auto oldRecurrence = recurrence(r);
    const QDate oldEnd = repeatUntil(r);
    const bool otherKind = r->allDay() != z.allDay;
    // The form shows one occurrence, shift the series by the same amount
    const qint64 dayCount = oldOccurrence.od.date().daysTo(z.od.date());
    Assignment whole_word = z;
    if (r->recurs()) {
        const qint64 len = z.allDay ? z.od.date().daysTo(z.to_.date()) : z.od.secsTo(z.to_);
        const QDate beginning = former.od.date().addDays(dayCount);
        whole_word.od = z.allDay ? beginning.startOfDay() : QDateTime(beginning, z.od.time());
        whole_word.to_ = z.allDay ? beginning.addDays(len).startOfDay() : whole_word.od.addSecs(len);
    }
    const bool offset = whole_word.od != former.od || otherKind;
    struct ExceptionRecord { Event::Ptr e; QDateTime original; };
    QList<ExceptionRecord> exceptions;
    for (const auto &e : k->rawEvents())
        if (e != r && e->hasRecurrenceId())
            exceptions << ExceptionRecord{duplicate(e), e->recurrenceId()};
    const auto skippedDays = r->recurs() ? r->recurrence()->exDates() : DateList();
    const auto skippedTimes = r->recurs() ? r->recurrence()->exDateTimes() : QList<QDateTime>();

    if (offset || whole_word.to_ != former.to_)
        setTime(r, whole_word);
    setTexts(r, z);
    // Keep a foreign complex rule until the user picks another
    const bool newRecurrence = z.recurrence != Assignment::Custom && (z.recurrence != oldRecurrence || z.repeatUntil != oldEnd || (offset && z.recurrence >= Assignment::Monthly));
    if (newRecurrence) {
        setRecurrence(r, z.recurrence, z.repeatUntil);
        if (r->recurs() && !otherKind) {
            for (const auto &d : skippedDays)
                r->recurrence()->addExDate(d);
            for (const auto &d : skippedTimes)
                r->recurrence()->addExDateTime(d);
        }
    }
    if (r->recurs() && (offset || newRecurrence)) {
        auto *p = r->recurrence();
        const auto fresh = [&](const QDateTime &t) {
            const auto m = localTime(t, former.allDay);
            return z.allDay ? m.date().addDays(dayCount).startOfDay() : toTimezone(QDateTime(m.date().addDays(dayCount), whole_word.od.time()), r->dtStart());
        };
        const auto matches = [&](const QDateTime &t) { return z.allDay ? p->recursOn(t.date(), t.timeZone()) : p->recursAt(t); };
        p->setExDates({});
        p->setExDateTimes({});
        k->deleteEventInstances(r);
        if (!otherKind) {
            for (const auto &d : skippedDays)
                if (const auto t = fresh(d.startOfDay()); matches(t))
                    z.allDay ? p->addExDate(t.date()) : p->addExDateTime(t);
            for (const auto &d : skippedTimes)
                if (const auto t = fresh(d); matches(t))
                    z.allDay ? p->addExDate(t.date()) : p->addExDateTime(t);
            for (const auto &v : std::as_const(exceptions)) {
                const auto t = fresh(v.original);
                if (!matches(t))
                    continue;
                if (v.e->dtStart() == v.original) {
                    const auto len = v.e->dtStart().secsTo(end(v.e));
                    v.e->setDtStart(t);
                    v.e->setDtEnd(t.addSecs(len));
                }
                v.e->setRecurrenceId(t);
                k->addEvent(v.e);
            }
        }
    } else if (!r->recurs() && !exceptions.isEmpty()) {
        k->deleteEventInstances(r);
    }
    markChange(r);
    return writeCalendar(z.uid, k);
}

Events::Failure Events::erase(const QString &uid, const QDateTime &which, bool onlyThis)
{
    const auto i = m_files.constFind(uid);
    if (i == m_files.cend())
        return NotThere;
    if (!onlyThis || !series(i->cal)->recurs())
        return write({{i->name, i->contents, {}}});
    const auto k = newCalendar();
    Calendar::load(k, i->contents);
    const auto r = series(k);
    const auto original = inSeriesTimezone(which, r);
    if (const auto v = exception(k, original))
        k->deleteEvent(v);
    if (r->allDay())
        r->recurrence()->addExDate(original.date());
    else
        r->recurrence()->addExDateTime(original);
    markChange(r);
    return writeCalendar(uid, k);
}

QString Events::nameFor(const QString &uid) const
{
    if (const auto i = m_files.constFind(uid); i != m_files.cend())
        return i->name;
    static const QRegularExpression safely(u"^[A-Za-z0-9_@-][A-Za-z0-9._@-]{0,99}$"_s);
    const QString j = (safely.match(uid).hasMatch() ? uid : QString::fromLatin1(QCryptographicHash::hash(uid.toUtf8(), QCryptographicHash::Sha1).toHex())) + u".ics"_s;
    // A bad file with the same name is not overwritten
    return QFile::exists(m_folder + u'/' + j) ? QUuid::createUuid().toString(QUuid::WithoutBraces) + u".ics"_s : j;
}

Events::Failure Events::writeCalendar(const QString &uid, const MemoryCalendar::Ptr &cal)
{
    const auto i = m_files.constFind(uid);
    const QByteArray fresh = text(cal);
    if (!parse({}, fresh))
        return CannotSave;
    return write({{nameFor(uid), i != m_files.cend() ? std::optional(i->contents) : std::nullopt, fresh}});
}

Events::Failure Events::write(QList<Change> changes, bool toHistory)
{
    if (!QDir().mkpath(m_folder))
        return CannotSave;
    const auto cti = [&](const QString &j) -> std::optional<QByteArray> {
        QFile f(m_folder + u'/' + j);
        return f.open(QIODevice::ReadOnly) ? std::optional(f.readAll()) : std::nullopt;
    };
    // Changed by someone else meanwhile: reload, do not overwrite
    bool elsewhereTimer = false;
    for (const auto &z : changes)
        if (cti(z.name) != z.pred) {
            loadOne(z.name);
            elsewhereTimer = true;
        }
    if (elsewhereTimer)
        return ChangedElsewhere;
    QList<Change> doneImages;
    Failure v = Ok;
    for (const auto &z : changes) {
        const QString path = m_folder + u'/' + z.name;
        // The library drops unknown data, so keep the original once
        if (toHistory && z.pred && z.po && !z.pred->contains("PRODID:-//" PROJECT_ID)) {
            QDir().mkpath(m_folder + u"/original"_s);
            QFile::copy(path, m_folder + u"/original/"_s + z.name);
        }
        bool ok;
        if (z.po) {
            QSaveFile f(path);
            ok = f.open(QIODevice::WriteOnly) && f.write(*z.po) == z.po->size() && f.commit();
        } else {
            ok = QFile::remove(path);
        }
        if (!ok) {
            v = CannotSave;
            break;
        }
        doneImages << z;
        loadOne(z.name);
    }
    if (toHistory && !doneImages.isEmpty()) {
        m_back << doneImages;
        if (m_back.size() > MaxUndo)
            m_back.removeFirst();
    }
    return v;
}

Events::Failure Events::undo()
{
    if (m_back.isEmpty())
        return NotThere;
    QList<Change> z;
    for (const auto &x : m_back.takeLast())
        z << Change{x.name, x.po, x.pred};
    return write(z, false);
}

Upload Events::read(const QByteArray &ics) const
{
    Upload n;
    const auto k = newCalendar();
    if (ics.size() > MaxFile || !Calendar::load(k, ics))
        return n;
    const auto based_on = byUid(k);
    if (based_on.empty())
        return n;
    static const QRegularExpression method_name(u"^METHOD:CANCEL\\s*$"_s, QRegularExpression::MultilineOption);
    static const QRegularExpression timezone(u"TZID=\"?([^\":;\\r\\n]+)"_s);
    const QString t = QString::fromUtf8(ics);
    for (auto i = timezone.globalMatch(t); i.hasNext();) {
        const QString p = i.next().captured(1);
        if (!QTimeZone(p.toUtf8()).isValid() && QTimeZone::windowsIdToDefaultIanaId(p.toUtf8()).isEmpty() && !n.unknownTimezones.contains(p))
            n.unknownTimezones << p;
    }
    bool cancellation = method_name.match(t).hasMatch();
    int allSame = 0;
    for (const auto &[uid, cal] : based_on) {
        const auto e = series(cal);
        const auto i = m_files.constFind(uid);
        if (i != m_files.cend() && !cancellation && !e->hasRecurrenceId()) {
            const auto installed = series(i->cal);
            // Our edits bump the revision, so the change time counts too
            if (e->revision() < installed->revision() || (e->revision() == installed->revision() && e->lastModified() <= installed->lastModified())) {
                ++allSame;
                continue;
            }
        }
        ++(i == m_files.cend() ? n.newCount : n.changedCount);
        n.events << Upload::Single{uid, e->summary(), text(cal)};
    }
    const auto first = series(based_on.begin()->second);
    if (based_on.size() == 1 && first->status() == Incidence::StatusCanceled)
        cancellation = true;
    n.demo = {first->uid(), first->summary(), first->location(), first->description(), first->allDay(), first->recurs(), first->recurrenceId(),
                localTime(first->dtStart(), first->allDay()), localTime(end(first), first->allDay()), {}};
    if (cancellation && n.newCount == int(based_on.size()))
        n.kind = Upload::AlreadyIs;
    else
        n.kind = cancellation ? Upload::Cancellation : based_on.size() > 1 ? (n.events.isEmpty() ? Upload::AlreadyIs : Upload::Bulk) : allSame ? Upload::AlreadyIs : n.changedCount ? Upload::Change : Upload::FreshOne;
    return n;
}

Events::Failure Events::receive(const Upload &n)
{
    QList<Change> changes;
    for (const auto &u : n.events) {
        const auto i = m_files.constFind(u.uid);
        const bool installed = i != m_files.cend();
        const auto freshOne = newCalendar();
        if (!Calendar::load(freshOne, u.ics))
            continue;
        const auto onlyKind = series(freshOne);
        const bool occurrence = installed && onlyKind->hasRecurrenceId() && series(i->cal)->recurs();
        if (n.kind == Upload::Cancellation && !installed)
            continue;
        if (n.kind == Upload::Cancellation && !occurrence) {
            changes << Change{i->name, i->contents, {}};
            continue;
        }
        if (!occurrence) {
            changes << Change{nameFor(u.uid), installed ? std::optional(i->contents) : std::nullopt, text(freshOne)};
            continue;
        }
        // Concerns only some occurrences of a series we already have
        const auto k = newCalendar();
        Calendar::load(k, i->contents);
        const auto r = series(k);
        for (const auto &e : freshOne->rawEvents()) {
            if (const auto v = exception(k, e->recurrenceId()))
                k->deleteEvent(v);
            if (n.kind != Upload::Cancellation)
                k->addEvent(duplicate(e));
            else if (r->allDay())
                r->recurrence()->addExDate(e->recurrenceId().date());
            else
                r->recurrence()->addExDateTime(e->recurrenceId());
        }
        changes << Change{i->name, i->contents, text(k)};
    }
    return changes.isEmpty() ? NotThere : write(changes);
}

QJsonObject Events::overview(const QDate &today) const
{
    const auto time = [](const QDateTime &t) { return t.toUTC().toString(Qt::ISODate); };
    QJsonArray list, alarms;
    for (const auto &x : occurrences(today.addMonths(-2), today.addMonths(14)))
        list << QJsonObject{{u"uid"_s, x.uid}, {u"label"_s, x.label}, {u"spot"_s, x.spot}, {u"allDay"_s, x.allDay}, {u"od"_s, time(x.od)}, {u"do"_s, time(x.to_)}};
    QHash<QString, const FileEntry *> based_on;
    for (const auto *s : allItems())
        based_on.insert(series(s->cal)->uid(), s);
    for (const auto &x : occurrences(today.addDays(-9), today.addDays(45))) {
        const auto *s = based_on.value(x.uid);
        const auto v = exception(s->cal, x.original);
        auto e = v ? v : series(s->cal);
        auto changed = e->lastModified();
        if (!x.link.isEmpty()) {
            const auto o = std::find_if(m_links.cbegin(), m_links.cend(), [&](const auto &o) { return o.id == x.link; });
            if (!o->remindFrom.isValid())
                continue;
            changed = changed.isValid() ? qMax(changed, o->remindFrom) : o->remindFrom;
            // Google puts no reminders into the link
            if (e->alarms().isEmpty()) {
                e = duplicate(e);
                setReminder(e, x.allDay ? DayAhead : 60);
            }
        }
        for (const auto &a : e->alarms()) {
            if (!a->enabled() || a->type() == Alarm::Email || (a->hasTime() && x.repeatIcon))
                continue;
            // All-day without zone: "9:00" must be nine even on a DST change day
            const auto offset = alarmOffset(a, x.allDay);
            const auto when = a->hasTime() ? a->time() : a->hasEndOffset() ? x.to_.addSecs(a->endOffset().asSeconds())
                : x.allDay ? QDateTime(x.od.date().addDays(offset < 0 ? -((-offset + 86399) / 86400) : offset / 86400), QTime(0, 0).addSecs(int(((offset % 86400) + 86400) % 86400))) : x.od.addSecs(offset);
            alarms << QJsonObject{{u"key"_s, x.uid + u'|' + (x.allDay ? x.original.date().toString(Qt::ISODate) : time(x.original)) + u'|' + QString::number(offset)}, {u"when"_s, time(when)}, {u"changed"_s, time(changed)},
                                  {u"label"_s, x.label}, {u"spot"_s, x.spot}, {u"allDay"_s, x.allDay}, {u"od"_s, time(x.od)}, {u"do"_s, time(x.to_)}};
        }
    }
    return {{u"occurrences"_s, list}, {u"reminder"_s, alarms}, {u"brokenCount"_s, int(m_brokenNotice.size())}};
}

Quick quick(const QString &input)
{
    // 14:30, 14.30, "v 14:30", "14:30-16:00", "v 15 h", trailing "v 15"
    static const QRegularExpression exact(u"(?:^|\\s)(?:(?:v|ve|od|at)\\s+)?([01]?\\d|2[0-3])[:.]([0-5]\\d)(?:\\s*(?:-|–|do|to)\\s*([01]?\\d|2[0-3])[:.]([0-5]\\d))?(?=[\\s,]|$)"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression entire(u"(?:^|\\s)(?:v|ve|od|at)\\s+([01]?\\d|2[0-3])(?:\\s*h(?:od)?\\.?(?=\\s|$)|\\s*$)"_s, QRegularExpression::CaseInsensitiveOption);
    Quick v{input.simplified(), {}, {}};
    auto m = exact.match(v.label);
    if (!m.hasMatch())
        m = entire.match(v.label);
    if (!m.hasMatch())
        return v;
    v.od = QTime(m.capturedView(1).toInt(), m.capturedView(2).toInt());
    if (m.lastCapturedIndex() >= 4)
        v.to_ = QTime(m.capturedView(3).toInt(), m.capturedView(4).toInt());
    v.label = (v.label.left(m.capturedStart()) + u' ' + v.label.mid(m.capturedEnd())).simplified().replace(u" ,"_s, u","_s);
    while (v.label.endsWith(u',') || v.label.startsWith(u','))
        v.label = (v.label.startsWith(u',') ? v.label.mid(1) : v.label.chopped(1)).trimmed();
    return v;
}
}
