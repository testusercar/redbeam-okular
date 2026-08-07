/*
    SPDX-FileCopyrightText: 2015 Alex Richardson <arichardson.kde@gmail.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include <KPluginFactory>
#include <QDebug>
#include <QDirIterator>
#include <QLibrary>
#include <QStringList>
#include <QTest>

#include "../generator.h"

class GeneratorsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void testLoadsCorrectly();
};

void GeneratorsTest::testLoadsCorrectly()
{
    QCoreApplication::setLibraryPaths(QStringList());
    QVERIFY2(QDir(QStringLiteral(GENERATORS_BUILD_DIR)).exists(), GENERATORS_BUILD_DIR);
    // find all possible generators in $CMAKE_BINARY_DIR/generators
    // We can't simply hardcore the list of generators since some might not be built
    // depending on which dependencies were found by CMake
    QStringList generatorLibs;
    QDir::Filters generatorFilters = QDir::Files;
#ifndef Q_OS_WIN
    generatorFilters |= QDir::Executable;
#endif
    QDirIterator it(QStringLiteral(GENERATORS_BUILD_DIR), generatorFilters, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        if (QLibrary::isLibrary(it.fileName())) {
            if (it.fileName().startsWith(QLatin1String("kio_"))) {
                continue; // don't check kio_msits.so
            }
            generatorLibs << it.fileInfo().absoluteFilePath();
        }
    }
    int failures = 0;
    int successful = 0;
    for (const QString &lib : std::as_const(generatorLibs)) {
        auto factory = KPluginFactory::loadFactory(KPluginMetaData(lib)).plugin;
        if (!factory) {
            qWarning() << "Could not get KPluginFactory for" << lib;
            failures++;
            continue;
        }
        Okular::Generator *generator = factory->create<Okular::Generator>();
        if (!generator) {
            qWarning() << "Failed to cast" << lib << "to Okular::Generator";
            // without the necessary Q_INTERFACES() qobject_cast fails!
            auto obj = factory->create<QObject>();
            qDebug() << "Object is of type " << obj->metaObject()->className();
            qDebug() << "dynamic_cast:" << dynamic_cast<Okular::Generator *>(obj);
            qDebug() << "qobject_cast:" << qobject_cast<Okular::Generator *>(obj);
            failures++;
            continue;
        }
        successful++;
    }
    qDebug() << "Successfully loaded" << successful << "generators";
    QCOMPARE(failures, 0);
#if REDBEAM_FOCUSED_BUILD
    QCOMPARE(successful, 3);
    const QString generatorNames = generatorLibs.join(QLatin1Char('\n')).toLower();
    QVERIFY(generatorNames.contains(QLatin1String("kimgio")));
    QVERIFY(generatorNames.contains(QLatin1String("poppler")));
    QVERIFY(generatorNames.contains(QLatin1String("tiff")));
#endif
}

QTEST_MAIN(GeneratorsTest)

#include "generatorstest.moc"
