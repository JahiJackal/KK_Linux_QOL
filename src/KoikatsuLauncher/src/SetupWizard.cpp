#include "SetupWizard.h"
#include "DesktopInstaller.h"
#include "StyleSheet.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>

static void setWizardPill(QLabel* label, const QString& text, const QString& kind) {
    label->setText(text);
    label->setProperty("pill", kind);
    label->style()->unpolish(label);
    label->style()->polish(label);
}

SetupWizard::SetupWizard(
    const GameInstallation& game,
    const AppConfig& config,
    const SetupSettings& setup,
    QWidget* parent)
    : QDialog(parent)
    , m_wineManager(new WineManager(this))
    , m_game(game)
    , m_config(config)
    , m_setup(setup) {
    setWindowTitle(QStringLiteral("Koikatsu Linux Setup Wizard"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/koikatsu-launcher.svg")));
    setModal(true);
    setMinimumSize(620, 540);
    resize(650, 580);
    setStyleSheet(appStyleSheet());

    buildUi();

    connect(m_wineManager, &WineManager::setupLog, this, [this](const QString& line) {
        m_logView->appendPlainText(line);
    });
    connect(m_wineManager, &WineManager::setupProgress, this, [this](int pct, const QString& stage) {
        m_progressBar->setValue(pct);
        m_stageLabel->setText(stage);
    });
    connect(m_wineManager, &WineManager::setupFinished, this, [this](bool ok, const QString& summary) {
        m_installSucceeded = ok;
        m_stageLabel->setText(summary);
        if (ok) {
            m_config.enableDxvk = true;
            m_config.enableBepInEx = true;
            m_config.setupCompleted = true;
            m_config.save();
            populateSummary();
            goToPage(4);
        } else {
            m_backBtn->setEnabled(true);
            m_nextBtn->setText(QStringLiteral("Retry Setup"));
            m_nextBtn->setEnabled(true);
            m_skipBtn->setVisible(true);
            m_skipBtn->setText(QStringLiteral("Close"));
        }
    });

    refreshDetectedGame(m_game.directory);
    syncPreferencesFromState();
    goToPage(0);
}

SetupWizard::~SetupWizard() = default;

void SetupWizard::closeEvent(QCloseEvent* event) {
    if (m_wineManager->isSetupRunning()) {
        const auto reply = QMessageBox::question(
            this,
            QStringLiteral("Cancel Setup?"),
            QStringLiteral("Setup is currently in progress. Cancel and close the wizard?"));
        if (reply != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        m_wineManager->cancelSetup();
    }
    QDialog::closeEvent(event);
}

void SetupWizard::buildUi() {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(18, 16, 18, 16);
    rootLayout->setSpacing(14);

    // Step indicator bar
    auto* stepRow = new QHBoxLayout();
    stepRow->setSpacing(6);
    const QStringList stepNames = {
        QStringLiteral("1. Welcome"),
        QStringLiteral("2. Wine & DXVK"),
        QStringLiteral("3. Preferences"),
        QStringLiteral("4. Install"),
        QStringLiteral("5. Done")
    };
    for (const QString& name : stepNames) {
        auto* pill = new QLabel(name, this);
        pill->setAlignment(Qt::AlignCenter);
        m_stepPills.append(pill);
        stepRow->addWidget(pill, 1);
    }
    rootLayout->addLayout(stepRow);

    // Stacked pages
    m_stack = new QStackedWidget(this);
    m_stack->addWidget(buildWelcomePage());
    m_stack->addWidget(buildWineDxvkPage());
    m_stack->addWidget(buildPreferencesPage());
    m_stack->addWidget(buildProgressPage());
    m_stack->addWidget(buildDonePage());
    rootLayout->addWidget(m_stack, 1);

    // Navigation footer
    auto* footer = new QHBoxLayout();
    footer->setSpacing(10);

    m_skipBtn = new QPushButton(QStringLiteral("Skip Setup"), this);
    connect(m_skipBtn, &QPushButton::clicked, this, [this]() {
        if (m_wineManager->isSetupRunning()) {
            m_wineManager->cancelSetup();
            return;
        }
        m_skipped = true;
        m_config.setupCompleted = true;
        if (m_game.isValid()) {
            m_config.gameDir = m_game.directory;
            m_config.save();
        }
        reject();
    });

    m_backBtn = new QPushButton(QStringLiteral("←  Back"), this);
    connect(m_backBtn, &QPushButton::clicked, this, [this]() {
        const int cur = m_stack->currentIndex();
        if (cur > 0 && !m_wineManager->isSetupRunning()) {
            goToPage(cur - 1);
        }
    });

    m_nextBtn = new QPushButton(QStringLiteral("Next  →"), this);
    m_nextBtn->setObjectName(QStringLiteral("setupPrimaryBtn"));
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() {
        const int cur = m_stack->currentIndex();
        if (cur == 0) {
            refreshPrefixStatus();
            goToPage(1);
        } else if (cur == 1) {
            goToPage(2);
        } else if (cur == 2) {
            goToPage(3);
            startInstall();
        } else if (cur == 3 && !m_wineManager->isSetupRunning()) {
            startInstall();
        } else if (cur == 4) {
            accept();
        }
    });

    footer->addWidget(m_skipBtn);
    footer->addStretch();
    footer->addWidget(m_backBtn);
    footer->addWidget(m_nextBtn);
    rootLayout->addLayout(footer);
}

QWidget* SetupWizard::buildWelcomePage() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(14);

    auto* headline = new QLabel(QStringLiteral("Welcome to Koikatsu Linux Setup"), page);
    headline->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 700; color: #ffffff;"));
    auto* sub = new QLabel(QStringLiteral(
        "This guided installer will set up an ideal Wine environment for Koikatsu on Linux — "
        "including DXVK (Vulkan), BepInEx mod support, CJK fonts, resolution, and Start Menu shortcuts."), page);
    sub->setWordWrap(true);
    sub->setObjectName(QStringLiteral("mutedLabel"));

    layout->addWidget(headline);
    layout->addWidget(sub);

    // Detected Game Card
    auto* gameCard = new QFrame(page);
    gameCard->setObjectName(QStringLiteral("card"));
    auto* gLayout = new QHBoxLayout(gameCard);
    gLayout->setContentsMargins(16, 14, 16, 14);
    gLayout->setSpacing(14);

    m_welcomeIcon = new QLabel(gameCard);
    m_welcomeIcon->setFixedSize(54, 54);
    m_welcomeIcon->setScaledContents(true);

    auto* gText = new QVBoxLayout();
    gText->setSpacing(4);
    m_welcomeTitle = new QLabel(QStringLiteral("Detecting Koikatsu..."), gameCard);
    m_welcomeTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #ffffff;"));
    m_welcomePath = new QLabel(gameCard);
    m_welcomePath->setObjectName(QStringLiteral("mutedLabel"));
    m_welcomePath->setWordWrap(true);
    m_welcomeDetails = new QLabel(gameCard);
    m_welcomeDetails->setStyleSheet(QStringLiteral("font-size: 12px; color: #7cb3ff;"));

    gText->addWidget(m_welcomeTitle);
    gText->addWidget(m_welcomePath);
    gText->addWidget(m_welcomeDetails);

    auto* browseBtn = new QPushButton(QStringLiteral("Change Folder..."), gameCard);
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString start = m_game.directory.isEmpty() ? QDir::homePath() : m_game.directory;
        const QString chosen = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Koikatsu Folder"), start);
        if (!chosen.isEmpty()) {
            refreshDetectedGame(chosen);
            syncPreferencesFromState();
            goToPage(0);
        }
    });

    gLayout->addWidget(m_welcomeIcon);
    gLayout->addLayout(gText, 1);
    gLayout->addWidget(browseBtn, 0, Qt::AlignVCenter);
    layout->addWidget(gameCard);

    // System Check Card
    auto* sysCard = new QFrame(page);
    sysCard->setObjectName(QStringLiteral("card"));
    auto* sGrid = new QGridLayout(sysCard);
    sGrid->setContentsMargins(16, 14, 16, 14);
    sGrid->setHorizontalSpacing(14);
    sGrid->setVerticalSpacing(8);
    sGrid->setColumnStretch(1, 1);

    auto* secSys = new QLabel(QStringLiteral("LINUX SYSTEM CHECK"), sysCard);
    secSys->setObjectName(QStringLiteral("sectionTitle"));
    sGrid->addWidget(secSys, 0, 0, 1, 2);

    auto addCheckRow = [&](int row, const QString& k, QLabel*& outLbl) {
        auto* kl = new QLabel(k, sysCard);
        kl->setObjectName(QStringLiteral("mutedLabel"));
        outLbl = new QLabel(QStringLiteral("Checking..."), sysCard);
        sGrid->addWidget(kl, row, 0);
        sGrid->addWidget(outLbl, row, 1);
    };
    addCheckRow(1, QStringLiteral("Wine Runtime:"), m_sysWineLabel);
    addCheckRow(2, QStringLiteral("Vulkan & Sync:"), m_sysVulkanLabel);
    addCheckRow(3, QStringLiteral("Display Server:"), m_sysSessionLabel);

    layout->addWidget(sysCard);
    layout->addStretch();
    return page;
}

QWidget* SetupWizard::buildWineDxvkPage() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(12);

    auto* headline = new QLabel(QStringLiteral("Wine Prefix & DXVK"), page);
    headline->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #ffffff;"));
    auto* sub = new QLabel(QStringLiteral("Choose where Koikatsu's Wine environment should live and which components to install."), page);
    sub->setObjectName(QStringLiteral("mutedLabel"));
    layout->addWidget(headline);
    layout->addWidget(sub);

    // Prefix Card
    auto* prefixCard = new QFrame(page);
    prefixCard->setObjectName(QStringLiteral("card"));
    auto* pLayout = new QVBoxLayout(prefixCard);
    pLayout->setContentsMargins(16, 14, 16, 14);
    pLayout->setSpacing(8);

    auto* pHeader = new QHBoxLayout();
    auto* secPrefix = new QLabel(QStringLiteral("WINE PREFIX LOCATION"), prefixCard);
    secPrefix->setObjectName(QStringLiteral("sectionTitle"));
    m_dxvkStatusPill = new QLabel(QStringLiteral("Checking..."), prefixCard);
    pHeader->addWidget(secPrefix);
    pHeader->addStretch();
    pHeader->addWidget(m_dxvkStatusPill);
    pLayout->addLayout(pHeader);

    m_prefixDedicatedRadio = new QRadioButton(QStringLiteral("Dedicated Koikatsu prefix (Recommended — clean & isolated)"), prefixCard);
    m_prefixSystemRadio = new QRadioButton(QStringLiteral("System default Wine prefix (~/.wine)"), prefixCard);
    m_prefixCustomRadio = new QRadioButton(QStringLiteral("Custom Wine prefix:"), prefixCard);

    auto* customRow = new QHBoxLayout();
    customRow->setContentsMargins(24, 0, 0, 0);
    m_customPrefixEdit = new QLineEdit(prefixCard);
    m_customPrefixEdit->setPlaceholderText(QStringLiteral("/path/to/wineprefix"));
    m_customPrefixBrowseBtn = new QPushButton(QStringLiteral("Browse..."), prefixCard);
    connect(m_customPrefixBrowseBtn, &QPushButton::clicked, this, [this]() {
        const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Wine Prefix"), QDir::homePath());
        if (!d.isEmpty()) {
            m_customPrefixEdit->setText(d);
            m_prefixCustomRadio->setChecked(true);
            refreshPrefixStatus();
        }
    });
    customRow->addWidget(m_customPrefixEdit, 1);
    customRow->addWidget(m_customPrefixBrowseBtn);

    m_prefixInfoLabel = new QLabel(prefixCard);
    m_prefixInfoLabel->setObjectName(QStringLiteral("mutedLabel"));
    m_prefixInfoLabel->setWordWrap(true);

    auto onPrefixToggle = [this]() {
        if (m_updatingUi) return;
        const bool isCustom = m_prefixCustomRadio->isChecked();
        m_customPrefixEdit->setEnabled(isCustom);
        m_customPrefixBrowseBtn->setEnabled(isCustom);
        refreshPrefixStatus();
    };
    connect(m_prefixDedicatedRadio, &QRadioButton::toggled, this, onPrefixToggle);
    connect(m_prefixSystemRadio, &QRadioButton::toggled, this, onPrefixToggle);
    connect(m_prefixCustomRadio, &QRadioButton::toggled, this, onPrefixToggle);
    connect(m_customPrefixEdit, &QLineEdit::editingFinished, this, onPrefixToggle);

    pLayout->addWidget(m_prefixDedicatedRadio);
    pLayout->addWidget(m_prefixSystemRadio);
    pLayout->addWidget(m_prefixCustomRadio);
    pLayout->addLayout(customRow);
    pLayout->addWidget(m_prefixInfoLabel);
    layout->addWidget(prefixCard);

    // Components Card
    auto* compCard = new QFrame(page);
    compCard->setObjectName(QStringLiteral("card"));
    auto* cLayout = new QVBoxLayout(compCard);
    cLayout->setContentsMargins(16, 14, 16, 14);
    cLayout->setSpacing(9);

    auto* secComp = new QLabel(QStringLiteral("INSTALLER COMPONENTS"), compCard);
    secComp->setObjectName(QStringLiteral("sectionTitle"));
    cLayout->addWidget(secComp);

    m_optInitPrefix = new QCheckBox(QStringLiteral("Initialize / update 64-bit Wine prefix (Windows 10 mode)"), compCard);
    m_optInstallDxvk = new QCheckBox(QStringLiteral("Download & install latest DXVK (Direct3D 9/10/11 → Vulkan)"), compCard);
    m_optRegisterOverrides = new QCheckBox(QStringLiteral("Register DXVK, BepInEx (winhttp=n,b) & Wayland driver overrides"), compCard);
    m_optLinkFonts = new QCheckBox(QStringLiteral("Link system Latin & Japanese (CJK) fonts (prevents missing text)"), compCard);

    m_optInitPrefix->setChecked(true);
    m_optInstallDxvk->setChecked(true);
    m_optRegisterOverrides->setChecked(true);
    m_optLinkFonts->setChecked(true);

    cLayout->addWidget(m_optInitPrefix);
    cLayout->addWidget(m_optInstallDxvk);
    cLayout->addWidget(m_optRegisterOverrides);
    cLayout->addWidget(m_optLinkFonts);
    layout->addWidget(compCard);

    layout->addStretch();
    return page;
}

QWidget* SetupWizard::buildPreferencesPage() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);

    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 4, 4);
    layout->setSpacing(12);

    auto* headline = new QLabel(QStringLiteral("Display, Console & Shortcuts"), page);
    headline->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #ffffff;"));
    auto* sub = new QLabel(QStringLiteral("Customize how Koikatsu opens and whether to add Start Menu shortcuts."), page);
    sub->setObjectName(QStringLiteral("mutedLabel"));
    layout->addWidget(headline);
    layout->addWidget(sub);

    // Display & Language Card
    auto* dispCard = new QFrame(page);
    dispCard->setObjectName(QStringLiteral("card"));
    auto* dLayout = new QVBoxLayout(dispCard);
    dLayout->setContentsMargins(16, 14, 16, 14);
    dLayout->setSpacing(10);

    auto* secDisp = new QLabel(QStringLiteral("DISPLAY & LANGUAGE"), dispCard);
    secDisp->setObjectName(QStringLiteral("sectionTitle"));
    dLayout->addWidget(secDisp);

    auto* segFrame = new QFrame(dispCard);
    segFrame->setObjectName(QStringLiteral("segmentedGroup"));
    auto* segLayout = new QHBoxLayout(segFrame);
    segLayout->setContentsMargins(4, 4, 4, 4);
    segLayout->setSpacing(4);

    m_modeWindowedBtn = new QPushButton(QStringLiteral("Windowed"), segFrame);
    m_modeWindowedBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_modeWindowedBtn->setCheckable(true);
    m_modeBorderlessBtn = new QPushButton(QStringLiteral("Borderless"), segFrame);
    m_modeBorderlessBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_modeBorderlessBtn->setCheckable(true);
    m_modeFullscreenBtn = new QPushButton(QStringLiteral("Fullscreen"), segFrame);
    m_modeFullscreenBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_modeFullscreenBtn->setCheckable(true);

    auto selectMode = [this](int m) {
        m_modeWindowedBtn->setChecked(m == 0);
        m_modeBorderlessBtn->setChecked(m == 1);
        m_modeFullscreenBtn->setChecked(m == 2);
    };
    connect(m_modeWindowedBtn, &QPushButton::clicked, this, [selectMode]() { selectMode(0); });
    connect(m_modeBorderlessBtn, &QPushButton::clicked, this, [selectMode]() { selectMode(1); });
    connect(m_modeFullscreenBtn, &QPushButton::clicked, this, [selectMode]() { selectMode(2); });

    segLayout->addWidget(m_modeWindowedBtn, 1);
    segLayout->addWidget(m_modeBorderlessBtn, 1);
    segLayout->addWidget(m_modeFullscreenBtn, 1);
    dLayout->addWidget(segFrame);

    auto* rlGrid = new QGridLayout();
    rlGrid->setHorizontalSpacing(10);
    rlGrid->setVerticalSpacing(8);
    rlGrid->setColumnStretch(1, 1);
    rlGrid->addWidget(new QLabel(QStringLiteral("Resolution"), dispCard), 0, 0);
    m_resCombo = new QComboBox(dispCard);
    populateResolutions();
    rlGrid->addWidget(m_resCombo, 0, 1);

    rlGrid->addWidget(new QLabel(QStringLiteral("Game Language"), dispCard), 1, 0);
    m_langCombo = new QComboBox(dispCard);
    rlGrid->addWidget(m_langCombo, 1, 1);

    rlGrid->addWidget(new QLabel(QStringLiteral("BepInEx Console"), dispCard), 2, 0);
    m_consoleCombo = new QComboBox(dispCard);
    m_consoleCombo->addItem(QStringLiteral("Native Linux Terminal (Recommended)"), QStringLiteral("terminal"));
    m_consoleCombo->addItem(QStringLiteral("Hidden (No Console Window)"), QStringLiteral("hidden"));
    m_consoleCombo->addItem(QStringLiteral("Wine Console (Original)"), QStringLiteral("wine"));
    rlGrid->addWidget(m_consoleCombo, 2, 1);
    dLayout->addLayout(rlGrid);

    auto* backendRow = new QHBoxLayout();
    m_waylandCheck = new QCheckBox(QStringLiteral("Native Wine Wayland (fixes mixed-DPI scaling)"), dispCard);
    m_gamescopeCheck = new QCheckBox(QStringLiteral("Use Gamescope"), dispCard);
    connect(m_waylandCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (on && m_gamescopeCheck->isChecked()) m_gamescopeCheck->setChecked(false);
    });
    connect(m_gamescopeCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (on && m_waylandCheck->isChecked()) m_waylandCheck->setChecked(false);
    });
    backendRow->addWidget(m_waylandCheck);
    backendRow->addStretch();
    backendRow->addWidget(m_gamescopeCheck);
    dLayout->addLayout(backendRow);

    layout->addWidget(dispCard);

    // Start Menu Shortcuts Card
    auto* shortCard = new QFrame(page);
    shortCard->setObjectName(QStringLiteral("card"));
    auto* scLayout = new QVBoxLayout(shortCard);
    scLayout->setContentsMargins(16, 14, 16, 14);
    scLayout->setSpacing(8);

    auto* secShort = new QLabel(QStringLiteral("START MENU SHORTCUTS (.DESKTOP)"), shortCard);
    secShort->setObjectName(QStringLiteral("sectionTitle"));
    scLayout->addWidget(secShort);

    m_optShortcutsMaster = new QCheckBox(QStringLiteral("Install Start Menu shortcuts in ~/.local/share/applications"), shortCard);
    m_optShortcutsMaster->setChecked(true);
    scLayout->addWidget(m_optShortcutsMaster);

    auto* subShort = new QVBoxLayout();
    subShort->setContentsMargins(24, 0, 0, 0);
    subShort->setSpacing(6);
    m_optShortcutLauncher = new QCheckBox(QStringLiteral("Koikatsu Launcher shortcut"), shortCard);
    m_optShortcutGame = new QCheckBox(QStringLiteral("Direct Game shortcut (launches with DXVK & Wine settings)"), shortCard);
    m_optShortcutStudio = new QCheckBox(QStringLiteral("Direct CharaStudio shortcut"), shortCard);
    m_optShortcutLauncher->setChecked(true);
    m_optShortcutGame->setChecked(true);
    m_optShortcutStudio->setChecked(true);
    subShort->addWidget(m_optShortcutLauncher);
    subShort->addWidget(m_optShortcutGame);
    subShort->addWidget(m_optShortcutStudio);
    scLayout->addLayout(subShort);

    connect(m_optShortcutsMaster, &QCheckBox::toggled, this, [this](bool enabled) {
        m_optShortcutLauncher->setEnabled(enabled);
        m_optShortcutGame->setEnabled(enabled && m_game.hasMainExe());
        m_optShortcutStudio->setEnabled(enabled && m_game.hasStudioExe());
    });

    layout->addWidget(shortCard);
    layout->addStretch();

    scroll->setWidget(page);
    return scroll;
}

QWidget* SetupWizard::buildProgressPage() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(12);

    auto* headline = new QLabel(QStringLiteral("Setting Up Koikatsu for Linux..."), page);
    headline->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #ffffff;"));
    m_stageLabel = new QLabel(QStringLiteral("Preparing setup tasks..."), page);
    m_stageLabel->setObjectName(QStringLiteral("mutedLabel"));

    m_progressBar = new QProgressBar(page);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setFixedHeight(18);

    m_logView = new QPlainTextEdit(page);
    m_logView->setObjectName(QStringLiteral("logView"));
    m_logView->setReadOnly(true);

    layout->addWidget(headline);
    layout->addWidget(m_stageLabel);
    layout->addWidget(m_progressBar);
    layout->addWidget(m_logView, 1);
    return page;
}

QWidget* SetupWizard::buildDonePage() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 12, 0, 0);
    layout->setSpacing(14);

    m_doneTitle = new QLabel(QStringLiteral("✓  Koikatsu is Ready on Linux!"), page);
    m_doneTitle->setStyleSheet(QStringLiteral("font-size: 21px; font-weight: 700; color: #4ade80;"));

    auto* card = new QFrame(page);
    card->setObjectName(QStringLiteral("card"));
    auto* cLayout = new QVBoxLayout(card);
    cLayout->setContentsMargins(18, 16, 18, 16);
    cLayout->setSpacing(10);

    auto* secSum = new QLabel(QStringLiteral("SETUP SUMMARY"), card);
    secSum->setObjectName(QStringLiteral("sectionTitle"));
    m_doneSummary = new QLabel(card);
    m_doneSummary->setWordWrap(true);
    m_doneSummary->setStyleSheet(QStringLiteral("font-size: 13px; color: #dce2ef; line-height: 1.5;"));
    cLayout->addWidget(secSum);
    cLayout->addWidget(m_doneSummary);

    m_doneLaunchGameBtn = new QPushButton(QStringLiteral("▶  Launch Koikatsu Now"), page);
    m_doneLaunchGameBtn->setObjectName(QStringLiteral("launchGameBtn"));
    m_doneLaunchGameBtn->setMinimumHeight(48);
    connect(m_doneLaunchGameBtn, &QPushButton::clicked, this, [this]() {
        m_launchGameAfterClose = true;
        accept();
    });

    layout->addWidget(m_doneTitle);
    layout->addWidget(card);
    layout->addWidget(m_doneLaunchGameBtn);
    layout->addStretch();
    return page;
}

void SetupWizard::updateStepIndicators(int activeIndex) {
    for (int i = 0; i < m_stepPills.size(); ++i) {
        QLabel* pill = m_stepPills[i];
        const QString state = (i < activeIndex)
                                  ? QStringLiteral("done")
                                  : (i == activeIndex ? QStringLiteral("active") : QStringLiteral("pending"));
        pill->setProperty("stepState", state);
        pill->style()->unpolish(pill);
        pill->style()->polish(pill);
    }
}

void SetupWizard::goToPage(int index) {
    m_stack->setCurrentIndex(index);
    updateStepIndicators(index);

    m_backBtn->setVisible(index == 1 || index == 2 || (index == 3 && !m_wineManager->isSetupRunning()));
    m_backBtn->setEnabled(index > 0 && !m_wineManager->isSetupRunning());

    if (index == 0) {
        m_skipBtn->setVisible(true);
        m_skipBtn->setText(QStringLiteral("Skip Setup"));
        m_nextBtn->setText(QStringLiteral("Get Started  →"));
        m_nextBtn->setEnabled(m_game.isValid());
    } else if (index == 1) {
        m_skipBtn->setVisible(true);
        m_skipBtn->setText(QStringLiteral("Skip Setup"));
        m_nextBtn->setText(QStringLiteral("Next: Preferences  →"));
        m_nextBtn->setEnabled(true);
    } else if (index == 2) {
        m_skipBtn->setVisible(true);
        m_skipBtn->setText(QStringLiteral("Skip Setup"));
        m_nextBtn->setText(QStringLiteral("⚡  Install & Configure"));
        m_nextBtn->setEnabled(m_wineStatus.wineFound);
    } else if (index == 3) {
        m_skipBtn->setVisible(true);
        m_skipBtn->setText(QStringLiteral("Cancel"));
        m_nextBtn->setText(QStringLiteral("Installing..."));
        m_nextBtn->setEnabled(false);
    } else if (index == 4) {
        m_skipBtn->setVisible(false);
        m_backBtn->setVisible(false);
        m_nextBtn->setText(QStringLiteral("Open Launcher"));
        m_nextBtn->setEnabled(true);
    }
}

void SetupWizard::refreshDetectedGame(const QString& dir) {
    m_game = GameDetector::detect(dir);
    m_config.gameDir = m_game.isValid() ? m_game.directory : dir;

    if (m_game.isValid()) {
        QPixmap px;
        if (!m_game.mainIconPath.isEmpty()) px.load(m_game.mainIconPath);
        if (px.isNull()) px = QIcon(QStringLiteral(":/icons/koikatsu-launcher.svg")).pixmap(54, 54);
        m_welcomeIcon->setPixmap(px);
        m_welcomeTitle->setText(m_game.displayName);
        m_welcomePath->setText(m_game.directory);

        QStringList found;
        if (m_game.hasMainExe()) found << m_game.mainExeName;
        if (m_game.hasStudioExe()) found << m_game.studioExeName;
        if (m_game.hasKKManager()) found << QStringLiteral("KKManager");
        if (m_game.hasBepInEx()) found << QStringLiteral("BepInEx");
        m_welcomeDetails->setText(QStringLiteral("Detected: ") + found.join(QStringLiteral("  •  ")));

        SetupXml::load(m_game.setupXmlPath(), m_setup);
        m_doneLaunchGameBtn->setText(QStringLiteral("▶  Launch %1 Now").arg(m_game.displayName));
        m_doneLaunchGameBtn->setVisible(m_game.hasMainExe());
    } else {
        m_welcomeIcon->setPixmap(QIcon(QStringLiteral(":/icons/koikatsu-launcher.svg")).pixmap(54, 54));
        m_welcomeTitle->setText(QStringLiteral("No Koikatsu Folder Selected"));
        m_welcomePath->setText(QStringLiteral("Select the folder containing KoikatsuSunshine.exe, Koikatu.exe, or CharaStudio.exe."));
        m_welcomeDetails->setText(QString());
        m_doneLaunchGameBtn->setVisible(false);
    }

    m_wineStatus = WineManager::inspect(m_config);
    m_sysWineLabel->setText(m_wineStatus.wineFound
                                ? QStringLiteral("✓  %1 (%2)").arg(m_wineStatus.wineVersion, m_wineStatus.winePath)
                                : QStringLiteral("✕  Wine not found in PATH — install Wine first"));
    m_sysWineLabel->setStyleSheet(m_wineStatus.wineFound ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #f87171;"));

    m_sysVulkanLabel->setText(m_wineStatus.vulkanIcdFound
                                  ? QStringLiteral("✓  Vulkan driver detected%1").arg(m_wineStatus.ntsyncAvailable ? QStringLiteral("  •  Kernel NTSync ready") : QString())
                                  : QStringLiteral("⚠  No Vulkan ICD found in /usr/share/vulkan/icd.d"));
    m_sysVulkanLabel->setStyleSheet(m_wineStatus.vulkanIcdFound ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #fbbf24;"));

    m_sysSessionLabel->setText(m_wineStatus.waylandSessionActive
                                   ? QStringLiteral("✓  Wayland session (Native Wine Wayland supported)")
                                   : QStringLiteral("✓  X11 session"));
    m_sysSessionLabel->setStyleSheet(QStringLiteral("color: #7cb3ff;"));

    m_updatingUi = true;
    m_prefixDedicatedRadio->setChecked(m_config.prefixMode == PrefixMode::Dedicated);
    m_prefixSystemRadio->setChecked(m_config.prefixMode == PrefixMode::SystemDefault);
    m_prefixCustomRadio->setChecked(m_config.prefixMode == PrefixMode::Custom);
    m_customPrefixEdit->setText(m_config.customPrefixPath);
    m_customPrefixEdit->setEnabled(m_config.prefixMode == PrefixMode::Custom);
    m_customPrefixBrowseBtn->setEnabled(m_config.prefixMode == PrefixMode::Custom);
    m_updatingUi = false;

    const QString sysWine = QDir::homePath() + QStringLiteral("/.wine");
    QString sysDxvkVer;
    if (WineManager::isDxvkInstalledInPrefix(sysWine, &sysDxvkVer)) {
        m_prefixSystemRadio->setText(QStringLiteral("System default Wine prefix (~/.wine — DXVK %1 already installed)").arg(sysDxvkVer));
    } else {
        m_prefixSystemRadio->setText(QStringLiteral("System default Wine prefix (~/.wine)"));
    }

    refreshPrefixStatus();
    populateLanguages();
}

void SetupWizard::refreshPrefixStatus() {
    if (m_prefixSystemRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::SystemDefault;
    } else if (m_prefixCustomRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::Custom;
        m_config.customPrefixPath = m_customPrefixEdit->text().trimmed();
    } else {
        m_config.prefixMode = PrefixMode::Dedicated;
    }

    m_wineStatus = WineManager::inspect(m_config);
    QString info = QStringLiteral("Prefix path: %1").arg(m_wineStatus.prefixPath);
    if (m_config.prefixMode == PrefixMode::Dedicated && !m_game.directory.isEmpty() && !GameDetector::isPosixFilesystem(m_game.directory)) {
        info += QStringLiteral("  (stored in ~/.local/share because game drive is non-POSIX)");
    }
    m_prefixInfoLabel->setText(info);

    if (m_wineStatus.dxvkInstalled) {
        setWizardPill(m_dxvkStatusPill, QStringLiteral("DXVK Active (%1)").arg(m_wineStatus.dxvkVersion), QStringLiteral("ok"));
    } else if (m_wineStatus.prefixExists) {
        setWizardPill(m_dxvkStatusPill, QStringLiteral("Prefix Exists • DXVK Missing"), QStringLiteral("warn"));
    } else {
        setWizardPill(m_dxvkStatusPill, QStringLiteral("New Prefix Will Be Created"), QStringLiteral("info"));
    }
}

void SetupWizard::populateResolutions() {
    m_resCombo->clear();
    QList<QSize> nativeSizes;
    for (QScreen* scr : QGuiApplication::screens()) {
        const QSize phys(qRound(scr->geometry().width() * scr->devicePixelRatio()),
                         qRound(scr->geometry().height() * scr->devicePixelRatio()));
        if (phys.width() >= 640 && phys.height() >= 480 && !nativeSizes.contains(phys)) {
            nativeSizes.append(phys);
        }
    }

    QList<QSize> presets = {
        {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080},
        {1920, 1200}, {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}
    };
    for (const QSize& ns : nativeSizes) {
        if (!presets.contains(ns)) presets.append(ns);
    }
    std::sort(presets.begin(), presets.end(), [](const QSize& a, const QSize& b) {
        return (a.width() * a.height()) < (b.width() * b.height());
    });

    for (const QSize& sz : presets) {
        QString label = SetupXml::formatSizeString(sz.width(), sz.height());
        if (nativeSizes.contains(sz)) label += QStringLiteral("  ★ Native");
        m_resCombo->addItem(label, sz);
    }
}

void SetupWizard::populateLanguages() {
    m_langCombo->clear();
    const QStringList installed = WineManager::installedTranslationLanguages(m_game.directory);
    auto hasInstalled = [&](const QString& code) {
        for (const QString& d : installed) {
            if (d.compare(code, Qt::CaseInsensitive) == 0) return true;
        }
        return false;
    };

    const QList<QPair<QString, QString>> langs = {
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("ja"), QStringLiteral("Japanese (日本語 — Original)")},
        {QStringLiteral("zh-CN"), QStringLiteral("Chinese — Simplified (简体中文)")},
        {QStringLiteral("zh-TW"), QStringLiteral("Chinese — Traditional (繁體中文)")},
        {QStringLiteral("ko"), QStringLiteral("Korean (한국어)")},
        {QStringLiteral("es"), QStringLiteral("Spanish (Español)")},
        {QStringLiteral("pt"), QStringLiteral("Portuguese (Português)")},
        {QStringLiteral("fr"), QStringLiteral("French (Français)")},
        {QStringLiteral("de"), QStringLiteral("German (Deutsch)")},
        {QStringLiteral("ru"), QStringLiteral("Russian (Русский)")}
    };
    for (const auto& pair : langs) {
        QString label = pair.second;
        if (pair.first != QStringLiteral("ja") && hasInstalled(pair.first)) label += QStringLiteral("  ✓");
        m_langCombo->addItem(label, pair.first);
    }

    const QString cur = WineManager::readGameLanguage(m_game, m_setup);
    int idx = -1;
    for (int i = 0; i < m_langCombo->count(); ++i) {
        if (m_langCombo->itemData(i).toString().compare(cur, Qt::CaseInsensitive) == 0) {
            idx = i;
            break;
        }
    }
    m_langCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void SetupWizard::syncPreferencesFromState() {
    const int modeIdx = m_setup.fullScreen ? 2 : (m_config.borderlessWindow ? 1 : 0);
    m_modeWindowedBtn->setChecked(modeIdx == 0);
    m_modeBorderlessBtn->setChecked(modeIdx == 1);
    m_modeFullscreenBtn->setChecked(modeIdx == 2);

    int resIdx = -1;
    for (int i = 0; i < m_resCombo->count(); ++i) {
        const QSize sz = m_resCombo->itemData(i).toSize();
        if (sz.width() == m_setup.width && sz.height() == m_setup.height) {
            resIdx = i;
            break;
        }
    }
    if (resIdx < 0 && m_setup.width > 0 && m_setup.height > 0) {
        m_resCombo->addItem(SetupXml::formatSizeString(m_setup.width, m_setup.height), QSize(m_setup.width, m_setup.height));
        resIdx = m_resCombo->count() - 1;
    }
    if (resIdx >= 0) m_resCombo->setCurrentIndex(resIdx);

    const int conIdx = m_consoleCombo->findData(m_config.bepinexConsoleMode);
    m_consoleCombo->setCurrentIndex(conIdx >= 0 ? conIdx : 0);

    m_waylandCheck->setEnabled(m_wineStatus.waylandSessionActive);
    m_waylandCheck->setChecked(m_wineStatus.waylandSessionActive && m_config.useWineWayland);
    m_gamescopeCheck->setEnabled(m_wineStatus.gamescopeFound);
    m_gamescopeCheck->setText(m_wineStatus.gamescopeFound ? QStringLiteral("Use Gamescope") : QStringLiteral("Use Gamescope (not installed)"));
    m_gamescopeCheck->setChecked(m_wineStatus.gamescopeFound && m_config.useGamescope);

    m_optShortcutGame->setVisible(m_game.hasMainExe());
    m_optShortcutStudio->setVisible(m_game.hasStudioExe());
}

void SetupWizard::applyChoicesToState() {
    m_config.gameDir = m_game.directory;
    if (m_prefixSystemRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::SystemDefault;
    } else if (m_prefixCustomRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::Custom;
        m_config.customPrefixPath = m_customPrefixEdit->text().trimmed();
    } else {
        m_config.prefixMode = PrefixMode::Dedicated;
    }

    m_setup.fullScreen = m_modeFullscreenBtn->isChecked();
    m_config.borderlessWindow = m_modeBorderlessBtn->isChecked();

    const QSize res = m_resCombo->currentData().toSize();
    if (res.isValid()) {
        m_setup.width = res.width();
        m_setup.height = res.height();
    }

    m_selectedLanguage = m_langCombo->currentData().toString();
    m_config.bepinexConsoleMode = m_consoleCombo->currentData().toString();
    m_config.useWineWayland = m_waylandCheck->isEnabled() && m_waylandCheck->isChecked();
    m_config.useGamescope = m_gamescopeCheck->isEnabled() && m_gamescopeCheck->isChecked();
    if (m_config.useGamescope && m_config.useWineWayland) {
        m_config.useWineWayland = false;
    }
    m_config.enableDxvk = true;
    m_config.enableBepInEx = true;
}

void SetupWizard::startInstall() {
    applyChoicesToState();

    m_logView->clear();
    m_progressBar->setValue(3);
    m_stageLabel->setText(QStringLiteral("Saving display, language & BepInEx configuration..."));
    m_backBtn->setEnabled(false);
    m_nextBtn->setEnabled(false);
    m_nextBtn->setText(QStringLiteral("Installing..."));
    m_skipBtn->setText(QStringLiteral("Cancel"));

    // Apply display & language & BepInEx console settings immediately
    if (m_game.isValid()) {
        QString xmlErr;
        if (SetupXml::save(m_game.setupXmlPath(), m_setup, &xmlErr)) {
            m_logView->appendPlainText(QStringLiteral("Saved UserData/setup.xml (%1×%2, %3)")
                                           .arg(m_setup.width)
                                           .arg(m_setup.height)
                                           .arg(m_setup.fullScreen ? QStringLiteral("Fullscreen")
                                                                   : (m_config.borderlessWindow ? QStringLiteral("Borderless") : QStringLiteral("Windowed"))));
        } else {
            m_logView->appendPlainText(QStringLiteral("[WARN] setup.xml: ") + xmlErr);
        }

        if (!m_selectedLanguage.isEmpty()) {
            QString langMsg;
            if (WineManager::writeGameLanguage(m_game, m_selectedLanguage, m_setup, &langMsg) && !langMsg.isEmpty()) {
                m_logView->appendPlainText(langMsg);
            }
        }

        if (m_game.hasBepInEx()) {
            QString bepMsg;
            if (WineManager::applyBepInExConsoleSetting(m_game.directory, m_config.bepinexConsoleMode, &bepMsg) && !bepMsg.isEmpty()) {
                m_logView->appendPlainText(bepMsg);
            }
        }
    }

    m_config.save();

    SetupOptions opts;
    opts.initPrefix = m_optInitPrefix->isChecked();
    opts.installDxvk = m_optInstallDxvk->isChecked();
    opts.registerOverrides = m_optRegisterOverrides->isChecked();
    opts.linkSystemFonts = m_optLinkFonts->isChecked();
    opts.installDesktopShortcuts = m_optShortcutsMaster->isChecked();
    opts.installLauncherShortcut = m_optShortcutLauncher->isChecked();
    opts.installDirectGameShortcut = m_optShortcutGame->isChecked();
    opts.installDirectStudioShortcut = m_optShortcutStudio->isChecked();

    m_wineManager->startSetup(m_config, m_game, opts);
}

void SetupWizard::populateSummary() {
    m_wineStatus = WineManager::inspect(m_config);

    const QString modeStr = m_setup.fullScreen
                                ? QStringLiteral("Fullscreen")
                                : (m_config.borderlessWindow ? QStringLiteral("Borderless Window") : QStringLiteral("Windowed"));
    const QString backendStr = m_config.useGamescope
                                   ? QStringLiteral("Gamescope")
                                   : (m_config.useWineWayland ? QStringLiteral("Native Wine Wayland") : QStringLiteral("XWayland / X11"));

    QStringList lines;
    lines << QStringLiteral("• <b>Game:</b> %1 (%2)").arg(m_game.displayName, m_game.directory);
    lines << QStringLiteral("• <b>Wine Prefix:</b> %1").arg(m_wineStatus.prefixPath);
    lines << QStringLiteral("• <b>DXVK:</b> %1").arg(m_wineStatus.dxvkInstalled ? m_wineStatus.dxvkVersion : QStringLiteral("Skipped"));
    lines << QStringLiteral("• <b>Display:</b> %1 × %2 (%3) via %4").arg(m_setup.width).arg(m_setup.height).arg(modeStr, backendStr);
    lines << QStringLiteral("• <b>Language:</b> %1").arg(m_langCombo->currentText());
    lines << QStringLiteral("• <b>BepInEx Console:</b> %1").arg(m_consoleCombo->currentText());
    lines << QStringLiteral("• <b>Start Menu Shortcuts:</b> %1")
                 .arg(m_optShortcutsMaster->isChecked() ? QStringLiteral("Installed in ~/.local/share/applications") : QStringLiteral("Skipped"));
    lines << QStringLiteral("<br><span style='color:#96a0b5;'>You can change any of these anytime under the <b>Settings</b> tab or re-run this wizard.</span>");

    m_doneSummary->setText(lines.join(QStringLiteral("<br>")));
}
