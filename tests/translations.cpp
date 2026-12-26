// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "drives.h"
#include "language/time.h"
#include "bus.h"
#include <QTest>
#include <QTranslator>

class TranslationTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void czech_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("className");
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("services") << QStringLiteral("services") << QByteArray("Bus") << QByteArray("An administrator has to allow this change.");
        QTest::newRow("language") << QStringLiteral("language") << QByteArray("Cas") << QByteArray("The time couldn't be set.");
        QTest::newRow("programs") << QStringLiteral("programs") << QByteArray("ProgramsFromWindows") << QByteArray("The same program");
    }
    void czech()
    {
        QFETCH(QString, file);
        QFETCH(QByteArray, className);
        QFETCH(QByteArray, text);
        QTranslator t;
        QVERIFY(t.load(QLocale(QStringLiteral("cs_CZ")), file, QStringLiteral("_"), QStringLiteral(":/translations")));
        const QString v = t.translate(className.constData(), text.constData());
        QVERIFY2(!v.isEmpty() && v != QString::fromLatin1(text), qPrintable(v));
    }
};
QTEST_GUILESS_MAIN(TranslationTest)
#include "translations.moc"
