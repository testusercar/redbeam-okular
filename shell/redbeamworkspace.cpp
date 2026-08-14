/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamworkspace.h"

#include "redbeamdesignsystem.h"
#include "redbeamdiagnostics.h"
#include "redbeamicons.h"
#include "../kdocumentviewer.h"
#include "../redbeam/redbeamprojectsession.h"
#include "../redbeam/redbeamprovider.h"
#include "../redbeam/redbeamsettingsservice.h"
#include "../redbeam/redbeamviewerinterface.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KPluginFactory>
#include <KParts/ReadWritePart>

#include <QAction>
#include <QActionGroup>
#include <QAbstractButton>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCursor>
#include <QDir>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFrame>
#include <QFormLayout>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QIcon>
#include <QInputDialog>
#include <QJsonObject>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <functional>

namespace
{
bool redbeamDarkThemeActive(const QWidget *widget)
{
    const QWidget *window = widget ? widget->window() : nullptr;
    const QString theme = window ? window->property("redbeamTheme").toString() : QString();
    if (!theme.isEmpty()) return theme != QLatin1String("light");
    return widget && widget->palette().color(QPalette::Window).lightness() < 128;
}

class InlineScopeSwitch final : public QAbstractButton
{
public:
    explicit InlineScopeSwitch(QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(30, 17);
    }

    void setAccentColor(const QColor &color)
    {
        // An invalid color keeps the theme default (interactive link blue).
        m_accent = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool dark = redbeamDarkThemeActive(this);
        const QColor accent = m_accent.isValid()
            ? m_accent
            : (dark ? QColor(QStringLiteral("#5A9CFF")) : QColor(QStringLiteral("#3B7DE0")));
        const QColor track = isChecked() ? accent : (dark ? QColor(QStringLiteral("#292D34")) : QColor(QStringLiteral("#E1E3E8")));
        painter.setPen(hasFocus() ? QPen(dark ? QColor(QStringLiteral("#5A9CFF")) : QColor(QStringLiteral("#3B7DE0")), 1.0) : Qt::NoPen);
        painter.setBrush(track);
        painter.drawRoundedRect(QRectF(0.5, 0.5, width() - 1.0, height() - 1.0), 8.0, 8.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(isChecked() ? QColor(QStringLiteral("#FFFFFF")) : (dark ? QColor(QStringLiteral("#646B76")) : QColor(QStringLiteral("#9096A0"))));
        const qreal thumbX = isChecked() ? width() - 15.0 : 2.0;
        painter.drawEllipse(QRectF(thumbX, 2.0, 13.0, 13.0));
    }

private:
    QColor m_accent;
};

class CompactDoubleSpinBox final : public QDoubleSpinBox
{
public:
    explicit CompactDoubleSpinBox(QWidget *parent = nullptr)
        : QDoubleSpinBox(parent)
    {
    }

protected:
    QString textFromValue(double value) const override
    {
        QString text = QString::number(value, 'f', decimals());
        while (text.contains(QLatin1Char('.')) && text.endsWith(QLatin1Char('0'))) {
            text.chop(1);
        }
        if (text.endsWith(QLatin1Char('.'))) {
            text.chop(1);
        }
        return text;
    }
};

class MiddleElideLabel final : public QLabel
{
public:
    explicit MiddleElideLabel(const QString &text, QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMinimumWidth(0);
        setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        setFullText(text);
    }

    void setFullText(const QString &text)
    {
        m_fullText = text;
        setToolTip(text);
        setAccessibleName(text);
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(qMin(260, fontMetrics().horizontalAdvance(m_fullText)), qMax(17, fontMetrics().height()));
    }

    QSize minimumSizeHint() const override
    {
        return QSize(40, qMax(17, fontMetrics().height()));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setFont(font());
        painter.setPen(palette().color(foregroundRole()));
        const QRect available = contentsRect();
        const QFontMetrics metrics = fontMetrics();
        // Breadcrumbs render their final segment one step brighter than the
        // leading path, matching the design spec's crumb treatment.
        const QString separator = QStringLiteral("  ›  ");
        const int separatorIndex = m_fullText.lastIndexOf(separator);
        if (separatorIndex < 0) {
            painter.drawText(available,
                             alignment() | Qt::TextSingleLine,
                             metrics.elidedText(m_fullText, Qt::ElideMiddle, available.width()));
            return;
        }
        const bool dark = redbeamDarkThemeActive(this);
        const QColor brightColor = dark ? QColor(QStringLiteral("#9BA1AA")) : QColor(QStringLiteral("#5A6069"));
        const QString prefix = m_fullText.left(separatorIndex + separator.size());
        const QString suffix = m_fullText.mid(separatorIndex + separator.size());
        const int suffixWidth = metrics.horizontalAdvance(suffix);
        if (suffixWidth >= available.width()) {
            painter.setPen(brightColor);
            painter.drawText(available,
                             alignment() | Qt::TextSingleLine,
                             metrics.elidedText(suffix, Qt::ElideMiddle, available.width()));
            return;
        }
        const QString elidedPrefix = metrics.elidedText(prefix, Qt::ElideMiddle, available.width() - suffixWidth);
        painter.drawText(available, alignment() | Qt::TextSingleLine, elidedPrefix);
        painter.setPen(brightColor);
        painter.drawText(available.adjusted(metrics.horizontalAdvance(elidedPrefix), 0, 0, 0),
                         alignment() | Qt::TextSingleLine,
                         suffix);
    }

private:
    QString m_fullText;
};

class EstimateScopeRow final : public QFrame
{
public:
    EstimateScopeRow(const QString &scopeId,
                     const QString &labelText,
                     const QString &typeText,
                     const QColor &scopeColor,
                     std::function<void()> openScope,
                     std::function<void()> takeOff,
                     QWidget *parent)
        : QFrame(parent)
        , m_openScope(std::move(openScope))
    {
        setObjectName(QStringLiteral("redbeamEstimateScopeRow_%1").arg(scopeId));
        setMinimumHeight(48);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        const bool dark = redbeamDarkThemeActive(this);
        setStyleSheet(QStringLiteral(
            "QFrame#%1 { background:transparent; border:0; border-bottom:1px solid %2; }"
            "QFrame#%1:hover { background:%3; }"
            "QFrame#%1[keyboardCurrent=\"true\"] { background:%4; }"
            "QFrame#%1:focus { background:%4; border:1px solid %5; }"
            "QFrame#%1 QLabel { color:%6; background:transparent; border:0; }"
            "QFrame#%1 QLabel[secondary=\"true\"] { color:%7; }")
                          .arg(objectName(),
                               dark ? QStringLiteral("#24272d") : QStringLiteral("#e4e6ea"),
                               dark ? QStringLiteral("#22252b") : QStringLiteral("#e9eaee"),
                               dark ? QStringLiteral("#292d34") : QStringLiteral("#e1e3e8"),
                               dark ? QStringLiteral("#5a9cff") : QStringLiteral("#3b7de0"),
                               dark ? QStringLiteral("#e8eaed") : QStringLiteral("#1b1d22"),
                               dark ? QStringLiteral("#9ba1aa") : QStringLiteral("#5a6069")));
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(8, 4, 6, 4);
        layout->setSpacing(8);
        auto *dot = new QLabel(this);
        dot->setFixedSize(9, 9);
        dot->setStyleSheet(QStringLiteral("background:%1; border-radius:4px;").arg(scopeColor.name(QColor::HexRgb)));
        layout->addWidget(dot);
        auto *copy = new QWidget(this);
        auto *copyLayout = new QVBoxLayout(copy);
        copyLayout->setContentsMargins(0, 0, 0, 0);
        copyLayout->setSpacing(0);
        auto *label = new QLabel(labelText, copy);
        auto *type = new QLabel(typeText, copy);
        type->setProperty("secondary", true);
        copyLayout->addWidget(label);
        copyLayout->addWidget(type);
        layout->addWidget(copy, 1);
        m_takeOff = new QToolButton(this);
        m_takeOff->setObjectName(QStringLiteral("redbeamEstimateScopeTakeOff_%1").arg(scopeId));
        m_takeOff->setText(i18n("Take off"));
        m_takeOff->setIcon(RedbeamIcons::icon(QStringLiteral("crosshair"), QColor(QStringLiteral("#050505"))));
        m_takeOff->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_takeOff->setStyleSheet(QStringLiteral(
            "QToolButton { color:#050505; background:%1; border:0; border-radius:6px; padding:4px 8px; font-size:12px; font-weight:600; }")
                                     .arg(scopeColor.name(QColor::HexRgb)));
        layout->addWidget(m_takeOff);
        connect(m_takeOff, &QToolButton::clicked, this, [takeOff = std::move(takeOff)] {
            if (takeOff) takeOff();
        });
    }

    void setKeyboardCurrent(bool current)
    {
        setProperty("keyboardCurrent", current);
        style()->unpolish(this);
        style()->polish(this);
        update();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) && m_openScope) {
            m_openScope();
            event->accept();
            return;
        }
        QFrame::keyPressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_openScope) {
            m_openScope();
            event->accept();
            return;
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    QToolButton *m_takeOff = nullptr;
    std::function<void()> m_openScope;
};

class TitleDragArea final : public QWidget
{
public:
    explicit TitleDragArea(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("redbeamTitleDragArea"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumWidth(12);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && window() && window()->windowHandle()) {
            window()->windowHandle()->startSystemMove();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && window()) {
            window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
            event->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }
};

QIcon scopeColorIcon(const QString &colorName)
{
    QColor color(colorName);
    if (!color.isValid()) {
        color = QColor(QStringLiteral("#6f7785"));
    }
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QRectF(3, 3, 10, 10));
    return QIcon(pixmap);
}

QString humanizedLabel(QString value)
{
    value.replace(QLatin1Char('_'), QLatin1Char(' '));
    value.replace(QLatin1Char('-'), QLatin1Char(' '));
    for (qsizetype index = value.size() - 1; index > 0; --index) {
        if (value.at(index).isUpper() && value.at(index - 1).isLower()) {
            value.insert(index, QLatin1Char(' '));
        }
    }
    value = value.simplified();
    if (!value.isEmpty()) value[0] = value.at(0).toUpper();
    return value;
}

QString redbeamScaleDisplayLabel(double feetPerPdfPoint)
{
    if (!(feetPerPdfPoint > 0.0) || !std::isfinite(feetPerPdfPoint)) return i18n("Scale unset");
    const double ratio = feetPerPdfPoint * 12.0 * 72.0;
    struct ImperialScale {
        double ratio;
        const char *label;
    };
    static const ImperialScale imperial[] = {
        {384.0, "1/32\" = 1'-0\""},
        {192.0, "1/16\" = 1'-0\""},
        {128.0, "3/32\" = 1'-0\""},
        {96.0, "1/8\" = 1'-0\""},
        {64.0, "3/16\" = 1'-0\""},
        {48.0, "1/4\" = 1'-0\""},
        {32.0, "3/8\" = 1'-0\""},
        {24.0, "1/2\" = 1'-0\""},
        {16.0, "3/4\" = 1'-0\""},
        {12.0, "1\" = 1'-0\""},
        {8.0, "1-1/2\" = 1'-0\""},
        {4.0, "3\" = 1'-0\""},
    };
    for (const ImperialScale &scale : imperial) {
        if (qAbs(ratio - scale.ratio) / scale.ratio <= 0.001) return QString::fromLatin1(scale.label);
    }
    const double rounded = qRound(ratio);
    return qAbs(ratio - rounded) <= 0.02
        ? QStringLiteral("1:%1").arg(qRound(ratio))
        : QStringLiteral("1:%1").arg(QString::number(ratio, 'f', 1));
}

QString compactJsonValue(const QJsonValue &value)
{
    if (value.isString()) {
        const QString text = value.toString().trimmed();
        if (text.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0) return i18n("On");
        if (text.compare(QLatin1String("false"), Qt::CaseInsensitive) == 0) return i18n("Off");
        return text.isEmpty() ? i18n("Not set") : text;
    }
    if (value.isBool()) return value.toBool() ? i18n("On") : i18n("Off");
    if (value.isDouble()) return QString::number(value.toDouble(), 'g', 12);
    if (value.isNull() || value.isUndefined()) return QStringLiteral("—");
    if (value.isObject()) return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    if (value.isArray()) return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    return QStringLiteral("—");
}

QJsonObject defaultScopeSpecifications(const QString &scopeType)
{
    QJsonObject specifications{
        {QStringLiteral("scopeColor"), QStringLiteral("#4C8DFF")},
        {QStringLiteral("layoutPreviewActive"), QStringLiteral("false")},
        {QStringLiteral("showOverflowPreview"), QStringLiteral("true")},
        {QStringLiteral("yieldGranularity"), QStringLiteral("full")},
        {QStringLiteral("alignSeams"), QStringLiteral("false")},
        {QStringLiteral("profileWidthInches"), QString()},
        {QStringLiteral("profileHeightInches"), QString()},
        {QStringLiteral("spacing"), QString()},
        {QStringLiteral("spacingUnit"), QStringLiteral("in")},
        {QStringLiteral("stockLength"), QString()},
        {QStringLiteral("stockLengthUnit"), QStringLiteral("ft")},
        {QStringLiteral("maxConnectorSpacing"), QStringLiteral("3")},
        {QStringLiteral("maxConnectorSpacingUnit"), QStringLiteral("ft")},
        {QStringLiteral("showJoiners"), QStringLiteral("true")},
        {QStringLiteral("showEndCaps"), QStringLiteral("true")},
        {QStringLiteral("showConnectors"), QStringLiteral("true")},
    };

    if (scopeType == QLatin1String("baffle_cassette")) {
        specifications.insert(QStringLiteral("cassetteWidth"), QString());
        specifications.insert(QStringLiteral("cassetteWidthUnit"), QStringLiteral("in"));
        specifications.insert(QStringLiteral("showEndCaps"), QStringLiteral("false"));
    } else if (scopeType == QLatin1String("panels")) {
        specifications.insert(QStringLiteral("panelWidth"), QString());
        specifications.insert(QStringLiteral("panelWidthUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("panelLength"), QString());
        specifications.insert(QStringLiteral("panelLengthUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("perimeterTrimLength"), QString());
        specifications.insert(QStringLiteral("perimeterTrimLengthUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("panelGranularity"), QStringLiteral("full"));
        specifications.insert(QStringLiteral("yieldGranularity"), QStringLiteral("full"));
        specifications.insert(QStringLiteral("alignSeams"), QStringLiteral("true"));
        specifications.insert(QStringLiteral("showJoiners"), QStringLiteral("false"));
        specifications.insert(QStringLiteral("showEndCaps"), QStringLiteral("false"));
        specifications.insert(QStringLiteral("showConnectors"), QStringLiteral("false"));
    } else if (scopeType == QLatin1String("planks")) {
        specifications.insert(QStringLiteral("plankWidth"), QString());
        specifications.insert(QStringLiteral("plankWidthUnit"), QStringLiteral("in"));
        specifications.insert(QStringLiteral("revealSpacing"), QStringLiteral("0"));
        specifications.insert(QStringLiteral("revealSpacingUnit"), QStringLiteral("in"));
        specifications.insert(QStringLiteral("railLength"), QString());
        specifications.insert(QStringLiteral("railLengthUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("minRailSpacing"), QString());
        specifications.insert(QStringLiteral("minRailSpacingUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("maxRailSpacing"), QString());
        specifications.insert(QStringLiteral("maxRailSpacingUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("perimeterTrimLength"), QString());
        specifications.insert(QStringLiteral("perimeterTrimLengthUnit"), QStringLiteral("ft"));
        specifications.insert(QStringLiteral("showJoiners"), QStringLiteral("false"));
        specifications.insert(QStringLiteral("showEndCaps"), QStringLiteral("false"));
        specifications.insert(QStringLiteral("showConnectors"), QStringLiteral("false"));
    }
    return specifications;
}

QJsonObject mergedScopeSpecifications(const QString &scopeType, const QJsonObject &existing)
{
    QJsonObject merged = defaultScopeSpecifications(scopeType);
    for (auto it = existing.constBegin(); it != existing.constEnd(); ++it) merged.insert(it.key(), it.value());
    if (scopeType == QLatin1String("panels")) {
        const QString granularity = merged.value(QStringLiteral("panelGranularity")).toString().toLower();
        merged.insert(QStringLiteral("panelGranularity"), granularity == QLatin1String("half") ? QStringLiteral("half") : QStringLiteral("full"));
        merged.insert(QStringLiteral("yieldGranularity"), QStringLiteral("full"));
    } else {
        merged.remove(QStringLiteral("panelGranularity"));
    }
    return merged;
}

bool scopeBoolean(const QJsonObject &specifications, const QString &key, bool defaultValue = false)
{
    const QJsonValue value = specifications.value(key);
    if (value.isBool()) return value.toBool();
    if (value.isString()) {
        if (value.toString().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0) return true;
        if (value.toString().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0) return false;
    }
    return defaultValue;
}

QString normalizedScopeType(QString scopeType)
{
    scopeType = scopeType.trimmed().toLower();
    scopeType.replace(QLatin1Char(' '), QLatin1Char('_'));
    scopeType.replace(QLatin1Char('-'), QLatin1Char('_'));
    if (scopeType == QLatin1String("panel")) return QStringLiteral("panels");
    if (scopeType == QLatin1String("plank")) return QStringLiteral("planks");
    if (scopeType == QLatin1String("cassette") || scopeType == QLatin1String("baffle_cassettes")) return QStringLiteral("baffle_cassette");
    if (scopeType == QLatin1String("custom") || scopeType == QLatin1String("customassembly")) return QStringLiteral("custom_assembly");
    if (scopeType != QLatin1String("baffle") && scopeType != QLatin1String("baffle_cassette")
        && scopeType != QLatin1String("panels") && scopeType != QLatin1String("planks")
        && scopeType != QLatin1String("custom_assembly")) {
        return QStringLiteral("baffle");
    }
    return scopeType;
}

QString scopeControlSuffix(const QString &key)
{
    QString suffix = key;
    if (!suffix.isEmpty()) suffix[0] = suffix.at(0).toUpper();
    return suffix;
}

QFont redbeamMonoFont()
{
    QFont font(QStringLiteral("IBM Plex Mono"));
    font.setStyleHint(QFont::Monospace);
    return font;
}

void addInactiveListItem(QListWidget *list, const QString &text)
{
    auto *item = new QListWidgetItem(text, list);
    item->setFlags(Qt::NoItemFlags);
    item->setForeground(QColor(redbeamDarkThemeActive(list) ? QStringLiteral("#646b76") : QStringLiteral("#9096a0")));
    item->setSizeHint(QSize(item->sizeHint().width(), 32));
}

// Section headers are 10px uppercase micro-labels with +0.8px letter spacing.
// Qt stylesheets cannot express letter-spacing or text-transform, so the label
// font and casing are applied here; color comes from the theme stylesheet.
void applySectionHeaderLabel(QLabel *label)
{
    if (!label) return;
    QFont font = label->font();
    font.setPixelSize(10);
    font.setWeight(QFont::DemiBold);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
    label->setFont(font);
    label->setText(label->text().toUpper());
    // Section header rows are 30px tall; the label carries the height so the
    // icon and trailing controls center against it.
    label->setMinimumHeight(30);
}

void addKeyValueListItem(QListWidget *list,
                         const QString &labelText,
                         const QString &valueText,
                         const QColor &identityColor = QColor())
{
    if (!list) return;
    auto *item = new QListWidgetItem(list);
    item->setFlags(Qt::ItemIsEnabled);
    item->setSizeHint(QSize(item->sizeHint().width(), 32));

    auto *row = new QWidget(list);
    row->setObjectName(QStringLiteral("redbeamKeyValueRow"));
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(8, 0, 8, 0);
    layout->setSpacing(7);
    auto *label = new QLabel(labelText, row);
    label->setProperty("secondary", true);
    const bool darkRow = redbeamDarkThemeActive(list);
    label->setStyleSheet(darkRow ? QStringLiteral("color:#9ba1aa;") : QStringLiteral("color:#5a6069;"));
    layout->addWidget(label, 1);
    if (identityColor.isValid()) {
        auto *dot = new QLabel(row);
        dot->setFixedSize(8, 8);
        dot->setStyleSheet(QStringLiteral("background:%1; border-radius:4px;").arg(identityColor.name(QColor::HexRgb)));
        layout->addWidget(dot);
    }
    auto *value = new QLabel(valueText.isEmpty() ? QStringLiteral("\u2014") : valueText, row);
    QFont valueFont = redbeamMonoFont();
    valueFont.setPixelSize(11);
    value->setFont(valueFont);
    value->setStyleSheet(darkRow ? QStringLiteral("color:#e8eaed;") : QStringLiteral("color:#1b1d22;"));
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(value);
    list->setItemWidget(item, row);
}

void fitDetailList(QListWidget *list, int maximumHeight)
{
    if (!list) return;
    int contentHeight = 2 * list->frameWidth();
    if (list->count() == 0) {
        contentHeight += 32;
    }
    for (int row = 0; row < list->count(); ++row) {
        contentHeight += list->sizeHintForRow(row);
    }
    // Sections keep a stable, bounded height: fit the content up to the cap,
    // then let the list scroll internally instead of growing the section and
    // starving its siblings out of the panel.
    list->setFixedHeight(qMin(maximumHeight, contentHeight + 1));
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
}

void prepareNamedInputDialog(QInputDialog *dialog, QWidget *parent, const QString &dialogName)
{
    if (!dialog) return;

    dialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    dialog->setWindowModality(Qt::WindowModal);

    // QInputDialog constructs some platform controls lazily. Name and position
    // them after the nested event loop starts so the automation bridge always
    // sees the same targets, including on the offscreen platform plugin.
    QTimer::singleShot(0, dialog, [dialog, parent, dialogName]() {
        if (QLineEdit *edit = dialog->findChild<QLineEdit *>()) {
            edit->setObjectName(dialogName + QStringLiteral("Input"));
        }
        if (QComboBox *combo = dialog->findChild<QComboBox *>()) {
            combo->setObjectName(dialogName + QStringLiteral("Options"));
        }
        if (QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>()) {
            buttons->setObjectName(dialogName + QStringLiteral("Buttons"));
            if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) {
                ok->setObjectName(dialogName + QStringLiteral("Accept"));
            }
            if (QAbstractButton *cancel = buttons->button(QDialogButtonBox::Cancel)) {
                cancel->setObjectName(dialogName + QStringLiteral("Cancel"));
            }
        }

        dialog->ensurePolished();
        dialog->adjustSize();
        QWidget *host = parent ? parent->window() : nullptr;
        if (host) {
            const QPoint topLeft = host->mapToGlobal(QPoint(0, 0));
            const int x = topLeft.x() + std::max(0, (host->width() - dialog->width()) / 2);
            const int y = topLeft.y() + std::max(0, (host->height() - dialog->height()) / 2);
            dialog->move(x, y);
        }
    });
}

QString namedTextPrompt(QWidget *parent,
                        const QString &dialogName,
                        const QString &title,
                        const QString &label,
                        const QString &suggested,
                        bool *accepted)
{
    QInputDialog dialog(parent);
    dialog.setObjectName(dialogName);
    dialog.setWindowTitle(title);
    dialog.setLabelText(label);
    dialog.setInputMode(QInputDialog::TextInput);
    dialog.setTextValue(suggested);
    prepareNamedInputDialog(&dialog, parent, dialogName);
    if (QLineEdit *edit = dialog.findChild<QLineEdit *>()) {
        edit->setObjectName(dialogName + QStringLiteral("Input"));
        edit->selectAll();
    }
    if (QDialogButtonBox *buttons = dialog.findChild<QDialogButtonBox *>()) {
        if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) ok->setObjectName(dialogName + QStringLiteral("Accept"));
        if (QAbstractButton *cancel = buttons->button(QDialogButtonBox::Cancel)) cancel->setObjectName(dialogName + QStringLiteral("Cancel"));
    }
    const bool confirmed = dialog.exec() == QDialog::Accepted;
    if (accepted) *accepted = confirmed;
    return confirmed ? dialog.textValue().trimmed() : QString();
}

QString namedItemPrompt(QWidget *parent,
                        const QString &dialogName,
                        const QString &title,
                        const QString &label,
                        const QStringList &items,
                        bool *accepted)
{
    QInputDialog dialog(parent);
    dialog.setObjectName(dialogName);
    dialog.setWindowTitle(title);
    dialog.setLabelText(label);
    dialog.setComboBoxItems(items);
    dialog.setComboBoxEditable(false);
    prepareNamedInputDialog(&dialog, parent, dialogName);
    if (QComboBox *combo = dialog.findChild<QComboBox *>()) combo->setObjectName(dialogName + QStringLiteral("Options"));
    if (QDialogButtonBox *buttons = dialog.findChild<QDialogButtonBox *>()) {
        if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) ok->setObjectName(dialogName + QStringLiteral("Accept"));
        if (QAbstractButton *cancel = buttons->button(QDialogButtonBox::Cancel)) cancel->setObjectName(dialogName + QStringLiteral("Cancel"));
    }
    const bool confirmed = dialog.exec() == QDialog::Accepted;
    if (accepted) *accepted = confirmed;
    return confirmed ? dialog.textValue() : QString();
}

QString quantityText(double quantity)
{
    QString text = QString::number(quantity, 'f', 3);
    while (text.contains(QLatin1Char('.')) && text.endsWith(QLatin1Char('0'))) text.chop(1);
    if (text.endsWith(QLatin1Char('.'))) text.chop(1);
    return text;
}

void addFloatingShadow(QWidget *widget, int blurRadius = 12, int verticalOffset = 2)
{
    if (!widget) return;
    auto *shadow = new QGraphicsDropShadowEffect(widget);
    shadow->setBlurRadius(blurRadius);
    shadow->setOffset(0, verticalOffset);
    shadow->setColor(QColor(0, 0, 0, 125));
    widget->setGraphicsEffect(shadow);
}

// Item-D scope picker: a design-native popup replacing the naked QMenu scope
// switcher. Anchored above the scope pill; supports Up/Down/Enter/Escape.
class RedbeamScopePickerPopup final : public QFrame
{
public:
    struct ScopeEntry {
        QString id;
        QString label;
        QString meta;
        QColor color;
        bool active = false;
    };

    RedbeamScopePickerPopup(const QString &estimateName,
                            const QList<ScopeEntry> &entries,
                            QWidget *anchor,
                            std::function<void(const QString &)> onScopeChosen,
                            std::function<void()> onNewScope)
        : QFrame(anchor ? anchor->window() : nullptr, Qt::Popup | Qt::FramelessWindowHint)
        , m_onScopeChosen(std::move(onScopeChosen))
        , m_onNewScope(std::move(onNewScope))
    {
        setObjectName(QStringLiteral("redbeamScopePickerPopup"));
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        const bool dark = redbeamDarkThemeActive(anchor);
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(14, 14, 14, 14);
        auto *surface = new QFrame(this);
        surface->setObjectName(QStringLiteral("redbeamScopePickerSurface"));
        surface->setStyleSheet(QStringLiteral(
                                   "QFrame#redbeamScopePickerSurface { background:%1; border:1px solid %2; border-radius:10px; }"
                                   "QFrame#redbeamScopePickerSurface QLabel { background:transparent; border:0; }")
                                   .arg(dark ? QStringLiteral("#1D2025") : QStringLiteral("#FFFFFF"),
                                        dark ? QStringLiteral("#32363E") : QStringLiteral("#D2D5DB")));
        addFloatingShadowForPicker(surface);
        outer->addWidget(surface);
        auto *layout = new QVBoxLayout(surface);
        layout->setContentsMargins(6, 8, 6, 6);
        layout->setSpacing(1);

        auto *header = new QLabel(estimateName.isEmpty() ? i18n("SCOPES") : estimateName.toUpper(), surface);
        header->setObjectName(QStringLiteral("redbeamScopePickerHeader"));
        QFont headerFont = header->font();
        headerFont.setPixelSize(10);
        headerFont.setWeight(QFont::DemiBold);
        headerFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        header->setFont(headerFont);
        header->setStyleSheet(QStringLiteral("color:%1; padding:0 8px 4px 8px;").arg(dark ? QStringLiteral("#7E848E") : QStringLiteral("#7B818B")));
        layout->addWidget(header);

        const QString rowStyle = QStringLiteral(
                                     "QFrame[pickerRow=\"true\"] { background:transparent; border:0; border-radius:6px; }"
                                     "QFrame[pickerRow=\"true\"]:hover, QFrame[pickerRow=\"true\"][kbCurrent=\"true\"] { background:%1; }"
                                     "QFrame[pickerRow=\"true\"] QLabel { color:%2; }"
                                     "QFrame[pickerRow=\"true\"] QLabel[secondary=\"true\"] { color:%3; }")
                                     .arg(dark ? QStringLiteral("#22252B") : QStringLiteral("#E9EAEE"),
                                          dark ? QStringLiteral("#E8EAED") : QStringLiteral("#1B1D22"),
                                          dark ? QStringLiteral("#7E848E") : QStringLiteral("#7B818B"));

        int rowIndex = 0;
        for (const ScopeEntry &entry : entries) {
            auto *row = new QFrame(surface);
            row->setObjectName(QStringLiteral("redbeamScopePickerRow_%1").arg(rowIndex++));
            row->setProperty("pickerRow", true);
            row->setProperty("scopeId", entry.id);
            row->setCursor(Qt::PointingHandCursor);
            row->setStyleSheet(rowStyle);
            row->setMinimumWidth(252);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(8, 6, 8, 6);
            rowLayout->setSpacing(8);
            auto *dot = new QLabel(row);
            dot->setFixedSize(9, 9);
            dot->setStyleSheet(QStringLiteral("background:%1; border-radius:4px;").arg((entry.color.isValid() ? entry.color : QColor(QStringLiteral("#6F7785"))).name(QColor::HexRgb)));
            rowLayout->addWidget(dot);
            auto *copy = new QWidget(row);
            auto *copyLayout = new QVBoxLayout(copy);
            copyLayout->setContentsMargins(0, 0, 0, 0);
            copyLayout->setSpacing(0);
            auto *name = new QLabel(entry.label, copy);
            QFont nameFont = name->font();
            nameFont.setPixelSize(12);
            if (entry.active) nameFont.setWeight(QFont::DemiBold);
            name->setFont(nameFont);
            copyLayout->addWidget(name);
            if (!entry.meta.isEmpty()) {
                auto *meta = new QLabel(entry.meta, copy);
                meta->setProperty("secondary", true);
                QFont metaFont = meta->font();
                metaFont.setPixelSize(10);
                meta->setFont(metaFont);
                copyLayout->addWidget(meta);
            }
            rowLayout->addWidget(copy, 1);
            if (entry.active) {
                auto *check = new QLabel(row);
                check->setPixmap(RedbeamIcons::icon(QStringLiteral("check"), RedbeamIcons::Role::Selected).pixmap(14, 14));
                rowLayout->addWidget(check);
            }
            row->installEventFilter(this);
            layout->addWidget(row);
            m_rows.append(row);
        }

        auto *divider = new QFrame(surface);
        divider->setFixedHeight(1);
        divider->setStyleSheet(QStringLiteral("background:%1; border:0; margin:0 4px;").arg(dark ? QStringLiteral("#2A2E35") : QStringLiteral("#E4E6EA")));
        layout->addWidget(divider);

        auto *newScopeRow = new QFrame(surface);
        newScopeRow->setObjectName(QStringLiteral("redbeamScopePickerNewScope"));
        newScopeRow->setProperty("pickerRow", true);
        newScopeRow->setProperty("newScopeRow", true);
        newScopeRow->setCursor(Qt::PointingHandCursor);
        newScopeRow->setStyleSheet(rowStyle);
        auto *newScopeLayout = new QHBoxLayout(newScopeRow);
        newScopeLayout->setContentsMargins(8, 6, 8, 6);
        newScopeLayout->setSpacing(8);
        auto *plus = new QLabel(newScopeRow);
        plus->setPixmap(RedbeamIcons::icon(QStringLiteral("plus"), RedbeamIcons::Role::Muted).pixmap(14, 14));
        newScopeLayout->addWidget(plus);
        auto *newScopeLabel = new QLabel(i18n("New scope"), newScopeRow);
        QFont newScopeFont = newScopeLabel->font();
        newScopeFont.setPixelSize(12);
        newScopeLabel->setFont(newScopeFont);
        newScopeLayout->addWidget(newScopeLabel, 1);
        newScopeRow->installEventFilter(this);
        layout->addWidget(newScopeRow);
        m_rows.append(newScopeRow);

        // Preselect the active scope for keyboard navigation.
        for (int index = 0; index < m_rows.size(); ++index) {
            if (m_rows.at(index)->property("scopeId").toString().isEmpty()) continue;
            if (entries.value(index).active) {
                setKeyboardRow(index);
                break;
            }
        }
        setFocusPolicy(Qt::StrongFocus);
    }

    void openAboveAnchor(QWidget *anchor)
    {
        adjustSize();
        if (anchor) {
            const QPoint anchorTopLeft = anchor->mapToGlobal(QPoint(0, 0));
            // Shadow margins are part of the widget; overlap them so the
            // visible surface sits 6 px above the pill, left-aligned to it.
            move(anchorTopLeft.x() - 14, anchorTopLeft.y() - height() + 8);
        }
        show();
        setFocus(Qt::PopupFocusReason);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonRelease) {
            if (auto *row = qobject_cast<QFrame *>(watched); row && row->property("pickerRow").toBool()) {
                activateRow(row);
                return true;
            }
        }
        return QFrame::eventFilter(watched, event);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            close();
            return;
        }
        if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Up) {
            if (m_rows.isEmpty()) return;
            const int delta = event->key() == Qt::Key_Down ? 1 : -1;
            int next = m_keyboardRow;
            next = next < 0 ? (delta > 0 ? 0 : m_rows.size() - 1) : (next + delta + m_rows.size()) % m_rows.size();
            setKeyboardRow(next);
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (m_keyboardRow >= 0 && m_keyboardRow < m_rows.size()) {
                activateRow(m_rows.at(m_keyboardRow));
            }
            return;
        }
        QFrame::keyPressEvent(event);
    }

private:
    static void addFloatingShadowForPicker(QWidget *widget)
    {
        auto *shadow = new QGraphicsDropShadowEffect(widget);
        shadow->setBlurRadius(22);
        shadow->setOffset(0, 4);
        shadow->setColor(QColor(0, 0, 0, 130));
        widget->setGraphicsEffect(shadow);
    }

    void setKeyboardRow(int index)
    {
        if (m_keyboardRow >= 0 && m_keyboardRow < m_rows.size()) {
            m_rows.at(m_keyboardRow)->setProperty("kbCurrent", false);
            m_rows.at(m_keyboardRow)->style()->unpolish(m_rows.at(m_keyboardRow));
            m_rows.at(m_keyboardRow)->style()->polish(m_rows.at(m_keyboardRow));
        }
        m_keyboardRow = index;
        if (m_keyboardRow >= 0 && m_keyboardRow < m_rows.size()) {
            m_rows.at(m_keyboardRow)->setProperty("kbCurrent", true);
            m_rows.at(m_keyboardRow)->style()->unpolish(m_rows.at(m_keyboardRow));
            m_rows.at(m_keyboardRow)->style()->polish(m_rows.at(m_keyboardRow));
        }
    }

    void activateRow(QFrame *row)
    {
        const QString scopeId = row->property("scopeId").toString();
        const bool isNewScope = row->property("newScopeRow").toBool();
        close();
        if (isNewScope) {
            if (m_onNewScope) m_onNewScope();
        } else if (!scopeId.isEmpty() && m_onScopeChosen) {
            m_onScopeChosen(scopeId);
        }
    }

    QList<QFrame *> m_rows;
    int m_keyboardRow = -1;
    std::function<void(const QString &)> m_onScopeChosen;
    std::function<void()> m_onNewScope;
};

QString messageText(const QJsonValue &content)
{
    if (content.isString()) {
        return content.toString();
    }
    const QJsonObject object = content.toObject();
    const QString text = object.value(QStringLiteral("text")).toString();
    return text.isEmpty() ? QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)) : text;
}

QString agentErrorText(const QString &message)
{
    if (message.contains(QLatin1String("runtimeWorkspaceRoots"), Qt::CaseInsensitive)
        && message.contains(QLatin1String("experimentalApi"), Qt::CaseInsensitive)) {
        return i18n("Codex could not start the project workspace. REDBEAM needs to reconnect using workspace support.");
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(message.trimmed().toUtf8(), &parseError);
    if (parseError.error == QJsonParseError::NoError && document.isObject()) {
        const QJsonObject payload = document.object();
        const QJsonObject error = payload.value(QStringLiteral("error")).toObject();
        const QString nestedMessage = error.value(QStringLiteral("message")).toString();
        if (!nestedMessage.isEmpty()) {
            return nestedMessage;
        }
        const QString topLevelMessage = payload.value(QStringLiteral("message")).toString();
        if (!topLevelMessage.isEmpty()) {
            return topLevelMessage;
        }
    }
    return message;
}

QString activityLabel(const QJsonObject &event)
{
    QString label = event.value(QStringLiteral("eventType")).toString();
    label.replace(QLatin1Char('_'), QLatin1Char(' '));
    label.replace(QLatin1Char('.'), QStringLiteral(" · "));
    return label + QStringLiteral("\n") + event.value(QStringLiteral("createdAt")).toString();
}

QString providerDisplayName(const QString &providerId)
{
    return providerId == QLatin1String("claude") ? QStringLiteral("Claude") : QStringLiteral("Codex");
}

QString authStateText(RedbeamProviderAuthState state)
{
    switch (state) {
    case RedbeamProviderAuthState::SignedOut: return i18n("Signed out");
    case RedbeamProviderAuthState::Authorizing: return i18n("Sign-in pending");
    case RedbeamProviderAuthState::Ready: return i18n("Ready");
    case RedbeamProviderAuthState::Error: return i18n("Needs attention");
    case RedbeamProviderAuthState::Unknown: return i18n("Checking");
    }
    return i18n("Checking");
}

}

RedbeamWorkspaceTopBar::RedbeamWorkspaceTopBar(QWidget *parent)
    : QToolBar(parent)
{
    setObjectName(QStringLiteral("redbeamTopBar"));
    setMovable(false);
    setFloatable(false);
    setContextMenuPolicy(Qt::PreventContextMenu);
    setIconSize(QSize(18, 18));
    setFixedHeight(42);
    if (layout()) {
        layout()->setContentsMargins(0, 0, 0, 0);
        layout()->setSpacing(0);
    }

    m_logoButton = RedbeamDesign::iconButton(QStringLiteral("scan-line"), i18n("REDBEAM menu"), this);
    m_logoButton->setIcon(RedbeamIcons::icon(QStringLiteral("scan-line"), QColor(QStringLiteral("#FF4D55"))));
    m_logoButton->setObjectName(QStringLiteral("redbeamLogoButton"));
    m_logoButton->setFixedSize(42, 42);
    m_logoButton->setPopupMode(QToolButton::InstantPopup);
    addWidget(m_logoButton);

    m_projectButton = RedbeamDesign::textButton(i18n("Project"), this);
    m_projectButton->setObjectName(QStringLiteral("redbeamProjectSwitcher"));
    m_projectButton->setProperty("workspaceIdentity", true);
    m_projectButton->setIcon(RedbeamIcons::icon(QStringLiteral("folder-documents"), RedbeamIcons::Role::Default));
    m_projectButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_projectButton->setPopupMode(QToolButton::InstantPopup);
    // Hug the project name like the mock's .proj cell; cap so pathological
    // names cannot push the tab strip off screen.
    m_projectButton->setMaximumWidth(280);
    m_projectMenu = new QMenu(m_projectButton);
    connect(m_projectMenu, &QMenu::aboutToShow, this, &RedbeamWorkspaceTopBar::projectMenuAboutToShow);
    m_projectButton->setMenu(m_projectMenu);
    m_logoButton->setMenu(m_projectMenu);
    rebuildProjectMenu();
    m_projectAction = addWidget(m_projectButton);

    m_documentTabs = new QTabBar(this);
    m_documentTabs->setObjectName(QStringLiteral("redbeamTopDocumentTabs"));
    m_documentTabs->setDocumentMode(true);
    m_documentTabs->setDrawBase(false);
    m_documentTabs->setTabsClosable(true);
    m_documentTabs->setMovable(true);
    m_documentTabs->setElideMode(Qt::ElideMiddle);
    m_documentTabs->setExpanding(false);
    m_documentTabs->setUsesScrollButtons(true);
    m_documentTabs->setIconSize(QSize(16, 16));
    m_documentTabs->setFixedHeight(42);
    m_documentTabs->setMinimumWidth(0);
    m_documentTabs->setMaximumWidth(780);
    m_documentTabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_documentTabs->setMouseTracking(true);
    m_documentTabs->installEventFilter(this);
    connect(m_documentTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (!m_syncingDocumentTabs && m_sourceDocumentTabs && index >= 0) {
            const int sourceIndex = m_documentTabs->tabData(index).toInt();
            if (sourceIndex >= 0 && sourceIndex < m_sourceDocumentTabs->count()) {
                m_sourceDocumentTabs->setCurrentIndex(sourceIndex);
            }
        }
    });
    connect(m_documentTabs, &QTabBar::tabCloseRequested, this, [this](int index) {
        Q_EMIT documentCloseRequested(m_documentTabs->tabData(index).toInt());
    });
    connect(m_documentTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (!m_syncingDocumentTabs && m_sourceDocumentTabs && m_sourceDocumentTabs->tabBar()) {
            // QTabBar emits after its own move. The moved tab is now at `to`;
            // the adjacent tab on the travel side occupied the destination.
            // Guard the source mutation so its currentChanged echo cannot
            // re-enter and fight the drag in progress.
            m_syncingDocumentTabs = true;
            const int sourceFrom = m_documentTabs->tabData(to).toInt();
            const int adjacentIndex = from < to ? to - 1 : to + 1;
            const int sourceTo = adjacentIndex >= 0 && adjacentIndex < m_documentTabs->count()
                ? m_documentTabs->tabData(adjacentIndex).toInt()
                : sourceFrom;
            if (sourceFrom >= 0 && sourceTo >= 0) {
                m_sourceDocumentTabs->tabBar()->moveTab(sourceFrom, sourceTo);
            }
            m_syncingDocumentTabs = false;
        }
    });
    m_documentTabsAction = addWidget(m_documentTabs);

    m_newDocumentButton = RedbeamDesign::iconButton(QStringLiteral("plus"), i18n("Open a project document"), this);
    m_newDocumentButton->setObjectName(QStringLiteral("redbeamNewDocumentButton"));
    m_newDocumentButton->setFixedSize(32, 42);
    connect(m_newDocumentButton, &QToolButton::clicked, this, &RedbeamWorkspaceTopBar::newDocumentRequested);
    m_newDocumentAction = addWidget(m_newDocumentButton);

    m_documentLabel = new QLabel(i18n("Settings"), this);
    m_documentLabel->setObjectName(QStringLiteral("redbeamSettingsTitle"));
    m_documentLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_documentLabel->setFixedSize(280, 42);
    m_documentLabel->setVisible(false);
    m_documentLabelAction = addWidget(m_documentLabel);
    m_documentLabelAction->setVisible(false);

    m_titleDragArea = new TitleDragArea(this);
    addWidget(m_titleDragArea);

    m_pageField = new QSpinBox(this);
    m_pageField->setObjectName(QStringLiteral("redbeamPageField"));
    m_pageField->setRange(1, 1);
    m_pageField->setKeyboardTracking(false);
    m_pageField->setAccessibleName(i18n("Page number"));
    m_pageField->setFixedWidth(48);
    connect(m_pageField, &QSpinBox::editingFinished, this, &RedbeamWorkspaceTopBar::goToEnteredPage);
    m_pageFieldAction = addWidget(m_pageField);
    m_pageCountLabel = new QLabel(i18n("/ %1", 0), this);
    m_pageCountLabel->setProperty("secondary", true);
    m_pageCountAction = addWidget(m_pageCountLabel);

    m_scaleLabel = new QLabel(i18n("Scale unset"), this);
    m_scaleLabel->setProperty("secondary", true);
    m_scaleLabel->setAccessibleName(i18n("Current page scale"));
    m_scaleLabel->setMaximumWidth(112);
    m_scaleLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_scaleAction = addWidget(m_scaleLabel);

    m_zoomOutButton = RedbeamDesign::iconButton(QStringLiteral("zoom-out"), i18n("Zoom out"), this);
    m_zoomInButton = RedbeamDesign::iconButton(QStringLiteral("zoom-in"), i18n("Zoom in"), this);
    connect(m_zoomOutButton, &QToolButton::clicked, this, [this] {
        if (m_part) {
            if (QAction *action = m_part->actionCollection()->action(QStringLiteral("view_zoom_out"))) action->trigger();
        }
    });
    connect(m_zoomInButton, &QToolButton::clicked, this, [this] {
        if (m_part) {
            if (QAction *action = m_part->actionCollection()->action(QStringLiteral("view_zoom_in"))) action->trigger();
        }
    });
    m_zoomOutAction = addWidget(m_zoomOutButton);
    m_zoomInAction = addWidget(m_zoomInButton);

    m_backgroundButton = RedbeamDesign::textButton(i18n("Working"), this);
    m_backgroundButton->setIcon(RedbeamIcons::icon(QStringLiteral("view-refresh")));
    m_backgroundButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_backgroundButton->setAccessibleName(i18n("Background job status"));
    m_backgroundButton->setVisible(false);
    m_backgroundAction = addWidget(m_backgroundButton);
    m_backgroundAction->setVisible(false);

    m_saveStateWidget = new QWidget(this);
    m_saveStateWidget->setObjectName(QStringLiteral("redbeamSaveState"));
    auto *saveLayout = new QHBoxLayout(m_saveStateWidget);
    saveLayout->setContentsMargins(10, 0, 10, 0);
    saveLayout->setSpacing(6);
    m_saveStateDot = new QLabel(m_saveStateWidget);
    m_saveStateDot->setObjectName(QStringLiteral("redbeamSaveDot"));
    m_saveStateDot->setFixedSize(7, 7);
    saveLayout->addWidget(m_saveStateDot);
    m_saveStateLabel = new QLabel(i18n("Saved"), m_saveStateWidget);
    m_saveStateLabel->setObjectName(QStringLiteral("redbeamSaveLabel"));
    saveLayout->addWidget(m_saveStateLabel);
    m_saveStateAction = addWidget(m_saveStateWidget);
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(900);
    connect(m_saveTimer, &QTimer::timeout, this, [this] { setSaveState(false); });
    setSaveState(false);

    m_unscopedButton = RedbeamDesign::textButton(i18n("Unscoped %1", 0), this);
    m_unscopedButton->setIcon(RedbeamIcons::icon(QStringLiteral("flag")));
    m_unscopedButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_unscopedButton->setToolTip(i18n("Show markups that are not assigned to a scope"));
    connect(m_unscopedButton, &QToolButton::clicked, this, &RedbeamWorkspaceTopBar::unscopedMarkupsRequested);
    m_unscopedAction = addWidget(m_unscopedButton);
    m_unscopedAction->setVisible(false);

    m_contextButton = RedbeamDesign::iconButton(QStringLiteral("window-new"), i18n("Open Context Window"), this);
    connect(m_contextButton, &QToolButton::clicked, this, &RedbeamWorkspaceTopBar::contextWindowRequested);
    m_contextAction = addWidget(m_contextButton);
    m_contextAction->setVisible(false);

    m_rightWorkspaceButton = RedbeamDesign::iconButton(QStringLiteral("right-sidebar"), i18n("Toggle estimates panel"), this);
    m_rightWorkspaceButton->setObjectName(QStringLiteral("redbeamRightWorkspaceToggle"));
    connect(m_rightWorkspaceButton, &QToolButton::clicked, this, &RedbeamWorkspaceTopBar::rightWorkspaceRequested);
    m_rightWorkspaceAction = addWidget(m_rightWorkspaceButton);
    m_rightWorkspaceAction->setVisible(false);

    m_minimizeButton = RedbeamDesign::iconButton(QStringLiteral("minus"), i18n("Minimize"), this);
    m_minimizeButton->setObjectName(QStringLiteral("redbeamCaptionMinimize"));
    m_minimizeButton->setProperty("captionControl", true);
    m_minimizeButton->setFixedSize(46, 44);
    connect(m_minimizeButton, &QToolButton::clicked, this, [this] { if (window()) window()->showMinimized(); });
    addWidget(m_minimizeButton);

    m_maximizeButton = RedbeamDesign::iconButton(QStringLiteral("square"), i18n("Maximize"), this);
    m_maximizeButton->setObjectName(QStringLiteral("redbeamCaptionMaximize"));
    m_maximizeButton->setProperty("captionControl", true);
    m_maximizeButton->setFixedSize(46, 44);
    connect(m_maximizeButton, &QToolButton::clicked, this, [this] {
        if (!window()) return;
        window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
    });
    addWidget(m_maximizeButton);

    m_closeButton = RedbeamDesign::iconButton(QStringLiteral("x"), i18n("Close"), this);
    m_closeButton->setObjectName(QStringLiteral("redbeamCaptionClose"));
    m_closeButton->setProperty("captionControl", true);
    m_closeButton->setProperty("closeCaptionControl", true);
    m_closeButton->setFixedSize(46, 44);
    connect(m_closeButton, &QToolButton::clicked, this, [this] { if (window()) window()->close(); });
    addWidget(m_closeButton);

    // Retained as a zero-width compatibility spacer for Context Window code.
    m_captionInset = new QWidget(this);
    m_captionInset->setObjectName(QStringLiteral("redbeamCaptionInset"));
    m_captionInset->setFixedWidth(0);
    m_captionInset->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    addWidget(m_captionInset);

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(350);
    connect(m_refreshTimer, &QTimer::timeout, this, &RedbeamWorkspaceTopBar::refreshState);
    m_refreshTimer->start();
    updateAdaptiveLayout();
}

void RedbeamWorkspaceTopBar::resizeEvent(QResizeEvent *event)
{
    QToolBar::resizeEvent(event);
    updateAdaptiveLayout();
}

void RedbeamWorkspaceTopBar::setSession(RedbeamProjectSession *session)
{
    if (m_session == session) {
        refreshState();
        return;
    }
    if (m_session) {
        disconnect(m_session, nullptr, this, nullptr);
    }
    m_session = session;
    m_summaryDirty = true;
    m_summaryAge.invalidate();
    m_cachedSummary = QJsonObject();
    if (m_session) {
        connect(m_session, &RedbeamProjectSession::projectChanged, this, [this](const QString &, const QString &) { m_summaryDirty = true; });
        connect(m_session, &RedbeamProjectSession::activeEstimateChanged, this, [this] { m_summaryDirty = true; });
    }
    refreshState();
}

void RedbeamWorkspaceTopBar::setViewer(KParts::ReadWritePart *part)
{
    m_part = part;
    refreshState();
}

void RedbeamWorkspaceTopBar::setDocumentTabs(QTabWidget *tabs)
{
    if (m_sourceDocumentTabs == tabs) {
        refreshDocumentTabs();
        return;
    }
    if (m_sourceDocumentTabs) {
        disconnect(m_sourceDocumentTabs, nullptr, this, nullptr);
    }
    m_sourceDocumentTabs = tabs;
    if (m_sourceDocumentTabs) {
        m_sourceDocumentTabs->tabBar()->hide();
        connect(m_sourceDocumentTabs, &QTabWidget::currentChanged, this, [this](int index) {
            if (!m_documentTabs || m_syncingDocumentTabs) {
                return;
            }
            // Display tabs skip untitled source tabs, so the source index must
            // be mapped through tabData — using it directly selects the wrong
            // display tab whenever the two orders diverge.
            m_syncingDocumentTabs = true;
            for (int display = 0; display < m_documentTabs->count(); ++display) {
                if (m_documentTabs->tabData(display).toInt() == index) {
                    m_documentTabs->setCurrentIndex(display);
                    break;
                }
            }
            m_syncingDocumentTabs = false;
        });
    }
    refreshDocumentTabs();
}

void RedbeamWorkspaceTopBar::setRecentProjects(const QList<QUrl> &projects, const QString &currentProjectRoot)
{
    m_recentProjects = projects;
    m_currentProjectRoot = QDir::cleanPath(QDir::fromNativeSeparators(currentProjectRoot));
    rebuildProjectMenu();
}

void RedbeamWorkspaceTopBar::setContextMode(bool contextMode)
{
    m_logoButton->setVisible(!contextMode);
    m_projectButton->setVisible(!contextMode);
    m_newDocumentButton->setVisible(!contextMode);
    m_contextButton->setVisible(!contextMode);
    m_rightWorkspaceButton->setVisible(!contextMode);
    if (m_contextAction) m_contextAction->setVisible(false);
    if (m_rightWorkspaceAction) m_rightWorkspaceAction->setVisible(!contextMode);
}

void RedbeamWorkspaceTopBar::setSettingsMode(bool settingsMode)
{
    m_settingsMode = settingsMode;
    const QList<QWidget *> workspaceControls{
        m_projectButton,
        m_documentTabs,
        m_newDocumentButton,
        m_documentLabel,
        m_pageField,
        m_pageCountLabel,
        m_scaleLabel,
        m_zoomOutButton,
        m_zoomInButton,
        m_backgroundButton,
        m_unscopedButton,
        m_contextButton,
        m_rightWorkspaceButton,
    };
    for (QWidget *control : workspaceControls) {
        if (control) control->setVisible(!settingsMode);
    }
    if (m_projectAction) m_projectAction->setVisible(!settingsMode);
    if (m_documentTabsAction) m_documentTabsAction->setVisible(!settingsMode);
    if (m_newDocumentAction) m_newDocumentAction->setVisible(!settingsMode);
    if (m_documentLabel) m_documentLabel->setVisible(settingsMode);
    if (m_documentLabelAction) m_documentLabelAction->setVisible(settingsMode);
    // Secondary project state is available from Project Center and the
    // Estimates workspace. Do not duplicate it in the title strip.
    if (m_backgroundButton) m_backgroundButton->setVisible(false);
    if (m_unscopedButton) m_unscopedButton->setVisible(false);
    if (m_contextButton) m_contextButton->setVisible(false);
    if (m_saveStateWidget) m_saveStateWidget->setVisible(!settingsMode);
    if (m_saveStateAction) m_saveStateAction->setVisible(!settingsMode);
    if (m_rightWorkspaceButton) m_rightWorkspaceButton->setVisible(!settingsMode);
    if (m_backgroundAction) m_backgroundAction->setVisible(false);
    if (m_unscopedAction) m_unscopedAction->setVisible(false);
    if (m_contextAction) m_contextAction->setVisible(false);
    if (m_rightWorkspaceAction) m_rightWorkspaceAction->setVisible(!settingsMode);
    if (m_titleDragArea) m_titleDragArea->setVisible(true);
}

void RedbeamWorkspaceTopBar::refreshState()
{
    refreshDocumentTabs();
    uint pages = 0;
    uint currentPage = 0;
    QString document;
    if (m_part) {
        QMetaObject::invokeMethod(m_part, "pages", Q_RETURN_ARG(uint, pages));
        QMetaObject::invokeMethod(m_part, "currentPage", Q_RETURN_ARG(uint, currentPage));
        QMetaObject::invokeMethod(m_part, "currentDocument", Q_RETURN_ARG(QString, document));
    }
    m_pageField->setMaximum(qMax(1u, pages));
    if (!m_pageField->hasFocus()) {
        m_pageField->setValue(qMax(1u, currentPage));
    }
    m_pageCountLabel->setText(QStringLiteral("/ %1").arg(pages));
    const bool hasDocument = !document.isEmpty() && pages > 0;
    m_documentTabs->setVisible(m_documentTabs->count() > 0);
    // Page, scale, and zoom belong to the floating document controls beside
    // the scope tools. Keeping them out of the title strip gives open files
    // the full-height tab treatment used by the approved desktop composition.
    m_pageFieldAction->setVisible(false);
    m_pageCountAction->setVisible(false);
    m_scaleAction->setVisible(false);
    m_zoomOutAction->setVisible(false);
    m_zoomInAction->setVisible(false);

    int unscoped = 0;
    QJsonObject backgroundJob;
    if (m_session) {
        // Cache the summary: re-query only after project changes, with a slow
        // fallback so background-job progress still advances. The old
        // per-tick query (plus a DocumentNavigation query for a hidden scale
        // label) kept SQLite busy enough to starve markup writes.
        const bool stale = !m_summaryAge.isValid() || m_summaryAge.elapsed() > 2000;
        if (m_summaryDirty || stale) {
            const RedbeamQueryResult summary = m_session->queries()->execute({RedbeamQueryType::ProjectSummary, {}});
            if (summary.ok) {
                m_cachedSummary = summary.data;
                m_summaryDirty = false;
                m_summaryAge.start();
            }
        }
        m_projectTitle = m_cachedSummary.value(QStringLiteral("name")).toString();
        unscoped = m_cachedSummary.value(QStringLiteral("unscopedMarkupCount")).toInt();
        backgroundJob = m_cachedSummary.value(QStringLiteral("backgroundJob")).toObject();
    }
    m_unscopedButton->setText(unscoped > 0 ? i18n("Unscoped %1", unscoped) : i18n("Unscoped"));
    m_unscopedButton->setProperty("redbeamAttention", unscoped > 0);
    // Background job state renders inside the single status chip (with the
    // save state); the separate "Working" pill is retired.
    m_backgroundJobActive = !backgroundJob.isEmpty() && !m_settingsMode;
    if (m_backgroundJobActive) {
        const int percent = qBound(0, qRound(backgroundJob.value(QStringLiteral("progress")).toDouble() * 100.0), 100);
        m_statusChipText = i18n("Indexing %1%", percent);
        QString kind = backgroundJob.value(QStringLiteral("kind")).toString();
        kind.replace(QLatin1Char('_'), QLatin1Char(' '));
        m_statusChipToolTip = i18n("REDBEAM is running a background job (%1), %2% complete. Editing stays available while it runs.", kind, percent);
    } else {
        m_statusChipText.clear();
        m_statusChipToolTip.clear();
    }
    applyStatusChip();
    m_backgroundButton->setVisible(false);
    m_backgroundAction->setVisible(false);
    m_unscopedButton->setVisible(false);
    m_contextButton->setVisible(false);
    // The estimates-panel toggle lives in the title bar now that the panel
    // itself has no tab strip.
    m_rightWorkspaceButton->setVisible(true);
    m_unscopedAction->setVisible(false);
    m_contextAction->setVisible(false);
    m_rightWorkspaceAction->setVisible(true);
    updateAdaptiveLayout();
    refreshWindowControls();
}

void RedbeamWorkspaceTopBar::updateAdaptiveLayout()
{
    if (!m_projectButton || !m_documentTabs) return;
    const bool compact = width() < 1120;
    // Hug the project name (mock .proj); the cap keeps pathological titles
    // from crowding out the tab strip and still bounds the elide width below.
    m_projectButton->setMaximumWidth(280);
    m_documentTabs->setMaximumWidth(compact ? 420 : 780);
    if (m_backgroundButton) m_backgroundButton->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    if (m_unscopedButton) m_unscopedButton->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    if (!m_projectTitle.isEmpty()) {
        const int textWidth = qMax(48, m_projectButton->maximumWidth() - 56);
        m_projectButton->setText(m_projectButton->fontMetrics().elidedText(m_projectTitle, Qt::ElideRight, textWidth));
        m_projectButton->setToolTip(m_projectTitle);
    }
}

void RedbeamWorkspaceTopBar::rebuildProjectMenu()
{
    if (!m_projectMenu) return;
    m_projectMenu->clear();

    // Design-native popup: raised surface, hairline border, 10 px radius, and
    // custom rows carrying a folder glyph, the project name, and its path.
    const bool dark = redbeamDarkThemeActive(this);
    m_projectMenu->setObjectName(QStringLiteral("redbeamProjectMenu"));
    m_projectMenu->setAttribute(Qt::WA_TranslucentBackground);
    m_projectMenu->setWindowFlag(Qt::FramelessWindowHint, true);
    m_projectMenu->setStyleSheet(QStringLiteral(
        "QMenu#redbeamProjectMenu { background:%1; border:1px solid %2; border-radius:10px; padding:6px; }"
        "QMenu#redbeamProjectMenu::separator { height:1px; background:%2; margin:5px 8px; }"
        "QMenu#redbeamProjectMenu::item { border-radius:6px; padding:6px 12px; color:%3; }"
        "QMenu#redbeamProjectMenu::item:selected { background:%4; }")
                                     .arg(dark ? QStringLiteral("#1D2025") : QStringLiteral("#FFFFFF"),
                                          dark ? QStringLiteral("#32363E") : QStringLiteral("#D2D5DB"),
                                          dark ? QStringLiteral("#E8EAED") : QStringLiteral("#1B1D22"),
                                          dark ? QStringLiteral("#22252B") : QStringLiteral("#E9EAEE")));

    const auto addProjectRow = [this, dark](const QString &name, const QString &path, bool isCurrent, const std::function<void()> &activate) {
        auto *rowAction = new QWidgetAction(m_projectMenu);
        auto *row = new QFrame(m_projectMenu);
        row->setObjectName(QStringLiteral("redbeamProjectMenuRow"));
        row->setCursor(activate ? Qt::PointingHandCursor : Qt::ArrowCursor);
        row->setStyleSheet(QStringLiteral(
            "QFrame#redbeamProjectMenuRow { background:transparent; border:0; border-radius:6px; }"
            "QFrame#redbeamProjectMenuRow:hover { background:%1; }"
            "QFrame#redbeamProjectMenuRow QLabel { background:transparent; border:0; color:%2; }"
            "QFrame#redbeamProjectMenuRow QLabel[secondary=\"true\"] { color:%3; }")
                               .arg(dark ? QStringLiteral("#22252B") : QStringLiteral("#E9EAEE"),
                                    dark ? QStringLiteral("#E8EAED") : QStringLiteral("#1B1D22"),
                                    dark ? QStringLiteral("#7E848E") : QStringLiteral("#7B818B")));
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(10, 6, 10, 6);
        layout->setSpacing(9);
        auto *icon = new QLabel(row);
        icon->setPixmap(RedbeamIcons::icon(QStringLiteral("folder"), isCurrent ? RedbeamIcons::Role::Selected : RedbeamIcons::Role::Muted).pixmap(16, 16));
        layout->addWidget(icon);
        auto *copy = new QWidget(row);
        auto *copyLayout = new QVBoxLayout(copy);
        copyLayout->setContentsMargins(0, 0, 0, 0);
        copyLayout->setSpacing(1);
        auto *nameLabel = new QLabel(name, copy);
        QFont nameFont = nameLabel->font();
        nameFont.setPixelSize(13);
        if (isCurrent) nameFont.setWeight(QFont::DemiBold);
        nameLabel->setFont(nameFont);
        copyLayout->addWidget(nameLabel);
        auto *pathLabel = new QLabel(row->fontMetrics().elidedText(QDir::toNativeSeparators(path), Qt::ElideMiddle, 300), copy);
        pathLabel->setProperty("secondary", true);
        QFont pathFont = pathLabel->font();
        pathFont.setPixelSize(11);
        pathLabel->setFont(pathFont);
        copyLayout->addWidget(pathLabel);
        layout->addWidget(copy, 1);
        if (isCurrent) {
            auto *check = new QLabel(row);
            check->setPixmap(RedbeamIcons::icon(QStringLiteral("check"), RedbeamIcons::Role::Selected).pixmap(15, 15));
            layout->addWidget(check);
        }
        row->setMinimumWidth(320);
        row->setToolTip(QDir::toNativeSeparators(path));
        rowAction->setDefaultWidget(row);
        if (activate) {
            connect(rowAction, &QAction::triggered, this, [activate] { activate(); });
            row->installEventFilter(this);
            row->setProperty("redbeamMenuRowAction", QVariant::fromValue<void *>(rowAction));
        }
        m_projectMenu->addAction(rowAction);
    };

    if (!m_currentProjectRoot.isEmpty()) {
        addProjectRow(QFileInfo(m_currentProjectRoot).fileName(), m_currentProjectRoot, true, {});
    }

    int added = 0;
    for (const QUrl &projectUrl : std::as_const(m_recentProjects)) {
        if (!projectUrl.isLocalFile()) continue;
        const QString path = QDir::cleanPath(QDir::fromNativeSeparators(projectUrl.toLocalFile()));
#ifdef Q_OS_WIN
        const bool isCurrent = path.compare(m_currentProjectRoot, Qt::CaseInsensitive) == 0;
#else
        const bool isCurrent = path == m_currentProjectRoot;
#endif
        if (path.isEmpty() || isCurrent) continue;
        if (added == 0 && !m_projectMenu->isEmpty()) m_projectMenu->addSeparator();
        addProjectRow(QFileInfo(path).fileName(), path, false, [this, projectUrl] { Q_EMIT projectRequested(projectUrl); });
        if (++added >= 8) break;
    }

    if (!m_projectMenu->isEmpty()) m_projectMenu->addSeparator();
    QAction *openProject = m_projectMenu->addAction(RedbeamIcons::icon(QStringLiteral("folder-open")), i18n("Add or open project…"));
    QAction *designLibrary = m_projectMenu->addAction(RedbeamIcons::icon(QStringLiteral("preferences-desktop-theme")), i18n("Design Library"));
    connect(openProject, &QAction::triggered, this, &RedbeamWorkspaceTopBar::openProjectRequested);
    connect(designLibrary, &QAction::triggered, this, &RedbeamWorkspaceTopBar::designLibraryRequested);
}

bool RedbeamWorkspaceTopBar::eventFilter(QObject *watched, QEvent *event)
{
    // Custom project-menu rows: QWidgetAction widgets swallow clicks, so route
    // a release back to the action and close the popup ourselves.
    if (event->type() == QEvent::MouseButtonRelease) {
        if (auto *row = qobject_cast<QWidget *>(watched); row && row->property("redbeamMenuRowAction").isValid()) {
            if (auto *action = static_cast<QAction *>(row->property("redbeamMenuRowAction").value<void *>())) {
                if (m_projectMenu) m_projectMenu->close();
                action->trigger();
                return true;
            }
        }
    }
    if (watched == m_documentTabs) {
        if (event->type() == QEvent::MouseMove) {
            updateDocumentTabHover(static_cast<QMouseEvent *>(event)->position().toPoint());
        } else if (event->type() == QEvent::HoverMove) {
            updateDocumentTabHover(static_cast<QHoverEvent *>(event)->position().toPoint());
        } else if (event->type() == QEvent::Enter) {
            QPoint position = m_documentTabs->mapFromGlobal(QCursor::pos());
            if (m_documentTabs->tabAt(position) < 0 && m_documentTabs->currentIndex() >= 0) {
                position = m_documentTabs->tabRect(m_documentTabs->currentIndex()).center();
            }
            updateDocumentTabHover(position);
        } else if (event->type() == QEvent::Leave) {
            updateDocumentTabHover(QPoint(-1, -1));
        }
    }
    return QToolBar::eventFilter(watched, event);
}

void RedbeamWorkspaceTopBar::updateDocumentTabHover(const QPoint &position)
{
    if (!m_documentTabs) return;
    // Visibility only — resizing the action container here would shift the
    // tabs under the cursor and make hover targets oscillate.
    const int hovered = m_documentTabs->tabAt(position);
    for (int index = 0; index < m_documentTabs->count(); ++index) {
        QWidget *actions = m_documentTabs->tabButton(index, QTabBar::RightSide);
        if (!actions) continue;
        const bool showPopOut = index == hovered || index == m_documentTabs->currentIndex();
        if (QToolButton *popOut = actions->findChild<QToolButton *>(QStringLiteral("redbeamDocumentTabPopOut"))) {
            popOut->setVisible(showPopOut);
        }
    }
}

void RedbeamWorkspaceTopBar::refreshWindowControls()
{
    if (!m_captionInset || !window()) return;
    m_captionInset->setFixedWidth(0);
    const bool maximized = window()->isMaximized();
    m_maximizeButton->setIcon(RedbeamIcons::icon(maximized ? QStringLiteral("copy") : QStringLiteral("square")));
    m_maximizeButton->setToolTip(maximized ? i18n("Restore") : i18n("Maximize"));
    m_maximizeButton->setAccessibleName(maximized ? i18n("Restore") : i18n("Maximize"));
    if (!property("redbeamCustomCaptionLogged").toBool()) {
        setProperty("redbeamCustomCaptionLogged", true);
        RedbeamDiagnostics::writeEvent(QStringLiteral("workspace"), QStringLiteral("custom caption controls ready"));
    }
}

void RedbeamWorkspaceTopBar::refreshDocumentTabs()
{
    if (!m_documentTabs) {
        return;
    }
    if (!m_sourceDocumentTabs) {
        m_documentTabs->hide();
        return;
    }
    m_sourceDocumentTabs->tabBar()->hide();
    // Never restructure the tab bar while the user is pressing or dragging on
    // it — the periodic refresh would yank tabs out from under the cursor.
    // The next refresh tick reconciles once the interaction ends.
    if (m_documentTabs->underMouse() && (QApplication::mouseButtons() & Qt::LeftButton)) {
        return;
    }
    struct VisibleTab {
        int sourceIndex;
        QString text;
        QString toolTip;
    };
    QList<VisibleTab> visibleTabs;
    for (int index = 0; index < m_sourceDocumentTabs->count(); ++index) {
        QString text = m_sourceDocumentTabs->tabText(index).trimmed();
        const QString toolTip = m_sourceDocumentTabs->tabToolTip(index);
        if (text.isEmpty() && !toolTip.trimmed().isEmpty()) {
            // A loading document can transiently blank its tab text; the
            // tooltip still carries the path. Keep the tab visible instead of
            // collapsing it into the neighbouring one.
            text = QFileInfo(toolTip.trimmed()).fileName();
        }
        if (!text.isEmpty()) {
            visibleTabs.append({index, text, toolTip});
        }
    }

    const bool needsRebuild = m_documentTabs->count() != visibleTabs.count();
    m_syncingDocumentTabs = true;
    if (needsRebuild) {
        while (m_documentTabs->count() > 0) {
            m_documentTabs->removeTab(m_documentTabs->count() - 1);
        }
        for (const VisibleTab &tab : std::as_const(visibleTabs)) {
            const int inserted = m_documentTabs->addTab(RedbeamIcons::icon(QStringLiteral("document-preview"), RedbeamIcons::Role::Default), tab.text);
            m_documentTabs->setTabToolTip(inserted, tab.toolTip);
            m_documentTabs->setTabData(inserted, tab.sourceIndex);
            auto *tabActions = new QWidget(m_documentTabs);
            tabActions->setObjectName(QStringLiteral("redbeamDocumentTabActions"));
            // Constant width: the pop-out button reserves its slot even while
            // hidden, so hovering never resizes the tab underneath the cursor.
            // Height must not exceed the 42 px bar: a taller container gets
            // centered with a negative offset, shifting the close button's
            // clickable area below its visual.
            tabActions->setFixedSize(52, 40);
            auto *tabActionLayout = new QHBoxLayout(tabActions);
            tabActionLayout->setContentsMargins(0, 0, 4, 0);
            tabActionLayout->setSpacing(0);
            // Buttons resolve their tab at click time; captured indices go
            // stale as soon as tabs are reordered or documents close.
            const auto sourceIndexForActions = [this](QWidget *actions) {
                for (int index = 0; index < m_documentTabs->count(); ++index) {
                    if (m_documentTabs->tabButton(index, QTabBar::RightSide) == actions) {
                        return m_documentTabs->tabData(index).toInt();
                    }
                }
                return -1;
            };
            auto *popOutButton = RedbeamDesign::iconButton(QStringLiteral("window-new"), i18n("Open in a project-linked context window"), tabActions);
            popOutButton->setObjectName(QStringLiteral("redbeamDocumentTabPopOut"));
            popOutButton->setFixedSize(24, 24);
            popOutButton->setIconSize(QSize(14, 14));
            QSizePolicy popOutPolicy = popOutButton->sizePolicy();
            popOutPolicy.setRetainSizeWhenHidden(true);
            popOutButton->setSizePolicy(popOutPolicy);
            popOutButton->setVisible(false);
            connect(popOutButton, &QToolButton::clicked, this, [this, tabActions, sourceIndexForActions]() {
                const int sourceIndex = sourceIndexForActions(tabActions);
                if (sourceIndex >= 0) Q_EMIT documentContextRequested(sourceIndex);
            });
            tabActionLayout->addWidget(popOutButton);
            auto *closeButton = RedbeamDesign::iconButton(QStringLiteral("x"), i18n("Close document"), tabActions);
            closeButton->setObjectName(QStringLiteral("redbeamDocumentTabClose"));
            closeButton->setIcon(RedbeamIcons::icon(QStringLiteral("x"), RedbeamIcons::Role::Muted));
            closeButton->setIconSize(QSize(14, 14));
            closeButton->setFixedSize(24, 24);
            connect(closeButton, &QToolButton::clicked, this, [this, tabActions, sourceIndexForActions]() {
                const int sourceIndex = sourceIndexForActions(tabActions);
                if (sourceIndex >= 0) Q_EMIT documentCloseRequested(sourceIndex);
            });
            tabActionLayout->addWidget(closeButton);
            m_documentTabs->setTabButton(inserted, QTabBar::RightSide, tabActions);
        }
    } else {
        // Same tab count: update text and mapping in place so the tab buttons
        // (and any hover state on them) survive title changes untouched.
        for (int index = 0; index < visibleTabs.count(); ++index) {
            const VisibleTab &tab = visibleTabs.at(index);
            if (m_documentTabs->tabText(index) != tab.text) m_documentTabs->setTabText(index, tab.text);
            if (m_documentTabs->tabToolTip(index) != tab.toolTip) m_documentTabs->setTabToolTip(index, tab.toolTip);
            if (m_documentTabs->tabData(index).toInt() != tab.sourceIndex) m_documentTabs->setTabData(index, tab.sourceIndex);
        }
    }
    int displayIndex = -1;
    for (int index = 0; index < m_documentTabs->count(); ++index) {
        if (m_documentTabs->tabData(index).toInt() == m_sourceDocumentTabs->currentIndex()) {
            displayIndex = index;
            break;
        }
    }
    if (displayIndex < 0 && m_documentTabs->count() > 0) {
        // The source landed on a tab that has no display twin. Only re-route
        // it when that tab really is an untitled placeholder — a transiently
        // caption-less document must keep its selection or opening a second
        // document appears to "swap back" to the previous one.
        const int sourceCurrent = m_sourceDocumentTabs->currentIndex();
        const bool placeholder = sourceCurrent >= 0 && m_sourceDocumentTabs->tabText(sourceCurrent).trimmed().isEmpty()
            && m_sourceDocumentTabs->tabToolTip(sourceCurrent).trimmed().isEmpty();
        if (placeholder) {
            displayIndex = qBound(0, m_documentTabs->currentIndex(), m_documentTabs->count() - 1);
            const int fallbackSource = m_documentTabs->tabData(displayIndex).toInt();
            if (fallbackSource >= 0 && fallbackSource < m_sourceDocumentTabs->count()) {
                m_sourceDocumentTabs->setCurrentIndex(fallbackSource);
            }
        }
    }
    if (displayIndex >= 0 && m_documentTabs->currentIndex() != displayIndex) {
        m_documentTabs->setCurrentIndex(displayIndex);
    }
    m_syncingDocumentTabs = false;
    m_documentTabs->setVisible(!visibleTabs.isEmpty());
    if (needsRebuild) {
        // A tab-count change alters the bar's size hint; without an explicit
        // relayout the toolbar can keep the old width and paint the new tab
        // on top of the previous one.
        m_documentTabs->updateGeometry();
        if (QWidget *bar = m_documentTabs->parentWidget()) {
            if (bar->layout()) bar->layout()->activate();
        }
    }
    updateDocumentTabHover(m_documentTabs->mapFromGlobal(QCursor::pos()));
    const int overflowProbeWidth = m_documentTabs->width();
    if (needsRebuild || overflowProbeWidth != m_lastDocumentTabsWidth) {
        m_lastDocumentTabsWidth = overflowProbeWidth;
        QTimer::singleShot(0, m_documentTabs, [this] {
            if (!m_documentTabs) return;
            int tabWidth = 0;
            for (int index = 0; index < m_documentTabs->count(); ++index) tabWidth += m_documentTabs->tabRect(index).width();
            const bool overflow = tabWidth > m_documentTabs->width();
            for (QToolButton *button : m_documentTabs->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly)) {
                if (button->objectName().startsWith(QLatin1String("redbeamDocumentTabClose"))
                    || button->objectName().startsWith(QLatin1String("redbeamDocumentTabPopOut"))) continue;
                button->setFixedSize(32, 42);
                button->setAutoRaise(true);
                const bool left = button->objectName().contains(QLatin1String("Left"), Qt::CaseInsensitive)
                    || button->x() < m_documentTabs->width() / 2;
                button->setIcon(RedbeamIcons::icon(left ? QStringLiteral("arrow-left") : QStringLiteral("arrow-right"), RedbeamIcons::Role::Default));
                button->setIconSize(QSize(16, 16));
                button->setVisible(overflow);
            }
        });
    }
}

void RedbeamWorkspaceTopBar::noteProjectActivity()
{
    setSaveState(true);
    if (m_saveTimer) m_saveTimer->start();
}

void RedbeamWorkspaceTopBar::setSaveState(bool saving)
{
    m_saving = saving;
    applyStatusChip();
}

void RedbeamWorkspaceTopBar::applyStatusChip()
{
    if (!m_saveStateLabel || !m_saveStateDot) return;
    // One status cluster: an active background job takes the slot with its
    // progress; otherwise the chip shows the save state.
    if (m_backgroundJobActive && !m_statusChipText.isEmpty()) {
        m_saveStateLabel->setText(m_statusChipText);
        m_saveStateDot->setStyleSheet(QStringLiteral("background:#5A9CFF;border-radius:3px;"));
        if (m_saveStateWidget) m_saveStateWidget->setToolTip(m_statusChipToolTip);
        return;
    }
    m_saveStateLabel->setText(m_saving ? i18n("Saving\u2026") : i18n("Saved"));
    m_saveStateDot->setStyleSheet(m_saving ? QStringLiteral("background:#F2B33D;border-radius:3px;")
                                           : QStringLiteral("background:#3ECF8E;border-radius:3px;"));
    if (m_saveStateWidget) {
        m_saveStateWidget->setToolTip(m_saving ? i18n("Changes are being written to the project database.")
                                               : i18n("All changes are saved to this project."));
    }
}

void RedbeamWorkspaceTopBar::goToEnteredPage()
{
    if (m_part) {
        QMetaObject::invokeMethod(m_part, "goToPage", Q_ARG(uint, static_cast<uint>(m_pageField->value())));
    }
}

RedbeamScopeDock::RedbeamScopeDock(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("redbeamScopeDock"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 12);
    layout->setSpacing(0);

    m_scopeRow = new QWidget(this);
    m_scopeRow->setObjectName(QStringLiteral("redbeamScopeRow"));
    auto *row = new QHBoxLayout(m_scopeRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addStretch(1);

    m_floatingControls = new QWidget(m_scopeRow);
    m_floatingControls->setObjectName(QStringLiteral("redbeamFloatingScopeControls"));
    addFloatingShadow(m_floatingControls, 18, 4);
    auto *floating = new QHBoxLayout(m_floatingControls);
    floating->setContentsMargins(6, 4, 6, 4);
    floating->setSpacing(0);
    // 1x20 hairline divider with 6px breathing room on both sides. Each
    // divider is the first child of the rail it precedes, so hiding a rail in
    // applyResponsiveLayout() hides its leading divider with it.
    auto addRailDivider = [](QHBoxLayout *target, QWidget *parent) {
        auto *divider = new QFrame(parent);
        divider->setObjectName(QStringLiteral("redbeamRailDivider"));
        divider->setFrameShape(QFrame::VLine);
        divider->setFixedSize(1, 20);
        target->addWidget(divider);
        target->addSpacing(6);
    };

    m_activeScopeGroup = new QWidget(m_floatingControls);
    m_activeScopeGroup->setObjectName(QStringLiteral("redbeamScopeSelectorRail"));
    m_activeScopeGroup->setFixedHeight(32);
    m_activeScopeGroup->setMaximumWidth(200);
    auto *activeTools = new QHBoxLayout(m_activeScopeGroup);
    activeTools->setContentsMargins(0, 0, 0, 0);
    activeTools->setSpacing(0);

    m_activeScopeLayout = new QHBoxLayout;
    m_activeScopeLayout->setContentsMargins(0, 0, 0, 0);
    m_activeScopeLayout->setSpacing(0);
    activeTools->addLayout(m_activeScopeLayout);
    floating->addWidget(m_activeScopeGroup);

    m_panShelf = new QWidget(m_floatingControls);
    m_panShelf->setObjectName(QStringLiteral("redbeamPanRail"));
    m_panShelf->setFixedHeight(32);
    auto *panLayout = new QHBoxLayout(m_panShelf);
    panLayout->setContentsMargins(0, 0, 0, 0);
    panLayout->setSpacing(0);
    m_panButton = RedbeamDesign::iconButton(QStringLiteral("hand"), i18n("Pan"), m_panShelf);
    m_panButton->setObjectName(QStringLiteral("redbeamPanButton"));
    m_panButton->setProperty("scopeTool", true);
    m_panButton->setFixedSize(28, 28);
    connect(m_panButton, &QToolButton::clicked, this, [this] { activateTool(QStringLiteral("pan")); });
    panLayout->addWidget(m_panButton);
    floating->addWidget(m_panShelf);

    m_toolShelf = new QWidget(m_floatingControls);
    m_toolShelf->setObjectName(QStringLiteral("redbeamToolShelf"));
    m_toolShelf->setFixedHeight(32);
    auto *tools = new QHBoxLayout(m_toolShelf);
    tools->setContentsMargins(6, 0, 0, 0);
    tools->setSpacing(0);
    addRailDivider(tools, m_toolShelf);
    struct ToolDefinition {
        QString id;
        QString label;
        QString icon;
    };
    const QList<ToolDefinition> takeoffTools = {
        {QStringLiteral("area"), i18n("Area"), QStringLiteral("draw-polygon")},
        {QStringLiteral("linear"), i18n("Linear"), QStringLiteral("draw-arrow")},
        {QStringLiteral("count"), i18n("Count"), QStringLiteral("crosshair")},
        {QStringLiteral("cutout"), i18n("Cutout"), QStringLiteral("draw-rectangle")},
    };
    const auto addTool = [this](QHBoxLayout *targetLayout, QWidget *host, const ToolDefinition &definition) {
        QToolButton *button = RedbeamDesign::iconButton(definition.icon, definition.label, host);
        button->setObjectName(QStringLiteral("redbeamScopeTool_%1").arg(definition.id));
        button->setProperty("toolId", definition.id);
        button->setProperty("toolIcon", definition.icon);
        button->setProperty("scopeTool", true);
        button->setCheckable(true);
        button->setFixedSize(28, 28);
        connect(button, &QToolButton::clicked, this, [this, definition, button] {
            for (QToolButton *candidate : std::as_const(m_toolButtons)) candidate->setChecked(candidate == button);
            activateTool(definition.id);
            updateToolColors();
        });
        m_toolButtons.append(button);
        targetLayout->addWidget(button);
    };
    for (const auto &definition : takeoffTools) {
        addTool(tools, m_toolShelf, definition);
    }
    floating->addWidget(m_toolShelf);

    m_markupShelf = new QWidget(m_floatingControls);
    m_markupShelf->setObjectName(QStringLiteral("redbeamMarkupToolShelf"));
    m_markupShelf->setFixedHeight(32);
    auto *markupTools = new QHBoxLayout(m_markupShelf);
    markupTools->setContentsMargins(0, 0, 0, 0);
    markupTools->setSpacing(0);
    const QList<ToolDefinition> secondaryTools = {
        {QStringLiteral("highlight"), i18n("Highlight"), QStringLiteral("draw-highlight")},
        {QStringLiteral("callout"), i18n("Callout"), QStringLiteral("comment")},
    };
    for (const auto &definition : secondaryTools) {
        addTool(markupTools, m_markupShelf, definition);
    }
    floating->addWidget(m_markupShelf);

    m_overflowButton = RedbeamDesign::textButton(QStringLiteral("+0"), m_floatingControls);
    m_overflowButton->setObjectName(QStringLiteral("redbeamScopeOverflowButton"));
    m_overflowButton->setVisible(false);
    connect(m_overflowButton, &QToolButton::clicked, this, &RedbeamScopeDock::openOverflowMenu);

    // The Add Scope button is retired: scopes are created from the estimates
    // sidebar or the scope picker's "New scope" row. The rail only hosts the
    // (hidden) pop-out and workbench toggles kept for compatibility.
    m_scopeActions = new QWidget(m_floatingControls);
    m_scopeActions->setObjectName(QStringLiteral("redbeamScopeActions"));
    m_scopeActions->setFixedHeight(32);
    auto *scopeActions = new QHBoxLayout(m_scopeActions);
    scopeActions->setContentsMargins(6, 0, 0, 0);
    scopeActions->setSpacing(0);
    addRailDivider(scopeActions, m_scopeActions);

    m_popOutButton = RedbeamDesign::iconButton(QStringLiteral("window-new"), i18n("Open scope workspace in a separate window"), m_scopeActions);
    connect(m_popOutButton, &QToolButton::clicked, this, &RedbeamScopeDock::popOutRequested);
    scopeActions->addWidget(m_popOutButton);
    m_popOutButton->hide();

    m_stateButton = RedbeamDesign::iconButton(QStringLiteral("arrow-up-double"), i18n("Expand scope workspace"), m_scopeActions);
    connect(m_stateButton, &QToolButton::clicked, this, [this] {
        setState(m_state == State::Workbench ? State::Collapsed : State::Workbench);
    });
    scopeActions->addWidget(m_stateButton);
    m_stateButton->hide();
    floating->insertWidget(1, m_scopeActions);
    m_scopeActions->hide();

    // Takeoff entry point: outside takeoff mode the dock collapses to a single
    // primary action that opens the scope picker.
    m_beginTakeoffButton = new QToolButton(m_floatingControls);
    m_beginTakeoffButton->setObjectName(QStringLiteral("redbeamBeginTakeoffButton"));
    m_beginTakeoffButton->setText(i18n("Begin takeoff"));
    m_beginTakeoffButton->setIcon(RedbeamIcons::icon(QStringLiteral("crosshair"), QColor(QStringLiteral("#FFFFFF"))));
    m_beginTakeoffButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_beginTakeoffButton->setCursor(Qt::PointingHandCursor);
    m_beginTakeoffButton->setAccessibleName(i18n("Begin takeoff"));
    m_beginTakeoffButton->setToolTip(i18n("Choose a scope and start measuring"));
    m_beginTakeoffButton->setStyleSheet(QStringLiteral(
        "QToolButton { color:#ffffff; border:0; background:#F0464F; border-radius:8px; padding:0 14px; min-height:30px; max-height:30px; font-size:12px; font-weight:600; }"
        "QToolButton:hover { background:#FF5A63; color:#ffffff; }"
        "QToolButton:pressed { background:#D93B44; color:#ffffff; }"));
    connect(m_beginTakeoffButton, &QToolButton::clicked, this, &RedbeamScopeDock::openOverflowMenu);
    floating->insertWidget(0, m_beginTakeoffButton);

    m_documentControls = new QWidget(m_floatingControls);
    m_documentControls->setObjectName(QStringLiteral("redbeamDocumentControlRail"));
    m_documentControls->setFixedHeight(32);
    auto *documentControls = new QHBoxLayout(m_documentControls);
    documentControls->setContentsMargins(6, 0, 0, 0);
    documentControls->setSpacing(2);
    addRailDivider(documentControls, m_documentControls);
    // KStandardAction::prior/next register under "go_previous"/"go_next"; the
    // "previous_page"/"next_page" names never existed, so the lookup silently
    // returned nullptr and both buttons did nothing.
    m_previousPageButton = RedbeamDesign::iconButton(QStringLiteral("arrow-left"), i18n("Previous page"), m_documentControls);
    m_previousPageButton->setProperty("scopeTool", true);
    m_previousPageButton->setFixedSize(28, 28);
    connect(m_previousPageButton, &QToolButton::clicked, this, [this] {
        if (m_part) if (QAction *action = m_part->actionCollection()->action(QStringLiteral("go_previous"))) action->trigger();
    });
    documentControls->addWidget(m_previousPageButton);
    m_pageField = new QSpinBox(m_documentControls);
    m_pageField->setFont(redbeamMonoFont());
    m_pageField->setObjectName(QStringLiteral("redbeamBottomPageField"));
    m_pageField->setRange(1, 1);
    m_pageField->setKeyboardTracking(false);
    m_pageField->setFixedWidth(34);
    m_pageField->setAlignment(Qt::AlignCenter);
    m_pageField->setAccessibleName(i18n("Page number"));
    connect(m_pageField, &QSpinBox::editingFinished, this, [this] {
        if (m_part) QMetaObject::invokeMethod(m_part, "goToPage", Q_ARG(uint, static_cast<uint>(m_pageField->value())));
    });
    documentControls->addWidget(m_pageField);
    m_pageCountLabel = new QLabel(i18n("of %1", 0), m_documentControls);
    m_pageCountLabel->setFont(redbeamMonoFont());
    m_pageCountLabel->setObjectName(QStringLiteral("redbeamBottomPageCount"));
    m_pageCountLabel->setProperty("secondary", true);
    documentControls->addWidget(m_pageCountLabel);
    m_nextPageButton = RedbeamDesign::iconButton(QStringLiteral("arrow-right"), i18n("Next page"), m_documentControls);
    m_nextPageButton->setProperty("scopeTool", true);
    m_nextPageButton->setFixedSize(28, 28);
    connect(m_nextPageButton, &QToolButton::clicked, this, [this] {
        if (m_part) if (QAction *action = m_part->actionCollection()->action(QStringLiteral("go_next"))) action->trigger();
    });
    documentControls->addWidget(m_nextPageButton);
    floating->addWidget(m_documentControls);

    m_scaleControls = new QWidget(m_floatingControls);
    m_scaleControls->setObjectName(QStringLiteral("redbeamScaleControlRail"));
    m_scaleControls->setFixedHeight(32);
    auto *scaleControls = new QHBoxLayout(m_scaleControls);
    scaleControls->setContentsMargins(6, 0, 0, 0);
    scaleControls->setSpacing(0);
    addRailDivider(scaleControls, m_scaleControls);
    m_scaleButton = RedbeamDesign::textButton(i18n("Scale unset"), m_scaleControls);
    m_scaleButton->setObjectName(QStringLiteral("redbeamBottomScale"));
    m_scaleButton->setIcon(RedbeamIcons::icon(QStringLiteral("ruler"), RedbeamIcons::Role::Default));
    m_scaleButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_scaleButton->setPopupMode(QToolButton::InstantPopup);
    m_scaleButton->setAccessibleName(i18n("Set drawing scale for the current page"));
    m_scaleMenu = new QMenu(m_scaleButton);
    connect(m_scaleMenu, &QMenu::aboutToShow, this, [this] {
        m_scaleMenu->clear();
        if (!m_part) return;
        if (QAction *manual = m_part->actionCollection()->action(QStringLiteral("redbeam_manual_calibration"))) {
            m_scaleMenu->addAction(manual);
        }
        // Part keeps this action's text and enabled state in sync with the
        // current sheet, so the row reads e.g. "Apply Scale to All A-1 Sheets
        // (12)" and greys out when the page is uncalibrated or alone.
        QMetaObject::invokeMethod(m_part, "updateRedbeamScaleSeriesAction");
        if (QAction *series = m_part->actionCollection()->action(QStringLiteral("redbeam_apply_scale_series"))) {
            m_scaleMenu->addAction(series);
        }
        m_scaleMenu->addSeparator();
        m_scaleMenu->addSection(i18n("Page scale presets"));
        for (QAction *action : m_part->actionCollection()->actions()) {
            if (action->property("redbeamScalePresetAction").toBool()) m_scaleMenu->addAction(action);
        }
    });
    m_scaleButton->setMenu(m_scaleMenu);
    scaleControls->addWidget(m_scaleButton);
    floating->addWidget(m_scaleControls);

    m_zoomControls = new QWidget(m_floatingControls);
    m_zoomControls->setObjectName(QStringLiteral("redbeamZoomControlRail"));
    m_zoomControls->setFixedHeight(32);
    auto *zoomControls = new QHBoxLayout(m_zoomControls);
    zoomControls->setContentsMargins(6, 0, 0, 0);
    zoomControls->setSpacing(2);
    addRailDivider(zoomControls, m_zoomControls);
    QToolButton *zoomOut = RedbeamDesign::iconButton(QStringLiteral("minus"), i18n("Zoom out"), m_zoomControls);
    zoomOut->setProperty("scopeTool", true);
    zoomOut->setFixedSize(28, 28);
    connect(zoomOut, &QToolButton::clicked, this, [this] {
        if (m_part) if (QAction *action = m_part->actionCollection()->action(QStringLiteral("view_zoom_out"))) action->trigger();
    });
    zoomControls->addWidget(zoomOut);
    m_zoomLabel = new QLabel(QStringLiteral("100%"), m_zoomControls);
    m_zoomLabel->setFont(redbeamMonoFont());
    m_zoomLabel->setObjectName(QStringLiteral("redbeamBottomZoom"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    zoomControls->addWidget(m_zoomLabel);
    QToolButton *zoomIn = RedbeamDesign::iconButton(QStringLiteral("plus"), i18n("Zoom in"), m_zoomControls);
    zoomIn->setProperty("scopeTool", true);
    zoomIn->setFixedSize(28, 28);
    connect(zoomIn, &QToolButton::clicked, this, [this] {
        if (m_part) if (QAction *action = m_part->actionCollection()->action(QStringLiteral("view_zoom_in"))) action->trigger();
    });
    zoomControls->addWidget(zoomIn);
    floating->addWidget(m_zoomControls);

    row->addWidget(m_floatingControls);
    row->addStretch(1);
    layout->addWidget(m_scopeRow);

    m_controlTimer = new QTimer(this);
    m_controlTimer->setInterval(350);
    connect(m_controlTimer, &QTimer::timeout, this, &RedbeamScopeDock::refreshDocumentControls);
    m_controlTimer->start();

    m_workbenchContainer = new QWidget(this);
    m_workbenchContainer->setObjectName(QStringLiteral("redbeamScopeWorkbench"));
    auto *workbenchOuter = new QHBoxLayout(m_workbenchContainer);
    workbenchOuter->setContentsMargins(0, 6, 0, 0);
    workbenchOuter->setSpacing(0);
    m_workbenchSplitter = new QSplitter(Qt::Horizontal, m_workbenchContainer);
    m_workbenchSplitter->setChildrenCollapsible(false);
    m_workbenchSplitter->setHandleWidth(1);

    m_scopeDetailsHost = new QWidget(m_workbenchSplitter);
    m_scopeDetailsHost->setObjectName(QStringLiteral("redbeamScopeSpecifications"));
    m_workbenchLayout = new QVBoxLayout(m_scopeDetailsHost);
    m_workbenchLayout->setContentsMargins(0, 0, 6, 0);
    m_workbenchLayout->setSpacing(0);

    auto *markupsPanel = new QWidget(m_workbenchSplitter);
    markupsPanel->setObjectName(QStringLiteral("redbeamScopeMarkups"));
    auto *markupsLayout = new QVBoxLayout(markupsPanel);
    markupsLayout->setContentsMargins(12, 12, 12, 12);
    markupsLayout->setSpacing(8);
    auto *markupsHeader = new QHBoxLayout;
    auto *markupsTitle = new QLabel(i18n("Markups"), markupsPanel);
    QFont markupsTitleFont = markupsTitle->font();
    markupsTitleFont.setBold(true);
    markupsTitle->setFont(markupsTitleFont);
    markupsHeader->addWidget(markupsTitle);
    markupsHeader->addStretch();
    m_markupCountLabel = new QLabel(markupsPanel);
    m_markupCountLabel->setProperty("secondary", true);
    markupsHeader->addWidget(m_markupCountLabel);
    markupsLayout->addLayout(markupsHeader);

    m_markupTree = new QTreeWidget(markupsPanel);
    m_markupTree->setObjectName(QStringLiteral("redbeamScopeMarkupTable"));
    m_markupTree->setColumnCount(3);
    m_markupTree->setHeaderLabels({i18n("Document"), i18n("Page"), i18n("Type")});
    m_markupTree->setRootIsDecorated(false);
    m_markupTree->setUniformRowHeights(true);
    m_markupTree->setAlternatingRowColors(false);
    m_markupTree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_markupTree->setAccessibleName(i18n("Markups assigned to the active scope"));
    m_markupTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_markupTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_markupTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    markupsLayout->addWidget(m_markupTree, 1);

    m_workbenchSplitter->addWidget(m_scopeDetailsHost);
    m_workbenchSplitter->addWidget(markupsPanel);
    m_workbenchSplitter->setStretchFactor(0, 3);
    m_workbenchSplitter->setStretchFactor(1, 2);
    m_workbenchSplitter->setSizes({680, 400});
    workbenchOuter->addWidget(m_workbenchSplitter);
    layout->addWidget(m_workbenchContainer, 1);
    setState(State::Collapsed);
}

void RedbeamScopeDock::setSession(RedbeamProjectSession *session)
{
    if (m_session) {
        disconnect(m_session, nullptr, this, nullptr);
    }
    m_session = session;
    m_navigationDirty = true;
    m_navigationAge.invalidate();
    m_cachedNavigationDocumentId.clear();
    m_cachedNavigationPages = QJsonArray();
    if (m_session) {
        connect(m_session, &RedbeamProjectSession::projectChanged, this, [this](const QString &entityType, const QString &) {
            m_navigationDirty = true;
            if (entityType == QLatin1String("scope") || entityType == QLatin1String("markup") || entityType == QLatin1String("change_set")) refreshScopes();
        });
        connect(m_session, &RedbeamProjectSession::activeEstimateChanged, this, [this] { refreshScopes(); });
    }
    refreshScopes();
}

void RedbeamScopeDock::setViewer(KParts::ReadWritePart *part)
{
    m_part = part;
    auto *viewer = m_part ? qobject_cast<RedbeamViewerInterface *>(m_part.data()) : nullptr;
    if (!viewer) {
        return;
    }
    viewer->setRedbeamWorkspaceMode(viewer->redbeamWindowRole() == RedbeamWindowRole::Context ? RedbeamWorkspaceMode::Context : RedbeamWorkspaceMode::Project);
    QWidget *workspace = viewer->redbeamScopeWorkspaceWidget();
    if (workspace && m_workbenchLayout->indexOf(workspace) < 0) {
        while (QLayoutItem *item = m_workbenchLayout->takeAt(0)) {
            if (item->widget()) item->widget()->hide();
            delete item;
        }
        workspace->setParent(m_workbenchContainer);
        workspace->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        m_workbenchLayout->addWidget(workspace);
    }
    if (!m_activeScopeId.isEmpty()) viewer->setRedbeamActiveScope(m_activeScopeId);
    refreshScopeWorkspace();
    refreshDocumentControls();
}

void RedbeamScopeDock::setState(State state)
{
    // Scope specifications, quantities, and markups now live in the Estimates
    // sidebar. The bottom workbench is deliberately a compact tool surface.
    if (state == State::Workbench) state = State::Shelf;
    m_state = state;
    m_toolShelf->setVisible(true);
    m_workbenchContainer->setVisible(false);
    Q_EMIT stateChanged();
}

RedbeamScopeDock::State RedbeamScopeDock::state() const { return m_state; }
QString RedbeamScopeDock::activeScopeId() const { return m_activeScopeId; }

void RedbeamScopeDock::setActiveScopeId(const QString &scopeId)
{
    activateScope(scopeId);
}

void RedbeamScopeDock::startTakeoff(const QString &scopeId)
{
    if (scopeId.isEmpty()) {
        return;
    }
    activateScope(scopeId, true);
    setState(State::Shelf);
    // Arm the area tool so the click has an immediate, visible effect: the
    // cursor is ready to draw the scope's first measurement.
    for (QToolButton *button : std::as_const(m_toolButtons)) {
        button->setChecked(button->property("toolId").toString() == QLatin1String("area"));
    }
    activateTool(QStringLiteral("area"));
    updateToolColors();
}

void RedbeamScopeDock::setWorkbenchAllowed(bool allowed)
{
    m_workbenchAllowed = allowed;
    if (m_stateButton) m_stateButton->setVisible(false);
    if (!allowed && m_state == State::Workbench) setState(State::Shelf);
}

int RedbeamScopeDock::preferredHeight(int windowHeight) const
{
    Q_UNUSED(windowHeight)
    return 60;
}

void RedbeamScopeDock::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    rebuildVisibleChips();
}

bool RedbeamScopeDock::takeoffToolsVisible() const
{
    return m_takeoffMode && !m_activeScopeId.isEmpty() && !m_scopes.isEmpty();
}

void RedbeamScopeDock::updateTakeoffPresentation()
{
    const bool toolsVisible = takeoffToolsVisible();
    if (m_beginTakeoffButton) m_beginTakeoffButton->setVisible(!toolsVisible);
    if (m_activeScopeGroup) m_activeScopeGroup->setVisible(toolsVisible);
    if (m_panShelf) m_panShelf->setVisible(toolsVisible);
    if (m_toolShelf) m_toolShelf->setVisible(toolsVisible);
    if (m_markupShelf) m_markupShelf->setVisible(toolsVisible);
    if (m_scopeActions) m_scopeActions->setVisible(false);
}

void RedbeamScopeDock::applyResponsiveLayout()
{
    if (!m_floatingControls || !m_scopeRow) {
        return;
    }
    // Narrow windows cannot hold every rail; restore the ones the current
    // takeoff state allows, then drop the lowest-priority rails until the
    // floating controls fit the row instead of overlapping and clipping.
    const bool toolsVisible = takeoffToolsVisible();
    const QList<QWidget *> optionalRails = {m_markupShelf, m_panShelf, m_zoomControls};
    if (m_markupShelf) m_markupShelf->setVisible(toolsVisible);
    if (m_panShelf) m_panShelf->setVisible(toolsVisible);
    if (m_zoomControls) m_zoomControls->setVisible(true);
    if (m_scopeActions) m_scopeActions->setVisible(false);
    const int available = m_scopeRow->width() - 8;
    if (available <= 0) {
        return;
    }
    for (QWidget *rail : optionalRails) {
        if (m_floatingControls->sizeHint().width() <= available) {
            break;
        }
        if (rail) rail->setVisible(false);
    }
}

void RedbeamScopeDock::refreshScopes()
{
    m_scopes = QJsonArray();
    if (m_session) {
        const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Scopes, {}});
        if (result.ok) m_scopes = result.data.value(QStringLiteral("scopes")).toArray();
    }
    bool activeExists = false;
    for (const QJsonValue &value : m_scopes) {
        if (value.toObject().value(QStringLiteral("id")).toString() == m_activeScopeId) activeExists = true;
    }
    if (!activeExists) m_activeScopeId = m_scopes.isEmpty() ? QString() : m_scopes.at(0).toObject().value(QStringLiteral("id")).toString();
    rebuildVisibleChips();
    refreshScopeWorkspace();
}

void RedbeamScopeDock::refreshScopeWorkspace()
{
    if (!m_markupTree || !m_markupCountLabel) return;
    m_markupTree->clear();
    m_markupCountLabel->clear();
    if (!m_session || m_activeScopeId.isEmpty()) {
        auto *empty = new QTreeWidgetItem(m_markupTree, {i18n("Select a scope to view its markups")});
        empty->setFlags(Qt::NoItemFlags);
        return;
    }

    const RedbeamQueryResult result = m_session->queries()->execute(
        {RedbeamQueryType::ScopeWorkspace,
         {{QStringLiteral("scopeId"), m_activeScopeId}, {QStringLiteral("markupLimit"), 250}}});
    if (!result.ok) {
        auto *error = new QTreeWidgetItem(m_markupTree, {i18n("Markups could not be loaded")});
        error->setFlags(Qt::NoItemFlags);
        error->setToolTip(0, result.errorMessage);
        return;
    }

    const int total = result.data.value(QStringLiteral("markupCount")).toInt();
    const QJsonArray markups = result.data.value(QStringLiteral("markups")).toArray();
    m_markupCountLabel->setText(total > markups.size() ? i18n("%1 total · newest %2", total, markups.size()) : i18np("%1 markup", "%1 markups", total));
    for (const QJsonValue &value : markups) {
        const QJsonObject markup = value.toObject();
        const QString relativePath = markup.value(QStringLiteral("relativePath")).toString();
        QString kind = markup.value(QStringLiteral("kind")).toString();
        if (!kind.isEmpty()) kind[0] = kind.at(0).toUpper();
        auto *item = new QTreeWidgetItem(m_markupTree,
                                         {QFileInfo(relativePath).fileName(),
                                          QString::number(markup.value(QStringLiteral("pageNumber")).toInt() + 1),
                                          kind});
        item->setToolTip(0, QDir::toNativeSeparators(relativePath));
        item->setData(0, Qt::UserRole, markup.value(QStringLiteral("id")).toString());
    }
    if (markups.isEmpty()) {
        auto *empty = new QTreeWidgetItem(m_markupTree, {i18n("No markups assigned to this scope")});
        empty->setFlags(Qt::NoItemFlags);
    }
}

QToolButton *RedbeamScopeDock::scopeChip(const QJsonObject &scope, bool activeToolHost)
{
    QToolButton *chip = RedbeamDesign::textButton(scope.value(QStringLiteral("label")).toString(), activeToolHost ? m_activeScopeGroup : m_floatingControls);
    chip->setProperty("scopeChip", true);
    chip->setProperty("activeToolScope", activeToolHost);
    chip->setCheckable(!activeToolHost);
    chip->setChecked(!activeToolHost && scope.value(QStringLiteral("id")).toString() == m_activeScopeId);
    chip->setIcon(scopeColorIcon(scope.value(QStringLiteral("color")).toString()));
    chip->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    chip->setMaximumWidth(activeToolHost ? 184 : 120);
    chip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const QString id = scope.value(QStringLiteral("id")).toString();
    const QString label = scope.value(QStringLiteral("label")).toString();
    if (activeToolHost) {
        chip->setToolTip(i18n("%1 — switch active scope", label));
        connect(chip, &QToolButton::clicked, this, &RedbeamScopeDock::openOverflowMenu);
    } else {
        chip->setToolTip(label);
        connect(chip, &QToolButton::clicked, this, [this, id] { activateScope(id); });
    }
    return chip;
}

void RedbeamScopeDock::rebuildVisibleChips()
{
    if (!m_activeScopeLayout) return;
    while (QLayoutItem *item = m_activeScopeLayout->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    if (m_scopes.isEmpty()) {
        for (QToolButton *button : std::as_const(m_toolButtons)) {
            button->setEnabled(false);
            button->setChecked(false);
        }
        m_overflowButton->setVisible(false);
        m_takeoffMode = false;
        updateToolColors();
        updateTakeoffPresentation();
        applyResponsiveLayout();
        return;
    }

    QJsonObject activeScope;
    for (const QJsonValue &value : m_scopes) {
        const QJsonObject scope = value.toObject();
        if (scope.value(QStringLiteral("id")).toString() == m_activeScopeId) activeScope = scope;
    }
    if (!activeScope.isEmpty()) {
        QToolButton *activeChip = scopeChip(activeScope, true);
        const int overflowCount = qMax(0, m_scopes.size() - 1);
        if (overflowCount > 0) activeChip->setText(i18n("%1  +%2", activeChip->text(), overflowCount));
        activeChip->setMaximumWidth(158);
        m_activeScopeLayout->addWidget(activeChip, 1);
        QToolButton *chevron = RedbeamDesign::iconButton(QStringLiteral("chevron-down"), i18n("Switch active scope"), m_activeScopeGroup);
        chevron->setObjectName(QStringLiteral("redbeamActiveScopeChevron"));
        chevron->setFixedSize(18, 28);
        connect(chevron, &QToolButton::clicked, this, &RedbeamScopeDock::openOverflowMenu);
        m_activeScopeLayout->addWidget(chevron);
    }
    for (QToolButton *button : std::as_const(m_toolButtons)) button->setEnabled(!activeScope.isEmpty());
    m_overflowButton->setVisible(false);
    updateToolColors();
    updateTakeoffPresentation();
    applyResponsiveLayout();
}

void RedbeamScopeDock::activateScope(const QString &scopeId, bool enterTakeoff)
{
    if (scopeId.isEmpty()) return;
    const bool changed = scopeId != m_activeScopeId;
    m_activeScopeId = scopeId;
    if (enterTakeoff) m_takeoffMode = true;
    if (auto *viewer = m_part ? qobject_cast<RedbeamViewerInterface *>(m_part.data()) : nullptr) viewer->setRedbeamActiveScope(scopeId);
    rebuildVisibleChips();
    refreshScopeWorkspace();
    if (changed) Q_EMIT activeScopeChanged(scopeId);
}

void RedbeamScopeDock::activateTool(const QString &toolId)
{
    if (toolId == QLatin1String("pan")) {
        if (m_part) if (QAction *action = m_part->actionCollection()->action(QStringLiteral("mouse_drag"))) action->trigger();
        return;
    }
    if (m_activeScopeId.isEmpty()) return;
    if (auto *viewer = m_part ? qobject_cast<RedbeamViewerInterface *>(m_part.data()) : nullptr) viewer->activateRedbeamTool(m_activeScopeId, toolId);
}

void RedbeamScopeDock::openOverflowMenu()
{
    // Item-D scope picker: estimate header, scope rows, and a "New scope" row
    // that hands off to the estimates sidebar's inline scope editor.
    QString estimateName;
    if (m_session && !m_session->activeEstimateId().isEmpty()) {
        const RedbeamQueryResult estimate = m_session->queries()->execute(
            {RedbeamQueryType::Estimate, {{QStringLiteral("estimateId"), m_session->activeEstimateId()}}});
        if (estimate.ok) {
            estimateName = estimate.data.value(QStringLiteral("estimate")).toObject().value(QStringLiteral("name")).toString();
        }
    }

    QList<RedbeamScopePickerPopup::ScopeEntry> entries;
    for (const QJsonValue &value : m_scopes) {
        const QJsonObject scope = value.toObject();
        RedbeamScopePickerPopup::ScopeEntry entry;
        entry.id = scope.value(QStringLiteral("id")).toString();
        entry.label = scope.value(QStringLiteral("label")).toString();
        entry.meta = humanizedLabel(scope.value(QStringLiteral("scopeType")).toString());
        entry.color = QColor(scope.value(QStringLiteral("color")).toString());
        entry.active = entry.id == m_activeScopeId;
        entries.append(entry);
    }

    QWidget *anchor = m_activeScopeGroup && m_activeScopeGroup->isVisible() ? m_activeScopeGroup : static_cast<QWidget *>(m_beginTakeoffButton);
    auto *popup = new RedbeamScopePickerPopup(estimateName,
                                              entries,
                                              anchor,
                                              [this](const QString &scopeId) { activateScope(scopeId, true); },
                                              [this] { Q_EMIT scopeCreationRequested(); });
    popup->openAboveAnchor(anchor);
}

void RedbeamScopeDock::updateToolColors()
{
    QColor activeColor(QStringLiteral("#737373"));
    bool hasActiveScope = false;
    for (const QJsonValue &value : m_scopes) {
        const QJsonObject scope = value.toObject();
        if (scope.value(QStringLiteral("id")).toString() != m_activeScopeId) continue;
        hasActiveScope = true;
        const QColor candidate(scope.value(QStringLiteral("color")).toString());
        if (candidate.isValid()) activeColor = candidate;
        break;
    }
    if (m_activeScopeGroup) {
        const bool dark = redbeamDarkThemeActive(this);
        m_activeScopeGroup->setStyleSheet(QStringLiteral(
            "QWidget#redbeamScopeSelectorRail { background:transparent; border:0; border-radius:8px; }"));
        Q_UNUSED(dark)
    }
    QColor idleColor = activeColor;
    idleColor.setAlphaF(0.62f);
    for (QToolButton *button : std::as_const(m_toolButtons)) {
        if (!button) continue;
        button->setEnabled(hasActiveScope);
        const QString iconName = button->property("toolIcon").toString();
        if (button->isChecked()) {
            button->setIcon(RedbeamIcons::icon(iconName, RedbeamIcons::Role::OnAccent));
        } else {
            QIcon stateIcon;
            stateIcon.addPixmap(RedbeamIcons::icon(iconName, idleColor).pixmap(16, 16), QIcon::Normal, QIcon::Off);
            stateIcon.addPixmap(RedbeamIcons::icon(iconName, activeColor).pixmap(16, 16), QIcon::Active, QIcon::Off);
            stateIcon.addPixmap(RedbeamIcons::icon(iconName, RedbeamIcons::Role::Disabled).pixmap(16, 16), QIcon::Disabled, QIcon::Off);
            button->setIcon(stateIcon);
        }
        const bool dark = redbeamDarkThemeActive(this);
        button->setStyleSheet(QStringLiteral(
            "QToolButton { border:0; border-radius:7px; background:transparent; }"
            "QToolButton:hover { background:%2; }"
            "QToolButton:checked { background:%1; }")
                                  .arg(activeColor.name(QColor::HexRgb), dark ? QStringLiteral("#181818") : QStringLiteral("#e8e8e5")));
    }
}

void RedbeamScopeDock::refreshDocumentControls()
{
    if (!m_pageField || !m_pageCountLabel || !m_scaleButton || !m_zoomLabel) return;
    uint pages = 0;
    uint currentPage = 0;
    QString document;
    if (m_part) {
        QMetaObject::invokeMethod(m_part, "pages", Q_RETURN_ARG(uint, pages));
        QMetaObject::invokeMethod(m_part, "currentPage", Q_RETURN_ARG(uint, currentPage));
        QMetaObject::invokeMethod(m_part, "currentDocument", Q_RETURN_ARG(QString, document));
    }
    const bool hasDocument = !document.isEmpty() && pages > 0;
    m_pageField->setEnabled(hasDocument);
    m_pageField->setMaximum(qMax(1u, pages));
    if (!m_pageField->hasFocus()) m_pageField->setValue(qMax(1u, currentPage));
    m_pageCountLabel->setText(i18n("of %1", pages));
    if (m_previousPageButton) m_previousPageButton->setEnabled(hasDocument && currentPage > 1);
    if (m_nextPageButton) m_nextPageButton->setEnabled(hasDocument && currentPage < pages);

    double feetPerPdfPoint = 0.0;
    if (hasDocument) {
        if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(m_part.data())) {
            if (m_session) {
                // Cache the navigation rows; the 350 ms poller only re-queries
                // after project changes (or a slow 2 s fallback) so it stops
                // competing with markup writes for the SQLite lock.
                const QString documentId = viewer->redbeamDocumentId();
                const bool stale = !m_navigationAge.isValid() || m_navigationAge.elapsed() > 2000;
                if (m_navigationDirty || stale || documentId != m_cachedNavigationDocumentId) {
                    const RedbeamQueryResult navigation = m_session->queries()->execute(
                        {RedbeamQueryType::DocumentNavigation, {{QStringLiteral("documentId"), documentId}}});
                    if (navigation.ok) {
                        m_cachedNavigationPages = navigation.data.value(QStringLiteral("pages")).toArray();
                        m_cachedNavigationDocumentId = documentId;
                        m_navigationDirty = false;
                        m_navigationAge.start();
                    }
                }
                for (const QJsonValue &value : std::as_const(m_cachedNavigationPages)) {
                    const QJsonObject page = value.toObject();
                    if (page.value(QStringLiteral("pageNumber")).toInt(-1) == static_cast<int>(currentPage) - 1) {
                        feetPerPdfPoint = page.value(QStringLiteral("feetPerPdfPoint")).toDouble();
                        break;
                    }
                }
            }
            // The project store only has calibration for indexed documents;
            // fall back to the viewer's runtime calibration so a calibrated
            // page never reads "Scale unset".
            if (feetPerPdfPoint <= 0.0) {
                feetPerPdfPoint = viewer->redbeamCalibratedFeetPerPdfPoint(static_cast<int>(currentPage) - 1);
            }
            m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(viewer->redbeamZoomPercent())));
        }
    } else {
        m_zoomLabel->setText(QStringLiteral("—"));
    }
    const bool scaleUnset = hasDocument && feetPerPdfPoint <= 0.0;
    if (m_scaleButton->property("scaleUnset").toBool() != scaleUnset) {
        m_scaleButton->setProperty("scaleUnset", scaleUnset);
        m_scaleButton->style()->unpolish(m_scaleButton);
        m_scaleButton->style()->polish(m_scaleButton);
    }
    m_scaleButton->setText(redbeamScaleDisplayLabel(feetPerPdfPoint));
}

RedbeamRightWorkspace::RedbeamRightWorkspace(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("redbeamRightWorkspace"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("redbeamRightTabs"));
    m_tabs->tabBar()->setObjectName(QStringLiteral("redbeamRightTabBar"));
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setExpanding(false);
    m_tabs->tabBar()->setUsesScrollButtons(false);
    layout->addWidget(m_tabs);

    auto *chat = new QWidget(m_tabs);
    chat->setObjectName(QStringLiteral("redbeamChat"));
    auto *chatLayout = new QVBoxLayout(chat);
    chatLayout->setContentsMargins(16, 0, 16, 16);
    chatLayout->setSpacing(8);
    auto *chatHeaderWidget = new QWidget(chat);
    chatHeaderWidget->setObjectName(QStringLiteral("redbeamChatHeader"));
    auto *chatHeader = new QHBoxLayout(chatHeaderWidget);
    chatHeader->setContentsMargins(0, 8, 0, 8);
    chatHeader->setSpacing(4);
    m_taskSelector = new QComboBox(chat);
    m_taskSelector->setObjectName(QStringLiteral("redbeamChatSelector"));
    m_taskSelector->setAccessibleName(i18n("Project chat"));
    m_taskSelector->setPlaceholderText(i18n("Select a chat"));
    chatHeader->addWidget(m_taskSelector, 1);
    QToolButton *newChat = RedbeamDesign::iconButton(QStringLiteral("chat-add"), i18n("New chat"), chat);
    connect(newChat, &QToolButton::clicked, this, &RedbeamRightWorkspace::createTask);
    chatHeader->addWidget(newChat);
    QToolButton *pinContext = RedbeamDesign::iconButton(QStringLiteral("insert-link"), i18n("Pin current document page"), chat);
    connect(pinContext, &QToolButton::clicked, this, &RedbeamRightWorkspace::pinCurrentPage);
    m_clearContextButton = RedbeamDesign::iconButton(QStringLiteral("unlink"), i18n("Clear pinned context"), chat);
    m_clearContextButton->setVisible(false);
    connect(m_clearContextButton, &QToolButton::clicked, this, [this] {
        m_pendingContext = {};
        updatePendingContextState();
    });
    chatHeader->addWidget(m_clearContextButton);
    chatLayout->addWidget(chatHeaderWidget);
    m_contextStatus = new QLabel(chat);
    m_contextStatus->setProperty("secondary", true);
    m_contextStatus->setVisible(false);
    m_contextStatus->setWordWrap(true);
    chatLayout->addWidget(m_contextStatus);
    m_providerStatus = new QLabel(chat);
    m_providerStatus->setObjectName(QStringLiteral("redbeamProviderStatus"));
    m_providerStatus->setText(providerDisplayName(RedbeamProviderManager::instance()->activeProviderId()) + QStringLiteral(" · ") + i18n("Checking"));
    QToolButton *providerSettings = RedbeamDesign::iconButton(QStringLiteral("settings-configure"), i18n("Agent provider settings"), chat);
    m_messages = new QListWidget(chat);
    m_messages->setObjectName(QStringLiteral("redbeamChatTimeline"));
    m_messages->setWordWrap(true);
    m_messages->setSpacing(0);
    m_messages->setSelectionMode(QAbstractItemView::NoSelection);
    m_messages->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_messages->setAccessibleName(i18n("Chat timeline"));
    chatLayout->addWidget(m_messages, 1);

    auto *composerFrame = new QFrame(chat);
    composerFrame->setObjectName(QStringLiteral("redbeamChatComposer"));
    auto *composer = new QVBoxLayout(composerFrame);
    composer->setContentsMargins(12, 10, 10, 10);
    composer->setSpacing(6);
    m_messageInput = new QTextEdit(composerFrame);
    m_messageInput->setObjectName(QStringLiteral("redbeamChatInput"));
    m_messageInput->setPlaceholderText(i18n("Work with the project agent — use @file:filename for specific context"));
    m_messageInput->setAcceptRichText(false);
    m_messageInput->setMinimumHeight(48);
    m_messageInput->setMaximumHeight(120);
    composer->addWidget(m_messageInput);
    auto *composerActions = new QHBoxLayout;
    composerActions->setContentsMargins(0, 0, 0, 0);
    composerActions->setSpacing(3);
    m_contextMode = new QComboBox(composerFrame);
    m_contextMode->setObjectName(QStringLiteral("redbeamChatContextMode"));
    m_contextMode->setAccessibleName(i18n("Context for this message"));
    m_contextMode->addItem(i18n("Current document"), QStringLiteral("currentDocument"));
    m_contextMode->addItem(i18n("All open documents"), QStringLiteral("allOpenDocuments"));
    const QString defaultContext = RedbeamSettingsService::instance()->value(QStringLiteral("agent.defaultContext")).toString();
    m_contextMode->setCurrentIndex(qMax(0, m_contextMode->findData(defaultContext)));
    m_contextMode->setToolTip(i18n("Choose context for this message. Mention a specific project file with @file:filename."));
    composerActions->addWidget(m_contextMode);
    composerActions->addWidget(pinContext);
    composerActions->addWidget(m_providerStatus);
    composerActions->addWidget(providerSettings);
    composerActions->addStretch();
    connect(RedbeamSettingsService::instance(), &RedbeamSettingsService::settingChanged, this, [this](const QString &id, const QVariant &value) {
        if (id != QLatin1String("agent.defaultContext") || !m_contextMode) return;
        const int index = m_contextMode->findData(value);
        if (index >= 0) m_contextMode->setCurrentIndex(index);
    });
    m_cancelButton = RedbeamDesign::iconButton(QStringLiteral("process-stop"), i18n("Cancel response"), composerFrame);
    m_cancelButton->setVisible(false);
    composerActions->addWidget(m_cancelButton);
    m_sendButton = RedbeamDesign::iconButton(QStringLiteral("document-send"), i18n("Send message"), composerFrame);
    m_sendButton->setObjectName(QStringLiteral("redbeamSendButton"));
    m_sendButton->setProperty("redbeamPrimary", true);
    composerActions->addWidget(m_sendButton);
    composer->addLayout(composerActions);
    chatLayout->addWidget(composerFrame);
    connect(m_sendButton, &QToolButton::clicked, this, &RedbeamRightWorkspace::sendMessage);
    connect(m_cancelButton, &QToolButton::clicked, this, [this] {
        if (!m_activeTurnId.isEmpty()) RedbeamProviderManager::instance()->cancelTurn(m_activeTurnId);
    });
    connect(providerSettings, &QToolButton::clicked, this, &RedbeamRightWorkspace::openProviderSettings);
    auto *sendShortcut = new QAction(chat);
    sendShortcut->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    sendShortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    chat->addAction(sendShortcut);
    connect(sendShortcut, &QAction::triggered, this, &RedbeamRightWorkspace::sendMessage);
    connect(m_taskSelector, &QComboBox::currentIndexChanged, this, &RedbeamRightWorkspace::selectTask);
    m_tabs->addTab(chat, i18n("Chat"));

    auto *estimates = new QWidget(m_tabs);
    estimates->setObjectName(QStringLiteral("redbeamEstimates"));
    auto *estimateLayout = new QVBoxLayout(estimates);
    estimateLayout->setContentsMargins(0, 0, 0, 0);
    estimateLayout->setSpacing(0);
    m_estimateStack = new QStackedWidget(estimates);
    m_estimateStack->setObjectName(QStringLiteral("redbeamEstimateStack"));
    estimateLayout->addWidget(m_estimateStack);

    m_estimateListPage = new QWidget(m_estimateStack);
    m_estimateListPage->setObjectName(QStringLiteral("redbeamEstimateListPage"));
    auto *estimateListLayout = new QVBoxLayout(m_estimateListPage);
    estimateListLayout->setContentsMargins(14, 14, 14, 14);
    estimateListLayout->setSpacing(10);
    auto *estimateListHeader = new QHBoxLayout;
    estimateListHeader->setContentsMargins(0, 0, 0, 0);
    auto *estimateListTitle = new QLabel(i18n("Estimates"), m_estimateListPage);
    estimateListTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(estimateListTitle);
    estimateListHeader->addWidget(estimateListTitle);
    estimateListHeader->addStretch();
    QToolButton *newEstimate = RedbeamDesign::iconButton(QStringLiteral("list-add"), i18n("New estimate"), m_estimateListPage);
    newEstimate->setObjectName(QStringLiteral("redbeamNewEstimateButton"));
    estimateListHeader->addWidget(newEstimate);
    estimateListLayout->addLayout(estimateListHeader);

    m_estimateCreateEditor = new QFrame(m_estimateListPage);
    m_estimateCreateEditor->setObjectName(QStringLiteral("redbeamEstimateCreateEditor"));
    m_estimateCreateEditor->setAccessibleName(i18n("Create estimate inline"));
    auto *estimateCreateLayout = new QHBoxLayout(m_estimateCreateEditor);
    estimateCreateLayout->setContentsMargins(8, 7, 7, 7);
    estimateCreateLayout->setSpacing(6);
    m_estimateCreateName = new QLineEdit(m_estimateCreateEditor);
    m_estimateCreateName->setObjectName(QStringLiteral("redbeamEstimateCreateName"));
    m_estimateCreateName->setPlaceholderText(i18n("Estimate name"));
    m_estimateCreateName->setAccessibleName(i18n("Estimate name"));
    m_estimateCreateName->setMinimumHeight(34);
    estimateCreateLayout->addWidget(m_estimateCreateName, 1);
    m_estimateCreateAccept = RedbeamDesign::iconButton(QStringLiteral("check"), i18n("Create estimate"), m_estimateCreateEditor);
    m_estimateCreateAccept->setObjectName(QStringLiteral("redbeamEstimateCreateAccept"));
    m_estimateCreateCancel = RedbeamDesign::iconButton(QStringLiteral("x"), i18n("Cancel estimate creation"), m_estimateCreateEditor);
    m_estimateCreateCancel->setObjectName(QStringLiteral("redbeamEstimateCreateCancel"));
    estimateCreateLayout->addWidget(m_estimateCreateAccept);
    estimateCreateLayout->addWidget(m_estimateCreateCancel);
    m_estimateCreateEditor->hide();
    estimateListLayout->addWidget(m_estimateCreateEditor);

    m_estimateList = new QListWidget(m_estimateListPage);
    m_estimateList->setObjectName(QStringLiteral("redbeamEstimateList"));
    m_estimateList->setAccessibleName(i18n("Project estimates"));
    m_estimateList->setWordWrap(true);
    estimateListLayout->addWidget(m_estimateList, 1);

    auto *reviewSection = new QWidget(m_estimateListPage);
    reviewSection->setObjectName(QStringLiteral("redbeamReviewSection"));
    auto *reviewLayout = new QVBoxLayout(reviewSection);
    reviewLayout->setContentsMargins(0, 6, 0, 0);
    reviewLayout->setSpacing(6);
    auto *reviewTitle = new QLabel(i18n("Reviews"), reviewSection);
    reviewTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(reviewTitle);
    reviewLayout->addWidget(reviewTitle);
    m_reviewList = new QListWidget(reviewSection);
    m_reviewList->setObjectName(QStringLiteral("redbeamReviewList"));
    m_reviewList->setAccessibleName(i18n("Proposed changes awaiting review"));
    m_reviewList->setWordWrap(true);
    reviewLayout->addWidget(m_reviewList);
    auto *reviewDetail = new QLabel(reviewSection);
    reviewDetail->setObjectName(QStringLiteral("redbeamReviewDetail"));
    reviewDetail->setProperty("secondary", true);
    reviewDetail->setWordWrap(true);
    reviewDetail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // The per-command detail grows one line per proposed command; keep it in a
    // bounded scroll viewport so long proposals cannot squeeze the estimate
    // list out of the panel.
    auto *reviewDetailScroll = new QScrollArea(reviewSection);
    reviewDetailScroll->setObjectName(QStringLiteral("redbeamReviewDetailScroll"));
    reviewDetailScroll->setWidgetResizable(true);
    reviewDetailScroll->setFrameShape(QFrame::NoFrame);
    reviewDetailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    reviewDetailScroll->setMaximumHeight(150);
    reviewDetailScroll->setWidget(reviewDetail);
    reviewDetailScroll->hide();
    reviewLayout->addWidget(reviewDetailScroll);
    connect(m_reviewList, &QListWidget::currentItemChanged, this, [reviewDetail, reviewDetailScroll](QListWidgetItem *item, QListWidgetItem *) {
        const QString detail = item ? item->data(Qt::UserRole + 6).toString() : QString();
        reviewDetail->setText(detail);
        reviewDetailScroll->setVisible(!detail.isEmpty());
    });
    auto *reviewActions = new QHBoxLayout;
    reviewActions->setContentsMargins(0, 0, 0, 0);
    reviewActions->setSpacing(6);
    QToolButton *reviewAccept = RedbeamDesign::textButton(i18n("Accept"), reviewSection, true);
    reviewAccept->setObjectName(QStringLiteral("redbeamReviewAccept"));
    reviewAccept->setAccessibleName(i18n("Accept selected proposed change"));
    QToolButton *reviewReject = RedbeamDesign::textButton(i18n("Reject"), reviewSection);
    reviewReject->setObjectName(QStringLiteral("redbeamReviewReject"));
    reviewReject->setAccessibleName(i18n("Reject selected proposed change"));
    QToolButton *reviewRevise = RedbeamDesign::textButton(i18n("Revise"), reviewSection);
    reviewRevise->setObjectName(QStringLiteral("redbeamReviewRevise"));
    reviewRevise->setAccessibleName(i18n("Request revision of selected proposed change"));
    reviewActions->addWidget(reviewAccept);
    reviewActions->addWidget(reviewReject);
    reviewActions->addWidget(reviewRevise);
    reviewActions->addStretch();
    reviewLayout->addLayout(reviewActions);
    reviewSection->hide();
    estimateListLayout->addWidget(reviewSection);
    connect(reviewAccept, &QToolButton::clicked, this, &RedbeamRightWorkspace::acceptReview);
    connect(reviewReject, &QToolButton::clicked, this, &RedbeamRightWorkspace::rejectReview);
    connect(reviewRevise, &QToolButton::clicked, this, &RedbeamRightWorkspace::requestReviewRevision);

    m_estimateEmptyState = new QWidget(m_estimateListPage);
    m_estimateEmptyState->setObjectName(QStringLiteral("redbeamEstimateEmptyState"));
    auto *emptyLayout = new QVBoxLayout(m_estimateEmptyState);
    emptyLayout->setContentsMargins(18, 42, 18, 42);
    emptyLayout->setSpacing(9);
    emptyLayout->addStretch();
    auto *emptyTitle = new QLabel(i18n("No estimates yet"), m_estimateEmptyState);
    emptyTitle->setObjectName(QStringLiteral("redbeamEstimateEmptyTitle"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyTitle);
    auto *emptyBody = new QLabel(i18n("Create an estimate to organize scopes and takeoff markups for this bidding round."), m_estimateEmptyState);
    emptyBody->setProperty("secondary", true);
    emptyBody->setAlignment(Qt::AlignCenter);
    emptyBody->setWordWrap(true);
    emptyLayout->addWidget(emptyBody);
    QToolButton *emptyCreate = RedbeamDesign::textButton(i18n("Create estimate"), m_estimateEmptyState, true);
    emptyCreate->setObjectName(QStringLiteral("redbeamCreateEstimateButton"));
    emptyCreate->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    emptyLayout->addWidget(emptyCreate, 0, Qt::AlignHCenter);
    emptyLayout->addStretch();
    estimateListLayout->addWidget(m_estimateEmptyState, 1);
    m_estimateStack->addWidget(m_estimateListPage);

    m_estimateOverviewPage = new QWidget(m_estimateStack);
    m_estimateOverviewPage->setObjectName(QStringLiteral("redbeamEstimateOverviewPage"));
    auto *overviewLayout = new QVBoxLayout(m_estimateOverviewPage);
    overviewLayout->setContentsMargins(14, 12, 14, 14);
    overviewLayout->setSpacing(8);
    auto *overviewHeader = new QHBoxLayout;
    overviewHeader->setContentsMargins(0, 0, 0, 0);
    QToolButton *estimateBack = RedbeamDesign::textButton(QStringLiteral("‹"), m_estimateOverviewPage);
    estimateBack->setObjectName(QStringLiteral("redbeamEstimateBack"));
    estimateBack->setToolTip(i18n("Back to estimates"));
    estimateBack->setAccessibleName(i18n("Back to estimates"));
    overviewHeader->addWidget(estimateBack);
    m_estimateTitle = new QLabel(m_estimateOverviewPage);
    m_estimateTitle->setProperty("estimatePageTitle", true);
    m_estimateTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    overviewHeader->addWidget(m_estimateTitle, 1);
    QToolButton *copyEstimate = RedbeamDesign::iconButton(QStringLiteral("edit-copy"), i18n("Copy estimate"), m_estimateOverviewPage);
    copyEstimate->setObjectName(QStringLiteral("redbeamCopyEstimateButton"));
    overviewHeader->addWidget(copyEstimate);
    overviewLayout->addLayout(overviewHeader);
    m_estimateSummary = new QLabel(m_estimateOverviewPage);
    m_estimateSummary->setProperty("secondary", true);
    m_estimateSummary->setWordWrap(true);
    overviewLayout->addWidget(m_estimateSummary);

    auto *pinnedTitle = new QLabel(i18n("Pinned"), m_estimateOverviewPage);
    pinnedTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(pinnedTitle);
    overviewLayout->addWidget(pinnedTitle);
    m_estimateFileList = new QListWidget(m_estimateOverviewPage);
    m_estimateFileList->setObjectName(QStringLiteral("redbeamEstimatePinnedFiles"));
    m_estimateFileList->setAccessibleName(i18n("Files affected by this estimate"));
    m_estimateFileList->setWordWrap(true);
    m_estimateFileList->setMaximumHeight(180);
    overviewLayout->addWidget(m_estimateFileList);

    auto *scopeHeader = new QHBoxLayout;
    scopeHeader->setContentsMargins(0, 4, 0, 0);
    auto *scopeTitle = new QLabel(i18n("Scopes"), m_estimateOverviewPage);
    scopeTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(scopeTitle);
    scopeHeader->addWidget(scopeTitle);
    scopeHeader->addStretch();
    QToolButton *newScope = RedbeamDesign::iconButton(QStringLiteral("list-add"), i18n("Add scope"), m_estimateOverviewPage);
    newScope->setObjectName(QStringLiteral("redbeamNewScopeButton"));
    scopeHeader->addWidget(newScope);
    overviewLayout->addLayout(scopeHeader);

    m_scopeCreateEditor = new QFrame(m_estimateOverviewPage);
    m_scopeCreateEditor->setObjectName(QStringLiteral("redbeamScopeCreateEditor"));
    m_scopeCreateEditor->setAccessibleName(i18n("Create scope inline"));
    auto *scopeCreateLayout = new QVBoxLayout(m_scopeCreateEditor);
    scopeCreateLayout->setContentsMargins(8, 7, 7, 7);
    scopeCreateLayout->setSpacing(6);
    auto *scopeNameRow = new QHBoxLayout;
    scopeNameRow->setContentsMargins(0, 0, 0, 0);
    scopeNameRow->setSpacing(6);
    m_scopeCreateName = new QLineEdit(m_scopeCreateEditor);
    m_scopeCreateName->setObjectName(QStringLiteral("redbeamScopeCreateName"));
    m_scopeCreateName->setPlaceholderText(i18n("Scope name"));
    m_scopeCreateName->setAccessibleName(i18n("Scope name"));
    m_scopeCreateName->setMinimumHeight(34);
    scopeNameRow->addWidget(m_scopeCreateName, 1);
    m_scopeCreateAccept = RedbeamDesign::iconButton(QStringLiteral("check"), i18n("Create scope"), m_scopeCreateEditor);
    m_scopeCreateAccept->setObjectName(QStringLiteral("redbeamScopeCreateAccept"));
    m_scopeCreateCancel = RedbeamDesign::iconButton(QStringLiteral("x"), i18n("Cancel scope creation"), m_scopeCreateEditor);
    m_scopeCreateCancel->setObjectName(QStringLiteral("redbeamScopeCreateCancel"));
    scopeNameRow->addWidget(m_scopeCreateAccept);
    scopeNameRow->addWidget(m_scopeCreateCancel);
    scopeCreateLayout->addLayout(scopeNameRow);
    auto *scopeAttributesRow = new QHBoxLayout;
    scopeAttributesRow->setContentsMargins(0, 0, 0, 0);
    scopeAttributesRow->setSpacing(6);
    m_scopeCreateType = new QComboBox(m_scopeCreateEditor);
    m_scopeCreateType->setObjectName(QStringLiteral("redbeamScopeCreateType"));
    m_scopeCreateType->setAccessibleName(i18n("Scope type"));
    m_scopeCreateType->addItem(RedbeamIcons::icon(QStringLiteral("layers")), i18n("Baffle"), QStringLiteral("baffle"));
    m_scopeCreateType->addItem(RedbeamIcons::icon(QStringLiteral("layers")), i18n("Baffle Cassette"), QStringLiteral("baffle_cassette"));
    m_scopeCreateType->addItem(RedbeamIcons::icon(QStringLiteral("layers")), i18n("Panels"), QStringLiteral("panels"));
    m_scopeCreateType->addItem(RedbeamIcons::icon(QStringLiteral("layers")), i18n("Planks"), QStringLiteral("planks"));
    m_scopeCreateType->addItem(RedbeamIcons::icon(QStringLiteral("layers")), i18n("Custom Assembly"), QStringLiteral("custom_assembly"));
    m_scopeCreateType->setCurrentIndex(0);
    scopeAttributesRow->addWidget(m_scopeCreateType, 2);
    m_scopeCreateColor = new QComboBox(m_scopeCreateEditor);
    m_scopeCreateColor->setObjectName(QStringLiteral("redbeamScopeCreateColor"));
    m_scopeCreateColor->setAccessibleName(i18n("Scope color"));
    const QList<QPair<QString, QString>> createScopeColors = {
        {i18n("Amber"), QStringLiteral("#F4B740")},
        {i18n("Teal"), QStringLiteral("#48C7B7")},
        {i18n("Purple"), QStringLiteral("#C57AF3")},
        {i18n("Blue"), QStringLiteral("#69A7FF")},
        {i18n("Green"), QStringLiteral("#63C174")},
        {i18n("Coral"), QStringLiteral("#FF7A6B")},
    };
    for (const auto &entry : createScopeColors) m_scopeCreateColor->addItem(scopeColorIcon(entry.second), entry.first, entry.second);
    scopeAttributesRow->addWidget(m_scopeCreateColor, 1);
    scopeCreateLayout->addLayout(scopeAttributesRow);
    auto *scopeCreateHelp = new QLabel(i18n("Name, type, and color identify this scope everywhere in the project."), m_scopeCreateEditor);
    scopeCreateHelp->setObjectName(QStringLiteral("redbeamScopeCreateHelp"));
    scopeCreateHelp->setWordWrap(true);
    scopeCreateLayout->addWidget(scopeCreateHelp);
    m_scopeCreateEditor->hide();
    overviewLayout->addWidget(m_scopeCreateEditor);

    m_estimateScopeList = new QListWidget(m_estimateOverviewPage);
    m_estimateScopeList->setObjectName(QStringLiteral("redbeamEstimateScopeList"));
    m_estimateScopeList->setAccessibleName(i18n("Scopes in this estimate"));
    m_estimateScopeList->setWordWrap(true);
    overviewLayout->addWidget(m_estimateScopeList, 1);
    m_estimateStack->addWidget(m_estimateOverviewPage);

    m_estimateScopePage = new QWidget(m_estimateStack);
    m_estimateScopePage->setObjectName(QStringLiteral("redbeamEstimateScopePage"));
    auto *scopePageLayout = new QVBoxLayout(m_estimateScopePage);
    scopePageLayout->setContentsMargins(10, 8, 10, 10);
    scopePageLayout->setSpacing(8);
    m_estimateBreadcrumb = new MiddleElideLabel(i18n("Estimates"), m_estimateScopePage);
    m_estimateBreadcrumb->setObjectName(QStringLiteral("redbeamEstimateBreadcrumb"));
    m_estimateBreadcrumb->setProperty("secondary", true);
    // Breadcrumb sits at 14px from the panel edge and 10px from the top
    // (page margins are 10/8); the label paints through contentsRect(), so
    // the extra inset lives on a wrapper layout rather than QSS padding.
    auto *crumbRow = new QHBoxLayout;
    crumbRow->setContentsMargins(4, 2, 4, 0);
    crumbRow->addWidget(m_estimateBreadcrumb);
    scopePageLayout->addLayout(crumbRow);

    m_estimateScopeIdentity = new QFrame(m_estimateScopePage);
    m_estimateScopeIdentity->setObjectName(QStringLiteral("redbeamEstimateScopeIdentity"));
    auto *identityOuter = new QHBoxLayout(m_estimateScopeIdentity);
    identityOuter->setContentsMargins(0, 0, 0, 0);
    identityOuter->setSpacing(0);
    m_estimateScopeColorStrip = new QFrame(m_estimateScopeIdentity);
    m_estimateScopeColorStrip->setObjectName(QStringLiteral("redbeamEstimateScopeColorStrip"));
    m_estimateScopeColorStrip->setFixedWidth(3);
    identityOuter->addWidget(m_estimateScopeColorStrip);
    auto *identityContent = new QWidget(m_estimateScopeIdentity);
    auto *identityLayout = new QVBoxLayout(identityContent);
    identityLayout->setContentsMargins(10, 9, 10, 9);
    identityLayout->setSpacing(4);
    identityOuter->addWidget(identityContent, 1);
    auto *scopePageHeader = new QHBoxLayout;
    scopePageHeader->setContentsMargins(0, 0, 0, 0);
    QToolButton *scopeBack = RedbeamDesign::textButton(QStringLiteral("‹"), m_estimateScopePage);
    scopeBack->setObjectName(QStringLiteral("redbeamEstimateScopeBack"));
    scopeBack->setToolTip(i18n("Back to estimate"));
    scopeBack->setAccessibleName(i18n("Back to estimate"));
    scopePageHeader->addWidget(scopeBack);
    m_estimateScopeColorDot = new QLabel(m_estimateScopeIdentity);
    m_estimateScopeColorDot->setObjectName(QStringLiteral("redbeamEstimateScopeColorDot"));
    m_estimateScopeColorDot->setFixedSize(10, 10);
    scopePageHeader->addWidget(m_estimateScopeColorDot);
    m_estimateScopeTitle = new QLabel(m_estimateScopePage);
    m_estimateScopeTitle->setProperty("estimatePageTitle", true);
    m_estimateScopeTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    scopePageHeader->addWidget(m_estimateScopeTitle, 1);
    m_takeOffButton = RedbeamDesign::textButton(i18n("Take off"), m_estimateScopePage, true);
    m_takeOffButton->setObjectName(QStringLiteral("redbeamTakeOffButton"));
    m_takeOffButton->setIcon(RedbeamIcons::icon(QStringLiteral("crosshair")));
    m_takeOffButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    scopePageHeader->addWidget(m_takeOffButton);
    identityLayout->addLayout(scopePageHeader);
    m_estimateScopeSummary = new QLabel(m_estimateScopePage);
    m_estimateScopeSummary->setProperty("secondary", true);
    m_estimateScopeSummary->setWordWrap(true);
    identityLayout->addWidget(m_estimateScopeSummary);
    scopePageLayout->addWidget(m_estimateScopeIdentity);

    m_estimateScopeScroll = new QScrollArea(m_estimateScopePage);
    m_estimateScopeScroll->setObjectName(QStringLiteral("redbeamEstimateScopeScroll"));
    m_estimateScopeScroll->setWidgetResizable(true);
    m_estimateScopeScroll->setFrameShape(QFrame::NoFrame);
    m_estimateScopeScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *scopeBody = new QWidget(m_estimateScopeScroll);
    scopeBody->setObjectName(QStringLiteral("redbeamEstimateScopeBody"));
    auto *scopeBodyLayout = new QVBoxLayout(scopeBody);
    scopeBodyLayout->setContentsMargins(0, 0, 0, 0);
    scopeBodyLayout->setSpacing(10);

    auto section = [scopeBody](const QString &objectName) {
        auto *frame = new QFrame(scopeBody);
        frame->setObjectName(objectName);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        return qMakePair(frame, layout);
    };

    const auto definitionSection = section(QStringLiteral("redbeamScopeDefinitionSection"));
    m_scopeDefinitionSection = definitionSection.first;
    auto *definitionLayout = definitionSection.second;
    auto *definitionHeader = new QHBoxLayout;
    definitionHeader->setContentsMargins(9, 0, 6, 0);
    definitionHeader->setSpacing(7);
    definitionHeader->setSizeConstraint(QLayout::SetMinimumSize);
    auto *definitionIcon = new QLabel(m_scopeDefinitionSection);
    definitionIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("sliders-horizontal"), RedbeamIcons::Role::Default).pixmap(16, 16));
    definitionHeader->addWidget(definitionIcon);
    auto *definitionTitle = new QLabel(i18n("Scope definition"), m_scopeDefinitionSection);
    definitionTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(definitionTitle);
    definitionHeader->addWidget(definitionTitle);
    definitionHeader->addStretch();
    m_scopeDefinitionState = new QLabel(i18n("Inline"), m_scopeDefinitionSection);
    m_scopeDefinitionState->setObjectName(QStringLiteral("redbeamScopeDefinitionState"));
    m_scopeDefinitionState->setAccessibleName(i18n("Scope definition save state"));
    definitionHeader->addWidget(m_scopeDefinitionState);
    definitionLayout->addLayout(definitionHeader);
    m_scopeDefinitionSection->setMinimumHeight(36);
    m_scopeDefinitionEditor = new QWidget(m_scopeDefinitionSection);
    m_scopeDefinitionEditor->setObjectName(QStringLiteral("redbeamScopeDefinitionEditor"));
    m_scopeDefinitionEditor->setAccessibleName(i18n("Directly editable scope definition"));
    m_scopeDefinitionLayout = new QVBoxLayout(m_scopeDefinitionEditor);
    m_scopeDefinitionLayout->setContentsMargins(0, 0, 0, 0);
    m_scopeDefinitionLayout->setSpacing(0);
    definitionLayout->addWidget(m_scopeDefinitionEditor);
    scopeBodyLayout->addWidget(m_scopeDefinitionSection);

    const auto quantitySection = section(QStringLiteral("redbeamScopeQuantitySection"));
    m_scopeQuantitySection = quantitySection.first;
    auto *quantityLayout = quantitySection.second;
    auto *quantityHeader = new QHBoxLayout;
    quantityHeader->setContentsMargins(9, 0, 9, 0);
    quantityHeader->setSpacing(7);
    auto *quantityIcon = new QLabel(m_scopeQuantitySection);
    quantityIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("calculator"), RedbeamIcons::Role::Default).pixmap(16, 16));
    quantityHeader->addWidget(quantityIcon);
    auto *quantityTitle = new QLabel(i18n("Scope quantities"), m_scopeQuantitySection);
    quantityTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(quantityTitle);
    quantityHeader->addWidget(quantityTitle);
    quantityHeader->addStretch();
    quantityLayout->addLayout(quantityHeader);
    m_scopeQuantityList = new QListWidget(m_scopeQuantitySection);
    m_scopeQuantityList->setObjectName(QStringLiteral("redbeamScopeQuantitiesList"));
    m_scopeQuantityList->setAccessibleName(i18n("Scope quantities"));
    m_scopeQuantityList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    quantityLayout->addWidget(m_scopeQuantityList);
    scopeBodyLayout->addWidget(m_scopeQuantitySection);

    const auto markupSection = section(QStringLiteral("redbeamScopeMarkupSection"));
    m_scopeMarkupSection = markupSection.first;
    auto *markupLayout = markupSection.second;
    auto *groupingRow = new QHBoxLayout;
    groupingRow->setContentsMargins(9, 0, 7, 0);
    groupingRow->setSpacing(7);
    auto *markupIcon = new QLabel(m_scopeMarkupSection);
    markupIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("contents"), RedbeamIcons::Role::Default).pixmap(16, 16));
    groupingRow->addWidget(markupIcon);
    auto *openMarkupsTitle = new QLabel(i18n("Open markups"), m_scopeMarkupSection);
    openMarkupsTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(openMarkupsTitle);
    groupingRow->addWidget(openMarkupsTitle);
    groupingRow->addStretch();
    m_scopeMarkupGrouping = new QComboBox(m_scopeMarkupSection);
    m_scopeMarkupGrouping->setObjectName(QStringLiteral("redbeamScopeMarkupGrouping"));
    m_scopeMarkupGrouping->addItem(i18n("By page"), QStringLiteral("page"));
    m_scopeMarkupGrouping->addItem(i18n("By type"), QStringLiteral("type"));
    groupingRow->addWidget(m_scopeMarkupGrouping);
    markupLayout->addLayout(groupingRow);
    m_scopeMarkupList = new QListWidget(m_scopeMarkupSection);
    m_scopeMarkupList->setObjectName(QStringLiteral("redbeamScopeMarkupsList"));
    m_scopeMarkupList->setAccessibleName(i18n("Markups assigned to this scope"));
    m_scopeMarkupList->setWordWrap(true);
    m_scopeMarkupList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    markupLayout->addWidget(m_scopeMarkupList);
    scopeBodyLayout->addWidget(m_scopeMarkupSection);

    const auto outputSection = section(QStringLiteral("redbeamScopeOutputSection"));
    m_scopeOutputSection = outputSection.first;
    auto *outputLayout = outputSection.second;
    auto *outputHeader = new QHBoxLayout;
    outputHeader->setContentsMargins(9, 0, 9, 0);
    outputHeader->setSpacing(7);
    auto *outputIcon = new QLabel(m_scopeOutputSection);
    outputIcon->setPixmap(RedbeamIcons::icon(QStringLiteral("export"), RedbeamIcons::Role::Default).pixmap(16, 16));
    outputHeader->addWidget(outputIcon);
    auto *outputTitle = new QLabel(i18n("Outputs"), m_scopeOutputSection);
    outputTitle->setProperty("estimateSectionTitle", true);
    applySectionHeaderLabel(outputTitle);
    outputHeader->addWidget(outputTitle);
    outputHeader->addStretch();
    outputLayout->addLayout(outputHeader);
    m_artifactList = new QListWidget(m_scopeOutputSection);
    m_artifactList->setObjectName(QStringLiteral("redbeamScopeOutputsList"));
    m_artifactList->setAccessibleName(i18n("Exports and other outputs for this scope"));
    m_artifactList->setWordWrap(true);
    m_artifactList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outputLayout->addWidget(m_artifactList);
    scopeBodyLayout->addWidget(m_scopeOutputSection);
    scopeBodyLayout->addStretch();
    scopeBodyLayout->addSpacing(16);
    m_estimateScopeScroll->setWidget(scopeBody);
    scopePageLayout->addWidget(m_estimateScopeScroll, 1);
    m_estimateStack->addWidget(m_estimateScopePage);

    connect(newEstimate, &QToolButton::clicked, this, &RedbeamRightWorkspace::createEstimate);
    connect(emptyCreate, &QToolButton::clicked, this, &RedbeamRightWorkspace::createEstimate);
    connect(m_estimateCreateAccept, &QToolButton::clicked, this, &RedbeamRightWorkspace::commitEstimateCreation);
    connect(m_estimateCreateCancel, &QToolButton::clicked, this, &RedbeamRightWorkspace::cancelEstimateCreation);
    connect(m_estimateCreateName, &QLineEdit::returnPressed, this, &RedbeamRightWorkspace::commitEstimateCreation);
    connect(m_estimateCreateName, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_estimateCreateAccept->setEnabled(!text.trimmed().isEmpty());
    });
    connect(copyEstimate, &QToolButton::clicked, this, &RedbeamRightWorkspace::copyEstimate);
    connect(newScope, &QToolButton::clicked, this, &RedbeamRightWorkspace::createEstimateScope);
    connect(m_scopeCreateAccept, &QToolButton::clicked, this, &RedbeamRightWorkspace::commitEstimateScopeCreation);
    connect(m_scopeCreateCancel, &QToolButton::clicked, this, &RedbeamRightWorkspace::cancelEstimateScopeCreation);
    connect(m_scopeCreateName, &QLineEdit::returnPressed, this, &RedbeamRightWorkspace::commitEstimateScopeCreation);
    connect(m_scopeCreateName, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_scopeCreateAccept->setEnabled(!text.trimmed().isEmpty());
    });
    auto *cancelEstimateShortcut = new QAction(m_estimateCreateEditor);
    cancelEstimateShortcut->setShortcut(QKeySequence(Qt::Key_Escape));
    cancelEstimateShortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_estimateCreateEditor->addAction(cancelEstimateShortcut);
    connect(cancelEstimateShortcut, &QAction::triggered, this, &RedbeamRightWorkspace::cancelEstimateCreation);
    auto *cancelScopeShortcut = new QAction(m_scopeCreateEditor);
    cancelScopeShortcut->setShortcut(QKeySequence(Qt::Key_Escape));
    cancelScopeShortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_scopeCreateEditor->addAction(cancelScopeShortcut);
    connect(cancelScopeShortcut, &QAction::triggered, this, &RedbeamRightWorkspace::cancelEstimateScopeCreation);
    connect(estimateBack, &QToolButton::clicked, this, &RedbeamRightWorkspace::showEstimateList);
    connect(scopeBack, &QToolButton::clicked, this, &RedbeamRightWorkspace::showEstimateOverview);
    connect(m_takeOffButton, &QToolButton::clicked, this, [this] {
        if (!m_openEstimateScopeId.isEmpty()) Q_EMIT takeOffRequested(m_openEstimateScopeId);
    });
    connect(m_scopeMarkupGrouping, &QComboBox::currentIndexChanged, this, &RedbeamRightWorkspace::rebuildScopeMarkupList);
    connect(m_estimateList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item) openEstimate(item->data(Qt::UserRole).toString());
    });
    connect(m_estimateScopeList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item && (item->flags() & Qt::ItemIsEnabled)) openEstimateScope(item->data(Qt::UserRole).toString());
    });
    connect(m_estimateScopeList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current, QListWidgetItem *previous) {
        if (previous) {
            if (auto *row = dynamic_cast<EstimateScopeRow *>(m_estimateScopeList->itemWidget(previous))) row->setKeyboardCurrent(false);
        }
        if (current) {
            if (auto *row = dynamic_cast<EstimateScopeRow *>(m_estimateScopeList->itemWidget(current))) row->setKeyboardCurrent(true);
        }
    });
    // Rows navigate: markup rows jump the canvas to the markup, file rows open
    // the document. Cursor feedback comes from the row widgets themselves.
    connect(m_estimateFileList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
        const QString relativePath = item->data(Qt::UserRole + 1).toString();
        if (!relativePath.isEmpty()) Q_EMIT documentNavigationRequested(relativePath);
    });
    connect(m_scopeMarkupList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
        const QString relativePath = item->data(Qt::UserRole + 1).toString();
        if (relativePath.isEmpty()) return;
        Q_EMIT markupNavigationRequested(relativePath, item->data(Qt::UserRole + 2).toInt(), item->data(Qt::UserRole + 3).toRectF());
    });
    // The right panel never scrolls horizontally: every list elides instead.
    const QList<QListWidget *> rightPanelLists = {m_estimateList, m_estimateFileList, m_estimateScopeList, m_scopeQuantityList, m_scopeMarkupList, m_artifactList};
    for (QListWidget *list : rightPanelLists) {
        if (!list) continue;
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setTextElideMode(Qt::ElideMiddle);
        list->setWordWrap(false);
    }
    m_tabs->addTab(estimates, RedbeamIcons::icon(QStringLiteral("layers")), i18n("Estimates"));
    m_tabs->setTabIcon(0, RedbeamIcons::icon(QStringLiteral("comment")));
    m_tabs->setCurrentIndex(1);

    // Chat is retired for now; the panel opens directly on Estimates with the
    // breadcrumb as its first row. Re-enable via the advanced.chatEnabled
    // setting. The collapse toggle lives in the title bar.
    const bool chatEnabled = RedbeamSettingsService::instance()->value(QStringLiteral("advanced.chatEnabled")).toBool();
    if (!chatEnabled) {
        m_tabs->removeTab(0);
        m_tabs->setCurrentIndex(0);
        m_tabs->tabBar()->setVisible(false);
    }

    if (chatEnabled) {
        auto *providers = RedbeamProviderManager::instance();
        connect(providers, &RedbeamProviderManager::activeProviderChanged, this, [this](const QString &providerId) {
            m_providerStatus->setText(providerDisplayName(providerId) + QStringLiteral(" · ") + i18n("Checking"));
        });
        connect(providers, &RedbeamProviderManager::authenticationChanged, this, [this](RedbeamProviderAuthState state, const QString &message) {
            m_providerStatus->setText(providerDisplayName(RedbeamProviderManager::instance()->activeProviderId()) + QStringLiteral(" · ") + authStateText(state));
            m_providerStatus->setToolTip(message);
        });
        connect(providers, &RedbeamProviderManager::turnDelta, this, &RedbeamRightWorkspace::providerTurnDelta);
        connect(providers, &RedbeamProviderManager::turnCompleted, this, &RedbeamRightWorkspace::providerTurnCompleted);
        connect(providers, &RedbeamProviderManager::turnFailed, this, &RedbeamRightWorkspace::providerTurnFailed);
        connect(providers, &RedbeamProviderManager::toolCallCompleted, this, &RedbeamRightWorkspace::providerToolCallCompleted);
        providers->start();
        providers->refreshAuthentication();
    }
}

void RedbeamRightWorkspace::setSession(RedbeamProjectSession *session)
{
    if (m_session) disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (m_session) {
        connect(m_session, &RedbeamProjectSession::projectChanged, this, [this](const QString &, const QString &) { QTimer::singleShot(0, this, &RedbeamRightWorkspace::refresh); });
        connect(m_session, &RedbeamProjectSession::activeEstimateChanged, this, [this] {
            QTimer::singleShot(0, this, &RedbeamRightWorkspace::refreshEstimates);
        });
    }
    refresh();
}

void RedbeamRightWorkspace::setViewer(KParts::ReadWritePart *part)
{
    m_part = part;
}

void RedbeamRightWorkspace::refresh()
{
    refreshTasks();
    refreshCurrentConversation();
    refreshEstimates();
    refreshArtifacts();
    refreshReviews();
    refreshActivity();
}

void RedbeamRightWorkspace::refreshTasks()
{
    const QString selected = m_taskSelector->currentData().toString();
    m_taskSelector->blockSignals(true);
    m_taskSelector->clear();
    if (m_session) {
        const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Tasks, {}});
        for (const QJsonValue &value : result.data.value(QStringLiteral("tasks")).toArray()) {
            const QJsonObject task = value.toObject();
            const QString title = task.value(QStringLiteral("title")).toString();
            const QString id = task.value(QStringLiteral("id")).toString();
            const int messageCount = task.value(QStringLiteral("messageCount")).toInt();
            m_taskSelector->addItem(title, id);
            m_taskSelector->setItemData(m_taskSelector->count() - 1,
                                        i18np("%1 message", "%1 messages", messageCount),
                                        Qt::ToolTipRole);
        }
    }
    const int selectedIndex = m_taskSelector->findData(selected);
    if (selectedIndex >= 0) {
        m_taskSelector->setCurrentIndex(selectedIndex);
    } else if (m_taskSelector->count() > 0) {
        m_taskSelector->setCurrentIndex(0);
    }
    m_taskSelector->blockSignals(false);
}

void RedbeamRightWorkspace::refreshCurrentConversation()
{
    m_messages->clear();
    if (!m_session || m_taskSelector->currentData().toString().isEmpty()) {
        auto *empty = new QListWidgetItem(i18n("Start a new chat, or select one from the header."), m_messages);
        empty->setTextAlignment(Qt::AlignCenter);
        empty->setFlags(Qt::NoItemFlags);
        return;
    }

    auto addCard = [this](const QString &role,
                          const QString &title,
                          const QString &bodyText,
                          const QString &metaText,
                          const QString &toolTip = QString()) {
        auto *item = new QListWidgetItem(m_messages);
        item->setFlags(Qt::NoItemFlags);

        auto *row = new QWidget(m_messages);
        auto *rowLayout = new QHBoxLayout(row);
        const bool isUser = role == QLatin1String("user");
        const bool isTool = role == QLatin1String("tool");
        const bool isProgress = role == QLatin1String("progress");
        rowLayout->setContentsMargins(4, isUser ? 10 : 14, 4, isUser ? 10 : 14);
        rowLayout->setSpacing(0);
        if (isUser) rowLayout->addStretch();

        auto *bubble = new QFrame(row);
        bubble->setProperty("chatRole", role);
        bubble->setObjectName(QStringLiteral("redbeamChatCard"));
        bubble->setMaximumWidth(isUser ? 390 : QWIDGETSIZE_MAX);
        bubble->setSizePolicy(isUser ? QSizePolicy::Preferred : QSizePolicy::Expanding, QSizePolicy::Preferred);
        if (!toolTip.isEmpty()) bubble->setToolTip(toolTip);
        auto *bubbleLayout = new QVBoxLayout(bubble);
        if (isUser) bubbleLayout->setContentsMargins(13, 10, 13, 10);
        else if (isTool || isProgress) bubbleLayout->setContentsMargins(4, 1, 4, 1);
        else bubbleLayout->setContentsMargins(2, 1, 2, 1);
        bubbleLayout->setSpacing(isTool || isProgress ? 2 : 7);

        const bool showTitle = !title.isEmpty() && role != QLatin1String("user")
            && role != QLatin1String("assistant") && role != QLatin1String("system");
        if (showTitle) {
            auto *titleLabel = new QLabel(title, bubble);
            titleLabel->setProperty("chatTitle", true);
            bubbleLayout->addWidget(titleLabel);
        }
        auto *body = new QLabel(bodyText, bubble);
        body->setTextFormat(Qt::PlainText);
        body->setTextInteractionFlags(Qt::TextSelectableByMouse);
        body->setWordWrap(true);
        body->setProperty("chatBody", true);
        body->setMinimumWidth(isUser ? 180 : 0);
        body->setMaximumWidth(isUser ? 360 : 460);
        bubbleLayout->addWidget(body);
        if (!metaText.isEmpty()) {
            auto *meta = new QLabel(metaText, bubble);
            meta->setProperty("secondary", true);
            meta->setProperty("chatMeta", true);
            meta->setWordWrap(true);
            bubbleLayout->addWidget(meta);
        }
        rowLayout->addWidget(bubble, isUser ? 0 : 1);

        const int height = qMax(isUser ? 48 : 44, bubble->sizeHint().height() + (isUser ? 20 : 24));
        item->setSizeHint(QSize(0, height));
        m_messages->setItemWidget(item, row);
    };

    const RedbeamQueryResult result = m_session->queries()->execute(
        {RedbeamQueryType::Task, {{QStringLiteral("taskId"), m_taskSelector->currentData().toString()}}});
    if (!result.ok) {
        addCard(QStringLiteral("system"), i18n("Chat unavailable"), result.errorMessage, {});
        return;
    }

    const QJsonObject task = result.data.value(QStringLiteral("task")).toObject();
    QList<QJsonObject> timeline;
    for (const QJsonValue &value : task.value(QStringLiteral("messages")).toArray()) {
        QJsonObject event = value.toObject();
        event.insert(QStringLiteral("timelineKind"), QStringLiteral("message"));
        event.insert(QStringLiteral("sortKey"), QString(event.value(QStringLiteral("createdAt")).toString() + QStringLiteral("|2")));
        timeline.append(event);
    }
    for (const QJsonValue &turnValue : task.value(QStringLiteral("turns")).toArray()) {
        const QJsonObject turn = turnValue.toObject();
        const QString turnId = turn.value(QStringLiteral("id")).toString();
        for (const QJsonValue &toolValue : turn.value(QStringLiteral("toolCalls")).toArray()) {
            QJsonObject event = toolValue.toObject();
            event.insert(QStringLiteral("timelineKind"), QStringLiteral("tool"));
            event.insert(QStringLiteral("provider"), turn.value(QStringLiteral("provider")));
            event.insert(QStringLiteral("model"), turn.value(QStringLiteral("model")));
            event.insert(QStringLiteral("turnId"), turnId);
            event.insert(QStringLiteral("sortKey"), QString(event.value(QStringLiteral("startedAt")).toString() + QStringLiteral("|1")));
            timeline.append(event);
        }
        const QString state = turn.value(QStringLiteral("state")).toString();
        const bool displayTurnState = state == QLatin1String("queued") || state == QLatin1String("running") || state == QLatin1String("interrupted");
        if (displayTurnState && !m_taskByTurn.contains(turnId)) {
            QJsonObject event = turn;
            event.insert(QStringLiteral("timelineKind"), QStringLiteral("turn"));
            event.insert(QStringLiteral("sortKey"), QString(turn.value(QStringLiteral("startedAt")).toString() + QStringLiteral("|0")));
            timeline.append(event);
        }
    }
    std::sort(timeline.begin(), timeline.end(), [](const QJsonObject &left, const QJsonObject &right) {
        return left.value(QStringLiteral("sortKey")).toString() < right.value(QStringLiteral("sortKey")).toString();
    });

    for (const QJsonObject &event : std::as_const(timeline)) {
        const QString kind = event.value(QStringLiteral("timelineKind")).toString();
        if (kind == QLatin1String("message")) {
            const QString role = event.value(QStringLiteral("role")).toString();
            const QString provider = event.value(QStringLiteral("provider")).toString();
            const QJsonObject content = event.value(QStringLiteral("content")).toObject();
            const bool isError = !content.value(QStringLiteral("errorCode")).toString().isEmpty();
            const QString displayRole = isError ? QStringLiteral("error") : role;
            const QString title = role == QLatin1String("user") ? i18n("You")
                : (!provider.isEmpty() ? providerDisplayName(provider) : i18n("REDBEAM"));
            QStringList meta;
            const QJsonArray references = event.value(QStringLiteral("contextReferences")).toArray();
            if (!references.isEmpty()) {
                QStringList labels;
                for (const QJsonValue &reference : references) labels.append(reference.toObject().value(QStringLiteral("label")).toString());
                meta.append(i18n("Context: %1", labels.join(QStringLiteral(", "))));
            }
            const QString rawText = messageText(event.value(QStringLiteral("content")));
            addCard(displayRole,
                    title,
                    isError ? agentErrorText(rawText) : rawText,
                    meta.join(QStringLiteral(" · ")),
                    isError && rawText != agentErrorText(rawText) ? rawText : QString());
        } else if (kind == QLatin1String("tool")) {
            QString toolName = event.value(QStringLiteral("name")).toString();
            toolName.replace(QLatin1Char('_'), QLatin1Char(' '));
            if (!toolName.isEmpty()) toolName[0] = toolName.at(0).toUpper();
            const QJsonObject output = event.value(QStringLiteral("output")).toObject();
            const bool succeeded = event.value(QStringLiteral("state")).toString() == QLatin1String("completed") && output.value(QStringLiteral("ok")).toBool(true);
            QString detail = succeeded ? i18n("Tool completed") : output.value(QStringLiteral("errorMessage")).toString(i18n("Tool needs attention"));
            if (!output.value(QStringLiteral("changeSetId")).toString().isEmpty()) detail = i18n("Proposed change ready for review");
            addCard(QStringLiteral("tool"), toolName, detail,
                    QStringLiteral("%1 · %2").arg(providerDisplayName(event.value(QStringLiteral("provider")).toString()), event.value(QStringLiteral("state")).toString()),
                    QString::fromUtf8(QJsonDocument(output).toJson(QJsonDocument::Indented)));
        } else if (kind == QLatin1String("turn")) {
            const QString state = event.value(QStringLiteral("state")).toString();
            const QJsonObject error = event.value(QStringLiteral("error")).toObject();
            const QString body = state == QLatin1String("queued") || state == QLatin1String("running")
                ? i18n("Working on this chat…")
                : error.value(QStringLiteral("message")).toString(i18n("The agent turn ended: %1", state));
            addCard(state == QLatin1String("failed") ? QStringLiteral("error") : QStringLiteral("progress"),
                    state == QLatin1String("failed") ? providerDisplayName(event.value(QStringLiteral("provider")).toString()) : QString(),
                    body,
                    event.value(QStringLiteral("model")).toString());
        }
    }

    for (auto iterator = m_taskByTurn.cbegin(); iterator != m_taskByTurn.cend(); ++iterator) {
        if (iterator.value() != m_taskSelector->currentData().toString()) continue;
        const QString text = m_streamedTextByTurn.value(iterator.key());
        addCard(QStringLiteral("progress"),
                QString(),
                text.isEmpty() ? i18n("Working on this chat…") : text,
                text.isEmpty() ? i18n("Planning and using project tools") : i18n("Streaming response"));
    }
    if (m_messages->count() > 0) m_messages->scrollToBottom();
}

void RedbeamRightWorkspace::refreshEstimates()
{
    if (!m_estimateList || !m_estimateEmptyState || !m_estimateStack) return;
    const QString activeEstimateId = m_session ? m_session->activeEstimateId() : QString();
    bool openEstimateExists = false;
    m_estimateList->clear();
    if (m_session) {
        const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Estimates, {}});
        if (result.ok) {
            for (const QJsonValue &value : result.data.value(QStringLiteral("estimates")).toArray()) {
                const QJsonObject estimate = value.toObject();
                const QString estimateId = estimate.value(QStringLiteral("id")).toString();
                auto *item = new QListWidgetItem(estimate.value(QStringLiteral("name")).toString(), m_estimateList);
                item->setData(Qt::UserRole, estimateId);
                item->setToolTip(i18n("%1 scopes · %2 affected files",
                                      estimate.value(QStringLiteral("scopeCount")).toInt(),
                                      estimate.value(QStringLiteral("documentCount")).toInt()));
                item->setSizeHint(QSize(item->sizeHint().width(), 38));
                if (estimateId == activeEstimateId) m_estimateList->setCurrentItem(item);
                if (estimateId == m_openEstimateId) openEstimateExists = true;
            }
        }
    }

    const bool empty = m_estimateList->count() == 0;
    m_estimateList->setVisible(!empty);
    m_estimateEmptyState->setVisible(empty);
    if (empty) {
        m_openEstimateId.clear();
        m_openEstimateName.clear();
        m_openEstimateScopeId.clear();
        showEstimateList();
        return;
    }

    if ((m_estimateStack->currentWidget() == m_estimateOverviewPage || m_estimateStack->currentWidget() == m_estimateScopePage)
        && !openEstimateExists) {
        showEstimateList();
        return;
    }
    if (m_estimateStack->currentWidget() == m_estimateOverviewPage) refreshEstimate();
    if (m_estimateStack->currentWidget() == m_estimateScopePage) refreshEstimateScope();
}

void RedbeamRightWorkspace::refreshEstimate()
{
    if (!m_estimateFileList || !m_estimateScopeList || !m_estimateSummary || !m_estimateTitle) return;
    m_estimateFileList->clear();
    m_estimateScopeList->clear();
    m_estimateTitle->clear();
    m_estimateSummary->clear();
    if (!m_session || m_openEstimateId.isEmpty()) {
        showEstimateList();
        return;
    }
    const RedbeamQueryResult result = m_session->queries()->execute(
        {RedbeamQueryType::Estimate, {{QStringLiteral("estimateId"), m_openEstimateId}}});
    if (!result.ok) {
        m_estimateSummary->setText(result.errorMessage);
        return;
    }
    const QJsonObject estimate = result.data.value(QStringLiteral("estimate")).toObject();
    m_openEstimateName = estimate.value(QStringLiteral("name")).toString();
    m_estimateTitle->setText(m_openEstimateName);
    const int scopeCount = estimate.value(QStringLiteral("scopeCount")).toInt();
    const int markupCount = estimate.value(QStringLiteral("markupCount")).toInt();
    const int documentCount = estimate.value(QStringLiteral("documentCount")).toInt();
    m_estimateSummary->setText(i18n("%1 · %2 · %3",
                                    i18np("%1 scope", "%1 scopes", scopeCount),
                                    i18np("%1 markup", "%1 markups", markupCount),
                                    i18np("%1 affected file", "%1 affected files", documentCount)));

    const QJsonArray documents = result.data.value(QStringLiteral("documents")).toArray();
    for (const QJsonValue &value : documents) {
        const QJsonObject document = value.toObject();
        const QString relativePath = document.value(QStringLiteral("relativePath")).toString();
        const QString displayName = document.value(QStringLiteral("displayName")).toString();
        const int markupCount = document.value(QStringLiteral("markupCount")).toInt();
        auto *item = new QListWidgetItem(RedbeamIcons::icon(QStringLiteral("document-preview")),
                                         displayName.isEmpty() ? QFileInfo(relativePath).fileName() : displayName,
                                         m_estimateFileList);
        item->setData(Qt::UserRole, document.value(QStringLiteral("id")).toString());
        item->setData(Qt::UserRole + 1, relativePath);
        item->setToolTip(i18n("%1\n%2 · Click to open", QDir::toNativeSeparators(relativePath), i18np("%1 markup", "%1 markups", markupCount)));
        item->setSizeHint(QSize(10, 34));
    }
    m_estimateFileList->setCursor(documents.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    if (documents.isEmpty()) {
        addInactiveListItem(m_estimateFileList, i18n("Files appear here when estimate markups are added"));
    }
    m_estimateFileList->setFixedHeight(qMin(180, qMax(38, m_estimateFileList->count() * 34 + 2)));

    const QJsonArray scopes = result.data.value(QStringLiteral("scopes")).toArray();
    for (const QJsonValue &value : scopes) {
        const QJsonObject scope = value.toObject();
        const QString scopeId = scope.value(QStringLiteral("id")).toString();
        QColor color(scope.value(QStringLiteral("color")).toString());
        if (!color.isValid()) color = QColor(QStringLiteral("#2d9cdb"));
        auto *item = new QListWidgetItem(m_estimateScopeList);
        item->setData(Qt::UserRole, scopeId);
        item->setSizeHint(QSize(item->sizeHint().width(), 48));
        auto *row = new EstimateScopeRow(scopeId,
                                         scope.value(QStringLiteral("label")).toString(),
                                         humanizedLabel(scope.value(QStringLiteral("scopeType")).toString()),
                                         color,
                                         [this, scopeId] { openEstimateScope(scopeId); },
                                         [this, scopeId] {
                                             openEstimateScope(scopeId);
                                             Q_EMIT takeOffRequested(scopeId);
                                         },
                                         m_estimateScopeList);
        m_estimateScopeList->setItemWidget(item, row);
        item->setSizeHint(QSize(item->sizeHint().width(), 48));
    }
    if (scopes.isEmpty()) {
        addInactiveListItem(m_estimateScopeList, i18n("No scopes in this estimate"));
    }
}

void RedbeamRightWorkspace::refreshEstimateScope()
{
    if (!m_estimateScopeTitle || !m_estimateScopeSummary || !m_scopeDefinitionEditor || !m_scopeQuantityList || !m_scopeMarkupList) return;
    m_estimateScopeTitle->clear();
    m_estimateScopeSummary->clear();
    rebuildScopeDefinitionEditor({});
    m_scopeQuantityList->clear();
    m_scopeMarkupList->clear();
    m_scopeMarkupData = QJsonArray();
    if (!m_session || m_openEstimateScopeId.isEmpty()) {
        showEstimateOverview();
        return;
    }

    const RedbeamQueryResult result = m_session->queries()->execute(
        {RedbeamQueryType::ScopeWorkspace,
         {{QStringLiteral("scopeId"), m_openEstimateScopeId}, {QStringLiteral("markupLimit"), 250}}});
    if (!result.ok) {
        m_estimateScopeTitle->setText(i18n("Scope"));
        m_estimateScopeSummary->setText(result.errorMessage);
        return;
    }

    const QJsonObject scope = result.data.value(QStringLiteral("scope")).toObject();
    const int markupCount = result.data.value(QStringLiteral("markupCount")).toInt();
    m_estimateScopeTitle->setText(scope.value(QStringLiteral("label")).toString());
    m_estimateScopeSummary->setText(i18n("%1 · %2",
                                         humanizedLabel(scope.value(QStringLiteral("scopeType")).toString()),
                                         i18np("%1 markup", "%1 markups", markupCount)));
    if (m_estimateBreadcrumb) {
        const QString fullBreadcrumb = i18n("Estimates  ›  %1  ›  %2",
                                             m_openEstimateName,
                                             scope.value(QStringLiteral("label")).toString());
        static_cast<MiddleElideLabel *>(m_estimateBreadcrumb)->setFullText(fullBreadcrumb);
    }
    const QColor scopeColor(scope.value(QStringLiteral("color")).toString());
    const QColor resolvedScopeColor = scopeColor.isValid() ? scopeColor : QColor(QStringLiteral("#ff4d3d"));
    const bool dark = redbeamDarkThemeActive(this);
    if (m_estimateScopeIdentity) {
        m_estimateScopeIdentity->setStyleSheet(QStringLiteral(
            "QFrame#redbeamEstimateScopeIdentity { background:%1; border:1px solid %2; border-radius:8px; }")
                                                   .arg(dark ? QStringLiteral("#1d2025") : QStringLiteral("#ffffff"),
                                                        dark ? QStringLiteral("#24272d") : QStringLiteral("#e4e6ea")));
    }
    if (m_estimateScopeColorStrip) {
        // The scope color reads from the 10px identity dot; a colored edge
        // strip would fight the card's rounded hairline border.
        m_estimateScopeColorStrip->setStyleSheet(QStringLiteral("background:transparent; border:0;"));
    }
    if (m_estimateScopeColorDot) {
        m_estimateScopeColorDot->setStyleSheet(QStringLiteral("background:%1; border-radius:5px;")
                                                   .arg(resolvedScopeColor.name(QColor::HexRgb)));
    }
    if (m_takeOffButton) {
        m_takeOffButton->setStyleSheet(QStringLiteral(
            "QToolButton { color:#ffffff; border:0; background:#F0464F; border-radius:7px; padding:0 12px; min-height:28px; max-height:28px; font-size:12px; font-weight:600; }"
            "QToolButton:hover { background:#FF5A63; color:#ffffff; }"));
        m_takeOffButton->setIcon(RedbeamIcons::icon(QStringLiteral("crosshair"), QColor(QStringLiteral("#FFFFFF"))));
    }

    rebuildScopeDefinitionEditor(scope);

    const QJsonArray calculations = result.data.value(QStringLiteral("calculations")).toArray();
    bool quantitiesAdded = false;
    if (!calculations.isEmpty()) {
        const QString calculationId = calculations.at(0).toObject().value(QStringLiteral("id")).toString();
        const RedbeamQueryResult calculation = m_session->queries()->execute(
            {RedbeamQueryType::CalculationResult, {{QStringLiteral("calculationId"), calculationId}}});
        if (calculation.ok) {
            const QJsonObject calculationData = calculation.data.value(QStringLiteral("calculation")).toObject();
            const QJsonArray quantities = calculationData.value(QStringLiteral("quantities")).toArray();
            for (const QJsonValue &value : quantities) {
                const QJsonObject quantity = value.toObject();
                addKeyValueListItem(m_scopeQuantityList,
                                    quantity.value(QStringLiteral("label")).toString(),
                                    i18n("%1 %2",
                                         quantityText(quantity.value(QStringLiteral("quantity")).toDouble()),
                                         quantity.value(QStringLiteral("unit")).toString()).trimmed());
                quantitiesAdded = true;
            }
            if (!quantitiesAdded) {
                const QJsonObject summary = calculationData.value(QStringLiteral("resultSummary")).toObject();
                for (auto it = summary.constBegin(); it != summary.constEnd(); ++it) {
                    addKeyValueListItem(m_scopeQuantityList, humanizedLabel(it.key()), compactJsonValue(it.value()));
                    quantitiesAdded = true;
                }
            }
        }
    }
    if (!quantitiesAdded) {
        // No persisted calculation record exists yet. Fall back to the live
        // calculation the viewer maintains so the estimator sees totals — or
        // the exact blocker preventing them — without an extra step.
        if (auto *viewer = m_part ? qobject_cast<RedbeamViewerInterface *>(m_part.data()) : nullptr) {
            const QJsonObject liveStatus = viewer->redbeamScopeCalculationStatus(m_openEstimateScopeId);
            if (liveStatus.value(QStringLiteral("complete")).toBool()) {
                const QJsonObject liveQuantities = liveStatus.value(QStringLiteral("quantities")).toObject();
                const QString productType = liveQuantities.value(QStringLiteral("productType")).toString();
                const double totalSquareFeet = liveQuantities.value(QStringLiteral("totalSquareFeet")).toDouble();
                if (totalSquareFeet > 0.0) {
                    addKeyValueListItem(m_scopeQuantityList, i18n("Total area"), i18n("%1 SF", quantityText(totalSquareFeet)));
                    quantitiesAdded = true;
                }
                const auto addCountRow = [this, &quantitiesAdded](const QString &label, double count) {
                    if (count <= 0.0) return;
                    addKeyValueListItem(m_scopeQuantityList, label, quantityText(count));
                    quantitiesAdded = true;
                };
                addCountRow(i18n("Panels"), liveQuantities.value(QStringLiteral("panelCount")).toDouble());
                addCountRow(i18n("Planks"), liveQuantities.value(QStringLiteral("plankCount")).toDouble());
                addCountRow(i18n("Baffles"), liveQuantities.value(QStringLiteral("baffleStockCount")).toDouble());
                addCountRow(i18n("Perimeter trim pieces"), liveQuantities.value(QStringLiteral("trimPieces")).toDouble());
                addCountRow(i18n("Connectors"), liveQuantities.value(QStringLiteral("connectors")).toDouble());
                addCountRow(i18n("End caps"), liveQuantities.value(QStringLiteral("endCaps")).toDouble());
                addCountRow(i18n("Joiners"), liveQuantities.value(QStringLiteral("joiners")).toDouble());
                Q_UNUSED(productType)
            } else if (liveStatus.value(QStringLiteral("available")).toBool()
                       && liveStatus.value(QStringLiteral("hasMarkedPages")).toBool()) {
                const QString blockerMessage = liveStatus.value(QStringLiteral("message")).toString();
                if (!blockerMessage.isEmpty()) {
                    auto *item = new QListWidgetItem(m_scopeQuantityList);
                    item->setFlags(Qt::ItemIsEnabled);
                    auto *row = new QWidget(m_scopeQuantityList);
                    row->setObjectName(QStringLiteral("redbeamQuantityBlocker"));
                    auto *blockerLayout = new QHBoxLayout(row);
                    blockerLayout->setContentsMargins(10, 8, 10, 8);
                    blockerLayout->setSpacing(8);
                    auto *icon = new QLabel(row);
                    icon->setPixmap(RedbeamIcons::icon(QStringLiteral("flag"), QColor(QStringLiteral("#F2B33D"))).pixmap(14, 14));
                    blockerLayout->addWidget(icon, 0, Qt::AlignTop);
                    auto *text = new QLabel(blockerMessage, row);
                    text->setWordWrap(true);
                    text->setObjectName(QStringLiteral("redbeamQuantityBlockerText"));
                    blockerLayout->addWidget(text, 1);
                    if (blockerMessage.contains(QLatin1String("scale"), Qt::CaseInsensitive)) {
                        auto *fix = new QToolButton(row);
                        fix->setObjectName(QStringLiteral("redbeamQuantityBlockerAction"));
                        fix->setText(i18n("Set scale"));
                        fix->setCursor(Qt::PointingHandCursor);
                        connect(fix, &QToolButton::clicked, this, [this] {
                            if (!m_part) return;
                            if (QAction *action = m_part->actionCollection()->action(QStringLiteral("redbeam_manual_calibration"))) action->trigger();
                        });
                        blockerLayout->addWidget(fix, 0, Qt::AlignTop);
                    }
                    item->setSizeHint(QSize(10, qMax(46, row->sizeHint().height())));
                    m_scopeQuantityList->setItemWidget(item, row);
                    quantitiesAdded = true;
                }
            }
        }
    }
    if (!quantitiesAdded) addInactiveListItem(m_scopeQuantityList, i18n("No quantities have been calculated"));
    fitDetailList(m_scopeQuantityList, 260);

    m_scopeMarkupData = result.data.value(QStringLiteral("markups")).toArray();
    rebuildScopeMarkupList();
    refreshArtifacts();
}

void RedbeamRightWorkspace::commitScopeDefinition(const QJsonObject &scope)
{
    if (!m_session || m_openEstimateScopeId.isEmpty() || scope.isEmpty()) return;

    QJsonObject nextScope = scope;
    const QString label = nextScope.value(QStringLiteral("label")).toString().trimmed();
    if (label.isEmpty()) {
        if (m_scopeDefinitionState) {
            m_scopeDefinitionState->setText(i18n("Name required"));
            m_scopeDefinitionState->setProperty("saveError", true);
            m_scopeDefinitionState->setToolTip(i18n("A scope name cannot be empty."));
            m_scopeDefinitionState->style()->unpolish(m_scopeDefinitionState);
            m_scopeDefinitionState->style()->polish(m_scopeDefinitionState);
        }
        return;
    }

    const QString scopeType = normalizedScopeType(nextScope.value(QStringLiteral("scopeType")).toString());
    QJsonObject specifications = nextScope.value(QStringLiteral("specifications")).toObject();
    QColor color(nextScope.value(QStringLiteral("color")).toString());
    if (!color.isValid()) color = QColor(QStringLiteral("#4C8DFF"));
    specifications.insert(QStringLiteral("scopeColor"), color.name(QColor::HexRgb));
    nextScope.insert(QStringLiteral("label"), label);
    nextScope.insert(QStringLiteral("scopeType"), scopeType);
    nextScope.insert(QStringLiteral("color"), color.name(QColor::HexRgb));
    nextScope.insert(QStringLiteral("specifications"), specifications);

    if (m_scopeDefinitionState) {
        m_scopeDefinitionState->setText(i18n("Saving"));
        m_scopeDefinitionState->setProperty("saveError", false);
        m_scopeDefinitionState->setToolTip(i18n("Saving scope definition"));
        m_scopeDefinitionState->style()->unpolish(m_scopeDefinitionState);
        m_scopeDefinitionState->style()->polish(m_scopeDefinitionState);
    }

    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::UpdateScopeSpecifications,
         {{QStringLiteral("scopeId"), m_openEstimateScopeId},
          {QStringLiteral("label"), label},
          {QStringLiteral("scopeType"), scopeType},
          {QStringLiteral("color"), color.name(QColor::HexRgb)},
          {QStringLiteral("specifications"), specifications}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("desktop-user"),
         {}});

    if (!result.ok) {
        if (m_scopeDefinitionState) {
            m_scopeDefinitionState->setText(i18n("Not saved"));
            m_scopeDefinitionState->setProperty("saveError", true);
            m_scopeDefinitionState->setToolTip(result.errorMessage);
            m_scopeDefinitionState->style()->unpolish(m_scopeDefinitionState);
            m_scopeDefinitionState->style()->polish(m_scopeDefinitionState);
        }
        return;
    }

    m_scopeDefinitionData = nextScope;
    if (m_scopeDefinitionState) {
        m_scopeDefinitionState->setText(i18n("Saved"));
        m_scopeDefinitionState->setProperty("saveError", false);
        m_scopeDefinitionState->setToolTip(i18n("Changes are saved to this project."));
        m_scopeDefinitionState->style()->unpolish(m_scopeDefinitionState);
        m_scopeDefinitionState->style()->polish(m_scopeDefinitionState);
    }
}

void RedbeamRightWorkspace::rebuildScopeDefinitionEditor(const QJsonObject &scope)
{
    if (!m_scopeDefinitionLayout || !m_scopeDefinitionEditor) return;
    while (QLayoutItem *item = m_scopeDefinitionLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_scopeDefinitionData = scope;
    if (m_scopeDefinitionState) {
        m_scopeDefinitionState->setText(i18n("Inline"));
        m_scopeDefinitionState->setProperty("saveError", false);
        m_scopeDefinitionState->setToolTip(i18n("Every field is directly editable and saved when changed."));
        m_scopeDefinitionState->style()->unpolish(m_scopeDefinitionState);
        m_scopeDefinitionState->style()->polish(m_scopeDefinitionState);
    }
    if (scope.isEmpty()) return;

    const QString scopeType = normalizedScopeType(scope.value(QStringLiteral("scopeType")).toString());
    const QColor requestedColor(scope.value(QStringLiteral("color")).toString());
    const QColor scopeColor = requestedColor.isValid() ? requestedColor : QColor(QStringLiteral("#4C8DFF"));
    const QJsonObject specifications = mergedScopeSpecifications(scopeType, scope.value(QStringLiteral("specifications")).toObject());
    m_scopeDefinitionData.insert(QStringLiteral("scopeType"), scopeType);
    m_scopeDefinitionData.insert(QStringLiteral("color"), scopeColor.name(QColor::HexRgb));
    m_scopeDefinitionData.insert(QStringLiteral("specifications"), specifications);

    auto addRow = [this](const QString &labelText, QWidget *control, const QString &objectName) {
        auto *row = new QFrame(m_scopeDefinitionEditor);
        row->setObjectName(objectName);
        row->setProperty("scopeDefinitionRow", true);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(8, 0, 8, 0);
        layout->setSpacing(10);
        auto *label = new QLabel(labelText, row);
        label->setProperty("scopeDefinitionLabel", true);
        layout->addWidget(label, 1);
        control->setParent(row);
        control->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        layout->addWidget(control, 0, Qt::AlignVCenter);
        m_scopeDefinitionLayout->addWidget(row);
    };

    auto *nameEdit = new QLineEdit(scope.value(QStringLiteral("label")).toString(), m_scopeDefinitionEditor);
    nameEdit->setObjectName(QStringLiteral("redbeamScopeNameInput"));
    nameEdit->setProperty("scopeDefinitionControl", true);
    nameEdit->setAccessibleName(i18n("Scope name"));
    nameEdit->setMinimumWidth(180);
    nameEdit->setMaximumWidth(220);
    connect(nameEdit, &QLineEdit::editingFinished, this, [this, nameEdit] {
        const QString label = nameEdit->text().trimmed();
        if (label.isEmpty()) {
            nameEdit->setText(m_scopeDefinitionData.value(QStringLiteral("label")).toString());
            return;
        }
        if (label == m_scopeDefinitionData.value(QStringLiteral("label")).toString()) return;
        QJsonObject next = m_scopeDefinitionData;
        next.insert(QStringLiteral("label"), label);
        commitScopeDefinition(next);
    });
    addRow(i18n("Scope name"), nameEdit, QStringLiteral("redbeamScopeNameRow"));

    auto *typeCombo = new QComboBox(m_scopeDefinitionEditor);
    typeCombo->setObjectName(QStringLiteral("redbeamScopeTypeDropdown"));
    typeCombo->setProperty("scopeDefinitionControl", true);
    typeCombo->setAccessibleName(i18n("Takeoff type"));
    typeCombo->setMinimumWidth(150);
    typeCombo->setMaximumWidth(220);
    typeCombo->addItem(i18n("Baffle"), QStringLiteral("baffle"));
    typeCombo->addItem(i18n("Baffle Cassette"), QStringLiteral("baffle_cassette"));
    typeCombo->addItem(i18n("Panels"), QStringLiteral("panels"));
    typeCombo->addItem(i18n("Planks"), QStringLiteral("planks"));
    typeCombo->addItem(i18n("Custom Assembly"), QStringLiteral("custom_assembly"));
    typeCombo->setCurrentIndex(qMax(0, typeCombo->findData(scopeType)));
    connect(typeCombo, &QComboBox::currentIndexChanged, this, [this, typeCombo](int) {
        const QString nextType = typeCombo->currentData().toString();
        if (nextType == m_scopeDefinitionData.value(QStringLiteral("scopeType")).toString()) return;
        QJsonObject next = m_scopeDefinitionData;
        next.insert(QStringLiteral("scopeType"), nextType);
        next.insert(QStringLiteral("specifications"), mergedScopeSpecifications(nextType, next.value(QStringLiteral("specifications")).toObject()));
        commitScopeDefinition(next);
    });
    addRow(i18n("Takeoff type"), typeCombo, QStringLiteral("redbeamScopeTypeRow"));

    auto *colorCombo = new QComboBox(m_scopeDefinitionEditor);
    colorCombo->setObjectName(QStringLiteral("redbeamScopeColorDropdown"));
    colorCombo->setProperty("scopeDefinitionControl", true);
    colorCombo->setAccessibleName(i18n("Scope color"));
    colorCombo->setMinimumWidth(150);
    colorCombo->setMaximumWidth(220);
    // Keep this palette identical to the inline-create palette so a scope's
    // named swatch survives the round trip into the definition editor.
    const QList<QPair<QString, QString>> colors = {
        {i18n("Amber"), QStringLiteral("#F4B740")},
        {i18n("Teal"), QStringLiteral("#48C7B7")},
        {i18n("Purple"), QStringLiteral("#C57AF3")},
        {i18n("Blue"), QStringLiteral("#69A7FF")},
        {i18n("Green"), QStringLiteral("#63C174")},
        {i18n("Coral"), QStringLiteral("#FF7A6B")},
        {i18n("Cyan"), QStringLiteral("#2D9CDB")},
        {i18n("Red"), QStringLiteral("#FF4D55")},
    };
    for (const auto &entry : colors) colorCombo->addItem(scopeColorIcon(entry.second), entry.first, entry.second.toLower());
    int colorIndex = colorCombo->findData(scopeColor.name(QColor::HexRgb).toLower());
    if (colorIndex < 0) {
        colorCombo->addItem(scopeColorIcon(scopeColor.name()), scopeColor.name(QColor::HexRgb).toUpper(), scopeColor.name(QColor::HexRgb).toLower());
        colorIndex = colorCombo->count() - 1;
    }
    colorCombo->setCurrentIndex(colorIndex);
    connect(colorCombo, &QComboBox::currentIndexChanged, this, [this, colorCombo](int) {
        const QString nextColor = colorCombo->currentData().toString();
        if (nextColor.compare(m_scopeDefinitionData.value(QStringLiteral("color")).toString(), Qt::CaseInsensitive) == 0) return;
        QJsonObject next = m_scopeDefinitionData;
        next.insert(QStringLiteral("color"), nextColor);
        QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
        nextSpecifications.insert(QStringLiteral("scopeColor"), nextColor);
        next.insert(QStringLiteral("specifications"), nextSpecifications);
        commitScopeDefinition(next);
    });
    addRow(i18n("Scope color"), colorCombo, QStringLiteral("redbeamScopeColorRow"));

    auto addMeasurement = [this, &addRow, &specifications](const QString &labelText,
                                                           const QString &valueKey,
                                                           const QString &unitKey,
                                                           bool allowZero = false) {
        auto *control = new QWidget(m_scopeDefinitionEditor);
        control->setObjectName(QStringLiteral("redbeamScope%1Control").arg(scopeControlSuffix(valueKey)));
        auto *layout = new QHBoxLayout(control);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        auto *valueInput = new CompactDoubleSpinBox(control);
        valueInput->setObjectName(QStringLiteral("redbeamScope%1Input").arg(scopeControlSuffix(valueKey)));
        valueInput->setProperty("scopeDefinitionControl", true);
        valueInput->setAccessibleName(labelText);
        valueInput->setButtonSymbols(QAbstractSpinBox::NoButtons);
        valueInput->setKeyboardTracking(false);
        valueInput->setDecimals(3);
        valueInput->setRange(0.0, 1000000.0);
        valueInput->setSingleStep(0.25);
        valueInput->setFixedWidth(68);
        bool hasValue = false;
        const double currentValue = specifications.value(valueKey).toVariant().toString().toDouble(&hasValue);
        if (!allowZero) valueInput->setSpecialValueText(QStringLiteral("—"));
        valueInput->setValue(hasValue ? currentValue : 0.0);
        layout->addWidget(valueInput);
        auto *unitCombo = new QComboBox(control);
        unitCombo->setObjectName(QStringLiteral("redbeamScope%1UnitDropdown").arg(scopeControlSuffix(valueKey)));
        unitCombo->setProperty("scopeDefinitionControl", true);
        unitCombo->setAccessibleName(i18n("%1 unit", labelText));
        unitCombo->setFixedWidth(56);
        const QStringList units = {QStringLiteral("in"), QStringLiteral("ft"), QStringLiteral("mm"), QStringLiteral("cm"), QStringLiteral("m")};
        for (const QString &unit : units) unitCombo->addItem(unit, unit);
        QString currentUnit = specifications.value(unitKey).toString();
        if (currentUnit.isEmpty()) currentUnit = QStringLiteral("in");
        int unitIndex = unitCombo->findData(currentUnit);
        if (unitIndex < 0) {
            unitCombo->addItem(currentUnit, currentUnit);
            unitIndex = unitCombo->count() - 1;
        }
        unitCombo->setCurrentIndex(unitIndex);
        layout->addWidget(unitCombo);
        const auto commitMeasurement = [this, valueInput, unitCombo, valueKey, unitKey, allowZero] {
            QJsonObject next = m_scopeDefinitionData;
            QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
            const double value = valueInput->value();
            nextSpecifications.insert(valueKey, (value > 0.0 || allowZero) ? QString::number(value, 'g', 12) : QString());
            nextSpecifications.insert(unitKey, unitCombo->currentData().toString());
            next.insert(QStringLiteral("specifications"), nextSpecifications);
            commitScopeDefinition(next);
        };
        connect(valueInput, &QDoubleSpinBox::editingFinished, this, commitMeasurement);
        connect(unitCombo, &QComboBox::currentIndexChanged, this, [commitMeasurement](int) { commitMeasurement(); });
        addRow(labelText, control, QStringLiteral("redbeamScope%1Row").arg(scopeControlSuffix(valueKey)));
    };

    auto addFixedInchMeasurement = [this, &addRow, &specifications](const QString &labelText, const QString &valueKey) {
        auto *control = new QWidget(m_scopeDefinitionEditor);
        auto *layout = new QHBoxLayout(control);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        auto *valueInput = new CompactDoubleSpinBox(control);
        valueInput->setObjectName(QStringLiteral("redbeamScope%1Input").arg(scopeControlSuffix(valueKey)));
        valueInput->setProperty("scopeDefinitionControl", true);
        valueInput->setAccessibleName(labelText);
        valueInput->setButtonSymbols(QAbstractSpinBox::NoButtons);
        valueInput->setKeyboardTracking(false);
        valueInput->setDecimals(3);
        valueInput->setRange(0.0, 1000000.0);
        valueInput->setSpecialValueText(QStringLiteral("—"));
        valueInput->setFixedWidth(68);
        bool hasValue = false;
        const double currentValue = specifications.value(valueKey).toVariant().toString().toDouble(&hasValue);
        valueInput->setValue(hasValue ? currentValue : 0.0);
        layout->addWidget(valueInput);
        auto *unit = new QLabel(i18n("in"), control);
        unit->setObjectName(QStringLiteral("redbeamScopeFixedUnit"));
        unit->setFixedWidth(56);
        unit->setAlignment(Qt::AlignCenter);
        unit->setToolTip(i18n("This existing field is stored in inches."));
        layout->addWidget(unit);
        connect(valueInput, &QDoubleSpinBox::editingFinished, this, [this, valueInput, valueKey] {
            QJsonObject next = m_scopeDefinitionData;
            QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
            nextSpecifications.insert(valueKey, valueInput->value() > 0.0 ? QString::number(valueInput->value(), 'g', 12) : QString());
            next.insert(QStringLiteral("specifications"), nextSpecifications);
            commitScopeDefinition(next);
        });
        addRow(labelText, control, QStringLiteral("redbeamScope%1Row").arg(scopeControlSuffix(valueKey)));
    };

    auto addSwitch = [this, &addRow, &specifications](const QString &labelText,
                                                      const QString &parameter,
                                                      bool defaultValue = false) {
        auto *control = new QWidget(m_scopeDefinitionEditor);
        auto *layout = new QHBoxLayout(control);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(7);
        auto *state = new QLabel(control);
        state->setObjectName(QStringLiteral("redbeamScope%1State").arg(scopeControlSuffix(parameter)));
        state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        state->setMinimumWidth(24);
        state->setProperty("secondary", true);
        QFont stateFont = state->font();
        stateFont.setPixelSize(10);
        state->setFont(stateFont);
        auto *toggle = new InlineScopeSwitch(control);
        toggle->setObjectName(QStringLiteral("redbeamScope%1Switch").arg(scopeControlSuffix(parameter)));
        toggle->setAccessibleName(labelText);
        toggle->setChecked(scopeBoolean(specifications, parameter, defaultValue));
        state->setText(toggle->isChecked() ? i18n("On") : i18n("Off"));
        layout->addWidget(state);
        layout->addWidget(toggle);
        connect(toggle, &QAbstractButton::toggled, this, [this, state, parameter](bool checked) {
            state->setText(checked ? i18n("On") : i18n("Off"));
            QJsonObject next = m_scopeDefinitionData;
            QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
            nextSpecifications.insert(parameter, checked ? QStringLiteral("true") : QStringLiteral("false"));
            next.insert(QStringLiteral("specifications"), nextSpecifications);
            commitScopeDefinition(next);
        });
        addRow(labelText, control, QStringLiteral("redbeamScope%1Row").arg(scopeControlSuffix(parameter)));
    };

    if (scopeType == QLatin1String("panels")) {
        addMeasurement(i18n("Panel width"), QStringLiteral("panelWidth"), QStringLiteral("panelWidthUnit"));
        addMeasurement(i18n("Panel length"), QStringLiteral("panelLength"), QStringLiteral("panelLengthUnit"));
        addMeasurement(i18n("Perimeter trim"), QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"));

        auto *control = new QWidget(m_scopeDefinitionEditor);
        auto *layout = new QHBoxLayout(control);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(7);
        auto *state = new QLabel(control);
        state->setMinimumWidth(24);
        state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        state->setProperty("secondary", true);
        QFont stateFont = state->font();
        stateFont.setPixelSize(10);
        state->setFont(stateFont);
        auto *toggle = new InlineScopeSwitch(control);
        toggle->setObjectName(QStringLiteral("redbeamScopeFullPanelsOnlySwitch"));
        toggle->setAccessibleName(i18n("Full panels only"));
        toggle->setChecked(specifications.value(QStringLiteral("panelGranularity")).toString().toLower() != QLatin1String("half"));
        state->setText(toggle->isChecked() ? i18n("On") : i18n("Off"));
        layout->addWidget(state);
        layout->addWidget(toggle);
        connect(toggle, &QAbstractButton::toggled, this, [this, state](bool checked) {
            state->setText(checked ? i18n("On") : i18n("Off"));
            QJsonObject next = m_scopeDefinitionData;
            QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
            nextSpecifications.insert(QStringLiteral("panelGranularity"), checked ? QStringLiteral("full") : QStringLiteral("half"));
            nextSpecifications.insert(QStringLiteral("yieldGranularity"), QStringLiteral("full"));
            next.insert(QStringLiteral("specifications"), nextSpecifications);
            commitScopeDefinition(next);
        });
        addRow(i18n("Full panels only"), control, QStringLiteral("redbeamScopeFullPanelsOnlyRow"));
    } else if (scopeType == QLatin1String("planks")) {
        addMeasurement(i18n("Plank width"), QStringLiteral("plankWidth"), QStringLiteral("plankWidthUnit"));
        addMeasurement(i18n("Reveal spacing"), QStringLiteral("revealSpacing"), QStringLiteral("revealSpacingUnit"), true);
        addMeasurement(i18n("Spacing on center"), QStringLiteral("spacing"), QStringLiteral("spacingUnit"));
        addMeasurement(i18n("Stock length"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
        addMeasurement(i18n("Rail stock"), QStringLiteral("railLength"), QStringLiteral("railLengthUnit"));
        addMeasurement(i18n("Minimum rail spacing"), QStringLiteral("minRailSpacing"), QStringLiteral("minRailSpacingUnit"));
        addMeasurement(i18n("Maximum rail spacing"), QStringLiteral("maxRailSpacing"), QStringLiteral("maxRailSpacingUnit"));
        addMeasurement(i18n("Perimeter trim"), QStringLiteral("perimeterTrimLength"), QStringLiteral("perimeterTrimLengthUnit"));
    } else {
        addFixedInchMeasurement(i18n("Profile width"), QStringLiteral("profileWidthInches"));
        addFixedInchMeasurement(i18n("Profile height"), QStringLiteral("profileHeightInches"));
        addMeasurement(i18n("Spacing on center"), QStringLiteral("spacing"), QStringLiteral("spacingUnit"));
        addMeasurement(i18n("Stock length"), QStringLiteral("stockLength"), QStringLiteral("stockLengthUnit"));
        addMeasurement(scopeType == QLatin1String("baffle_cassette") ? i18n("Backing maximum spacing") : i18n("Connector maximum spacing"),
                       QStringLiteral("maxConnectorSpacing"),
                       QStringLiteral("maxConnectorSpacingUnit"));
        if (scopeType == QLatin1String("baffle_cassette")) {
            addMeasurement(i18n("Cassette width"), QStringLiteral("cassetteWidth"), QStringLiteral("cassetteWidthUnit"));
        }
    }

    if (scopeType != QLatin1String("panels")) {
        auto *yieldCombo = new QComboBox(m_scopeDefinitionEditor);
        yieldCombo->setObjectName(QStringLiteral("redbeamScopeYieldGranularityDropdown"));
        yieldCombo->setProperty("scopeDefinitionControl", true);
        yieldCombo->setMinimumWidth(150);
        yieldCombo->setMaximumWidth(220);
        yieldCombo->addItem(i18n("Full stock"), QStringLiteral("full"));
        yieldCombo->addItem(i18n("Allow halves"), QStringLiteral("half"));
        yieldCombo->addItem(i18n("Allow thirds"), QStringLiteral("third"));
        yieldCombo->addItem(i18n("Allow quarters"), QStringLiteral("quarter"));
        yieldCombo->setCurrentIndex(qMax(0, yieldCombo->findData(specifications.value(QStringLiteral("yieldGranularity")).toString(QStringLiteral("full")))));
        connect(yieldCombo, &QComboBox::currentIndexChanged, this, [this, yieldCombo](int) {
            QJsonObject next = m_scopeDefinitionData;
            QJsonObject nextSpecifications = next.value(QStringLiteral("specifications")).toObject();
            nextSpecifications.insert(QStringLiteral("yieldGranularity"), yieldCombo->currentData().toString());
            next.insert(QStringLiteral("specifications"), nextSpecifications);
            commitScopeDefinition(next);
        });
        addRow(i18n("Stock yield"), yieldCombo, QStringLiteral("redbeamScopeYieldGranularityRow"));
        addSwitch(i18n("Align seams"), QStringLiteral("alignSeams"));
    }

    addSwitch(i18n("Show overflow preview"), QStringLiteral("showOverflowPreview"), true);
    // Marker toggles apply to every product type; only their defaults differ.
    addSwitch(i18n("Show joiners"), QStringLiteral("showJoiners"), scopeType == QLatin1String("baffle") || scopeType == QLatin1String("baffle_cassette") || scopeType == QLatin1String("custom_assembly"));
    addSwitch(i18n("Show end caps"), QStringLiteral("showEndCaps"), scopeType == QLatin1String("baffle") || scopeType == QLatin1String("custom_assembly"));
    addSwitch(scopeType == QLatin1String("baffle_cassette") ? i18n("Show backing rails") : i18n("Show connectors"),
              QStringLiteral("showConnectors"),
              scopeType == QLatin1String("baffle") || scopeType == QLatin1String("baffle_cassette") || scopeType == QLatin1String("custom_assembly"));
}

void RedbeamRightWorkspace::rebuildScopeMarkupList()
{
    if (!m_scopeMarkupList) return;
    m_scopeMarkupList->clear();
    if (m_scopeMarkupData.isEmpty()) {
        addInactiveListItem(m_scopeMarkupList, i18n("No markups assigned to this scope"));
        fitDetailList(m_scopeMarkupList, 320);
        return;
    }

    const QString grouping = m_scopeMarkupGrouping
        ? m_scopeMarkupGrouping->currentData().toString()
        : QStringLiteral("page");
    QMap<QString, QList<QJsonObject>> groups;
    for (const QJsonValue &value : m_scopeMarkupData) {
        const QJsonObject markup = value.toObject();
        const QString relativePath = markup.value(QStringLiteral("relativePath")).toString();
        const QString type = humanizedLabel(markup.value(QStringLiteral("kind")).toString());
        const int pageNumber = markup.value(QStringLiteral("pageNumber")).toInt() + 1;
        const QString key = grouping == QLatin1String("type")
            ? type
            : i18n("Page %1 · %2", pageNumber, QFileInfo(relativePath).completeBaseName().toUpper());
        groups[key].append(markup);
    }

    const bool darkMarkups = redbeamDarkThemeActive(this);
    const QColor secondaryColor(darkMarkups ? QStringLiteral("#9BA1AA") : QStringLiteral("#5A6069"));
    const QColor mutedColor(darkMarkups ? QStringLiteral("#7E848E") : QStringLiteral("#7B818B"));
    const QColor primaryColor(darkMarkups ? QStringLiteral("#E8EAED") : QStringLiteral("#1B1D22"));
    for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
        // Group heading: 11 px DemiBold secondary label plus a small mono count.
        auto *headingItem = new QListWidgetItem(m_scopeMarkupList);
        headingItem->setFlags(Qt::NoItemFlags);
        headingItem->setSizeHint(QSize(10, 26));
        auto *heading = new QWidget(m_scopeMarkupList);
        auto *headingLayout = new QHBoxLayout(heading);
        headingLayout->setContentsMargins(6, 6, 8, 2);
        headingLayout->setSpacing(6);
        auto *headingLabel = new MiddleElideLabel(it.key(), heading);
        QFont headingFont = headingLabel->font();
        headingFont.setPixelSize(11);
        headingFont.setWeight(QFont::DemiBold);
        headingLabel->setFont(headingFont);
        headingLabel->setStyleSheet(QStringLiteral("color:%1; background:transparent; border:0;").arg(secondaryColor.name(QColor::HexRgb)));
        headingLayout->addWidget(headingLabel, 1);
        auto *headingCount = new QLabel(QString::number(it.value().size()), heading);
        QFont headingCountFont = redbeamMonoFont();
        headingCountFont.setPixelSize(10);
        headingCount->setFont(headingCountFont);
        headingCount->setStyleSheet(QStringLiteral("color:%1; background:transparent; border:0;").arg(mutedColor.name(QColor::HexRgb)));
        headingLayout->addWidget(headingCount);
        m_scopeMarkupList->setItemWidget(headingItem, heading);

        for (const QJsonObject &markup : it.value()) {
            const QString relativePath = markup.value(QStringLiteral("relativePath")).toString();
            const QString kind = markup.value(QStringLiteral("kind")).toString();
            const QString type = humanizedLabel(kind);
            const int pageNumber = markup.value(QStringLiteral("pageNumber")).toInt() + 1;
            QString iconName = QStringLiteral("polygon");
            if (kind.contains(QLatin1String("linear"), Qt::CaseInsensitive)) iconName = QStringLiteral("direction");
            else if (kind.contains(QLatin1String("count"), Qt::CaseInsensitive)) iconName = QStringLiteral("crosshair");
            else if (kind.contains(QLatin1String("cutout"), Qt::CaseInsensitive)) iconName = QStringLiteral("rectangle-selection");
            else if (kind.contains(QLatin1String("highlight"), Qt::CaseInsensitive)) iconName = QStringLiteral("draw-highlight");
            else if (kind.contains(QLatin1String("callout"), Qt::CaseInsensitive)) iconName = QStringLiteral("comment");
            const QString label = grouping == QLatin1String("type")
                ? i18n("Page %1 · %2", pageNumber, QFileInfo(relativePath).fileName())
                : type;
            const QJsonObject content = markup.value(QStringLiteral("content")).toObject();
            QString measurement = content.value(QStringLiteral("measurement")).toString();
            if (measurement.isEmpty()) {
                static const QRegularExpression measurePattern(QStringLiteral(":\\s*([0-9][0-9,.]*\\s*(?:SF|LF|EA|FT|IN)\\b)"), QRegularExpression::CaseInsensitiveOption);
                const QStringList contentKeys{QStringLiteral("text"), QStringLiteral("contents"), QStringLiteral("label")};
                for (const QString &key : contentKeys) {
                    const auto match = measurePattern.match(content.value(key).toString());
                    if (match.hasMatch()) {
                        measurement = match.captured(1).toUpper();
                        break;
                    }
                }
            }
            const QString rawContents = content.value(QStringLiteral("contents")).toString();
            const bool needsDirection = rawContents.contains(QStringLiteral("\u26a0"));

            auto *item = new QListWidgetItem(m_scopeMarkupList);
            item->setData(Qt::UserRole, markup.value(QStringLiteral("id")).toString());
            item->setData(Qt::UserRole + 1, relativePath);
            item->setData(Qt::UserRole + 2, pageNumber - 1);
            const QJsonObject bounds = markup.value(QStringLiteral("geometry")).toObject().value(QStringLiteral("bounds")).toObject();
            item->setData(Qt::UserRole + 3,
                          QRectF(QPointF(bounds.value(QStringLiteral("left")).toDouble(), bounds.value(QStringLiteral("top")).toDouble()),
                                 QPointF(bounds.value(QStringLiteral("right")).toDouble(), bounds.value(QStringLiteral("bottom")).toDouble())));
            item->setToolTip(i18n("%1\nClick to show this markup on the canvas", QDir::toNativeSeparators(relativePath)));
            item->setSizeHint(QSize(10, 27));

            auto *row = new QWidget(m_scopeMarkupList);
            row->setCursor(Qt::PointingHandCursor);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(8, 0, 8, 0);
            rowLayout->setSpacing(8);
            auto *icon = new QLabel(row);
            icon->setPixmap(RedbeamIcons::icon(iconName, RedbeamIcons::Role::Muted).pixmap(13, 13));
            rowLayout->addWidget(icon);
            auto *nameLabel = new MiddleElideLabel(label, row);
            QFont nameFont = nameLabel->font();
            nameFont.setPixelSize(12);
            nameLabel->setFont(nameFont);
            nameLabel->setStyleSheet(QStringLiteral("color:%1; background:transparent; border:0;").arg(primaryColor.name(QColor::HexRgb)));
            rowLayout->addWidget(nameLabel, 1);
            if (needsDirection) {
                auto *warn = new QLabel(QStringLiteral("!"), row);
                warn->setObjectName(QStringLiteral("redbeamMarkupDirectionWarning"));
                warn->setAlignment(Qt::AlignCenter);
                warn->setFixedSize(13, 13);
                QFont warnFont = warn->font();
                warnFont.setPixelSize(10);
                warnFont.setBold(true);
                warn->setFont(warnFont);
                warn->setStyleSheet(QStringLiteral("color:#3A2A00; background:#F2B33D; border-radius:6px;"));
                warn->setToolTip(i18n("This area needs a pattern direction before panels or planks can be laid out."));
                rowLayout->addWidget(warn);
            }
            if (!measurement.isEmpty()) {
                auto *meta = new QLabel(measurement, row);
                QFont metaFont = redbeamMonoFont();
                metaFont.setPixelSize(10);
                meta->setFont(metaFont);
                meta->setStyleSheet(QStringLiteral("color:%1; background:transparent; border:0;").arg(mutedColor.name(QColor::HexRgb)));
                meta->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                rowLayout->addWidget(meta);
            }
            m_scopeMarkupList->setItemWidget(item, row);
        }
    }
    fitDetailList(m_scopeMarkupList, 320);
}

void RedbeamRightWorkspace::showEstimateList()
{
    if (!m_estimateStack || !m_estimateListPage) return;
    cancelEstimateScopeCreation();
    m_openEstimateScopeId.clear();
    m_estimateStack->setCurrentWidget(m_estimateListPage);
}

void RedbeamRightWorkspace::openEstimate(const QString &estimateId)
{
    if (!m_session || estimateId.isEmpty()) return;
    cancelEstimateCreation();
    QString error;
    if (!m_session->setActiveEstimateId(estimateId, &error)) {
        QMessageBox::warning(this, i18n("Estimate could not be opened"), error);
        return;
    }
    m_openEstimateId = estimateId;
    m_openEstimateScopeId.clear();
    refreshEstimate();
    if (m_estimateStack && m_estimateOverviewPage) m_estimateStack->setCurrentWidget(m_estimateOverviewPage);
}

void RedbeamRightWorkspace::openEstimateScope(const QString &scopeId)
{
    if (!m_session || scopeId.isEmpty()) return;
    cancelEstimateScopeCreation();
    m_openEstimateScopeId = scopeId;
    if (auto *viewer = m_part ? qobject_cast<RedbeamViewerInterface *>(m_part.data()) : nullptr) {
        viewer->setRedbeamActiveScope(scopeId);
    }
    refreshEstimateScope();
    if (m_estimateStack && m_estimateScopePage) m_estimateStack->setCurrentWidget(m_estimateScopePage);
}

void RedbeamRightWorkspace::showEstimateOverview()
{
    if (m_openEstimateId.isEmpty()) {
        showEstimateList();
        return;
    }
    m_openEstimateScopeId.clear();
    refreshEstimate();
    if (m_estimateStack && m_estimateOverviewPage) m_estimateStack->setCurrentWidget(m_estimateOverviewPage);
}

void RedbeamRightWorkspace::createEstimate()
{
    if (!m_session || !m_estimateCreateEditor || !m_estimateCreateName) return;
    const QString suggested = i18n("Estimate %1", m_estimateList ? m_estimateList->count() + 1 : 1);
    m_estimateCreateName->setText(suggested);
    m_estimateCreateAccept->setEnabled(true);
    m_estimateCreateEditor->show();
    m_estimateCreateEditor->raise();
    m_estimateCreateName->setFocus(Qt::ShortcutFocusReason);
    m_estimateCreateName->selectAll();
}

void RedbeamRightWorkspace::cancelEstimateCreation()
{
    if (!m_estimateCreateEditor) return;
    m_estimateCreateEditor->hide();
    if (m_estimateCreateName) m_estimateCreateName->clear();
}

void RedbeamRightWorkspace::commitEstimateCreation()
{
    if (!m_session || !m_estimateCreateName) return;
    const QString name = m_estimateCreateName->text().trimmed();
    if (name.isEmpty()) {
        m_estimateCreateName->setFocus(Qt::OtherFocusReason);
        return;
    }
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::CreateEstimate,
         {{QStringLiteral("name"), name}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("desktop-user"),
         {}});
    if (!result.ok) {
        QMessageBox::warning(this, i18n("Estimate could not be created"), result.errorMessage);
        return;
    }
    const QString estimateId = result.data.value(QStringLiteral("entityId")).toString();
    cancelEstimateCreation();
    m_session->setActiveEstimateId(estimateId);
    refreshEstimates();
    openEstimate(estimateId);
}

void RedbeamRightWorkspace::copyEstimate()
{
    if (!m_session || m_session->activeEstimateId().isEmpty()) return;
    bool accepted = false;
    const QString currentName = m_openEstimateName.isEmpty() ? i18n("Estimate") : m_openEstimateName;
    const QString name = namedTextPrompt(this,
                                         QStringLiteral("redbeamCopyEstimateDialog"),
                                         i18n("Copy estimate"),
                                         i18n("New estimate name"),
                                         i18n("Copy of %1", currentName),
                                         &accepted);
    if (!accepted || name.isEmpty()) return;
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::CopyEstimate,
         {{QStringLiteral("sourceEstimateId"), m_session->activeEstimateId()}, {QStringLiteral("name"), name}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("desktop-user"),
         {}});
    if (!result.ok) {
        QMessageBox::warning(this, i18n("Estimate could not be copied"), result.errorMessage);
        return;
    }
    const QString estimateId = result.data.value(QStringLiteral("entityId")).toString();
    m_session->setActiveEstimateId(estimateId);
    refreshEstimates();
    openEstimate(estimateId);
}

void RedbeamRightWorkspace::beginScopeCreation()
{
    if (!m_session) return;
    // Land on the active estimate's overview (creating one is a prerequisite
    // the estimates panel itself communicates), then open the inline editor.
    if (m_openEstimateId.isEmpty()) {
        const QString activeEstimateId = m_session->activeEstimateId();
        if (activeEstimateId.isEmpty()) {
            showEstimateList();
            createEstimate();
            return;
        }
        openEstimate(activeEstimateId);
    } else if (m_estimateStack && m_estimateOverviewPage && m_estimateStack->currentWidget() != m_estimateOverviewPage) {
        showEstimateOverview();
    }
    createEstimateScope();
}

void RedbeamRightWorkspace::createEstimateScope()
{
    if (!m_session || m_openEstimateId.isEmpty() || !m_scopeCreateEditor || !m_scopeCreateName) return;
    m_scopeCreateName->clear();
    if (m_scopeCreateType) m_scopeCreateType->setCurrentIndex(qMax(0, m_scopeCreateType->findData(QStringLiteral("panels"))));
    if (m_scopeCreateColor) m_scopeCreateColor->setCurrentIndex(0);
    m_scopeCreateAccept->setEnabled(false);
    m_scopeCreateEditor->show();
    m_scopeCreateEditor->raise();
    m_scopeCreateName->setFocus(Qt::ShortcutFocusReason);
}

void RedbeamRightWorkspace::cancelEstimateScopeCreation()
{
    if (!m_scopeCreateEditor) return;
    m_scopeCreateEditor->hide();
    if (m_scopeCreateName) m_scopeCreateName->clear();
}

void RedbeamRightWorkspace::commitEstimateScopeCreation()
{
    if (!m_session || m_openEstimateId.isEmpty() || !m_scopeCreateName || !m_scopeCreateType || !m_scopeCreateColor) return;
    const QString label = m_scopeCreateName->text().trimmed();
    if (label.isEmpty()) {
        m_scopeCreateName->setFocus(Qt::OtherFocusReason);
        return;
    }
    const QString typeId = m_scopeCreateType->currentData().toString();
    const QString color = m_scopeCreateColor->currentData().toString();
    const QJsonObject specifications{{QStringLiteral("scopeColor"), color}};

    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::CreateScope,
          {{QStringLiteral("label"), label},
           {QStringLiteral("estimateId"), m_openEstimateId},
           {QStringLiteral("scopeType"), typeId},
           {QStringLiteral("color"), color},
           {QStringLiteral("specifications"), specifications}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("desktop-user"),
         {}});
    if (!result.ok) {
        QMessageBox::warning(this, i18n("Scope could not be created"), result.errorMessage);
        return;
    }
    cancelEstimateScopeCreation();
    refreshEstimate();
    openEstimateScope(result.data.value(QStringLiteral("entityId")).toString());
}

void RedbeamRightWorkspace::refreshArtifacts()
{
    if (!m_artifactList) return;
    m_artifactList->clear();
    if (!m_session) return;
    const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Artifacts, {}});
    int visibleCount = 0;
    for (const QJsonValue &value : result.data.value(QStringLiteral("artifacts")).toArray()) {
        const QJsonObject artifact = value.toObject();
        const QJsonObject metadata = artifact.value(QStringLiteral("metadata")).toObject();
        const QString artifactScopeId = metadata.value(QStringLiteral("scopeId")).toString();
        if (!m_openEstimateScopeId.isEmpty() && !artifactScopeId.isEmpty() && artifactScopeId != m_openEstimateScopeId) continue;
        auto *item = new QListWidgetItem(QStringLiteral("%1\n%2 · %3")
                                             .arg(artifact.value(QStringLiteral("title")).toString(),
                                                  artifact.value(QStringLiteral("artifactType")).toString(),
                                                  artifact.value(QStringLiteral("state")).toString()),
                                         m_artifactList);
        item->setData(Qt::UserRole, artifact.value(QStringLiteral("id")).toString());
        item->setIcon(RedbeamIcons::icon(QStringLiteral("export"), RedbeamIcons::Role::Default));
        item->setSizeHint(QSize(item->sizeHint().width(), 42));
        ++visibleCount;
    }
    if (visibleCount == 0) addInactiveListItem(m_artifactList, i18n("No outputs created for this scope"));
    fitDetailList(m_artifactList, 200);
}

void RedbeamRightWorkspace::refreshReviews()
{
    if (!m_reviewList) return;
    m_reviewList->clear();
    if (!m_session) return;
    const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Reviews, {}});
    for (const QJsonValue &value : result.data.value(QStringLiteral("reviews")).toArray()) {
        const QJsonObject review = value.toObject();
        QString label = QStringLiteral("%1\n%2 · %3 item(s)")
                            .arg(review.value(QStringLiteral("title")).toString(),
                                 review.value(QStringLiteral("state")).toString())
                            .arg(review.value(QStringLiteral("items")).toArray().size());
        const QJsonObject lastError = review.value(QStringLiteral("lastError")).toObject();
        if (!lastError.isEmpty() && review.value(QStringLiteral("state")).toString() == QLatin1String("proposed")) {
            label += QStringLiteral("\n") + i18n("Could not apply: %1", lastError.value(QStringLiteral("message")).toString(lastError.value(QStringLiteral("code")).toString()));
        }
        auto *item = new QListWidgetItem(label, m_reviewList);
        item->setData(Qt::UserRole, review.value(QStringLiteral("id")).toString());
        item->setData(Qt::UserRole + 1, review.value(QStringLiteral("state")).toString());
        item->setData(Qt::UserRole + 2, review.value(QStringLiteral("taskId")).toString());
        item->setData(Qt::UserRole + 3, review.value(QStringLiteral("title")).toString());
        item->setData(Qt::UserRole + 4, QStringLiteral("change_set"));
        // Per-item command detail for the selected card (WS6.4). One line per
        // proposed command with the payload facts a reviewer needs.
        QStringList detailLines;
        int ordinal = 1;
        for (const QJsonValue &itemValue : review.value(QStringLiteral("items")).toArray()) {
            const QJsonObject reviewItem = itemValue.toObject();
            const QJsonObject payload = reviewItem.value(QStringLiteral("payload")).toObject();
            QStringList facts;
            for (const QString &key : {QStringLiteral("name"), QStringLiteral("label"), QStringLiteral("title"), QStringLiteral("kind"), QStringLiteral("scopeType"), QStringLiteral("markupId"), QStringLiteral("scopeId"), QStringLiteral("feetPerPdfPoint")}) {
                const QJsonValue fact = payload.value(key);
                if (!fact.isUndefined() && !fact.toString().isEmpty()) {
                    facts.append(QStringLiteral("%1: %2").arg(key, fact.isDouble() ? QString::number(fact.toDouble()) : fact.toString()));
                } else if (fact.isDouble()) {
                    facts.append(QStringLiteral("%1: %2").arg(key, QString::number(fact.toDouble())));
                }
            }
            detailLines.append(QStringLiteral("%1. %2%3").arg(ordinal++).arg(reviewItem.value(QStringLiteral("commandType")).toString(), facts.isEmpty() ? QString() : QStringLiteral(" — ") + facts.join(QStringLiteral(", "))));
        }
        if (!lastError.isEmpty()) {
            detailLines.append(i18n("Last error: %1", lastError.value(QStringLiteral("message")).toString(lastError.value(QStringLiteral("code")).toString())));
        }
        item->setData(Qt::UserRole + 6, detailLines.join(QLatin1Char('\n')));
    }
    const RedbeamQueryResult legacy = m_session->queries()->execute(
        {RedbeamQueryType::LegacyImports, {{QStringLiteral("unresolvedOnly"), true}}});
    for (const QJsonValue &value : legacy.data.value(QStringLiteral("legacyImports")).toArray()) {
        const QJsonObject report = value.toObject();
        const QJsonObject details = report.value(QStringLiteral("details")).toObject();
        auto *item = new QListWidgetItem(
            QStringLiteral("%1\n%2")
                .arg(i18n("Legacy data conflict"),
                     details.value(QStringLiteral("summary")).toString(i18n("Project data was kept; the legacy source was not merged."))),
            m_reviewList);
        item->setData(Qt::UserRole, report.value(QStringLiteral("id")).toString());
        item->setData(Qt::UserRole + 1, report.value(QStringLiteral("state")).toString());
        item->setData(Qt::UserRole + 4, QStringLiteral("legacy_import"));
        item->setData(Qt::UserRole + 5, QString::fromUtf8(QJsonDocument(details).toJson(QJsonDocument::Indented)));
    }
    fitDetailList(m_reviewList, 190);
    if (QWidget *section = m_reviewList->parentWidget()) {
        section->setVisible(m_reviewList->count() > 0);
    }
}

void RedbeamRightWorkspace::refreshActivity()
{
    if (!m_activityList) return;
    m_activityList->clear();
    if (!m_session) return;
    const RedbeamQueryResult result = m_session->queries()->execute({RedbeamQueryType::Activity, {{QStringLiteral("limit"), 100}}});
    for (const QJsonValue &value : result.data.value(QStringLiteral("activity")).toArray()) new QListWidgetItem(activityLabel(value.toObject()), m_activityList);
}

void RedbeamRightWorkspace::createTask()
{
    if (!m_session) return;
    bool accepted = false;
    const QString title = QInputDialog::getText(this,
                                                i18n("New chat"),
                                                i18n("Chat title"),
                                                QLineEdit::Normal,
                                                {},
                                                &accepted)
                              .trimmed();
    if (!accepted || title.isEmpty()) return;
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::CreateTask,
         {{QStringLiteral("title"), title}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("viewer"),
         {}});
    if (result.ok) {
        refreshTasks();
        const int index = m_taskSelector->findData(result.data.value(QStringLiteral("entityId")).toString());
        if (index >= 0) m_taskSelector->setCurrentIndex(index);
        m_tabs->setCurrentIndex(0);
        refreshCurrentConversation();
        m_messageInput->setFocus(Qt::ShortcutFocusReason);
    }
}

void RedbeamRightWorkspace::sendMessage()
{
    if (!m_session || m_messageInput->toPlainText().trimmed().isEmpty()) return;
    if (m_taskSelector->currentData().toString().isEmpty()) {
        const RedbeamCommandResult created = m_session->commands()->execute(
            {RedbeamCommandType::CreateTask,
             {{QStringLiteral("title"), m_messageInput->toPlainText().trimmed().left(72)}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("viewer"),
             {}});
        if (!created.ok) return;
        refreshTasks();
        const int createdIndex = m_taskSelector->findData(created.data.value(QStringLiteral("entityId")).toString());
        if (createdIndex >= 0) m_taskSelector->setCurrentIndex(createdIndex);
    }
    const QString taskId = m_taskSelector->currentData().toString();
    if (taskId.isEmpty()) return;
    const QString prompt = m_messageInput->toPlainText().trimmed();
    QJsonArray messageContext = m_pendingContext;
    const auto appendDocument = [&messageContext](const QJsonObject &document, const QString &source) {
        const QString documentId = document.value(QStringLiteral("documentId")).toString();
        if (documentId.isEmpty()) return;
        for (const QJsonValue &existing : std::as_const(messageContext)) {
            const QJsonObject reference = existing.toObject();
            if (reference.value(QStringLiteral("documentId")).toString() == documentId && !reference.contains(QStringLiteral("pageId"))) return;
        }
        QJsonObject reference = document;
        reference.insert(QStringLiteral("source"), source);
        messageContext.append(reference);
    };
    const QString contextMode = m_contextMode ? m_contextMode->currentData().toString() : QStringLiteral("currentDocument");
    if (contextMode == QLatin1String("allOpenDocuments")) {
        for (const QJsonValue &document : std::as_const(m_openDocuments)) appendDocument(document.toObject(), QStringLiteral("allOpenDocuments"));
    } else {
        for (const QJsonValue &document : std::as_const(m_openDocuments)) {
            const QJsonObject object = document.toObject();
            if (object.value(QStringLiteral("current")).toBool()) {
                appendDocument(object, QStringLiteral("currentDocument"));
                break;
            }
        }
    }
    // Explicit @file mentions supplement the selected default for this one
    // message without changing the application preference.
    for (const QJsonValue &document : std::as_const(m_openDocuments)) {
        const QJsonObject object = document.toObject();
        const QString label = object.value(QStringLiteral("label")).toString();
        const QString path = object.value(QStringLiteral("path")).toString();
        const QString fileName = QFileInfo(path).fileName();
        if ((!label.isEmpty() && prompt.contains(QStringLiteral("@file:%1").arg(label), Qt::CaseInsensitive))
            || (!fileName.isEmpty() && prompt.contains(QStringLiteral("@file:%1").arg(fileName), Qt::CaseInsensitive))) {
            appendDocument(object, QStringLiteral("fileMention"));
        }
    }
    const RedbeamQueryResult projectDocuments = m_session->queries()->execute({RedbeamQueryType::Documents, {}});
    for (const QJsonValue &value : projectDocuments.data.value(QStringLiteral("documents")).toArray()) {
        const QJsonObject projectDocument = value.toObject();
        const QString relativePath = projectDocument.value(QStringLiteral("relativePath")).toString();
        const QString label = projectDocument.value(QStringLiteral("displayName")).toString(QFileInfo(relativePath).fileName());
        if ((!label.isEmpty() && prompt.contains(QStringLiteral("@file:%1").arg(label), Qt::CaseInsensitive))
            || (!relativePath.isEmpty() && prompt.contains(QStringLiteral("@file:%1").arg(relativePath), Qt::CaseInsensitive))) {
            appendDocument(QJsonObject{{QStringLiteral("documentId"), projectDocument.value(QStringLiteral("id"))},
                                       {QStringLiteral("label"), label},
                                       {QStringLiteral("path"), QDir(m_session->rootPath()).filePath(relativePath)}},
                           QStringLiteral("fileMention"));
        }
    }
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::SubmitTaskMessage,
         {{QStringLiteral("taskId"), taskId},
          {QStringLiteral("role"), QStringLiteral("user")},
          {QStringLiteral("content"), QJsonObject{{QStringLiteral("text"), prompt}}},
          {QStringLiteral("contextReferences"), messageContext}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("viewer"),
         {}});
    if (result.ok) {
        m_messageInput->clear();
        refresh();
        auto *providers = RedbeamProviderManager::instance();
        const QString providerId = providers->activeProviderId();
        const QString model = RedbeamSettingsService::instance()->value(QStringLiteral("agent.model")).toString();
        const QJsonObject agentContext{{QStringLiteral("references"), messageContext}, {QStringLiteral("mode"), contextMode}};
        const QString turnId = providers->startTurn(m_session, taskId, prompt, model, agentContext);
        if (turnId.isEmpty()) {
            QMessageBox::warning(this, i18n("Agent could not start"), i18n("The provider turn could not be recorded or started. Check Agent provider settings."));
            return;
        }
        m_activeTurnId = turnId;
        m_taskByTurn.insert(turnId, taskId);
        m_providerByTurn.insert(turnId, providerId);
        m_streamedTextByTurn.insert(turnId, {});
        if (!m_pendingRevisionId.isEmpty()) {
            m_revisionOfByTurn.insert(turnId, m_pendingRevisionId);
            m_pendingRevisionId.clear();
        }
        m_pendingContext = {};
        updatePendingContextState();
        updateComposerState();
        refreshCurrentConversation();
    }
}

void RedbeamRightWorkspace::pinCurrentPage()
{
    if (!m_session || !m_part) return;
    auto *viewer = qobject_cast<RedbeamViewerInterface *>(m_part.data());
    if (!viewer || viewer->redbeamDocumentId().isEmpty()) return;
    uint currentPage = 0;
    QString documentPath;
    QMetaObject::invokeMethod(m_part, "currentPage", Q_RETURN_ARG(uint, currentPage));
    QMetaObject::invokeMethod(m_part, "currentDocument", Q_RETURN_ARG(QString, documentPath));
    const RedbeamQueryResult navigation = m_session->queries()->execute(
        {RedbeamQueryType::DocumentNavigation, {{QStringLiteral("documentId"), viewer->redbeamDocumentId()}}});
    QString pageId;
    for (const QJsonValue &value : navigation.data.value(QStringLiteral("pages")).toArray()) {
        const QJsonObject page = value.toObject();
        if (page.value(QStringLiteral("pageNumber")).toInt() == qMax(0, static_cast<int>(currentPage) - 1)) {
            pageId = page.value(QStringLiteral("id")).toString();
            break;
        }
    }
    if (pageId.isEmpty()) return;
    for (const QJsonValue &value : std::as_const(m_pendingContext)) {
        const QJsonObject existing = value.toObject();
        if (existing.value(QStringLiteral("documentId")).toString() == viewer->redbeamDocumentId()
            && existing.value(QStringLiteral("pageId")).toString() == pageId) return;
    }
    m_pendingContext.append(QJsonObject{{QStringLiteral("documentId"), viewer->redbeamDocumentId()},
                                        {QStringLiteral("pageId"), pageId},
                                        {QStringLiteral("label"), i18n("%1, page %2", QFileInfo(documentPath).fileName(), currentPage)}});
    updatePendingContextState();
}

void RedbeamRightWorkspace::updatePendingContextState()
{
    QStringList labels;
    for (const QJsonValue &value : std::as_const(m_pendingContext)) labels.append(value.toObject().value(QStringLiteral("label")).toString());
    const bool hasContext = !labels.isEmpty();
    m_contextStatus->setVisible(hasContext);
    m_clearContextButton->setVisible(hasContext);
    m_contextStatus->setText(hasContext ? i18n("Pinned for next message: %1", labels.join(QStringLiteral(", "))) : QString());
}

void RedbeamRightWorkspace::openProviderSettings()
{
    QMetaObject::invokeMethod(window(),
                              "openSettings",
                              Qt::DirectConnection,
                              Q_ARG(QString, QStringLiteral("agent")),
                              Q_ARG(QString, QStringLiteral("agent.authentication")));
}

void RedbeamRightWorkspace::providerTurnDelta(const QString &turnId, const QString &delta)
{
    if (!m_taskByTurn.contains(turnId)) return;
    m_streamedTextByTurn[turnId] += delta;
    refreshCurrentConversation();
}

void RedbeamRightWorkspace::providerTurnCompleted(const QString &turnId, const QJsonObject &result)
{
    if (!m_taskByTurn.contains(turnId) || !m_session) return;
    QString text = result.value(QStringLiteral("text")).toString();
    if (text.isEmpty()) text = m_streamedTextByTurn.value(turnId);
    if (!text.trimmed().isEmpty()) {
        m_session->commands()->execute(
            {RedbeamCommandType::SubmitTaskMessage,
             {{QStringLiteral("taskId"), m_taskByTurn.value(turnId)},
              {QStringLiteral("role"), QStringLiteral("assistant")},
              {QStringLiteral("provider"), m_providerByTurn.value(turnId)},
              {QStringLiteral("content"), QJsonObject{{QStringLiteral("text"), text}}}},
             RedbeamCommandOrigin::System,
             QStringLiteral("native-agent"),
             turnId + QStringLiteral(":assistant")});
    }
    m_taskByTurn.remove(turnId);
    m_providerByTurn.remove(turnId);
    m_streamedTextByTurn.remove(turnId);
    m_revisionOfByTurn.remove(turnId);
    if (m_activeTurnId == turnId) m_activeTurnId.clear();
    updateComposerState();
    refresh();
}

void RedbeamRightWorkspace::providerTurnFailed(const QString &turnId, const QString &errorCode, const QString &message, bool recoverable)
{
    if (!m_taskByTurn.contains(turnId) || !m_session) return;
    m_session->commands()->execute(
        {RedbeamCommandType::SubmitTaskMessage,
         {{QStringLiteral("taskId"), m_taskByTurn.value(turnId)},
          {QStringLiteral("role"), QStringLiteral("system")},
          {QStringLiteral("provider"), m_providerByTurn.value(turnId)},
          {QStringLiteral("content"), QJsonObject{{QStringLiteral("text"), message}, {QStringLiteral("errorCode"), errorCode}, {QStringLiteral("recoverable"), recoverable}}}},
         RedbeamCommandOrigin::System,
         QStringLiteral("native-agent"),
         turnId + QStringLiteral(":failure")});
    m_taskByTurn.remove(turnId);
    m_providerByTurn.remove(turnId);
    m_streamedTextByTurn.remove(turnId);
    m_revisionOfByTurn.remove(turnId);
    if (m_activeTurnId == turnId) m_activeTurnId.clear();
    updateComposerState();
    refresh();
}

void RedbeamRightWorkspace::providerToolCallCompleted(const QString &turnId, const QString &, const QJsonObject &result)
{
    const QString originalId = m_revisionOfByTurn.value(turnId);
    const QString replacementId = result.value(QStringLiteral("changeSetId")).toString();
    if (m_session && !originalId.isEmpty() && !replacementId.isEmpty()) {
        const RedbeamCommandResult linked = m_session->commands()->execute(
            {RedbeamCommandType::ReviseChangeSet,
             {{QStringLiteral("changeSetId"), originalId}, {QStringLiteral("replacementChangeSetId"), replacementId}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("viewer"),
             turnId + QStringLiteral(":revision")});
        if (linked.ok) m_revisionOfByTurn.remove(turnId);
    }
    refreshCurrentConversation();
    refreshReviews();
}

void RedbeamRightWorkspace::requestReviewRevision()
{
    if (!m_session || !m_reviewList->currentItem()) return;
    if (m_reviewList->currentItem()->data(Qt::UserRole + 4).toString() == QLatin1String("legacy_import")) {
        QMessageBox::information(this,
                                 i18n("Legacy conflict requires inspection"),
                                 i18n("Legacy import conflicts cannot be revised by an agent because REDBEAM cannot infer which historical source is authoritative."));
        return;
    }
    const QString changeSetId = selectedReviewId();
    if (changeSetId.isEmpty() || m_reviewList->currentItem()->data(Qt::UserRole + 1).toString() != QLatin1String("proposed")) return;
    bool accepted = false;
    const QString feedback = QInputDialog::getMultiLineText(this,
                                                            i18n("Revise proposed change"),
                                                            i18n("What should the agent change?"),
                                                            {},
                                                            &accepted).trimmed();
    if (!accepted || feedback.isEmpty()) return;
    QString taskId = m_reviewList->currentItem()->data(Qt::UserRole + 2).toString();
    if (taskId.isEmpty()) {
        const RedbeamCommandResult task = m_session->commands()->execute(
            {RedbeamCommandType::CreateTask,
             {{QStringLiteral("title"), i18n("Revise %1", m_reviewList->currentItem()->data(Qt::UserRole + 3).toString())}},
             RedbeamCommandOrigin::Manual,
             QStringLiteral("viewer"),
             {}});
        if (!task.ok) return;
        taskId = task.data.value(QStringLiteral("entityId")).toString();
        refreshTasks();
    }
    m_session->agents()->recordEvaluation(
        taskId,
        QStringLiteral("revised"),
        {{QStringLiteral("changeSetId"), changeSetId}, {QStringLiteral("userCorrection"), feedback}},
        QSettings().value(QStringLiteral("Redbeam/Evaluation/optIn"), false).toBool());
    const int taskIndex = m_taskSelector->findData(taskId);
    if (taskIndex >= 0) m_taskSelector->setCurrentIndex(taskIndex);
    m_pendingRevisionId = changeSetId;
    m_messageInput->setText(i18n("Revise proposed change set %1. Feedback: %2", changeSetId, feedback));
    m_tabs->setCurrentIndex(0);
    sendMessage();
}

void RedbeamRightWorkspace::updateComposerState()
{
    const bool busy = !m_activeTurnId.isEmpty();
    m_messageInput->setEnabled(!busy);
    m_sendButton->setEnabled(!busy);
    m_cancelButton->setVisible(busy);
}

void RedbeamRightWorkspace::selectTask(int)
{
    refreshCurrentConversation();
}

QString RedbeamRightWorkspace::selectedReviewId() const
{
    return m_reviewList->currentItem() ? m_reviewList->currentItem()->data(Qt::UserRole).toString() : QString();
}

void RedbeamRightWorkspace::acceptReview()
{
    const QString id = selectedReviewId();
    if (!m_session || id.isEmpty()) return;
    if (m_reviewList->currentItem()->data(Qt::UserRole + 4).toString() == QLatin1String("legacy_import")) {
        QMessageBox::information(this,
                                 i18n("Legacy conflict requires inspection"),
                                 i18n("REDBEAM did not merge the competing legacy state. Review the legacy PDF or settings source and recreate only the data you intend to keep.\n\n%1",
                                      m_reviewList->currentItem()->data(Qt::UserRole + 5).toString()));
        return;
    }
    const QString taskId = m_reviewList->currentItem()->data(Qt::UserRole + 2).toString();
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::AcceptChangeSet,
         {{QStringLiteral("changeSetId"), id}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("viewer"),
         {}});
    // Failures surface inline on the review card (change_sets.last_error);
    // a modal here would hide the reason the moment it was dismissed and
    // blocked review automation (remediation plan WS6.2).
    if (result.ok) {
        m_session->agents()->recordEvaluation(taskId,
                                              QStringLiteral("accepted"),
                                              {{QStringLiteral("changeSetId"), id}},
                                              QSettings().value(QStringLiteral("Redbeam/Evaluation/optIn"), false).toBool());
    }
    refresh();
}

void RedbeamRightWorkspace::rejectReview()
{
    const QString id = selectedReviewId();
    if (!m_session || id.isEmpty()) return;
    if (m_reviewList->currentItem()->data(Qt::UserRole + 4).toString() == QLatin1String("legacy_import")) {
        QMessageBox::information(this,
                                 i18n("Legacy conflict preserved"),
                                 i18n("Legacy conflicts remain in the migration report until they are resolved deliberately. Nothing was changed."));
        return;
    }
    const QString taskId = m_reviewList->currentItem()->data(Qt::UserRole + 2).toString();
    const RedbeamCommandResult result = m_session->commands()->execute(
        {RedbeamCommandType::RejectChangeSet,
         {{QStringLiteral("changeSetId"), id}},
         RedbeamCommandOrigin::Manual,
         QStringLiteral("viewer"),
         {}});
    if (!result.ok) QMessageBox::warning(this, i18n("Change could not be rejected"), result.errorMessage);
    else m_session->agents()->recordEvaluation(taskId,
                                               QStringLiteral("rejected"),
                                               {{QStringLiteral("changeSetId"), id}},
                                               QSettings().value(QStringLiteral("Redbeam/Evaluation/optIn"), false).toBool());
    refresh();
}

RedbeamContextWindow::RedbeamContextWindow(KPluginFactory *partFactory, RedbeamProjectSession *session, QWidget *parent, const QUrl &initialDocument)
    : QMainWindow(parent, Qt::Window)
    , m_session(session)
    , m_windowId(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("redbeamContextWindow"));
    setWindowTitle(i18n("%1 — Context", session ? session->projectName() : i18n("REDBEAM")));
    setMinimumSize(640, 480);
    resize(1180, 780);
    RedbeamDesign::apply(this);

    auto *settingsAction = new QAction(i18n("Settings"), this);
    settingsAction->setObjectName(QStringLiteral("redbeam_context_settings"));
    settingsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    settingsAction->setShortcutContext(Qt::WindowShortcut);
    addAction(settingsAction);
    connect(settingsAction, &QAction::triggered, this, [this] {
        QWidget *owner = parentWidget();
        if (!owner) return;
        owner->show();
        owner->raise();
        owner->activateWindow();
        QMetaObject::invokeMethod(owner,
                                  "openSettings",
                                  Qt::DirectConnection,
                                  Q_ARG(QString, QStringLiteral("general")),
                                  Q_ARG(QString, QString()));
    });

    m_topBar = new RedbeamWorkspaceTopBar(this);
    m_topBar->setContextMode(true);
    m_topBar->setSession(session);
    m_documentSelector = new QComboBox(m_topBar);
    m_documentSelector->setMinimumWidth(260);
    m_documentSelector->setAccessibleName(i18n("Context document"));
    m_topBar->insertWidget(m_topBar->actions().value(0), m_documentSelector);
    m_scopeLinkButton = RedbeamDesign::textButton(i18n("Scope linked"), m_topBar);
    m_scopeLinkButton->setIcon(RedbeamIcons::icon(QStringLiteral("insert-link")));
    m_scopeLinkButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_scopeLinkButton->setCheckable(true);
    m_scopeLinkButton->setChecked(true);
    m_scopeLinkButton->setToolTip(i18n("Keep this window on the primary window's active scope"));
    m_topBar->insertWidget(m_topBar->actions().value(0), m_scopeLinkButton);
    connect(m_scopeLinkButton, &QToolButton::toggled, this, [this](bool linked) {
        m_scopeLinked = linked;
        m_scopeLinkButton->setText(linked ? i18n("Scope linked") : i18n("Scope independent"));
        m_scopeLinkButton->setIcon(RedbeamIcons::icon(linked ? QStringLiteral("insert-link") : QStringLiteral("edit-unlink")));
    });
    addToolBar(Qt::TopToolBarArea, m_topBar);

    if (partFactory) m_part = partFactory->create<KParts::ReadWritePart>(this);
    if (!m_part) {
        auto *failure = new QLabel(i18n("The document viewer could not be created."), this);
        failure->setAlignment(Qt::AlignCenter);
        setCentralWidget(failure);
        return;
    }
    setCentralWidget(m_part->widget());
    m_topBar->setViewer(m_part);

    const RedbeamQueryResult documents = session->queries()->execute({RedbeamQueryType::Documents, {}});
    const QString restoredDocument = QSettings().value(QStringLiteral("Redbeam/Context/%1/documentId").arg(session->projectId())).toString();
    int restoredIndex = -1;
    int initialIndex = -1;
    const QString initialPath = initialDocument.isLocalFile() ? QFileInfo(initialDocument.toLocalFile()).canonicalFilePath() : QString();
    for (const QJsonValue &value : documents.data.value(QStringLiteral("documents")).toArray()) {
        const QJsonObject document = value.toObject();
        const QString relativePath = document.value(QStringLiteral("relativePath")).toString();
        if (QFileInfo(relativePath).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) != 0 || document.value(QStringLiteral("missing")).toBool()) continue;
        m_documentSelector->addItem(document.value(QStringLiteral("displayName")).toString(), document);
        if (document.value(QStringLiteral("id")).toString() == restoredDocument) restoredIndex = m_documentSelector->count() - 1;
        const QString candidatePath = QFileInfo(QDir(session->rootPath()).filePath(relativePath)).canonicalFilePath();
#ifdef Q_OS_WIN
        if (!initialPath.isEmpty() && candidatePath.compare(initialPath, Qt::CaseInsensitive) == 0) initialIndex = m_documentSelector->count() - 1;
#else
        if (!initialPath.isEmpty() && candidatePath == initialPath) initialIndex = m_documentSelector->count() - 1;
#endif
    }
    if (!initialPath.isEmpty() && initialIndex < 0) {
        QJsonObject document;
        document.insert(QStringLiteral("id"), session->documentIdForPath(initialPath));
        document.insert(QStringLiteral("relativePath"), QDir(session->rootPath()).relativeFilePath(initialPath));
        document.insert(QStringLiteral("displayName"), QFileInfo(initialPath).fileName());
        m_documentSelector->addItem(QFileInfo(initialPath).fileName(), document);
        initialIndex = m_documentSelector->count() - 1;
    }
    connect(m_documentSelector, &QComboBox::currentIndexChanged, this, &RedbeamContextWindow::openSelectedDocument);

    m_bottomDock = new QDockWidget(this);
    m_bottomDock->setObjectName(QStringLiteral("redbeamBottomDock"));
    m_bottomDock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    m_bottomDock->setTitleBarWidget(new QWidget(m_bottomDock));
    m_scopeDock = new RedbeamScopeDock(m_bottomDock);
    m_scopeDock->setWorkbenchAllowed(false);
    m_scopeDock->setSession(session);
    m_scopeDock->setViewer(m_part);
    m_bottomDock->setWidget(m_scopeDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_bottomDock);
    connect(m_scopeDock, &RedbeamScopeDock::stateChanged, this, &RedbeamContextWindow::updateBottomHeight);
    connect(m_scopeDock, &RedbeamScopeDock::activeScopeChanged, this, &RedbeamContextWindow::activeScopeChanged);

    const QByteArray geometry = QSettings().value(QStringLiteral("Redbeam/Context/%1/geometry").arg(session->projectId())).toByteArray();
    if (!geometry.isEmpty()) restoreGeometry(geometry);
    if (m_documentSelector->count() > 0) {
        const int targetIndex = initialIndex >= 0 ? initialIndex : (restoredIndex >= 0 ? restoredIndex : 0);
        m_documentSelector->setCurrentIndex(-1);
        m_documentSelector->setCurrentIndex(targetIndex);
    }
    updateBottomHeight();
}

RedbeamContextWindow::~RedbeamContextWindow() = default;

void RedbeamContextWindow::focusWindow()
{
    showNormal();
    raise();
    activateWindow();
}

QString RedbeamContextWindow::activeScopeId() const
{
    return m_scopeDock ? m_scopeDock->activeScopeId() : QString();
}

bool RedbeamContextWindow::scopeLinked() const
{
    return m_scopeLinked;
}

void RedbeamContextWindow::setLinkedScopeId(const QString &scopeId)
{
    if (m_scopeLinked && m_scopeDock) m_scopeDock->setActiveScopeId(scopeId);
}

void RedbeamContextWindow::applyRedbeamApplicationSetting(const QString &settingId, const QVariant &value)
{
    if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(m_part.data())) viewer->applyRedbeamApplicationSetting(settingId, value);
    if (settingId == QLatin1String("appearance.theme")
        || settingId == QLatin1String("appearance.applicationBackground")
        || settingId == QLatin1String("accessibility.visibleFocus")) {
        RedbeamDesign::apply(this);
    }
}

void RedbeamContextWindow::closeEvent(QCloseEvent *event)
{
    if (m_session) {
        QSettings settings;
        settings.setValue(QStringLiteral("Redbeam/Context/%1/geometry").arg(m_session->projectId()), saveGeometry());
        settings.setValue(QStringLiteral("Redbeam/Context/%1/documentId").arg(m_session->projectId()),
                          m_documentSelector ? m_documentSelector->currentData().toJsonObject().value(QStringLiteral("id")).toString() : QString());
    }
    Q_EMIT closed();
    QMainWindow::closeEvent(event);
}

void RedbeamContextWindow::openSelectedDocument(int index)
{
    if (!m_session || !m_part || index < 0) return;
    const QJsonObject document = m_documentSelector->itemData(index).toJsonObject();
    const QString id = document.value(QStringLiteral("id")).toString();
    const QString path = QDir(m_session->rootPath()).filePath(document.value(QStringLiteral("relativePath")).toString());
    setWindowTitle(i18n("%1 — %2", QFileInfo(path).fileName(), m_session->projectName()));
    if (auto *viewer = qobject_cast<RedbeamViewerInterface *>(m_part.data())) {
        viewer->attachRedbeamProject(m_session, id, m_windowId, RedbeamWindowRole::Context);
        viewer->setRedbeamWorkspaceMode(RedbeamWorkspaceMode::Context);
    }
    m_part->closeUrl(false);
    m_part->openUrl(QUrl::fromLocalFile(path));
}

void RedbeamContextWindow::updateBottomHeight()
{
    if (!m_bottomDock || !m_scopeDock) return;
    const int height = m_scopeDock->preferredHeight(this->height());
    m_bottomDock->setMinimumHeight(height);
    m_bottomDock->setMaximumHeight(height);
}
