// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "events.h"
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using namespace Calendar;

class Trial : public QObject
{
    Q_OBJECT
    static QDateTime t(const char *s) { return QDateTime::fromString(QLatin1String(s), u"yyyy-MM-dd H:mm"_s); }
    static QDate d(const char *s) { return QDate::fromString(QLatin1String(s), Qt::ISODate); }
    static Assignment time(const char *label, const char *od, const char *to_, Assignment::Recurrence o = Assignment::Never) { Assignment z; z.label = QString::fromUtf8(label); z.allDay = false; z.od = t(od); z.to_ = t(to_); z.recurrence = o; return z; }
    static Assignment den(const char *label, const char *od, Assignment::Recurrence o = Assignment::Never) { Assignment z; z.label = QString::fromUtf8(label); z.od = z.to_ = d(od).startOfDay(); z.recurrence = o; return z; }
    static QStringList days(const Events &u, const char *od, const char *to_)
    {
        QStringList v;
        for (const auto &x : u.occurrences(d(od), d(to_)))
            v << (x.allDay ? x.od.toString(u"d.M."_s) : x.od.toString(u"d.M. H:mm"_s));
        return v;
    }
    static void writeOut(const QString &kde, const QByteArray &co) { QFile f(kde); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(co); }
    static QByteArray ics(const QByteArray &body, const QByteArray &pred = {}) { return ("BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Cizi//CZ\n" + pred + "BEGIN:VEVENT\n" + body + "END:VEVENT\nEND:VCALENDAR\n").replace("\n", "\r\n"); }
private Q_SLOTS:
    void initTestCase() { qputenv("TZ", "Europe/Prague"); QCOMPARE(QTimeZone::systemTimeZoneId(), "Europe/Prague"); }

    void linkAddress_data()
    {
        QTest::addColumn<QString>("input"); QTest::addColumn<QString>("ma");
        QTest::newRow("google") << u" https://calendar.google.com/calendar/ical/a%40b.cz/private-1/basic.ics\n"_s << u"https://calendar.google.com/calendar/ical/a%40b.cz/private-1/basic.ics"_s;
        QTest::newRow("webcal") << u"webcal://p1.icloud.com/published/2/abc"_s << u"https://p1.icloud.com/published/2/abc"_s;
        QTest::newRow("without https") << u"skola.cz/rozvrh.ics"_s << u"https://skola.cz/rozvrh.ics"_s;
        QTest::newRow("nesifrovane") << u"http://skola.cz:80/r.ics"_s << u"https://skola.cz/r.ics"_s;
        QTest::newRow("tady") << u"http://127.0.0.1:81/r.ics"_s << u"http://127.0.0.1:81/r.ics"_s;
        for (const auto &x : {u"zubar"_s, u"zubar v 15"_s, u"file:///etc/passwd"_s, u"https://skola.cz"_s, u""_s, u"javascript://a.b/c"_s})
            QTest::newRow(qPrintable(u"not "_s + x)) << x << QString();
    }
    void linkAddress() { QFETCH(QString, input); QFETCH(QString, ma); QCOMPARE(calendarAddress(input).toString(QUrl::FullyEncoded), ma); }

    void calendarFromLink()
    {
        QTemporaryDir s;
        const QByteArray stamp = "LAST-MODIFIED:20270101T000000Z\n";
        const auto whole = [&](const QByteArray &u) { return ("BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Google//CZ\nX-WR-CALNAME:Rodina\\, dě\n ti\n" + u + "END:VCALENDAR\n").replace("\n", "\r\n"); };
        const auto ud = [&](const QByteArray &uid, const QByteArray &den, const QByteArray &label) { return "BEGIN:VEVENT\nUID:" + uid + "\n" + stamp + "DTSTART:" + den + "T100000Z\nDTEND:" + den + "T110000Z\nSUMMARY:" + label + "\nEND:VEVENT\n"; };
        const auto first = whole(ud("a", "20270112", "Schůzka") + ud("b", "20270113", "Trénink"));
        QVERIFY(isCalendar(first));
        QVERIFY(!isCalendar(first.chopped(8)));
        QVERIFY(!isCalendar("<!doctype html><html>BEGIN:VCALENDAR"));
        QCOMPARE(calendarTitle(first), u"Rodina, děti"_s);

        LinkItem o; o.id = u"x"_s; o.label = u"Rodina"_s; o.address = u"https://a.cz/tajne"_s;
        QVERIFY(saveLink(s.path(), o));
        QVERIFY(editLink(s.path(), o.id, [](LinkItem &) {}, first));
        QVERIFY(!(QFile::permissions(linkFolder(s.path()) + u"/x.json"_s) & (QFile::ReadGroup | QFile::ReadOther)));
        Events u(s.path());
        auto v = u.occurrences(d("2027-01-01"), d("2027-01-31"));
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0].link, u"x"_s);
        QCOMPARE(u.search(u"trenink"_s, d("2027-01-01")).size(), 1);
        QCOMPARE(u.erase(u"a"_s, {}, false), Events::NotThere);
        QCOMPARE(u.overview(d("2027-01-12"))["occurrences"_L1].toArray().size(), 2);
        QVERIFY(u.overview(d("2027-01-12"))["reminder"_L1].toArray().isEmpty());
        QVERIFY(editLink(s.path(), o.id, [](LinkItem &x) { x.remindFrom = QDateTime(QDate(2027, 1, 12), QTime(0, 0), QTimeZone::utc()); }));
        QVERIFY(u.restore());
        const auto p = u.overview(d("2027-01-12"))["reminder"_L1].toArray();
        QCOMPARE(p.size(), 2);
        QCOMPARE(p[0]["when"_L1].toString(), u"2027-01-12T09:00:00Z"_s);
        QCOMPARE(p[0]["changed"_L1].toString(), u"2027-01-12T00:00:00Z"_s);
        QCOMPARE(u.receive(u.read(whole("BEGIN:VEVENT\nUID:a\nLAST-MODIFIED:20260101T000000Z\nDTSTART:20270120T100000Z\nSUMMARY:Stará\nEND:VEVENT\n"))), Events::Ok);
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), (QStringList{u"12.1. 11:00"_s, u"13.1. 11:00"_s}));
        QVERIFY(editLink(s.path(), o.id, [](LinkItem &) {}, whole(ud("b", "20270114", "Trénink"))));
        QVERIFY(u.restore());
        QVERIFY(!u.restore());
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), (QStringList{u"14.1. 11:00"_s, u"20.1. 11:00"_s}));
        QVERIFY(editLink(s.path(), o.id, [](LinkItem &x) { x.concealed = true; }));
        u.restore();
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), QStringList{u"20.1. 11:00"_s});
        QVERIFY(eraseLink(s.path(), o.id));
        QVERIFY(!editLink(s.path(), o.id, [](LinkItem &) {}, first));
        QVERIFY(QDir(linkFolder(s.path())).entryList({u"*.ics"_s, u"*.json"_s}).isEmpty());
        u.restore();
        QVERIFY(u.links().isEmpty());
        QCOMPARE(u.count(), 1);
    }

    void saveChangeUndo()
    {
        QTemporaryDir s;
        Events u(s.path());
        auto z = time("Zubař", "2027-01-12 14:30", "2027-01-12 15:00");
        z.spot = u"Poliklinika"_s;
        z.remind = 60;
        QCOMPARE(u.save(z, false), Events::Ok);
        const auto v = Events(s.path()).occurrences(d("2027-01-12"), d("2027-01-12"));
        QCOMPARE(v.size(), 1);
        QCOMPARE(v[0].label, u"Zubař"_s);
        auto y = Events(s.path()).assignment(v[0].uid, v[0].original);
        QCOMPARE(y.spot, u"Poliklinika"_s);
        QCOMPARE(y.remind, 60);
        QCOMPARE(y.od, z.od);
        QCOMPARE(y.to_, z.to_);
        y.od = t("2027-01-13 9:00"); y.to_ = t("2027-01-13 10:00");
        QCOMPARE(u.save(y, false), Events::Ok);
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), QStringList{u"13.1. 9:00"_s});
        QCOMPARE(u.erase(y.uid, {}, false), Events::Ok);
        QVERIFY(QDir(s.path()).entryList({u"*.ics"_s}).isEmpty());
        QCOMPARE(u.undo(), Events::Ok);
        QCOMPARE(u.undo(), Events::Ok);
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), QStringList{u"12.1. 14:30"_s});
        QCOMPARE(u.undo(), Events::Ok);
        QCOMPARE(u.count(), 0);
        QVERIFY(!u.canUndo());
        QVERIFY(QDir(s.path()).entryList(QDir::Files | QDir::Hidden).isEmpty());
    }

    void birthday29February()
    {
        QTemporaryDir s;
        Events u(s.path());
        u.save(den("Eva", "2024-02-29", Assignment::Yearly), false);
        QCOMPARE(days(u, "2027-01-01", "2028-12-31"), (QStringList{u"28.2."_s, u"29.2."_s}));
        QCOMPARE(u.assignment(u.occurrences(d("2027-02-28"), d("2027-02-28"))[0].uid, {}).recurrence, Assignment::Yearly);
        u.save(den("Nájem", "2027-01-31", Assignment::Monthly), false);
        QCOMPARE(days(u, "2027-03-01", "2027-05-31"), (QStringList{u"31.3."_s, u"30.4."_s, u"31.5."_s}));
        QCOMPARE(days(u, "2027-02-01", "2027-02-28"), (QStringList{u"28.2."_s, u"28.2."_s}));
        QCOMPARE(u.assignment(u.occurrences(d("2027-04-30"), d("2027-04-30"))[0].uid, {}).recurrence, Assignment::Monthly);
    }

    void repeatUntilAndTimeChange()
    {
        QTemporaryDir s;
        Events u(s.path());
        auto z = time("Kroužek", "2027-03-22 17:00", "2027-03-22 18:00", Assignment::Weekly);
        z.repeatUntil = d("2027-04-12");
        u.save(z, false);
        QCOMPARE(days(u, "2027-03-01", "2027-06-30"), (QStringList{u"22.3. 17:00"_s, u"29.3. 17:00"_s, u"5.4. 17:00"_s, u"12.4. 17:00"_s}));
        const auto y = u.assignment(u.occurrences(d("2027-03-22"), d("2027-03-22"))[0].uid, {});
        QCOMPARE(y.repeatUntil, d("2027-04-12"));
        QCOMPARE(y.recurrence, Assignment::Weekly);
        u.save(time("Noc", "2027-03-27 2:30", "2027-03-27 2:45", Assignment::Daily), false);
        // 2:30 on 28 Mar does not exist and is skipped, 31 Oct is doubled and shown once
        QCOMPARE(days(u, "2027-03-27", "2027-03-29"), (QStringList{u"27.3. 2:30"_s, u"29.3. 2:30"_s, u"29.3. 17:00"_s}));
        QCOMPARE(u.occurrences(d("2027-10-30"), d("2027-11-01")).size(), 3);
    }

    void onlyOneOccurrence()
    {
        QTemporaryDir s;
        Events u(s.path());
        u.save(time("Kroužek", "2027-01-04 17:00", "2027-01-04 18:00", Assignment::Weekly), false);
        const auto v = u.occurrences(d("2027-01-01"), d("2027-01-31"));
        QCOMPARE(v.size(), 4);
        auto z = u.assignment(v[1].uid, v[1].original);
        QCOMPARE(z.od, t("2027-01-11 17:00"));
        z.od = t("2027-01-12 16:00"); z.to_ = t("2027-01-12 17:00");
        QCOMPARE(u.save(z, true), Events::Ok);
        QCOMPARE(u.erase(v[2].uid, v[2].original, true), Events::Ok);
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), (QStringList{u"4.1. 17:00"_s, u"12.1. 16:00"_s, u"25.1. 17:00"_s}));
        QCOMPARE(days(Events(s.path()), "2027-01-01", "2027-01-31").size(), 3);

        // Shift the series via the fourth occurrence: no ghost, deleted stays deleted, moved stays
        z = u.assignment(v[3].uid, v[3].original);
        z.od = t("2027-01-25 18:00"); z.to_ = t("2027-01-25 19:00");
        QCOMPARE(u.save(z, false), Events::Ok);
        QCOMPARE(days(u, "2027-01-01", "2027-02-01"), (QStringList{u"4.1. 18:00"_s, u"12.1. 16:00"_s, u"25.1. 18:00"_s, u"1.2. 18:00"_s}));
        z = u.assignment(v[3].uid, u.occurrences(d("2027-01-25"), d("2027-01-25"))[0].original);
        z.od = t("2027-01-27 18:00"); z.to_ = t("2027-01-27 19:00");
        u.save(z, false);
        QCOMPARE(days(u, "2027-01-01", "2027-02-01"), (QStringList{u"6.1. 18:00"_s, u"12.1. 16:00"_s, u"27.1. 18:00"_s}));
        z = u.assignment(v[3].uid, u.occurrences(d("2027-01-06"), d("2027-01-06"))[0].original);
        z.recurrence = Assignment::Never;
        u.save(z, false);
        QCOMPARE(days(u, "2027-01-01", "2027-12-31"), QStringList{u"6.1. 18:00"_s});
    }

    void exceptionInForeignTimezone()
    {
        QTemporaryDir s;
        writeOut(s.path() + u"/a.ics"_s, ics("UID:a\nDTSTART;TZID=America/New_York:20270104T100000\nDTEND;TZID=America/New_York:20270104T110000\nSUMMARY:Hovor\nRRULE:FREQ=WEEKLY\n"));
        Events u(s.path());
        QCOMPARE(u.erase(u"a"_s, t("2027-01-11 16:00"), true), Events::Ok);
        auto z = u.assignment(u"a"_s, t("2027-01-18 16:00"));
        z.od = t("2027-01-18 20:00"); z.to_ = t("2027-01-18 21:00");
        QCOMPARE(u.save(z, true), Events::Ok);
        QFile f(s.path() + u"/a.ics"_s); QVERIFY(f.open(QIODevice::ReadOnly)); const auto o = f.readAll();
        QVERIFY(o.contains("EXDATE;TZID=America/New_York:20270111T100000"));
        QVERIFY(o.contains("RECURRENCE-ID;TZID=America/New_York:20270118T100000"));
        QCOMPARE(days(Events(s.path()), "2027-01-01", "2027-01-31"), (QStringList{u"4.1. 16:00"_s, u"18.1. 20:00"_s, u"25.1. 16:00"_s}));
    }

    void restoring()
    {
        QTemporaryDir s;
        Events u(s.path());
        u.save(den("A", "2027-01-10"), false);
        QVERIFY(!u.restore());
        Events differs(s.path());
        differs.save(den("B", "2027-01-11"), false);
        QVERIFY(u.restore());
        QCOMPARE(u.count(), 2);
        writeOut(s.path() + u"/vadny.ics"_s, "x");
        QVERIFY(u.restore() && u.brokenNotice().size() == 1 && !u.restore());
        QVERIFY(QFile::remove(s.path() + u"/vadny.ics"_s));
        QVERIFY(u.restore() && u.brokenNotice().isEmpty() && u.count() == 2);
    }

    void exceptionsOnOtherRecurrence()
    {
        QTemporaryDir s;
        Events u(s.path());
        u.save(den("Úklid", "2027-01-04", Assignment::Weekly), false);
        const auto v = u.occurrences(d("2027-01-01"), d("2027-02-28"));
        u.erase(v[1].uid, v[1].original, true);
        u.erase(v[2].uid, v[2].original, true);
        auto z = u.assignment(v[0].uid, v[0].original);
        z.recurrence = Assignment::Fortnightly;
        u.save(z, false);
        QCOMPARE(days(u, "2027-01-01", "2027-02-28"), (QStringList{u"4.1."_s, u"1.2."_s, u"15.2."_s}));
    }

    void multiDay()
    {
        QTemporaryDir s;
        Events u(s.path());
        auto z = den("Hory", "2027-02-05");
        z.to_ = d("2027-02-08").startOfDay();
        u.save(z, false);
        for (const char *x : {"2027-02-05", "2027-02-07", "2027-02-08"})
            QCOMPARE(u.occurrences(d(x), d(x)).size(), 1);
        QCOMPARE(u.occurrences(d("2027-02-09"), d("2027-02-09")).size(), 0);
        QCOMPARE(u.occurrences(d("2027-02-04"), d("2027-02-04")).size(), 0);
        QCOMPARE(u.assignment(u.occurrences(d("2027-02-06"), d("2027-02-06"))[0].uid, {}).to_.date(), d("2027-02-08"));
        u.save(time("Večírek", "2027-03-05 20:00", "2027-03-06 0:00"), false);
        QCOMPARE(u.occurrences(d("2027-03-06"), d("2027-03-06")).size(), 0);
    }

    void foreign()
    {
        QTemporaryDir s;
        const QString f = s.path() + u"/cizi.ics"_s;
        const auto original = ics("UID:abc\nDTSTAMP:20261201T100000Z\nDTSTART;TZID=America/New_York:20270115T100000\nDTEND;TZID=America/New_York:20270115T110000\nSUMMARY:Porada\nCONFERENCE;VALUE=URI:https://x.cz/1\nX-MOJE:zustane\nRRULE:FREQ=WEEKLY;BYDAY=MO,FR\n");
        writeOut(f, original);
        Events u(s.path());
        QCOMPARE(days(u, "2027-01-15", "2027-01-18"), (QStringList{u"15.1. 16:00"_s, u"18.1. 16:00"_s}));
        auto z = u.assignment(u"abc"_s, u.occurrences(d("2027-01-15"), d("2027-01-15"))[0].original);
        QCOMPARE(z.recurrence, Assignment::Custom);
        z.label = u"Porada týmu"_s;
        QCOMPARE(u.save(z, false), Events::Ok);
        QFile g(f); QVERIFY(g.open(QIODevice::ReadOnly)); const auto po = g.readAll();
        QVERIFY(po.contains("X-MOJE:zustane") && po.contains("America/New_York") && po.contains("BYDAY=MO,FR"));
        QFile h(s.path() + u"/original/cizi.ics"_s); QVERIFY(h.open(QIODevice::ReadOnly));
        QCOMPARE(h.readAll(), original);
        QCOMPARE(days(u, "2027-01-15", "2027-01-18"), (QStringList{u"15.1. 16:00"_s, u"18.1. 16:00"_s}));
    }

    void outsideChangeAndBroken()
    {
        QTemporaryDir s;
        Events u(s.path());
        u.save(den("Naše", "2027-01-10"), false);
        const QString j = QDir(s.path()).entryList({u"*.ics"_s}).first();
        auto z = u.assignment(u.occurrences(d("2027-01-10"), d("2027-01-10"))[0].uid, {});
        Events differs(s.path());
        auto y = z;
        y.label = u"Jejich"_s;
        QCOMPARE(differs.save(y, false), Events::Ok);
        z.label = u"Starší"_s;
        QCOMPARE(u.save(z, false), Events::ChangedElsewhere);
        QCOMPARE(u.occurrences(d("2027-01-10"), d("2027-01-10"))[0].label, u"Jejich"_s);
        QVERIFY(QFile::copy(s.path() + u'/' + j, s.path() + u"/kopie konflikt.ics"_s));
        writeOut(s.path() + u"/prazdny.ics"_s, ""); writeOut(s.path() + u"/smeti.ics"_s, QByteArray(3000, '\xff')); writeOut(s.path() + u"/pul.ics"_s, ics("UID:x\nDTSTART:20270110T1000").left(90));
        Events w(s.path());
        QCOMPARE(w.occurrences(d("2027-01-10"), d("2027-01-10")).size(), 1);
        QCOMPARE(w.brokenNotice().size(), 3);
        QCOMPARE(QFileInfo(s.path() + u"/smeti.ics"_s).size(), 3000);
    }

    // File shapes as these programs write them; does not replace real exports
    void fromElsewhere_data()
    {
        QTest::addColumn<QByteArray>("file"); QTest::addColumn<QStringList>("when"); QTest::addColumn<int>("remind");
        const QByteArray prague = "BEGIN:VTIMEZONE\nTZID:%1\nBEGIN:DAYLIGHT\nTZOFFSETFROM:+0100\nTZOFFSETTO:+0200\nTZNAME:CEST\nDTSTART:19700329T020000\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\nEND:DAYLIGHT\nBEGIN:STANDARD\nTZOFFSETFROM:+0200\nTZOFFSETTO:+0100\nTZNAME:CET\nDTSTART:19701025T030000\nRRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\nEND:STANDARD\nEND:VTIMEZONE\n";
        const auto timezone = [&](const char *j) { return QByteArray(prague).replace("%1", j); };
        QTest::newRow("Google") << ics("DTSTART;TZID=Europe/Prague:20270322T170000\nDTEND;TZID=Europe/Prague:20270322T180000\nRRULE:FREQ=WEEKLY;WKST=MO;COUNT=3;BYDAY=MO\nDTSTAMP:20261224T190000Z\nUID:7abc@google.com\nCREATED:20261201T100000Z\nDESCRIPTION:První řádek\\nDruhý\\, s čárkou\nLAST-MODIFIED:20261201T100000Z\nSEQUENCE:1\nSTATUS:CONFIRMED\nSUMMARY:Kroužek\nTRANSP:OPAQUE\nBEGIN:VALARM\nACTION:DISPLAY\nDESCRIPTION:This is an event reminder\nTRIGGER:-P0DT0H30M0S\nEND:VALARM\n", "METHOD:PUBLISH\nX-WR-CALNAME:Rodina\nX-WR-TIMEZONE:Europe/Prague\n" + timezone("Europe/Prague"))
            << QStringList{u"22.3. 17:00"_s, u"29.3. 17:00"_s, u"5.4. 17:00"_s} << 30;
        QTest::newRow("Outlook") << ics("CLASS:PUBLIC\nDESCRIPTION:První řádek\\nDruhý\\, s čárkou\nDTEND;TZID=\"Central Europe Standard Time\":20270322T180000\nDTSTAMP:20261224T190000Z\nDTSTART;TZID=\"Central Europe Standard Time\":20270322T170000\nPRIORITY:5\nRRULE:FREQ=WEEKLY;COUNT=3;BYDAY=MO\nSEQUENCE:0\nSUMMARY;LANGUAGE=cs:Kroužek\nTRANSP:OPAQUE\nUID:040000008200E00074C5B7101A82E008\nX-MICROSOFT-CDO-BUSYSTATUS:BUSY\nBEGIN:VALARM\nTRIGGER:-PT15M\nACTION:DISPLAY\nDESCRIPTION:Reminder\nEND:VALARM\n", "METHOD:PUBLISH\nX-MS-OLK-FORCEINSPECTOROPEN:TRUE\n" + timezone("Central Europe Standard Time"))
            << QStringList{u"22.3. 17:00"_s, u"29.3. 17:00"_s, u"5.4. 17:00"_s} << 15;
        QTest::newRow("Thunderbird") << ics("CREATED:20261201T100000Z\nLAST-MODIFIED:20261201T100000Z\nDTSTAMP:20261201T100000Z\nUID:5f0c0f3e-0000-4000-8000-000000000001\nSUMMARY:Kroužek\nRRULE:FREQ=WEEKLY;UNTIL=20270405T150000Z\nEXDATE:20270329T150000Z\nDTSTART;TZID=Europe/Prague:20270322T170000\nDTEND;TZID=Europe/Prague:20270322T180000\nDESCRIPTION:První řádek\\nDruhý\\, s čárkou\nX-MOZ-GENERATION:2\nBEGIN:VALARM\nACTION:DISPLAY\nTRIGGER;VALUE=DURATION:-PT1H\nDESCRIPTION:x\nEND:VALARM\n", timezone("Europe/Prague"))
            << QStringList{u"22.3. 17:00"_s, u"5.4. 17:00"_s} << 60;
    }
    void fromElsewhere()
    {
        QFETCH(QByteArray, file); QFETCH(QStringList, when); QFETCH(int, remind);
        QTemporaryDir s, back;
        Events u(s.path());
        const auto n = u.read(file);
        QCOMPARE(n.kind, Upload::FreshOne);
        QVERIFY(n.unknownTimezones.isEmpty());
        QCOMPARE(u.receive(n), Events::Ok);
        QFile f(s.path() + u'/' + QDir(s.path()).entryList({u"*.ics"_s}).first()); QVERIFY(f.open(QIODevice::ReadOnly));
        Events kinds(back.path());
        QCOMPARE(kinds.receive(kinds.read(f.readAll())), Events::Ok);
        for (const auto *k : {&u, &kinds}) {
            QCOMPARE(days(*k, "2027-03-01", "2027-06-30"), when);
            const auto v = k->occurrences(d("2027-03-22"), d("2027-03-22"))[0];
            const auto z = k->assignment(v.uid, v.original);
            QCOMPARE(z.label, u"Kroužek"_s);
            QCOMPARE(z.note, u"První řádek\nDruhý, s čárkou"_s);
            QCOMPARE(z.recurrence, Assignment::Weekly);
            QCOMPARE(z.remind, remind);
        }
    }

    void invitations()
    {
        QTemporaryDir s;
        Events u(s.path());
        const QByteArray body = "UID:poz1\nDTSTAMP:20261201T100000Z\nLAST-MODIFIED:20261201T100000Z\nDTSTART:20270115T090000Z\nDTEND:20270115T100000Z\nSUMMARY:Schůzka\n";
        auto n = u.read(ics(body + "SEQUENCE:0\n", "METHOD:REQUEST\n"));
        QCOMPARE(n.kind, Upload::FreshOne);
        QCOMPARE(n.demo.od, t("2027-01-15 10:00"));
        QCOMPARE(u.receive(n), Events::Ok);
        QCOMPARE(u.read(ics(body + "SEQUENCE:0\n")).kind, Upload::AlreadyIs);
        auto newer = body; newer.replace("T090000Z", "T110000Z").replace("T100000Z\nSUMMARY", "T120000Z\nSUMMARY");
        n = u.read(ics(newer + "SEQUENCE:2\n", "METHOD:REQUEST\n"));
        QCOMPARE(n.kind, Upload::Change);
        u.receive(n);
        QCOMPARE(days(u, "2027-01-15", "2027-01-15"), QStringList{u"15.1. 12:00"_s});
        n = u.read(ics(body + "SEQUENCE:3\nSTATUS:CANCELLED\n", "METHOD:CANCEL\n"));
        QCOMPARE(n.kind, Upload::Cancellation);
        QCOMPARE(u.receive(n), Events::Ok);
        QCOMPARE(u.count(), 0);
        QCOMPARE(u.read(ics(body, "METHOD:CANCEL\n")).kind, Upload::AlreadyIs);
        QCOMPARE(u.read("nesmysl").kind, Upload::Nothing);
        // Unknown zone is reported, Windows names are known
        QCOMPARE(u.read(ics("UID:p\nDTSTART;TZID=Moje pasmo:20270115T090000\nSUMMARY:X\n")).unknownTimezones, QStringList{u"Moje pasmo"_s});
        QVERIFY(u.read(ics("UID:p\nDTSTART;TZID=Central Europe Standard Time:20270115T090000\nSUMMARY:X\n")).unknownTimezones.isEmpty());
        u.receive(u.read(ics("UID:r\nDTSTART;TZID=Europe/Prague:20270104T090000\nDTEND;TZID=Europe/Prague:20270104T100000\nSUMMARY:Řada\nRRULE:FREQ=WEEKLY;COUNT=3\n")));
        n = u.read(ics("UID:r\nRECURRENCE-ID;TZID=Europe/Prague:20270111T090000\nDTSTART;TZID=Europe/Prague:20270111T090000\nSUMMARY:Řada\nSTATUS:CANCELLED\n", "METHOD:CANCEL\n"));
        QCOMPARE(n.kind, Upload::Cancellation);
        u.receive(n);
        QCOMPARE(days(u, "2027-01-01", "2027-01-31"), (QStringList{u"4.1. 9:00"_s, u"18.1. 9:00"_s}));
    }

    void bulkAndSearch()
    {
        QTemporaryDir s;
        Events u(s.path());
        QByteArray v = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//G//EN\r\n";
        const QDate beginning(2020, 1, 1);
        for (int i = 0; i < 5000; ++i)
            v += "BEGIN:VEVENT\r\nUID:g" + QByteArray::number(i) + "@google.com\r\nDTSTART;VALUE=DATE:" + beginning.addDays(i).toString(u"yyyyMMdd"_s).toLatin1() + "\r\nSUMMARY:Událost " + QByteArray::number(i) + (i % 100 == 0 ? " u zubaře\r\nRRULE:FREQ=YEARLY" : "") + "\r\nEND:VEVENT\r\n";
        v += "END:VCALENDAR\r\n";
        QElapsedTimer m; m.start();
        const auto n = u.read(v);
        QCOMPARE(n.kind, Upload::Bulk);
        QCOMPARE(n.newCount, 5000);
        const auto a = m.restart();
        QCOMPARE(u.receive(n), Events::Ok);
        const auto b = m.restart();
        Events w(s.path());
        const auto c = m.restart();
        QVERIFY(w.occurrences(d("2026-12-28"), d("2027-02-07")).size() >= 42);
        const auto e = m.restart();
        const auto h = w.search(u"ZUBARE"_s, d("2026-12-24"));
        QVERIFY(h.size() == 44 && h.first().od.date() >= d("2026-12-24"));
        QCOMPARE(w.search(u"udalost 1"_s, d("2026-12-24")).size(), 200);
        QCOMPARE(w.search(u"Událost 1234"_s, d("2026-12-24")).size(), 1);
        const auto f = m.restart();
        const auto p = w.overview(d("2026-12-24"));
        qInfo("5000 events: read %lld, save %lld, load %lld, month %lld, search %lld, overview %lld ms", a, b, c, e, f, m.elapsed());
        QVERIFY(p[u"occurrences"_s].toArray().size() > 300);
        QVERIFY(e < 300);
        QCOMPARE(u.undo(), Events::Ok);
        QCOMPARE(u.count(), 0);
    }

    void reminder()
    {
        QTemporaryDir s;
        Events u(s.path());
        const auto when = [&](const char *today) {
            QStringList v;
            for (const auto &x : u.overview(d(today))[u"reminder"_s].toArray())
                v << QDateTime::fromString(x[u"when"_s].toString(), Qt::ISODate).toLocalTime().toString(u"d.M. H:mm"_s);
            return v;
        };
        auto z = den("Eva", "2027-03-28", Assignment::Yearly);
        z.remind = DayAhead;
        u.save(z, false);
        QCOMPARE(when("2027-03-20"), QStringList{u"27.3. 18:00"_s});
        QCOMPARE(u.assignment(u.occurrences(d("2027-03-28"), d("2027-03-28"))[0].uid, {}).remind, DayAhead);
        // Nine stays nine on the DST change day
        z = u.assignment(u.occurrences(d("2027-03-28"), d("2027-03-28"))[0].uid, u.occurrences(d("2027-03-28"), d("2027-03-28"))[0].original);
        z.remind = WeekDayCount;
        u.save(z, false);
        QCOMPARE(when("2027-03-20"), QStringList{u"28.3. 9:00"_s});
        u.undo(); u.undo();
        z = time("Zubař", "2027-03-29 14:30", "2027-03-29 15:00");
        z.remind = 60;
        u.save(z, false);
        QCOMPARE(when("2027-03-20"), QStringList{u"29.3. 13:30"_s});
        u.undo();
        u.receive(u.read(ics("UID:g\nDTSTART;VALUE=DATE:20270401\nSUMMARY:G\nBEGIN:VALARM\nACTION:DISPLAY\nDESCRIPTION:G\nTRIGGER:-P1D\nEND:VALARM\n")));
        QCOMPARE(when("2027-03-20"), QStringList{u"31.3. 18:00"_s});
    }

    void quickEntry_data()
    {
        QTest::addColumn<QString>("text"); QTest::addColumn<QString>("label"); QTest::addColumn<QString>("od"); QTest::addColumn<QString>("to_");
        const auto r = [](const char *a, const char *b, const char *c, const char *e) { QTest::newRow(a) << QString::fromUtf8(a) << QString::fromUtf8(b) << QString::fromLatin1(c) << QString::fromLatin1(e); };
        r("zubař 14:30", "zubař", "14:30", ""); r("14.30 zubař", "zubař", "14:30", ""); r("Zubař v 8:00, Praha", "Zubař, Praha", "8:00", ""); r("kino 19:00-21:15", "kino", "19:00", "21:15");
        r("oběd ve 12", "oběd", "12:00", ""); r("schůzka v 15 h s Janou", "schůzka s Janou", "15:00", ""); r("oslava v 15 lidech", "oslava v 15 lidech", "", ""); r("Eva 40", "Eva 40", "", "");
        r("autobus 25:10", "autobus 25:10", "", ""); r("verze 1.2.30", "verze 1.2.30", "", "");
    }
    void quickEntry()
    {
        QFETCH(QString, text); QFETCH(QString, label); QFETCH(QString, od); QFETCH(QString, to_);
        const auto v = quick(text);
        QCOMPARE(v.label, label);
        QCOMPARE(v.od.toString(u"H:mm"_s), od);
        QCOMPARE(v.to_.toString(u"H:mm"_s), to_);
    }
};
QTEST_GUILESS_MAIN(Trial)
#include "events.moc"
