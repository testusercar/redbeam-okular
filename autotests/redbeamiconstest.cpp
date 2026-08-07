/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamicons.h"

#include <QDir>
#include <QImage>
#include <QPixmap>
#include <QApplication>
#include <QPalette>
#include <QTest>

class RedbeamIconsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void bundledSetIsComplete()
    {
        const QStringList assets = QDir(QStringLiteral(":/redbeam/icons/lucide-line"))
                                       .entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name);
        QCOMPARE(assets.size(), 55);
        for (const QString &asset : assets) {
            QVERIFY2(RedbeamIcons::hasAsset(asset.chopped(4)), qPrintable(asset));
        }
    }

    void representativeIconsUseTheWholeLogicalCanvas_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("folder") << QStringLiteral("folder-documents");
        QTest::newRow("file") << QStringLiteral("document");
        QTest::newRow("zoom") << QStringLiteral("zoom-in");
        QTest::newRow("selection") << QStringLiteral("draw-rectangle");
        QTest::newRow("comment") << QStringLiteral("comment");
        QTest::newRow("right-sidebar") << QStringLiteral("right-sidebar");
        QTest::newRow("send") << QStringLiteral("document-send");
        QTest::newRow("new-tab") << QStringLiteral("plus");
        QTest::newRow("next") << QStringLiteral("arrow-right");
        QTest::newRow("maximize") << QStringLiteral("square");
    }

    void representativeIconsUseTheWholeLogicalCanvas()
    {
        QFETCH(QString, name);
        const QPixmap pixmap = RedbeamIcons::icon(name).pixmap(QSize(24, 24), QIcon::Normal, QIcon::Off);
        QVERIFY2(!pixmap.isNull(), qPrintable(name));
        const QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);

        int minX = image.width();
        int minY = image.height();
        int maxX = -1;
        int maxY = -1;
        int painted = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(image.pixel(x, y)) < 16) {
                    continue;
                }
                minX = qMin(minX, x);
                minY = qMin(minY, y);
                maxX = qMax(maxX, x);
                maxY = qMax(maxY, y);
                ++painted;
            }
        }

        QVERIFY2(painted > 20, qPrintable(name));
        QVERIFY2(maxX > image.width() * 0.65, qPrintable(name));
        QVERIFY2(maxY > image.height() * 0.65, qPrintable(name));
        QVERIFY2(minX < image.width() * 0.35, qPrintable(name));
        QVERIFY2(minY < image.height() * 0.35, qPrintable(name));
        QVERIFY2(maxX < image.width() - 1, qPrintable(name));
        QVERIFY2(maxY < image.height() - 1, qPrintable(name));
    }

    void iconsFollowTheApplicationTextPalette()
    {
        const QPalette originalPalette = qApp->palette();
        auto iconLightness = [] {
            const QImage image = RedbeamIcons::icon(QStringLiteral("search"))
                                     .pixmap(QSize(24, 24), QIcon::Normal, QIcon::Off)
                                     .toImage()
                                     .convertToFormat(QImage::Format_ARGB32);
            qint64 lightness = 0;
            int painted = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor pixel = QColor::fromRgba(image.pixel(x, y));
                    if (pixel.alpha() < 16) {
                        continue;
                    }
                    lightness += pixel.lightness();
                    ++painted;
                }
            }
            return painted > 0 ? static_cast<int>(lightness / painted) : -1;
        };

        QPalette darkPalette = originalPalette;
        darkPalette.setColor(QPalette::Window, QColor(QStringLiteral("#050505")));
        darkPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#f2f2f2")));
        qApp->setPalette(darkPalette);
        const int darkThemeIcon = iconLightness();

        QPalette lightPalette = originalPalette;
        lightPalette.setColor(QPalette::Window, QColor(QStringLiteral("#fbfbfa")));
        lightPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#1f1f1f")));
        qApp->setPalette(lightPalette);
        const int lightThemeIcon = iconLightness();
        qApp->setPalette(originalPalette);

        QVERIFY(darkThemeIcon >= 160);
        QVERIFY(lightThemeIcon >= 0);
        QVERIFY(lightThemeIcon < 100);
    }

    void semanticRolesAndSupportedSizesRender_data()
    {
        QTest::addColumn<int>("role");
        QTest::addColumn<int>("size");
        for (int role = static_cast<int>(RedbeamIcons::Role::Default);
             role <= static_cast<int>(RedbeamIcons::Role::OnAccent);
             ++role) {
            for (const int size : {14, 16, 18, 20}) {
                QTest::newRow(qPrintable(QStringLiteral("role-%1-size-%2").arg(role).arg(size))) << role << size;
            }
        }
    }

    void semanticRolesAndSupportedSizesRender()
    {
        QFETCH(int, role);
        QFETCH(int, size);
        const QPixmap pixmap = RedbeamIcons::icon(QStringLiteral("scan-line"), static_cast<RedbeamIcons::Role>(role)).pixmap(size, size);
        QVERIFY(!pixmap.isNull());
        QCOMPARE(pixmap.devicePixelRatio(), 2.0);
        QCOMPARE(pixmap.width(), size * 2);
        QCOMPARE(pixmap.height(), size * 2);
    }

    void unknownMappingsFailClosed()
    {
        QVERIFY(!RedbeamIcons::hasAsset(QStringLiteral("definitely-not-a-lucide-asset")));
        QVERIFY(RedbeamIcons::icon(QStringLiteral("definitely-not-a-lucide-asset")).isNull());
    }
};

QTEST_MAIN(RedbeamIconsTest)
#include "redbeamiconstest.moc"
