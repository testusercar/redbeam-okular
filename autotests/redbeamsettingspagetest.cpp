/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../redbeam/redbeamsettingsservice.h"
#include "../shell/redbeamsettingspage.h"

#include <KActionCollection>

#include <QAction>
#include <QCoreApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

class RedbeamSettingsPageTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void exposesTenAccessibleScrollableCategories();
    void searchesAliasesAndDeepLinks();
    void remembersIndependentScrollPositions();
    void exposesCommandsAndBackNavigation();
};

void RedbeamSettingsPageTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void RedbeamSettingsPageTest::exposesTenAccessibleScrollableCategories()
{
    RedbeamSettingsPage page(nullptr, false);
    page.resize(1200, 760);
    page.show();

    const auto categories = RedbeamSettingsService::instance()->categories();
    QCOMPARE(categories.size(), 10);
    auto *sidebar = page.findChild<QListWidget *>(QStringLiteral("redbeamSettingsCategories"));
    QVERIFY(sidebar);
    QCOMPARE(sidebar->count(), categories.size());
    QVERIFY(!sidebar->accessibleName().isEmpty());

    QSet<QScrollArea *> uniquePages;
    for (const auto &category : categories) {
        auto *scroll = page.findChild<QScrollArea *>(QStringLiteral("redbeamSettingsScroll_%1").arg(category.id));
        QVERIFY2(scroll, qPrintable(category.id));
        QVERIFY(!scroll->accessibleName().isEmpty());
        uniquePages.insert(scroll);
    }
    QCOMPARE(uniquePages.size(), categories.size());
}

void RedbeamSettingsPageTest::searchesAliasesAndDeepLinks()
{
    RedbeamSettingsPage page(nullptr, false);
    page.resize(1200, 760);
    page.show();
    auto *search = page.findChild<QLineEdit *>(QStringLiteral("redbeamSettingsSearch"));
    auto *sidebar = page.findChild<QListWidget *>(QStringLiteral("redbeamSettingsCategories"));
    auto *pages = page.findChild<QStackedWidget *>(QStringLiteral("redbeamSettingsPages"));
    QVERIFY(search);
    QVERIFY(sidebar);
    QVERIFY(pages);

    search->setText(QStringLiteral("trackpad"));
    QTRY_COMPARE(sidebar->count(), 1);
    QCOMPARE(sidebar->item(0)->text(), QStringLiteral("Pointer input mode"));
    QTest::mouseClick(sidebar->viewport(), Qt::LeftButton, Qt::NoModifier, sidebar->visualItemRect(sidebar->item(0)).center());
    QTRY_COMPARE(pages->currentWidget()->objectName(), QStringLiteral("redbeamSettingsScroll_input"));

    page.openSetting(QStringLiteral("appearance"), QStringLiteral("appearance.theme"));
    auto *themeRow = page.findChild<QWidget *>(QStringLiteral("redbeamSettingRow_appearance.theme"));
    QVERIFY(themeRow);
    QTRY_VERIFY(themeRow->property("searchHighlight").toBool());
}

void RedbeamSettingsPageTest::remembersIndependentScrollPositions()
{
    RedbeamSettingsPage page(nullptr, false);
    page.resize(960, 640);
    page.show();
    QTest::qWait(20);
    auto *advanced = page.findChild<QScrollArea *>(QStringLiteral("redbeamSettingsScroll_advanced"));
    auto *accessibility = page.findChild<QScrollArea *>(QStringLiteral("redbeamSettingsScroll_accessibility"));
    QVERIFY(advanced);
    QVERIFY(accessibility);

    page.openSetting(QStringLiteral("advanced"));
    QCoreApplication::processEvents();
    QVERIFY(advanced->verticalScrollBar()->maximum() > 0);
    const int advancedPosition = qMax(1, advanced->verticalScrollBar()->maximum() / 2);
    advanced->verticalScrollBar()->setValue(advancedPosition);
    page.openSetting(QStringLiteral("accessibility"));
    accessibility->verticalScrollBar()->setValue(accessibility->verticalScrollBar()->maximum());
    page.openSetting(QStringLiteral("advanced"));
    QCOMPARE(advanced->verticalScrollBar()->value(), advancedPosition);
}

void RedbeamSettingsPageTest::exposesCommandsAndBackNavigation()
{
    RedbeamSettingsPage page(nullptr, false);
    KActionCollection collection(&page);
    QAction *first = collection.addAction(QStringLiteral("test_first"));
    first->setText(QStringLiteral("First command"));
    first->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    first->setProperty("redbeamDefaultShortcuts", QStringList{QStringLiteral("Ctrl+1")});
    QAction *second = collection.addAction(QStringLiteral("test_second"));
    second->setText(QStringLiteral("Second command"));
    second->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    second->setProperty("redbeamDefaultShortcuts", QStringList{QStringLiteral("Ctrl+2")});
    page.setActionCollections({&collection});

    auto *table = page.findChild<QTreeWidget *>(QStringLiteral("redbeamShortcutTable"));
    QVERIFY(table);
    QCOMPARE(table->topLevelItemCount(), 2);

    QSignalSpy backSpy(&page, &RedbeamSettingsPage::backRequested);
    auto *back = page.findChild<QToolButton *>(QStringLiteral("redbeamSettingsBack"));
    QVERIFY(back);
    QVERIFY(!back->accessibleDescription().isEmpty());
    back->click();
    QCOMPARE(backSpy.count(), 1);
}

QTEST_MAIN(RedbeamSettingsPageTest)
#include "redbeamsettingspagetest.moc"
