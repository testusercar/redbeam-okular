/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "redbeamsettingspage.h"

#include "redbeamdiagnostics.h"
#include "redbeamdesignsystem.h"
#include "redbeamicons.h"
#include "../redbeam/redbeamprovider.h"
#include "../redbeam/redbeamsettingsservice.h"

#include <KActionCollection>
#include <KLocalizedString>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSettings>
#include <QSignalBlocker>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QSysInfo>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>

namespace
{
constexpr int CategoryRole = Qt::UserRole;
constexpr int SettingRole = Qt::UserRole + 1;
constexpr int CommandRole = Qt::UserRole + 2;

class RedbeamToggleSwitch final : public QCheckBox
{
public:
    explicit RedbeamToggleSwitch(QWidget *parent = nullptr)
        : QCheckBox(parent)
    {
        setFixedSize(34, 18);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        QColor track = isChecked()
            ? QColor(dark ? QStringLiteral("#5a9cff") : QStringLiteral("#3b7de0"))
            : QColor(dark ? QStringLiteral("#292d34") : QStringLiteral("#e1e3e8"));
        if (!isEnabled()) track = QColor(dark ? QStringLiteral("#1d2025") : QStringLiteral("#eef0f3"));
        if (underMouse() && isEnabled()) track = track.lighter(dark ? 112 : 103);
        painter.setPen(Qt::NoPen);
        painter.setBrush(track);
        painter.drawRoundedRect(rect(), 9, 9);
        const qreal x = isChecked() ? 18.0 : 2.0;
        painter.setBrush(isChecked()
                             ? QColor(QStringLiteral("#ffffff"))
                             : QColor(dark ? QStringLiteral("#646b76") : QStringLiteral("#9096a0")));
        painter.drawEllipse(QRectF(x, 2, 14, 14));
        if (hasFocus()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(dark ? QStringLiteral("#5a9cff") : QStringLiteral("#3b7de0")), 1));
            painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 9, 9);
        }
    }

    bool hitButton(const QPoint &position) const override
    {
        return rect().contains(position);
    }
};

QString authStateText(RedbeamProviderAuthState state)
{
    switch (state) {
    case RedbeamProviderAuthState::SignedOut: return i18n("Signed out");
    case RedbeamProviderAuthState::Authorizing: return i18n("Sign-in pending");
    case RedbeamProviderAuthState::Ready: return i18n("Connected");
    case RedbeamProviderAuthState::Error: return i18n("Needs attention");
    case RedbeamProviderAuthState::Unknown: return i18n("Checking");
    }
    return i18n("Checking");
}

QString actionButtonText(const QString &settingId)
{
    if (settingId == QLatin1String("files.supportedFormats")) return i18n("View formats");
    if (settingId == QLatin1String("agent.authentication")) return i18n("Manage sign-in");
    if (settingId == QLatin1String("agent.connectionStatus")) return i18n("Refresh");
    if (settingId == QLatin1String("accessibility.windowsScaling")) return i18n("Open Windows Settings");
    if (settingId == QLatin1String("shortcuts.commandTable")) return i18n("Search commands");
    if (settingId == QLatin1String("shortcuts.resetAll")) return i18n("Reset shortcuts");
    if (settingId == QLatin1String("advanced.resetAll")) return i18n("Reset all preferences");
    if (settingId == QLatin1String("about.systemInformation")) return i18n("Copy");
    if (settingId == QLatin1String("about.openLogs")) return i18n("Open logs");
    if (settingId == QLatin1String("about.runDiagnostics")) return i18n("Run diagnostics");
    if (settingId == QLatin1String("about.licenses")) return i18n("View notices");
    return i18n("Open");
}
}

RedbeamSettingsPage::RedbeamSettingsPage(QWidget *parent, bool initializeProvider)
    : QWidget(parent)
    , m_initializeProvider(initializeProvider)
{
    setObjectName(QStringLiteral("redbeamSettingsPage"));
    setMinimumSize(760, 540);
    setAccessibleName(i18n("REDBEAM Settings"));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *sidebarHost = new QWidget(this);
    sidebarHost->setObjectName(QStringLiteral("redbeamSettingsSidebar"));
    sidebarHost->setFixedWidth(324);
    auto *sidebarLayout = new QVBoxLayout(sidebarHost);
    sidebarLayout->setContentsMargins(16, 16, 12, 16);
    sidebarLayout->setSpacing(10);

    auto *back = RedbeamDesign::textButton(i18n("Back to project"), sidebarHost);
    back->setObjectName(QStringLiteral("redbeamSettingsBack"));
    back->setIcon(RedbeamIcons::icon(QStringLiteral("go-previous")));
    back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    back->setAccessibleDescription(i18n("Return to the project exactly where you left it"));
    connect(back, &QToolButton::clicked, this, &RedbeamSettingsPage::backRequested);
    sidebarLayout->addWidget(back, 0, Qt::AlignLeft);
    auto *escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escapeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escapeShortcut, &QShortcut::activated, this, &RedbeamSettingsPage::backRequested);

    m_search = new QLineEdit(sidebarHost);
    m_search->setObjectName(QStringLiteral("redbeamSettingsSearch"));
    m_search->setPlaceholderText(i18n("Search settings…"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(i18n("Search all settings"));
    sidebarLayout->addWidget(m_search);

    m_sidebar = new QListWidget(sidebarHost);
    m_sidebar->setObjectName(QStringLiteral("redbeamSettingsCategories"));
    m_sidebar->setFrameShape(QFrame::NoFrame);
    m_sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sidebar->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sidebar->setAccessibleName(i18n("Settings categories and search results"));
    sidebarLayout->addWidget(m_sidebar, 1);
    root->addWidget(sidebarHost);

    auto *contentHost = new QWidget(this);
    contentHost->setObjectName(QStringLiteral("redbeamSettingsContent"));
    auto *contentLayout = new QVBoxLayout(contentHost);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);
    m_pages = new QStackedWidget(contentHost);
    m_pages->setObjectName(QStringLiteral("redbeamSettingsPages"));
    contentLayout->addWidget(m_pages, 1);
    m_error = new QLabel(contentHost);
    m_error->setObjectName(QStringLiteral("redbeamSettingsInlineError"));
    m_error->setProperty("error", true);
    m_error->setWordWrap(true);
    m_error->setVisible(false);
    m_error->setContentsMargins(24, 8, 24, 12);
    contentLayout->addWidget(m_error);
    root->addWidget(contentHost, 1);

    auto *service = RedbeamSettingsService::instance();
    for (const auto &category : service->categories()) {
        QWidget *page = createCategoryPage(category.id, category.title);
        m_pages->addWidget(page);
        m_pageByCategory.insert(category.id, page);
    }
    rebuildSidebar();
    const bool showScrollbars = service->value(QStringLiteral("appearance.scrollbars")).toBool();
    for (QScrollArea *scroll : std::as_const(m_scrollByCategory)) {
        scroll->setVerticalScrollBarPolicy(showScrollbars ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    }
    m_sidebar->setVerticalScrollBarPolicy(showScrollbars ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);

    connect(m_search, &QLineEdit::textChanged, this, &RedbeamSettingsPage::showSearchResults);
    connect(m_sidebar, &QListWidget::currentRowChanged, this, &RedbeamSettingsPage::activateSidebarItem);
    connect(service, &RedbeamSettingsService::settingChanged, this, [this](const QString &id, const QVariant &value) {
        if (id.startsWith(QLatin1String("shortcuts.override."))) {
            refreshShortcutTable();
            return;
        }
        if (id == QLatin1String("appearance.scrollbars")) {
            for (QScrollArea *scroll : std::as_const(m_scrollByCategory)) {
                scroll->setVerticalScrollBarPolicy(value.toBool() ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
            }
            m_sidebar->setVerticalScrollBarPolicy(value.toBool() ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        }
        syncControl(id);
        if (id == QLatin1String("agent.provider")) refreshProviderControls();
    });

    if (m_initializeProvider) {
    auto *manager = RedbeamProviderManager::instance();
    connect(manager, &RedbeamProviderManager::authenticationChanged, this, [this](RedbeamProviderAuthState state, const QString &message) {
        if (m_providerStatus) m_providerStatus->setText(QStringLiteral("%1 — %2").arg(authStateText(state), message));
    });
    connect(manager, &RedbeamProviderManager::authorizationRequired, this, [this](const QUrl &url, const QString &code) {
        if (m_providerStatus) {
            m_providerStatus->setText(code.isEmpty() ? i18n("Complete sign-in in your browser.") : i18n("Complete sign-in in your browser using code %1.", code));
        }
        if (url.isValid()) QDesktopServices::openUrl(url);
    });
    connect(manager, &RedbeamProviderManager::modelsChanged, this, [this](const QJsonArray &models) {
        if (!m_providerModel) return;
        const QString selected = RedbeamSettingsService::instance()->value(QStringLiteral("agent.model")).toString();
        m_providerModel->blockSignals(true);
        m_providerModel->clear();
        for (const QJsonValue &value : models) {
            const QJsonObject model = value.toObject();
            const QString id = model.value(QStringLiteral("id")).toString(model.value(QStringLiteral("model")).toString());
            if (id.isEmpty()) continue;
            const QString label = model.value(QStringLiteral("displayName")).toString(model.value(QStringLiteral("display_name")).toString(model.value(QStringLiteral("name")).toString(id)));
            m_providerModel->addItem(label, id);
        }
        const int index = m_providerModel->findData(selected);
        if (index >= 0) m_providerModel->setCurrentIndex(index);
        else if (!selected.isEmpty()) m_providerModel->setEditText(selected);
        m_providerModel->blockSignals(false);
    });
    manager->start();
    }
    refreshProviderControls();
    openSetting();
}

QWidget *RedbeamSettingsPage::createCategoryPage(const QString &categoryId, const QString &title)
{
    auto *scroll = new QScrollArea(m_pages);
    scroll->setObjectName(QStringLiteral("redbeamSettingsScroll_%1").arg(categoryId));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setAccessibleName(i18n("%1 settings", title));
    m_scrollByCategory.insert(categoryId, scroll);

    auto *canvas = new QWidget(scroll);
    canvas->setObjectName(QStringLiteral("redbeamSettingsCanvas_%1").arg(categoryId));
    canvas->setMaximumWidth(1040);
    scroll->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    auto *layout = new QVBoxLayout(canvas);
    layout->setContentsMargins(56, 44, 56, 64);
    layout->setSpacing(14);

    auto *heading = new QLabel(title, canvas);
    heading->setObjectName(QStringLiteral("redbeamSettingsHeading"));
    heading->setAccessibleName(i18n("%1 settings page", title));
    layout->addWidget(heading);

    QString currentSection;
    QSet<QString> seenSections;
    const auto descriptors = RedbeamSettingsService::instance()->descriptorsForCategory(categoryId);
    for (const auto &descriptor : descriptors) {
        if (descriptor.section != currentSection) {
            currentSection = descriptor.section;
            QString displayedSection = currentSection;
            if (currentSection == QLatin1String("Startup") && seenSections.contains(currentSection)) {
                displayedSection = i18n("New Projects");
            }
            seenSections.insert(currentSection);
            auto *section = new QLabel(displayedSection.toUpper(), canvas);
            section->setObjectName(QStringLiteral("redbeamSettingsSection"));
            // Section headers are uppercase micro-labels with +0.8px tracking;
            // stylesheets cannot express letter-spacing, so set it on the font.
            QFont sectionFont = section->font();
            sectionFont.setPixelSize(10);
            sectionFont.setWeight(QFont::DemiBold);
            sectionFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
            section->setFont(sectionFont);
            if (layout->count() > 1) section->setContentsMargins(0, 18, 0, 0);
            layout->addWidget(section);
        }

        auto *row = new QFrame(canvas);
        row->setObjectName(QStringLiteral("redbeamSettingRow_%1").arg(descriptor.id));
        row->setProperty("settingRow", true);
        row->setAccessibleName(descriptor.title);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(18, 14, 16, 14);
        rowLayout->setSpacing(22);
        auto *textHost = new QWidget(row);
        auto *textLayout = new QVBoxLayout(textHost);
        textLayout->setContentsMargins(0, 0, 0, 0);
        textLayout->setSpacing(3);
        auto *settingTitle = new QLabel(descriptor.title, textHost);
        settingTitle->setObjectName(QStringLiteral("redbeamSettingTitle"));
        auto *description = new QLabel(descriptor.description, textHost);
        description->setObjectName(QStringLiteral("redbeamSettingDescription"));
        description->setProperty("secondary", true);
        description->setWordWrap(true);
        textLayout->addWidget(settingTitle);
        textLayout->addWidget(description);
        rowLayout->addWidget(textHost, 1);
        auto *controlHost = new QWidget(row);
        controlHost->setObjectName(QStringLiteral("redbeamSettingControlColumn"));
        controlHost->setFixedWidth(220);
        auto *controlLayout = new QHBoxLayout(controlHost);
        controlLayout->setContentsMargins(0, 0, 0, 0);
        controlLayout->setSpacing(0);
        controlLayout->addStretch();
        QWidget *control = createSettingControl(descriptor.id, controlHost);
        if (control) {
            control->setAccessibleName(descriptor.title);
            control->setAccessibleDescription(descriptor.description);
            controlLayout->addWidget(control, 0, Qt::AlignVCenter);
            rowLayout->addWidget(controlHost, 0, Qt::AlignVCenter);
            m_controlBySetting.insert(descriptor.id, control);
        } else {
            controlHost->deleteLater();
        }
        layout->addWidget(row);
        m_rowBySetting.insert(descriptor.id, row);
    }

    if (categoryId == QLatin1String("agent")) layout->addWidget(createProviderPanel(canvas));
    if (categoryId == QLatin1String("shortcuts")) layout->addWidget(createShortcutPanel(canvas));
    if (categoryId == QLatin1String("about")) {
        auto *version = new QLabel(systemInformation(), canvas);
        version->setObjectName(QStringLiteral("redbeamSystemInformation"));
        version->setProperty("secondary", true);
        version->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
        version->setWordWrap(true);
        layout->insertWidget(1, version);
    }

    auto *restoreRow = new QHBoxLayout;
    restoreRow->addStretch();
    auto *restore = RedbeamDesign::textButton(i18n("Restore category defaults"), canvas);
    restore->setObjectName(QStringLiteral("redbeamRestoreCategory_%1").arg(categoryId));
    connect(restore, &QToolButton::clicked, this, [this, categoryId] {
        if (categoryId == QLatin1String("shortcuts")) {
            resetAllShortcuts();
            return;
        }
        QString error;
        if (!RedbeamSettingsService::instance()->resetCategory(categoryId, &error)) {
            showInlineError(error);
            return;
        }
    });
    restoreRow->addWidget(restore);
    layout->addLayout(restoreRow);
    layout->addStretch();
    scroll->setWidget(canvas);
    return scroll;
}

QWidget *RedbeamSettingsPage::createSettingControl(const QString &settingId, QWidget *parent)
{
    const auto *descriptor = RedbeamSettingsService::instance()->descriptor(settingId);
    if (!descriptor) return nullptr;
    switch (descriptor->type) {
    case RedbeamSettingType::Boolean: {
        auto *control = new RedbeamToggleSwitch(parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        control->setChecked(RedbeamSettingsService::instance()->value(settingId).toBool());
        connect(control, &QCheckBox::toggled, this, [this, settingId](bool checked) {
            if (!m_syncingControl) writeControlValue(settingId, checked);
        });
        return control;
    }
    case RedbeamSettingType::Integer: {
        auto *control = new QSpinBox(parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        control->setRange(descriptor->minimum, descriptor->maximum);
        control->setSingleStep(descriptor->step);
        if (settingId == QLatin1String("input.defaultZoom") || settingId == QLatin1String("input.pageOverlap")) control->setSuffix(QStringLiteral("%"));
        control->setValue(RedbeamSettingsService::instance()->value(settingId).toInt());
        connect(control, &QSpinBox::valueChanged, this, [this, settingId](int value) {
            if (!m_syncingControl) writeControlValue(settingId, value);
        });
        return control;
    }
    case RedbeamSettingType::String: {
        if (settingId == QLatin1String("agent.model")) {
            m_providerModel = new QComboBox(parent);
            m_providerModel->setObjectName(QStringLiteral("redbeamSettingControl_agent.model"));
            m_providerModel->setEditable(true);
            m_providerModel->setMinimumWidth(220);
            const QString current = RedbeamSettingsService::instance()->value(settingId).toString();
            if (!current.isEmpty()) m_providerModel->addItem(current, current);
            connect(m_providerModel, &QComboBox::currentTextChanged, this, [this, settingId](const QString &text) {
                if (!m_syncingControl && !text.trimmed().isEmpty()) writeControlValue(settingId, m_providerModel->currentData().toString().isEmpty() ? text : m_providerModel->currentData());
            });
            return m_providerModel;
        }
        if (settingId == QLatin1String("takeoff.favoritePresets")) {
            auto *control = new QToolButton(parent);
            control->setObjectName(QStringLiteral("redbeamSettingControl_takeoff.favoritePresets"));
            control->setPopupMode(QToolButton::InstantPopup);
            auto *menu = new QMenu(control);
            control->setMenu(menu);
            const QList<QPair<QString, QString>> presets{
                {QStringLiteral("length"), i18n("Length")},
                {QStringLiteral("area"), i18n("Area")},
                {QStringLiteral("count"), i18n("Count")},
                {QStringLiteral("highlighter"), i18n("Highlighter")},
                {QStringLiteral("note"), i18n("Note")},
            };
            const auto refresh = [control, menu, settingId] {
                const QStringList selectedIds = RedbeamSettingsService::instance()->value(settingId).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
                const QSet<QString> selected(selectedIds.cbegin(), selectedIds.cend());
                int count = 0;
                for (QAction *action : menu->actions()) {
                    const bool checked = selected.contains(action->data().toString());
                    const QSignalBlocker blocker(action);
                    action->setChecked(checked);
                    if (checked) ++count;
                }
                control->setText(i18np("%1 favorite", "%1 favorites", count));
            };
            for (const auto &[id, label] : presets) {
                QAction *action = menu->addAction(label);
                action->setCheckable(true);
                action->setData(id);
                connect(action, &QAction::toggled, this, [this, menu, settingId, refresh](bool) {
                    if (m_syncingControl) return;
                    QStringList selected;
                    for (QAction *candidate : menu->actions()) {
                        if (candidate->isChecked()) selected.append(candidate->data().toString());
                    }
                    writeControlValue(settingId, selected.join(QLatin1Char(',')));
                    refresh();
                });
            }
            refresh();
            return control;
        }
        auto *control = new QLineEdit(parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        control->setMinimumWidth(220);
        control->setText(RedbeamSettingsService::instance()->value(settingId).toString());
        connect(control, &QLineEdit::editingFinished, this, [this, control, settingId] {
            if (!m_syncingControl) writeControlValue(settingId, control->text());
        });
        return control;
    }
    case RedbeamSettingType::Choice: {
        auto *control = new QComboBox(parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        control->setMinimumWidth(190);
        for (const auto &choice : descriptor->choices) control->addItem(choice.label, choice.value);
        control->setCurrentIndex(qMax(0, control->findData(RedbeamSettingsService::instance()->value(settingId))));
        connect(control, &QComboBox::currentIndexChanged, this, [this, control, settingId](int) {
            if (!m_syncingControl) writeControlValue(settingId, control->currentData());
        });
        return control;
    }
    case RedbeamSettingType::Color: {
        auto *control = new QPushButton(parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        const auto refresh = [control, settingId] {
            const QColor color(RedbeamSettingsService::instance()->value(settingId).toString());
            control->setText(color.name(QColor::HexRgb).toUpper());
            control->setStyleSheet(QStringLiteral("QPushButton { border-left: 22px solid %1; }").arg(color.name()));
        };
        refresh();
        connect(control, &QPushButton::clicked, this, [this, control, settingId, refresh] {
            const QColor current(RedbeamSettingsService::instance()->value(settingId).toString());
            const QColor selected = QColorDialog::getColor(current, this, i18n("Choose color"));
            if (!selected.isValid()) return;
            writeControlValue(settingId, selected.name());
            refresh();
        });
        return control;
    }
    case RedbeamSettingType::Action: {
        auto *control = new QPushButton(actionButtonText(settingId), parent);
        control->setObjectName(QStringLiteral("redbeamSettingControl_%1").arg(settingId));
        connect(control, &QPushButton::clicked, this, [this, settingId] { handleExplicitAction(settingId); });
        return control;
    }
    }
    return nullptr;
}

QWidget *RedbeamSettingsPage::createProviderPanel(QWidget *parent)
{
    m_providerPanel = new QFrame(parent);
    m_providerPanel->setObjectName(QStringLiteral("redbeamProviderInlinePanel"));
    m_providerPanel->setProperty("settingsPanel", true);
    auto *layout = new QVBoxLayout(m_providerPanel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);
    auto *heading = new QLabel(i18n("Provider sign-in").toUpper(), m_providerPanel);
    heading->setObjectName(QStringLiteral("redbeamSettingsSection"));
    {
        QFont sectionFont = heading->font();
        sectionFont.setPixelSize(10);
        sectionFont.setWeight(QFont::DemiBold);
        sectionFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        heading->setFont(sectionFont);
    }
    layout->addWidget(heading);
    m_providerStatus = new QLabel(i18n("Checking provider status…"), m_providerPanel);
    m_providerStatus->setWordWrap(true);
    m_providerStatus->setProperty("secondary", true);
    layout->addWidget(m_providerStatus);
    auto *authRow = new QHBoxLayout;
    m_providerAuth = new QComboBox(m_providerPanel);
    m_providerAuth->setAccessibleName(i18n("Provider authentication method"));
    m_providerSecret = new QLineEdit(m_providerPanel);
    m_providerSecret->setEchoMode(QLineEdit::Password);
    m_providerSecret->setPlaceholderText(i18n("Stored in Windows Credential Manager"));
    m_providerSecret->setAccessibleName(i18n("Provider API key"));
    authRow->addWidget(m_providerAuth);
    authRow->addWidget(m_providerSecret, 1);
    layout->addLayout(authRow);
    auto *actions = new QHBoxLayout;
    auto *connectButton = new QPushButton(i18n("Connect"), m_providerPanel);
    connectButton->setProperty("primary", true);
    auto *signOutButton = new QPushButton(i18n("Sign out"), m_providerPanel);
    auto *refreshButton = new QPushButton(i18n("Refresh models"), m_providerPanel);
    actions->addWidget(connectButton);
    actions->addWidget(signOutButton);
    actions->addWidget(refreshButton);
    actions->addStretch();
    layout->addLayout(actions);

    connect(m_providerAuth, &QComboBox::currentIndexChanged, this, [this](int) {
        const bool secretRequired = m_providerAuth->currentData().toString() == QLatin1String("apiKey");
        m_providerSecret->setVisible(secretRequired);
    });
    connect(connectButton, &QPushButton::clicked, this, [this] {
        const QString mode = m_providerAuth->currentData().toString();
        if (mode == QLatin1String("apiKey") && m_providerSecret->text().trimmed().isEmpty()) {
            showInlineError(i18n("Enter an API key before connecting."));
            m_providerSecret->setFocus();
            return;
        }
        RedbeamProviderManager::instance()->authenticate(mode, m_providerSecret->text().trimmed());
        m_providerSecret->clear();
    });
    connect(signOutButton, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, i18n("Sign out of agent provider"), i18n("Sign out of the active agent provider and remove its stored REDBEAM credential?")) != QMessageBox::Yes) return;
        RedbeamProviderManager::instance()->signOut();
    });
    connect(refreshButton, &QPushButton::clicked, RedbeamProviderManager::instance(), &RedbeamProviderManager::listModels);
    refreshProviderControls();
    return m_providerPanel;
}

QWidget *RedbeamSettingsPage::createShortcutPanel(QWidget *parent)
{
    auto *panel = new QFrame(parent);
    panel->setObjectName(QStringLiteral("redbeamShortcutEditor"));
    panel->setProperty("settingsPanel", true);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);
    m_shortcutSearch = new QLineEdit(panel);
    m_shortcutSearch->setPlaceholderText(i18n("Search commands…"));
    m_shortcutSearch->setClearButtonEnabled(true);
    m_shortcutSearch->setAccessibleName(i18n("Search keyboard commands"));
    layout->addWidget(m_shortcutSearch);
    m_shortcutTable = new QTreeWidget(panel);
    m_shortcutTable->setObjectName(QStringLiteral("redbeamShortcutTable"));
    m_shortcutTable->setHeaderLabels({i18n("Command"), i18n("Shortcut"), i18n("Status")});
    m_shortcutTable->setRootIsDecorated(false);
    m_shortcutTable->setAlternatingRowColors(true);
    m_shortcutTable->setAccessibleName(i18n("Keyboard shortcut commands"));
    layout->addWidget(m_shortcutTable, 1);
    auto *editRow = new QHBoxLayout;
    m_shortcutEditor = new QKeySequenceEdit(panel);
    m_shortcutEditor->setAccessibleName(i18n("New shortcut"));
    auto *apply = new QPushButton(i18n("Apply override"), panel);
    auto *reset = new QPushButton(i18n("Reset selected"), panel);
    editRow->addWidget(m_shortcutEditor, 1);
    editRow->addWidget(apply);
    editRow->addWidget(reset);
    layout->addLayout(editRow);
    m_shortcutConflict = new QLabel(panel);
    m_shortcutConflict->setProperty("error", true);
    m_shortcutConflict->setWordWrap(true);
    m_shortcutConflict->setVisible(false);
    layout->addWidget(m_shortcutConflict);
    connect(m_shortcutSearch, &QLineEdit::textChanged, this, [this](const QString &query) {
        if (!m_shortcutTable) return;
        for (int index = 0; index < m_shortcutTable->topLevelItemCount(); ++index) {
            QTreeWidgetItem *item = m_shortcutTable->topLevelItem(index);
            item->setHidden(!query.trimmed().isEmpty() && !item->text(0).contains(query, Qt::CaseInsensitive));
        }
    });
    connect(m_shortcutTable, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (!item) return;
        if (QAction *action = shortcutAction(item->data(0, CommandRole).toString())) {
            m_shortcutEditor->setKeySequence(action->shortcut());
        }
    });
    connect(apply, &QPushButton::clicked, this, &RedbeamSettingsPage::applySelectedShortcut);
    connect(reset, &QPushButton::clicked, this, &RedbeamSettingsPage::resetSelectedShortcut);
    return panel;
}

void RedbeamSettingsPage::rebuildSidebar()
{
    m_sidebar->blockSignals(true);
    m_sidebar->clear();
    int selected = 0;
    int index = 0;
    const QHash<QString, QString> categoryIcons = {
        {QStringLiteral("general"), QStringLiteral("settings")},
        {QStringLiteral("appearance"), QStringLiteral("theme")},
        {QStringLiteral("input"), QStringLiteral("move")},
        {QStringLiteral("takeoff"), QStringLiteral("pencil")},
        {QStringLiteral("files"), QStringLiteral("folder")},
        {QStringLiteral("agent"), QStringLiteral("comment")},
        {QStringLiteral("accessibility"), QStringLiteral("visible")},
        {QStringLiteral("shortcuts"), QStringLiteral("crosshair")},
        {QStringLiteral("advanced"), QStringLiteral("sliders-horizontal")},
        {QStringLiteral("about"), QStringLiteral("scan-line")},
    };
    for (const auto &category : RedbeamSettingsService::instance()->categories()) {
        auto *item = new QListWidgetItem(RedbeamIcons::icon(categoryIcons.value(category.id, QStringLiteral("settings")), RedbeamIcons::Role::Default),
                                         category.title,
                                         m_sidebar);
        item->setData(CategoryRole, category.id);
        if (category.id == m_currentCategory) selected = index;
        ++index;
    }
    m_sidebar->setCurrentRow(selected);
    m_sidebar->blockSignals(false);
}

void RedbeamSettingsPage::showSearchResults(const QString &rawQuery)
{
    const QString query = rawQuery.trimmed();
    if (query.isEmpty()) {
        rebuildSidebar();
        return;
    }
    m_sidebar->blockSignals(true);
    m_sidebar->clear();
    for (const auto &descriptor : RedbeamSettingsService::instance()->descriptors()) {
        QStringList haystack{descriptor.title, descriptor.description, descriptor.id, descriptor.categoryId};
        haystack.append(descriptor.searchAliases);
        if (!haystack.join(QLatin1Char(' ')).contains(query, Qt::CaseInsensitive)) continue;
        auto *item = new QListWidgetItem(descriptor.title, m_sidebar);
        item->setToolTip(descriptor.description);
        item->setData(CategoryRole, descriptor.categoryId);
        item->setData(SettingRole, descriptor.id);
    }
    m_sidebar->blockSignals(false);
    if (m_sidebar->count() > 0) m_sidebar->setCurrentRow(0);
}

void RedbeamSettingsPage::activateSidebarItem(int row)
{
    if (row < 0) return;
    const QListWidgetItem *item = m_sidebar->item(row);
    if (!item) return;
    openSetting(item->data(CategoryRole).toString(), item->data(SettingRole).toString());
}

void RedbeamSettingsPage::openSetting(const QString &categoryId, const QString &settingId)
{
    const QString category = m_pageByCategory.contains(categoryId) ? categoryId : QStringLiteral("general");
    m_currentCategory = category;
    m_pages->setCurrentWidget(m_pageByCategory.value(category));
    if (m_search->text().isEmpty()) {
        for (int row = 0; row < m_sidebar->count(); ++row) {
            if (m_sidebar->item(row)->data(CategoryRole).toString() == category) {
                m_sidebar->blockSignals(true);
                m_sidebar->setCurrentRow(row);
                m_sidebar->blockSignals(false);
                break;
            }
        }
    }
    if (!settingId.isEmpty() && m_rowBySetting.contains(settingId)) {
        QPointer<QFrame> row = m_rowBySetting.value(settingId);
        QPointer<QScrollArea> scroll = m_scrollByCategory.value(category);
        QTimer::singleShot(0, this, [row, scroll] {
            if (!row || !scroll) return;
            scroll->ensureWidgetVisible(row, 0, 70);
            row->setProperty("searchHighlight", true);
            row->style()->unpolish(row);
            row->style()->polish(row);
            QTimer::singleShot(1400, row, [row] {
                if (!row) return;
                row->setProperty("searchHighlight", false);
                row->style()->unpolish(row);
                row->style()->polish(row);
            });
        });
    }
}

void RedbeamSettingsPage::syncControl(const QString &settingId)
{
    QWidget *widget = m_controlBySetting.value(settingId);
    const auto *descriptor = RedbeamSettingsService::instance()->descriptor(settingId);
    if (!widget || !descriptor || descriptor->type == RedbeamSettingType::Action) return;
    m_syncingControl = true;
    const QVariant value = RedbeamSettingsService::instance()->value(settingId);
    if (auto *check = qobject_cast<QCheckBox *>(widget)) check->setChecked(value.toBool());
    else if (auto *spin = qobject_cast<QSpinBox *>(widget)) spin->setValue(value.toInt());
    else if (auto *edit = qobject_cast<QLineEdit *>(widget)) edit->setText(value.toString());
    else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
        const int index = combo->findData(value);
        if (index >= 0) combo->setCurrentIndex(index);
        else if (combo->isEditable()) combo->setEditText(value.toString());
    } else if (settingId == QLatin1String("takeoff.favoritePresets")) {
        auto *button = qobject_cast<QToolButton *>(widget);
        if (button && button->menu()) {
            const QStringList selectedIds = value.toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
            const QSet<QString> selected(selectedIds.cbegin(), selectedIds.cend());
            int count = 0;
            for (QAction *action : button->menu()->actions()) {
                const bool checked = selected.contains(action->data().toString());
                action->setChecked(checked);
                if (checked) ++count;
            }
            button->setText(i18np("%1 favorite", "%1 favorites", count));
        }
    } else if (auto *button = qobject_cast<QPushButton *>(widget); descriptor->type == RedbeamSettingType::Color && button) {
        const QColor color(value.toString());
        button->setText(color.name(QColor::HexRgb).toUpper());
        button->setStyleSheet(QStringLiteral("QPushButton { border-left: 22px solid %1; }").arg(color.name()));
    }
    m_syncingControl = false;
}

void RedbeamSettingsPage::writeControlValue(const QString &settingId, const QVariant &value)
{
    QString error;
    if (!RedbeamSettingsService::instance()->setValue(settingId, value, &error)) {
        syncControl(settingId);
        showInlineError(error);
        return;
    }
    m_error->setVisible(false);
}

void RedbeamSettingsPage::showInlineError(const QString &message)
{
    m_error->setText(message);
    m_error->setVisible(true);
    m_error->setFocus(Qt::OtherFocusReason);
}

void RedbeamSettingsPage::refreshProviderControls()
{
    if (!m_providerAuth) return;
    const QString provider = RedbeamSettingsService::instance()->value(QStringLiteral("agent.provider")).toString();
    RedbeamProviderManager::instance()->setActiveProviderId(provider);
    m_providerAuth->blockSignals(true);
    m_providerAuth->clear();
    if (provider == QLatin1String("codex")) {
        m_providerAuth->addItem(i18n("ChatGPT sign-in"), QStringLiteral("chatgpt"));
        m_providerAuth->addItem(i18n("OpenAI API key"), QStringLiteral("apiKey"));
    } else {
        m_providerAuth->addItem(i18n("Anthropic API key"), QStringLiteral("apiKey"));
    }
    m_providerAuth->blockSignals(false);
    m_providerSecret->setVisible(m_providerAuth->currentData().toString() == QLatin1String("apiKey"));
    if (m_initializeProvider) {
        RedbeamProviderManager::instance()->refreshAuthentication();
        RedbeamProviderManager::instance()->listModels();
    } else if (m_providerStatus) {
        m_providerStatus->setText(i18n("Provider status is checked when Settings opens in REDBEAM."));
    }
}

void RedbeamSettingsPage::handleExplicitAction(const QString &settingId)
{
    if (settingId == QLatin1String("files.supportedFormats")) {
        QMessageBox::information(this, i18n("Official viewer formats"), i18n("REDBEAM opens PDF, PNG, JPEG, and TIFF. Unsupported project references remain visible and open in their Windows default application."));
    } else if (settingId == QLatin1String("agent.authentication")) {
        if (m_providerPanel) {
            m_scrollByCategory.value(QStringLiteral("agent"))->ensureWidgetVisible(m_providerPanel);
            m_providerAuth->setFocus();
        }
    } else if (settingId == QLatin1String("agent.connectionStatus")) {
        RedbeamProviderManager::instance()->refreshAuthentication();
    } else if (settingId == QLatin1String("accessibility.windowsScaling")) {
        QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:display")));
    } else if (settingId == QLatin1String("shortcuts.commandTable")) {
        if (m_shortcutSearch) m_shortcutSearch->setFocus();
    } else if (settingId == QLatin1String("shortcuts.resetAll")) {
        resetAllShortcuts();
    } else if (settingId == QLatin1String("advanced.resetAll")) {
        if (QMessageBox::question(this,
                                  i18n("Reset all preferences"),
                                  i18n("Restore every application preference and shortcut to its REDBEAM default? Projects, recent projects, credentials, and project data will not be deleted."))
            != QMessageBox::Yes) return;
        QString error;
        if (!RedbeamSettingsService::instance()->resetAll(&error)) showInlineError(error);
        else {
            for (auto iterator = m_defaultShortcuts.cbegin(); iterator != m_defaultShortcuts.cend(); ++iterator) {
                if (QAction *action = shortcutAction(iterator.key())) action->setShortcuts(iterator.value());
            }
            refreshShortcutTable();
        }
    } else if (settingId == QLatin1String("about.systemInformation")) {
        QGuiApplication::clipboard()->setText(systemInformation());
    } else if (settingId == QLatin1String("about.openLogs")) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(RedbeamDiagnostics::logDirectoryPath()));
    } else if (settingId == QLatin1String("about.runDiagnostics")) {
        RedbeamDiagnostics::writeEvent(QStringLiteral("diagnostics"), QStringLiteral("manual diagnostics requested; %1").arg(systemInformation().replace(QLatin1Char('\n'), QStringLiteral(" | "))));
        if (m_providerStatus) RedbeamProviderManager::instance()->refreshAuthentication();
        QMessageBox::information(this, i18n("Diagnostics complete"), i18n("A fresh, credential-free diagnostic snapshot was written to the REDBEAM log."));
    } else if (settingId == QLatin1String("about.licenses")) {
        QString path = QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("licenses"), QStandardPaths::LocateDirectory);
        if (path.isEmpty()) path = QFileInfo(QCoreApplication::applicationDirPath() + QStringLiteral("/../share/licenses")).absoluteFilePath();
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void RedbeamSettingsPage::setActionCollections(const QList<KActionCollection *> &collections)
{
    m_actionCollections = collections;
    auto *service = RedbeamSettingsService::instance();
    for (KActionCollection *collection : m_actionCollections) {
        if (!collection) continue;
        for (QAction *action : collection->actions()) {
            if (!action || action->objectName().isEmpty() || action->text().isEmpty()) continue;
            const QString id = action->objectName();
            if (!m_defaultShortcuts.contains(id)) {
                const QStringList storedDefaults = action->property("redbeamDefaultShortcuts").toStringList();
                QList<QKeySequence> defaults;
                for (const QString &sequence : storedDefaults) {
                    defaults.append(QKeySequence::fromString(sequence, QKeySequence::PortableText));
                }
                m_defaultShortcuts.insert(id, storedDefaults.isEmpty() ? action->shortcuts() : defaults);
            }
            const QString override = service->shortcutOverride(id);
            if (!override.isNull()) action->setShortcut(QKeySequence::fromString(override, QKeySequence::PortableText));
        }
    }
    refreshShortcutTable();
}

QAction *RedbeamSettingsPage::shortcutAction(const QString &commandId) const
{
    for (KActionCollection *collection : m_actionCollections) {
        if (!collection) continue;
        if (QAction *action = collection->action(commandId)) return action;
    }
    return nullptr;
}

void RedbeamSettingsPage::refreshShortcutTable()
{
    if (!m_shortcutTable) return;
    const QString selectedId = m_shortcutTable->currentItem() ? m_shortcutTable->currentItem()->data(0, CommandRole).toString() : QString();
    m_shortcutTable->clear();
    QSet<QString> seen;
    auto *service = RedbeamSettingsService::instance();
    for (KActionCollection *collection : m_actionCollections) {
        if (!collection) continue;
        for (QAction *action : collection->actions()) {
            if (!action || action->objectName().isEmpty() || action->text().isEmpty() || seen.contains(action->objectName())) continue;
            seen.insert(action->objectName());
            auto *item = new QTreeWidgetItem(m_shortcutTable);
            item->setText(0, action->text().remove(QLatin1Char('&')));
            item->setText(1, action->shortcut().toString(QKeySequence::NativeText));
            item->setText(2, service->shortcutOverride(action->objectName()).isNull() ? i18n("Default") : i18n("Override"));
            item->setData(0, CommandRole, action->objectName());
            if (action->objectName() == selectedId) m_shortcutTable->setCurrentItem(item);
        }
    }
    m_shortcutTable->sortItems(0, Qt::AscendingOrder);
    if (!m_shortcutTable->currentItem() && m_shortcutTable->topLevelItemCount() > 0) m_shortcutTable->setCurrentItem(m_shortcutTable->topLevelItem(0));
}

void RedbeamSettingsPage::applySelectedShortcut()
{
    QTreeWidgetItem *item = m_shortcutTable ? m_shortcutTable->currentItem() : nullptr;
    if (!item || !m_shortcutEditor) return;
    const QString id = item->data(0, CommandRole).toString();
    QAction *selectedAction = shortcutAction(id);
    if (!selectedAction) return;
    const QKeySequence sequence = m_shortcutEditor->keySequence();
    for (KActionCollection *collection : m_actionCollections) {
        if (!collection) continue;
        for (QAction *action : collection->actions()) {
            if (!action || action == selectedAction || sequence.isEmpty()) continue;
            if (action->shortcuts().contains(sequence)) {
                m_shortcutConflict->setText(i18n("%1 is already assigned to %2.", sequence.toString(QKeySequence::NativeText), action->text().remove(QLatin1Char('&'))));
                m_shortcutConflict->setVisible(true);
                return;
            }
        }
    }
    QString error;
    if (!RedbeamSettingsService::instance()->setShortcutOverride(id, sequence.toString(QKeySequence::PortableText), &error)) {
        showInlineError(error);
        return;
    }
    selectedAction->setShortcut(sequence);
    m_shortcutConflict->setVisible(false);
    refreshShortcutTable();
}

void RedbeamSettingsPage::resetSelectedShortcut()
{
    QTreeWidgetItem *item = m_shortcutTable ? m_shortcutTable->currentItem() : nullptr;
    if (!item) return;
    const QString id = item->data(0, CommandRole).toString();
    QString error;
    if (!RedbeamSettingsService::instance()->resetShortcutOverride(id, &error)) {
        showInlineError(error);
        return;
    }
    if (QAction *action = shortcutAction(id)) action->setShortcuts(m_defaultShortcuts.value(id));
    refreshShortcutTable();
}

void RedbeamSettingsPage::resetAllShortcuts()
{
    if (QMessageBox::question(this, i18n("Reset keyboard shortcuts"), i18n("Remove every keyboard shortcut override and restore REDBEAM defaults?")) != QMessageBox::Yes) return;
    QString error;
    const QStringList ids = RedbeamSettingsService::instance()->shortcutOverrideIds();
    for (const QString &id : ids) {
        if (!RedbeamSettingsService::instance()->resetShortcutOverride(id, &error)) {
            showInlineError(error);
            return;
        }
    }
    for (auto iterator = m_defaultShortcuts.cbegin(); iterator != m_defaultShortcuts.cend(); ++iterator) {
        if (QAction *action = shortcutAction(iterator.key())) action->setShortcuts(iterator.value());
    }
    refreshShortcutTable();
}

QString RedbeamSettingsPage::systemInformation() const
{
    return i18n("REDBEAM %1\nArchitecture: %2\nOperating system: %3\nQt: %4\nSettings schema: %5\nSupported formats: PDF, PNG, JPEG, TIFF",
                QCoreApplication::applicationVersion().isEmpty() ? QStringLiteral("development build") : QCoreApplication::applicationVersion(),
                QSysInfo::currentCpuArchitecture(),
                QSysInfo::prettyProductName(),
                QString::fromLatin1(qVersion()),
                RedbeamSettingsService::instance()->schemaVersion());
}
