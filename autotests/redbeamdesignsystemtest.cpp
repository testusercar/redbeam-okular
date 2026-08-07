/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../shell/redbeamdesignsystem.h"

#include <QTest>

#include <cmath>

namespace
{
double relativeLuminance(const QColor &color)
{
    const auto linear = [](double value) {
        value /= 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.red()) + 0.7152 * linear(color.green()) + 0.0722 * linear(color.blue());
}

double contrastRatio(const QColor &first, const QColor &second)
{
    const double lighter = qMax(relativeLuminance(first), relativeLuminance(second));
    const double darker = qMin(relativeLuminance(first), relativeLuminance(second));
    return (lighter + 0.05) / (darker + 0.05);
}
}

class RedbeamDesignSystemTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void semanticTokenValues()
    {
        const auto dark = RedbeamDesign::semanticTokens(true);
        QCOMPARE(dark.canvas.name().toUpper(), QStringLiteral("#000000"));
        QCOMPARE(dark.chrome.name().toUpper(), QStringLiteral("#050505"));
        QCOMPARE(dark.panel.name().toUpper(), QStringLiteral("#080808"));
        QCOMPARE(dark.raised.name().toUpper(), QStringLiteral("#111111"));
        QCOMPARE(dark.brand.name().toUpper(), QStringLiteral("#FF4D55"));

        const auto light = RedbeamDesign::semanticTokens(false);
        QCOMPARE(light.canvas.name().toUpper(), QStringLiteral("#F5F5F4"));
        QCOMPARE(light.chrome.name().toUpper(), QStringLiteral("#FBFBFA"));
        QCOMPARE(light.panel.name().toUpper(), QStringLiteral("#FFFFFF"));
        QCOMPARE(light.primaryText.name().toUpper(), QStringLiteral("#1F1F1F"));
    }

    void textAndInteractionContrast_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("dark") << true;
        QTest::newRow("light") << false;
    }

    void textAndInteractionContrast()
    {
        QFETCH(bool, dark);
        const auto tokens = RedbeamDesign::semanticTokens(dark);
        for (const QColor &surface : {tokens.canvas, tokens.chrome, tokens.panel, tokens.raised, tokens.hover, tokens.selected}) {
            QVERIFY2(contrastRatio(tokens.primaryText, surface) >= 4.5, qPrintable(surface.name()));
        }
        QVERIFY(contrastRatio(tokens.secondaryText, tokens.panel) >= 4.5);
        QVERIFY(contrastRatio(tokens.mutedText, tokens.panel) >= 4.5);
        QVERIFY(contrastRatio(tokens.defaultIcon, tokens.panel) >= 3.0);
        QVERIFY(contrastRatio(tokens.focus, tokens.panel) >= 3.0);
    }
};

QTEST_MAIN(RedbeamDesignSystemTest)
#include "redbeamdesignsystemtest.moc"
