/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMDESIGNSYSTEM_H
#define REDBEAMDESIGNSYSTEM_H

#include <QColor>
#include <QString>

class QDialog;
class QToolButton;
class QWidget;

namespace RedbeamDesign
{
struct SemanticTokens
{
    QColor canvas;
    QColor chrome;
    QColor panel;
    QColor raised;
    QColor hover;
    QColor selected;
    QColor subtleBorder;
    QColor strongBorder;
    QColor primaryText;
    QColor secondaryText;
    QColor mutedText;
    QColor defaultIcon;
    QColor disabledIcon;
    QColor focus;
    QColor brand;
    QColor destructive;
};

SemanticTokens semanticTokens(bool dark);
QString applicationStyleSheet();
void apply(QWidget *root);
QToolButton *iconButton(const QString &iconName, const QString &accessibleName, QWidget *parent = nullptr);
QToolButton *textButton(const QString &text, QWidget *parent = nullptr, bool primary = false);
QDialog *createComponentGallery(QWidget *parent = nullptr);
}

#endif
