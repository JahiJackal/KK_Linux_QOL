#include "MainWindow.h"
#include "DesktopInstaller.h"
#include "SetupWizard.h"
#include "StyleSheet.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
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
#include <QMimeData>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

static void setPillStyle(QLabel* label, const QString& text, const QString& kind) {
    label->setText(text);
    label->setProperty("pill", kind);
    label->style()->unpolish(label);
    label->style()->polish(label);
}

MainWindow::MainWindow(const QString& initialGameDir, bool openSetupTab, QWidget* parent)
    : QMainWindow(parent)
    , m_wineManager(new WineManager(this)) {
    setWindowTitle(QStringLiteral("Koikatsu Linux Launcher"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/koikatsu-launcher.png")));
    setMinimumSize(520, 420);
    resize(560, 440);
    setAcceptDrops(true);
    setStyleSheet(appStyleSheet());

    buildUi();

    connect(m_wineManager, &WineManager::setupLog, this, [this](const QString& line) {
        m_setupLogView->appendPlainText(line);
        appendRuntimeLog(line);
    });
    connect(m_wineManager, &WineManager::setupProgress, this, [this](int pct, const QString& stage) {
        m_setupProgress->setValue(pct);
        m_setupStageLabel->setText(stage);
    });
    connect(m_wineManager, &WineManager::setupFinished, this, [this](bool ok, const QString& summary) {
        m_runSetupBtn->setText(QStringLiteral("⚡  Run Ideal Linux Setup"));
        m_runSetupBtn->setEnabled(true);
        if (ok) {
            m_config.enableDxvk = true;
            m_config.enableBepInEx = true;
            m_config.save();
            syncUiFromConfig();
        }
        refreshEnvironmentStatus();
        m_setupStageLabel->setText(summary);
        if (ok) {
            QMessageBox::information(this, QStringLiteral("Setup Complete"), summary);
        } else if (!summary.contains(QStringLiteral("cancelled"), Qt::CaseInsensitive)) {
            QMessageBox::warning(this, QStringLiteral("Setup Incomplete"), summary);
        }
    });

    loadGameDirectory(initialGameDir);
    if (openSetupTab || !m_config.setupCompleted) {
        QTimer::singleShot(0, this, &MainWindow::openSetupWizard);
    }
}

MainWindow::~MainWindow() = default;

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            const QString path = url.toLocalFile();
            if (QFileInfo(path).isDir()) {
                loadGameDirectory(path);
                return;
            }
        }
    }
}

void MainWindow::browseGameDirectory() {
    const QString startDir = m_game.directory.isEmpty() ? QDir::homePath() : m_game.directory;
    const QString chosen = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Koikatsu Folder"), startDir);
    if (!chosen.isEmpty()) {
        loadGameDirectory(chosen);
    }
}

void MainWindow::buildUi() {
    auto* root = new QWidget(this);
    root->setObjectName(QStringLiteral("centralRoot"));
    setCentralWidget(root);

    auto* mainLayout = new QVBoxLayout(root);
    mainLayout->setContentsMargins(16, 14, 16, 16);
    mainLayout->setSpacing(10);

    m_tabs = new QTabWidget(root);
    m_tabs->addTab(buildLaunchTab(), QStringLiteral("Launch"));
    m_tabs->addTab(buildFoldersTab(), QStringLiteral("Folders"));
    m_settingsTab = buildSettingsTab();
    m_tabs->addTab(m_settingsTab, QStringLiteral("Settings"));

    // Grow window gently when switching into Settings if it's currently very compact
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int idx) {
        if (m_tabs->widget(idx) == m_settingsTab && (width() < 660 || height() < 600)) {
            resize(std::max(width(), 680), std::max(height(), 620));
        }
    });

    mainLayout->addWidget(m_tabs, 1);
}

QWidget* MainWindow::buildLaunchTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 6, 0, 0);
    layout->setSpacing(14);

    // Compact Hero Header
    auto* heroRow = new QHBoxLayout();
    heroRow->setSpacing(12);

    m_iconLabel = new QLabel(page);
    m_iconLabel->setFixedSize(46, 46);
    m_iconLabel->setScaledContents(true);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(4);
    m_gameTitleLabel = new QLabel(QStringLiteral("Koikatsu Linux Launcher"), page);
    m_gameTitleLabel->setObjectName(QStringLiteral("gameTitle"));

    auto* badgeRow = new QHBoxLayout();
    badgeRow->setSpacing(6);
    m_statusBadge = new QLabel(QStringLiteral("Checking..."), page);
    badgeRow->addWidget(m_statusBadge);
    badgeRow->addStretch();

    titleCol->addWidget(m_gameTitleLabel);
    titleCol->addLayout(badgeRow);

    m_missingDirBtn = new QPushButton(QStringLiteral("Select Folder..."), page);
    m_missingDirBtn->setVisible(false);
    connect(m_missingDirBtn, &QPushButton::clicked, this, &MainWindow::browseGameDirectory);

    heroRow->addWidget(m_iconLabel);
    heroRow->addLayout(titleCol, 1);
    heroRow->addWidget(m_missingDirBtn, 0, Qt::AlignVCenter);
    layout->addLayout(heroRow);

    // First-run DXVK/Wine nudge banner (hidden automatically once ready)
    m_nudgeBanner = new QFrame(page);
    m_nudgeBanner->setObjectName(QStringLiteral("nudgeBanner"));
    auto* nudgeLayout = new QHBoxLayout(m_nudgeBanner);
    nudgeLayout->setContentsMargins(12, 10, 12, 10);
    nudgeLayout->setSpacing(10);
    m_nudgeLabel = new QLabel(QStringLiteral("DXVK is not installed yet. Run one-click Linux setup for optimal performance."), m_nudgeBanner);
    m_nudgeLabel->setWordWrap(true);
    m_nudgeLabel->setStyleSheet(QStringLiteral("color: #fde68a; font-size: 12.5px;"));
    auto* nudgeBtn = new QPushButton(QStringLiteral("Run Setup Wizard"), m_nudgeBanner);
    nudgeBtn->setObjectName(QStringLiteral("nudgeBtn"));
    connect(nudgeBtn, &QPushButton::clicked, this, &MainWindow::openSetupWizard);
    nudgeLayout->addWidget(m_nudgeLabel, 1);
    nudgeLayout->addWidget(nudgeBtn);
    m_nudgeBanner->setVisible(false);
    layout->addWidget(m_nudgeBanner);

    // Minimal Display Card: Window Mode + Resolution Dropdown only
    auto* displayCard = new QFrame(page);
    displayCard->setObjectName(QStringLiteral("card"));
    auto* cardLayout = new QVBoxLayout(displayCard);
    cardLayout->setContentsMargins(16, 16, 16, 16);
    cardLayout->setSpacing(14);

    // 3-way Display Mode segmented bar
    auto* modeCol = new QVBoxLayout();
    modeCol->setSpacing(6);
    auto* modeLbl = new QLabel(QStringLiteral("DISPLAY MODE"), displayCard);
    modeLbl->setObjectName(QStringLiteral("sectionTitle"));
    modeCol->addWidget(modeLbl);

    auto* segFrame = new QFrame(displayCard);
    segFrame->setObjectName(QStringLiteral("segmentedGroup"));
    auto* segLayout = new QHBoxLayout(segFrame);
    segLayout->setContentsMargins(4, 4, 4, 4);
    segLayout->setSpacing(4);

    m_windowedBtn = new QPushButton(QStringLiteral("Windowed"), segFrame);
    m_windowedBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_windowedBtn->setCheckable(true);

    m_borderlessBtn = new QPushButton(QStringLiteral("Borderless"), segFrame);
    m_borderlessBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_borderlessBtn->setCheckable(true);

    m_fullscreenBtn = new QPushButton(QStringLiteral("Fullscreen"), segFrame);
    m_fullscreenBtn->setObjectName(QStringLiteral("segmentBtn"));
    m_fullscreenBtn->setCheckable(true);

    connect(m_windowedBtn, &QPushButton::clicked, this, [this]() { applyWindowMode(WindowMode::Windowed); });
    connect(m_borderlessBtn, &QPushButton::clicked, this, [this]() { applyWindowMode(WindowMode::Borderless); });
    connect(m_fullscreenBtn, &QPushButton::clicked, this, [this]() { applyWindowMode(WindowMode::Fullscreen); });

    segLayout->addWidget(m_windowedBtn, 1);
    segLayout->addWidget(m_borderlessBtn, 1);
    segLayout->addWidget(m_fullscreenBtn, 1);
    modeCol->addWidget(segFrame);
    cardLayout->addLayout(modeCol);

    // Resolution Dropdown (+ hidden Custom spinboxes shown only when Custom is selected)
    auto* resCol = new QVBoxLayout();
    resCol->setSpacing(6);
    auto* resLbl = new QLabel(QStringLiteral("RESOLUTION"), displayCard);
    resLbl->setObjectName(QStringLiteral("sectionTitle"));
    resCol->addWidget(resLbl);

    m_resPresetCombo = new QComboBox(displayCard);
    m_resPresetCombo->setMinimumHeight(36);
    populateResolutions();
    resCol->addWidget(m_resPresetCombo);

    m_customResRow = new QWidget(displayCard);
    auto* customRowLayout = new QHBoxLayout(m_customResRow);
    customRowLayout->setContentsMargins(0, 4, 0, 0);
    customRowLayout->setSpacing(8);

    m_widthSpin = new QSpinBox(m_customResRow);
    m_widthSpin->setRange(640, 7680);
    m_widthSpin->setSingleStep(16);
    m_widthSpin->setSuffix(QStringLiteral(" px"));

    auto* xLabel = new QLabel(QStringLiteral("×"), m_customResRow);
    xLabel->setAlignment(Qt::AlignCenter);

    m_heightSpin = new QSpinBox(m_customResRow);
    m_heightSpin->setRange(480, 4320);
    m_heightSpin->setSingleStep(16);
    m_heightSpin->setSuffix(QStringLiteral(" px"));

    customRowLayout->addWidget(m_widthSpin, 1);
    customRowLayout->addWidget(xLabel);
    customRowLayout->addWidget(m_heightSpin, 1);
    m_customResRow->setVisible(false);
    resCol->addWidget(m_customResRow);

    connect(m_resPresetCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingUi || idx < 0) return;
        const QSize sz = m_resPresetCombo->itemData(idx).toSize();
        const bool isCustom = !sz.isValid();
        m_customResRow->setVisible(isCustom);
        if (!isCustom) {
            m_updatingUi = true;
            m_widthSpin->setValue(sz.width());
            m_heightSpin->setValue(sz.height());
            m_updatingUi = false;
            syncSetupFromUi();
        }
    });

    auto onCustomResChanged = [this]() {
        if (m_updatingUi) return;
        syncSetupFromUi();
    };
    connect(m_widthSpin, &QSpinBox::valueChanged, this, onCustomResChanged);
    connect(m_heightSpin, &QSpinBox::valueChanged, this, onCustomResChanged);

    cardLayout->addLayout(resCol);
    layout->addWidget(displayCard);
    layout->addStretch();

    // Primary App Launch Buttons
    auto* launchRow = new QHBoxLayout();
    launchRow->setSpacing(12);

    m_launchGameBtn = new QPushButton(QStringLiteral("▶  Launch Koikatsu"), page);
    m_launchGameBtn->setObjectName(QStringLiteral("launchGameBtn"));
    m_launchGameBtn->setMinimumHeight(56);
    connect(m_launchGameBtn, &QPushButton::clicked, this, [this]() {
        launchTarget(m_game.displayName, m_game.mainExePath());
    });

    m_launchStudioBtn = new QPushButton(QStringLiteral("🎬  Launch CharaStudio"), page);
    m_launchStudioBtn->setObjectName(QStringLiteral("launchStudioBtn"));
    m_launchStudioBtn->setMinimumHeight(56);
    connect(m_launchStudioBtn, &QPushButton::clicked, this, [this]() {
        launchTarget(QStringLiteral("CharaStudio"), m_game.studioExePath());
    });

    m_launchVrBtn = new QPushButton(QStringLiteral("VR"), page);
    m_launchVrBtn->setMinimumHeight(56);
    m_launchVrBtn->setFixedWidth(64);
    m_launchVrBtn->setToolTip(QStringLiteral("Launch Koikatsu VR executable"));
    m_launchVrBtn->setVisible(false);
    connect(m_launchVrBtn, &QPushButton::clicked, this, [this]() {
        launchTarget(m_game.displayName + QStringLiteral(" VR"), m_game.vrExePath());
    });

    launchRow->addWidget(m_launchGameBtn, 1);
    launchRow->addWidget(m_launchStudioBtn, 1);
    launchRow->addWidget(m_launchVrBtn, 0);
    layout->addLayout(launchRow);

    // Optional KKManager button (shown only when KKManager.exe is detected)
    m_launchKKManagerBtn = new QPushButton(QStringLiteral("🧰  Open KKManager"), page);
    m_launchKKManagerBtn->setObjectName(QStringLiteral("launchUtilityBtn"));
    m_launchKKManagerBtn->setMinimumHeight(40);
    m_launchKKManagerBtn->setVisible(false);
    connect(m_launchKKManagerBtn, &QPushButton::clicked, this, &MainWindow::launchKKManager);
    layout->addWidget(m_launchKKManagerBtn);

    return page;
}

QWidget* MainWindow::buildFoldersTab() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);

    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 6, 4, 4);
    layout->setSpacing(12);

    auto addFolderCard = [&](const QString& sectionTitle, const QList<QPair<QString, QString>>& entries) {
        auto* card = new QFrame(page);
        card->setObjectName(QStringLiteral("card"));
        auto* cLayout = new QVBoxLayout(card);
        cLayout->setContentsMargins(14, 12, 14, 14);
        cLayout->setSpacing(10);

        auto* sec = new QLabel(sectionTitle, card);
        sec->setObjectName(QStringLiteral("sectionTitle"));
        cLayout->addWidget(sec);

        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(8);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);

        for (int i = 0; i < entries.size(); ++i) {
            const QString& label = entries[i].first;
            const QString& relPath = entries[i].second;

            auto* btn = new QPushButton(label, card);
            btn->setObjectName(QStringLiteral("folderBtn"));
            btn->setMinimumHeight(40);
            connect(btn, &QPushButton::clicked, this, [this, relPath]() {
                if (relPath == QStringLiteral("$PREFIX")) {
                    openPathInHost(m_config.effectiveWinePrefix());
                } else if (relPath == QStringLiteral("$BEPLOG")) {
                    openBepInExLog();
                } else if (relPath == QStringLiteral("$VIDEOEXPORT") && !m_game.directory.isEmpty()) {
                    const QString outDir = QDir(m_game.directory).filePath(QStringLiteral("UserData/VideoExport/Output"));
                    openPathInHost(QFileInfo::exists(outDir) ? outDir : QDir(m_game.directory).filePath(QStringLiteral("UserData/VideoExport")));
                } else if (!m_game.directory.isEmpty()) {
                    const QString target = relPath.isEmpty() ? m_game.directory : QDir(m_game.directory).filePath(relPath);
                    openPathInHost(target);
                }
            });

            m_folderShortcuts.append({btn, relPath});
            grid->addWidget(btn, i / 2, i % 2);
        }

        cLayout->addLayout(grid);
        layout->addWidget(card);
    };

    addFolderCard(QStringLiteral("SCENES & CHARACTERS"), {
        {QStringLiteral("🎬  Studio Scenes"), QStringLiteral("UserData/studio/scene")},
        {QStringLiteral("👤  Characters (All)"), QStringLiteral("UserData/chara")},
        {QStringLiteral("👩  Female Characters"), QStringLiteral("UserData/chara/female")},
        {QStringLiteral("👨  Male Characters"), QStringLiteral("UserData/chara/male")},
        {QStringLiteral("👗  Coordinates / Outfits"), QStringLiteral("UserData/coordinate")},
        {QStringLiteral("🎨  Overlays"), QStringLiteral("UserData/Overlays")}
    });

    addFolderCard(QStringLiteral("OUTPUT"), {
        {QStringLiteral("📸  Screenshots"), QStringLiteral("UserData/cap")},
        {QStringLiteral("🎥  VideoExport"), QStringLiteral("$VIDEOEXPORT")}
    });

    addFolderCard(QStringLiteral("PLUGINS & MODS"), {
        {QStringLiteral("🧩  Plugins"), QStringLiteral("BepInEx/plugins")},
        {QStringLiteral("📦  Mods (Zipmods)"), QStringLiteral("mods")},
        {QStringLiteral("⚙️  BepInEx Config"), QStringLiteral("BepInEx/config")},
        {QStringLiteral("📄  BepInEx Log"), QStringLiteral("$BEPLOG")}
    });

    addFolderCard(QStringLiteral("GAME & SYSTEM"), {
        {QStringLiteral("📁  Koikatsu Root"), QString()},
        {QStringLiteral("📂  UserData"), QStringLiteral("UserData")},
        {QStringLiteral("🍷  Wine Prefix"), QStringLiteral("$PREFIX")}
    });

    layout->addStretch();
    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildSettingsTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 2, 0, 0);
    layout->setSpacing(0);

    m_settingsTabs = new QTabWidget(page);
    m_settingsTabs->setObjectName(QStringLiteral("subTabs"));
    m_settingsTabs->addTab(buildGeneralSettingsPage(), QStringLiteral("General && Wine"));
    m_settingsTabs->addTab(buildSetupPage(), QStringLiteral("Setup && DXVK"));
    m_settingsTabs->addTab(buildLogsPage(), QStringLiteral("Logs"));

    layout->addWidget(m_settingsTabs, 1);
    return page;
}

QWidget* MainWindow::buildGeneralSettingsPage() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);

    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 2, 4, 4);
    layout->setSpacing(12);

    // Game & Display Details Card
    auto* gameCard = new QFrame(page);
    gameCard->setObjectName(QStringLiteral("card"));
    auto* gameGrid = new QGridLayout(gameCard);
    gameGrid->setContentsMargins(14, 12, 14, 12);
    gameGrid->setHorizontalSpacing(10);
    gameGrid->setVerticalSpacing(9);
    gameGrid->setColumnStretch(1, 1);

    auto* secGame = new QLabel(QStringLiteral("GAME FOLDER & GRAPHICS"), gameCard);
    secGame->setObjectName(QStringLiteral("sectionTitle"));
    gameGrid->addWidget(secGame, 0, 0, 1, 3);

    gameGrid->addWidget(new QLabel(QStringLiteral("Koikatsu Folder"), gameCard), 1, 0);
    m_gameDirEdit = new QLineEdit(gameCard);
    m_gameDirEdit->setReadOnly(true);
    auto* browseDirBtn = new QPushButton(QStringLiteral("Change..."), gameCard);
    connect(browseDirBtn, &QPushButton::clicked, this, &MainWindow::browseGameDirectory);
    gameGrid->addWidget(m_gameDirEdit, 1, 1);
    gameGrid->addWidget(browseDirBtn, 1, 2);

    gameGrid->addWidget(new QLabel(QStringLiteral("Quality / Display"), gameCard), 2, 0);
    auto* qdRow = new QHBoxLayout();
    qdRow->setSpacing(8);
    m_qualityCombo = new QComboBox(gameCard);
    m_qualityCombo->addItem(QStringLiteral("Performance (Low)"), 0);
    m_qualityCombo->addItem(QStringLiteral("Normal (Medium)"), 1);
    m_qualityCombo->addItem(QStringLiteral("Quality (High)"), 2);
    m_qualityCombo->setFixedWidth(170);

    m_displayCombo = new QComboBox(gameCard);
    populateMonitors();

    connect(m_qualityCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (!m_updatingUi) syncSetupFromUi();
    });
    connect(m_displayCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (!m_updatingUi) syncSetupFromUi();
    });

    qdRow->addWidget(m_qualityCombo);
    qdRow->addWidget(m_displayCombo, 1);
    gameGrid->addLayout(qdRow, 2, 1, 1, 2);

    gameGrid->addWidget(new QLabel(QStringLiteral("Game Language"), gameCard), 3, 0);
    m_languageCombo = new QComboBox(gameCard);
    m_languageCombo->setToolTip(QStringLiteral(
        "Selects Koikatsu's display language.\n"
        "Updates BepInEx/config/AutoTranslatorConfig.ini (for HF Patch / BetterRepack)\n"
        "and UserData/setup.xml (for Koikatsu Party / vanilla installs)."));
    connect(m_languageCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingUi || idx < 0 || !m_game.isValid()) return;
        const QString code = m_languageCombo->itemData(idx).toString();
        QString msg;
        if (WineManager::writeGameLanguage(m_game, code, m_setup, &msg) && !msg.isEmpty()) {
            appendRuntimeLog(msg);
        }
    });
    gameGrid->addWidget(m_languageCombo, 3, 1, 1, 2);

    layout->addWidget(gameCard);

    // Linux Display & Runtime Card
    auto* rtCard = new QFrame(page);
    rtCard->setObjectName(QStringLiteral("card"));
    auto* rtLayout = new QVBoxLayout(rtCard);
    rtLayout->setContentsMargins(14, 12, 14, 12);
    rtLayout->setSpacing(9);

    auto* secRt = new QLabel(QStringLiteral("DXVK, WAYLAND & RUNTIME"), rtCard);
    secRt->setObjectName(QStringLiteral("sectionTitle"));
    rtLayout->addWidget(secRt);

    auto* dxvkRow = new QHBoxLayout();
    m_enableDxvkCheck = new QCheckBox(QStringLiteral("Enable DXVK (Vulkan acceleration)"), rtCard);
    auto* hudLbl = new QLabel(QStringLiteral("DXVK HUD:"), rtCard);
    hudLbl->setObjectName(QStringLiteral("mutedLabel"));
    m_dxvkHudCombo = new QComboBox(rtCard);
    m_dxvkHudCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    m_dxvkHudCombo->addItem(QStringLiteral("FPS Only"), QStringLiteral("fps"));
    m_dxvkHudCombo->addItem(QStringLiteral("GPU + FPS"), QStringLiteral("devinfo,fps"));
    m_dxvkHudCombo->addItem(QStringLiteral("Full"), QStringLiteral("full"));
    m_dxvkHudCombo->setFixedWidth(130);
    dxvkRow->addWidget(m_enableDxvkCheck);
    dxvkRow->addStretch();
    dxvkRow->addWidget(hudLbl);
    dxvkRow->addWidget(m_dxvkHudCombo);
    rtLayout->addLayout(dxvkRow);

    auto* bepRow = new QHBoxLayout();
    m_enableBepInExCheck = new QCheckBox(QStringLiteral("Enable BepInEx mods (winhttp=n,b)"), rtCard);
    auto* consoleLbl = new QLabel(QStringLiteral("BepInEx Console:"), rtCard);
    consoleLbl->setObjectName(QStringLiteral("mutedLabel"));
    m_bepinexConsoleCombo = new QComboBox(rtCard);
    m_bepinexConsoleCombo->addItem(QStringLiteral("Native Linux Terminal"), QStringLiteral("terminal"));
    m_bepinexConsoleCombo->addItem(QStringLiteral("Hidden (No Window)"), QStringLiteral("hidden"));
    m_bepinexConsoleCombo->addItem(QStringLiteral("Wine Console (Default)"), QStringLiteral("wine"));
    m_bepinexConsoleCombo->setToolTip(QStringLiteral(
        "Native Linux Terminal: disables Wine's ugly wineconsole in BepInEx.cfg and tails BepInEx/LogOutput.log with colors in your native Linux terminal.\n"
        "Hidden: disables wineconsole completely (logs still saved to BepInEx/LogOutput.log).\n"
        "Wine Console: uses BepInEx's original Windows console window."));
    m_bepinexConsoleCombo->setFixedWidth(185);
    bepRow->addWidget(m_enableBepInExCheck);
    bepRow->addStretch();
    bepRow->addWidget(consoleLbl);
    bepRow->addWidget(m_bepinexConsoleCombo);
    rtLayout->addLayout(bepRow);

    auto* closeRow = new QHBoxLayout();
    m_closeOnLaunchCheck = new QCheckBox(QStringLiteral("Close launcher after starting game"), rtCard);
    closeRow->addWidget(m_closeOnLaunchCheck);
    closeRow->addStretch();
    rtLayout->addLayout(closeRow);

    auto* backendRow = new QHBoxLayout();
    m_wineWaylandCheck = new QCheckBox(QStringLiteral("Native Wine Wayland (fixes mixed-DPI scaling)"), rtCard);
    m_wineWaylandCheck->setToolTip(QStringLiteral("Runs Wine with winewayland.drv instead of XWayland.\nFixes fractional/mixed-DPI scaling across multiple monitors."));
    m_gamescopeCheck = new QCheckBox(QStringLiteral("Use Gamescope"), rtCard);
    m_gamescopeCheck->setToolTip(QStringLiteral("Wraps Wine inside Gamescope at the chosen resolution (-W/-H/-w/-h and -b/-f).\nMutually exclusive with Native Wine Wayland."));
    backendRow->addWidget(m_wineWaylandCheck);
    backendRow->addStretch();
    backendRow->addWidget(m_gamescopeCheck);
    rtLayout->addLayout(backendRow);

    layout->addWidget(rtCard);

    // Advanced Wine & Environment Card
    auto* advCard = new QFrame(page);
    advCard->setObjectName(QStringLiteral("card"));
    auto* grid = new QGridLayout(advCard);
    grid->setContentsMargins(14, 12, 14, 12);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(9);
    grid->setColumnStretch(1, 1);

    auto* secAdv = new QLabel(QStringLiteral("ADVANCED WINE & LAUNCH ARGUMENTS"), advCard);
    secAdv->setObjectName(QStringLiteral("sectionTitle"));
    grid->addWidget(secAdv, 0, 0, 1, 3);

    grid->addWidget(new QLabel(QStringLiteral("Wine Binary"), advCard), 1, 0);
    m_wineBinEdit = new QLineEdit(advCard);
    m_wineBinEdit->setPlaceholderText(QStringLiteral("wine (or path to custom Wine/Proton binary)"));
    auto* wineBrowseBtn = new QPushButton(QStringLiteral("Browse..."), advCard);
    connect(wineBrowseBtn, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Select Wine Executable"), QStringLiteral("/usr/bin"));
        if (!f.isEmpty()) {
            m_wineBinEdit->setText(f);
            syncConfigFromUi();
            m_config.save();
            refreshEnvironmentStatus();
        }
    });
    grid->addWidget(m_wineBinEdit, 1, 1);
    grid->addWidget(wineBrowseBtn, 1, 2);

    grid->addWidget(new QLabel(QStringLiteral("Sync Mode"), advCard), 2, 0);
    m_syncModeCombo = new QComboBox(advCard);
    m_syncModeCombo->addItem(QStringLiteral("Auto (NTSync if available, else FSync/ESync)"), QStringLiteral("auto"));
    m_syncModeCombo->addItem(QStringLiteral("NTSync (Kernel 6.14+)"), QStringLiteral("ntsync"));
    m_syncModeCombo->addItem(QStringLiteral("FSync + ESync"), QStringLiteral("fsync"));
    m_syncModeCombo->addItem(QStringLiteral("ESync only"), QStringLiteral("esync"));
    m_syncModeCombo->addItem(QStringLiteral("Disabled"), QStringLiteral("none"));
    grid->addWidget(m_syncModeCombo, 2, 1, 1, 2);

    auto* flagsRow1 = new QHBoxLayout();
    m_dxvkCacheCheck = new QCheckBox(QStringLiteral("DXVK State Cache"), advCard);
    m_laaCheck = new QCheckBox(QStringLiteral("Large Address Aware"), advCard);
    m_passUnityArgsCheck = new QCheckBox(QStringLiteral("Pass Unity screen flags"), advCard);
    flagsRow1->addWidget(m_dxvkCacheCheck);
    flagsRow1->addWidget(m_laaCheck);
    flagsRow1->addWidget(m_passUnityArgsCheck);
    flagsRow1->addStretch();
    grid->addLayout(flagsRow1, 3, 0, 1, 3);

    auto* flagsRow2 = new QHBoxLayout();
    m_gameModeCheck = new QCheckBox(QStringLiteral("Use GameMode (gamemoderun)"), advCard);
    m_mangoHudCheck = new QCheckBox(QStringLiteral("Use MangoHud"), advCard);
    flagsRow2->addWidget(m_gameModeCheck);
    flagsRow2->addWidget(m_mangoHudCheck);
    flagsRow2->addStretch();
    grid->addLayout(flagsRow2, 4, 0, 1, 3);

    grid->addWidget(new QLabel(QStringLiteral("Extra CLI Args"), advCard), 5, 0);
    m_extraArgsEdit = new QLineEdit(advCard);
    m_extraArgsEdit->setPlaceholderText(QStringLiteral("Optional arguments passed to Koikatsu/Studio"));
    grid->addWidget(m_extraArgsEdit, 5, 1, 1, 2);

    grid->addWidget(new QLabel(QStringLiteral("Gamescope Args"), advCard), 6, 0);
    m_extraGamescopeArgsEdit = new QLineEdit(advCard);
    m_extraGamescopeArgsEdit->setPlaceholderText(QStringLiteral("Optional extra gamescope flags, e.g. --hdr-enabled -r 120"));
    grid->addWidget(m_extraGamescopeArgsEdit, 6, 1, 1, 2);

    grid->addWidget(new QLabel(QStringLiteral("Custom Env Vars"), advCard), 7, 0, Qt::AlignTop);
    m_customEnvEdit = new QPlainTextEdit(advCard);
    m_customEnvEdit->setPlaceholderText(QStringLiteral("# One KEY=VALUE per line, e.g.\n# DXVK_FRAME_RATE=60\n# LC_ALL=ja_JP.UTF-8"));
    m_customEnvEdit->setMaximumHeight(74);
    grid->addWidget(m_customEnvEdit, 7, 1, 1, 2);

    layout->addWidget(advCard);
    layout->addStretch();

    // Wire config saves
    auto onConfigChanged = [this]() {
        if (m_updatingUi) return;
        m_dxvkHudCombo->setEnabled(m_enableDxvkCheck->isChecked());
        syncConfigFromUi();
        m_config.save();
        refreshEnvironmentStatus();
    };
    connect(m_enableDxvkCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_dxvkHudCombo, &QComboBox::currentIndexChanged, this, onConfigChanged);
    connect(m_enableBepInExCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_bepinexConsoleCombo, &QComboBox::currentIndexChanged, this, onConfigChanged);
    connect(m_closeOnLaunchCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_wineWaylandCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingUi) return;
        if (checked && m_gamescopeCheck->isChecked()) {
            m_updatingUi = true;
            m_gamescopeCheck->setChecked(false);
            m_updatingUi = false;
        }
        syncConfigFromUi();
        m_config.save();
        refreshEnvironmentStatus();
    });
    connect(m_gamescopeCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingUi) return;
        if (checked && m_wineWaylandCheck->isChecked()) {
            m_updatingUi = true;
            m_wineWaylandCheck->setChecked(false);
            m_updatingUi = false;
        }
        syncConfigFromUi();
        m_config.save();
        refreshEnvironmentStatus();
    });
    connect(m_wineBinEdit, &QLineEdit::editingFinished, this, onConfigChanged);
    connect(m_syncModeCombo, &QComboBox::currentIndexChanged, this, onConfigChanged);
    connect(m_dxvkCacheCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_laaCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_passUnityArgsCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_gameModeCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_mangoHudCheck, &QCheckBox::toggled, this, onConfigChanged);
    connect(m_extraArgsEdit, &QLineEdit::editingFinished, this, onConfigChanged);
    connect(m_extraGamescopeArgsEdit, &QLineEdit::editingFinished, this, onConfigChanged);
    connect(m_customEnvEdit, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_updatingUi) return;
        syncConfigFromUi();
        m_config.save();
    });

    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildSetupPage() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);

    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 2, 4, 4);
    layout->setSpacing(12);

    // Readiness Card
    auto* statusCard = new QFrame(page);
    statusCard->setObjectName(QStringLiteral("card"));
    auto* statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(14, 12, 14, 12);
    statusLayout->setSpacing(8);

    auto* statusHeader = new QHBoxLayout();
    auto* secStatus = new QLabel(QStringLiteral("ENVIRONMENT READINESS"), statusCard);
    secStatus->setObjectName(QStringLiteral("sectionTitle"));
    auto* refreshBtn = new QPushButton(QStringLiteral("Refresh"), statusCard);
    refreshBtn->setFixedHeight(28);
    connect(refreshBtn, &QPushButton::clicked, this, &MainWindow::refreshEnvironmentStatus);
    statusHeader->addWidget(secStatus);
    statusHeader->addStretch();
    statusHeader->addWidget(refreshBtn);
    statusLayout->addLayout(statusHeader);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);

    auto addRow = [&](int r, int c, const QString& label, QLabel*& valueOut) {
        auto* k = new QLabel(label, statusCard);
        k->setObjectName(QStringLiteral("mutedLabel"));
        valueOut = new QLabel(QStringLiteral("Checking..."), statusCard);
        valueOut->setWordWrap(true);
        grid->addWidget(k, r, c);
        grid->addWidget(valueOut, r, c + 1);
    };

    addRow(0, 0, QStringLiteral("Game:"), m_chkGame);
    addRow(0, 2, QStringLiteral("Wine:"), m_chkWine);
    addRow(1, 0, QStringLiteral("Prefix:"), m_chkPrefix);
    addRow(1, 2, QStringLiteral("DXVK:"), m_chkDxvk);
    addRow(2, 0, QStringLiteral("BepInEx:"), m_chkBepInEx);
    addRow(2, 2, QStringLiteral("Vulkan:"), m_chkVulkan);
    addRow(3, 0, QStringLiteral("Shortcuts:"), m_chkShortcuts);

    statusLayout->addLayout(grid);
    layout->addWidget(statusCard);

    // Prefix & Setup Options Card
    auto* setupCard = new QFrame(page);
    setupCard->setObjectName(QStringLiteral("card"));
    auto* setupLayout = new QVBoxLayout(setupCard);
    setupLayout->setContentsMargins(14, 12, 14, 12);
    setupLayout->setSpacing(10);

    auto* secPrefixHeader = new QHBoxLayout();
    auto* secPrefix = new QLabel(QStringLiteral("WINE PREFIX & ONE-CLICK INSTALLER"), setupCard);
    secPrefix->setObjectName(QStringLiteral("sectionTitle"));
    auto* wizardBtn = new QPushButton(QStringLiteral("✨  Launch Setup Wizard..."), setupCard);
    wizardBtn->setFixedHeight(30);
    connect(wizardBtn, &QPushButton::clicked, this, &MainWindow::openSetupWizard);
    secPrefixHeader->addWidget(secPrefix);
    secPrefixHeader->addStretch();
    secPrefixHeader->addWidget(wizardBtn);
    setupLayout->addLayout(secPrefixHeader);

    m_prefixDedicatedRadio = new QRadioButton(QStringLiteral("Dedicated Koikatsu prefix (Recommended — clean & isolated)"), setupCard);
    m_prefixSystemRadio = new QRadioButton(QStringLiteral("System default Wine prefix (~/.wine)"), setupCard);
    m_prefixCustomRadio = new QRadioButton(QStringLiteral("Custom Wine prefix:"), setupCard);

    auto* customPrefixRow = new QHBoxLayout();
    customPrefixRow->setContentsMargins(24, 0, 0, 0);
    m_customPrefixEdit = new QLineEdit(setupCard);
    m_customPrefixEdit->setPlaceholderText(QStringLiteral("/path/to/wineprefix"));
    m_customPrefixBrowseBtn = new QPushButton(QStringLiteral("Browse..."), setupCard);
    connect(m_customPrefixBrowseBtn, &QPushButton::clicked, this, [this]() {
        const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Wine Prefix Folder"), QDir::homePath());
        if (!d.isEmpty()) {
            m_customPrefixEdit->setText(d);
            m_prefixCustomRadio->setChecked(true);
            syncConfigFromUi();
            m_config.save();
            refreshEnvironmentStatus();
        }
    });
    customPrefixRow->addWidget(m_customPrefixEdit, 1);
    customPrefixRow->addWidget(m_customPrefixBrowseBtn);

    m_effectivePrefixLabel = new QLabel(setupCard);
    m_effectivePrefixLabel->setObjectName(QStringLiteral("mutedLabel"));
    m_effectivePrefixLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto onPrefixChanged = [this]() {
        if (m_updatingUi) return;
        const bool isCustom = m_prefixCustomRadio->isChecked();
        m_customPrefixEdit->setEnabled(isCustom);
        m_customPrefixBrowseBtn->setEnabled(isCustom);
        syncConfigFromUi();
        m_config.save();
        refreshEnvironmentStatus();
    };
    connect(m_prefixDedicatedRadio, &QRadioButton::toggled, this, onPrefixChanged);
    connect(m_prefixSystemRadio, &QRadioButton::toggled, this, onPrefixChanged);
    connect(m_prefixCustomRadio, &QRadioButton::toggled, this, onPrefixChanged);
    connect(m_customPrefixEdit, &QLineEdit::editingFinished, this, onPrefixChanged);

    setupLayout->addWidget(m_prefixDedicatedRadio);
    setupLayout->addWidget(m_prefixSystemRadio);
    setupLayout->addWidget(m_prefixCustomRadio);
    setupLayout->addLayout(customPrefixRow);
    setupLayout->addWidget(m_effectivePrefixLabel);

    auto* sep = new QFrame(setupCard);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background-color: #283044; max-height: 1px;"));
    setupLayout->addWidget(sep);

    m_optInitPrefix = new QCheckBox(QStringLiteral("Initialize / update 64-bit Wine prefix (Windows 10 mode)"), setupCard);
    m_optInstallDxvk = new QCheckBox(QStringLiteral("Download & install latest DXVK (D3D9/D3D10/D3D11/DXGI → Vulkan)"), setupCard);
    m_optRegisterOverrides = new QCheckBox(QStringLiteral("Register DXVK, BepInEx (winhttp=n,b) & Wayland driver in registry"), setupCard);
    m_optLinkFonts = new QCheckBox(QStringLiteral("Link system Latin & Japanese (CJK) fonts into prefix"), setupCard);
    m_optInstallShortcuts = new QCheckBox(QStringLiteral("Install Start Menu (.desktop) shortcuts for Launcher, Koikatsu & Studio"), setupCard);

    m_optInitPrefix->setChecked(true);
    m_optInstallDxvk->setChecked(true);
    m_optRegisterOverrides->setChecked(true);
    m_optLinkFonts->setChecked(true);
    m_optInstallShortcuts->setChecked(true);

    setupLayout->addWidget(m_optInitPrefix);
    setupLayout->addWidget(m_optInstallDxvk);
    setupLayout->addWidget(m_optRegisterOverrides);
    setupLayout->addWidget(m_optLinkFonts);
    setupLayout->addWidget(m_optInstallShortcuts);

    auto* actionsRow = new QHBoxLayout();
    actionsRow->setSpacing(8);
    m_runSetupBtn = new QPushButton(QStringLiteral("⚡  Run Ideal Linux Setup"), setupCard);
    m_runSetupBtn->setObjectName(QStringLiteral("setupPrimaryBtn"));
    connect(m_runSetupBtn, &QPushButton::clicked, this, &MainWindow::runIdealSetup);

    m_installShortcutsBtn = new QPushButton(QStringLiteral("Install Shortcuts"), setupCard);
    connect(m_installShortcutsBtn, &QPushButton::clicked, this, &MainWindow::installShortcutsOnly);

    m_wineCfgBtn = new QPushButton(QStringLiteral("winecfg"), setupCard);
    connect(m_wineCfgBtn, &QPushButton::clicked, this, &MainWindow::openWineCfg);

    auto* openFolderBtn = new QPushButton(QStringLiteral("Game Folder"), setupCard);
    connect(openFolderBtn, &QPushButton::clicked, this, &MainWindow::openGameFolder);

    actionsRow->addWidget(m_runSetupBtn, 1);
    actionsRow->addWidget(m_installShortcutsBtn);
    actionsRow->addWidget(m_wineCfgBtn);
    actionsRow->addWidget(openFolderBtn);
    setupLayout->addLayout(actionsRow);

    m_setupStageLabel = new QLabel(QStringLiteral("Ready to configure Wine & DXVK."), setupCard);
    m_setupStageLabel->setObjectName(QStringLiteral("mutedLabel"));
    m_setupProgress = new QProgressBar(setupCard);
    m_setupProgress->setRange(0, 100);
    m_setupProgress->setValue(0);

    m_setupLogView = new QPlainTextEdit(setupCard);
    m_setupLogView->setObjectName(QStringLiteral("logView"));
    m_setupLogView->setReadOnly(true);
    m_setupLogView->setMinimumHeight(110);
    m_setupLogView->setMaximumHeight(170);

    setupLayout->addWidget(m_setupStageLabel);
    setupLayout->addWidget(m_setupProgress);
    setupLayout->addWidget(m_setupLogView);

    layout->addWidget(setupCard);
    layout->addStretch();

    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildLogsPage() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 2, 0, 0);
    layout->setSpacing(10);

    auto* logCard = new QFrame(page);
    logCard->setObjectName(QStringLiteral("card"));
    auto* logLayout = new QVBoxLayout(logCard);
    logLayout->setContentsMargins(14, 12, 14, 12);
    logLayout->setSpacing(8);

    auto* logHdr = new QHBoxLayout();
    auto* secLog = new QLabel(QStringLiteral("LAUNCHER & PROCESS LOG"), logCard);
    secLog->setObjectName(QStringLiteral("sectionTitle"));
    auto* openBepLogBtn = new QPushButton(QStringLiteral("Open BepInEx Log"), logCard);
    auto* copyLogBtn = new QPushButton(QStringLiteral("Copy"), logCard);
    auto* clearLogBtn = new QPushButton(QStringLiteral("Clear"), logCard);
    connect(openBepLogBtn, &QPushButton::clicked, this, &MainWindow::openBepInExLog);
    connect(copyLogBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_runtimeLogView->toPlainText());
    });
    connect(clearLogBtn, &QPushButton::clicked, this, [this]() { m_runtimeLogView->clear(); });

    logHdr->addWidget(secLog);
    logHdr->addStretch();
    logHdr->addWidget(openBepLogBtn);
    logHdr->addWidget(copyLogBtn);
    logHdr->addWidget(clearLogBtn);
    logLayout->addLayout(logHdr);

    m_runtimeLogView = new QPlainTextEdit(logCard);
    m_runtimeLogView->setObjectName(QStringLiteral("logView"));
    m_runtimeLogView->setReadOnly(true);
    logLayout->addWidget(m_runtimeLogView, 1);

    layout->addWidget(logCard, 1);
    return page;
}

void MainWindow::populateResolutions() {
    m_resPresetCombo->clear();

    QList<QSize> nativeSizes;
    for (QScreen* scr : QGuiApplication::screens()) {
        const QSize phys(qRound(scr->geometry().width() * scr->devicePixelRatio()),
                         qRound(scr->geometry().height() * scr->devicePixelRatio()));
        if (phys.width() >= 640 && phys.height() >= 480 && !nativeSizes.contains(phys)) {
            nativeSizes.append(phys);
        }
    }

    QList<QSize> presets = {
        {1280, 720},
        {1366, 768},
        {1600, 900},
        {1920, 1080},
        {1920, 1200},
        {2560, 1080},
        {2560, 1440},
        {3440, 1440},
        {3840, 2160}
    };
    for (const QSize& ns : nativeSizes) {
        if (!presets.contains(ns)) {
            presets.append(ns);
        }
    }
    std::sort(presets.begin(), presets.end(), [](const QSize& a, const QSize& b) {
        return (a.width() * a.height()) < (b.width() * b.height());
    });

    for (const QSize& sz : presets) {
        QString label = SetupXml::formatSizeString(sz.width(), sz.height());
        if (nativeSizes.contains(sz)) {
            label += QStringLiteral("  ★ Native");
        }
        m_resPresetCombo->addItem(label, sz);
    }
    m_resPresetCombo->addItem(QStringLiteral("Custom Resolution..."), QSize());
}

void MainWindow::populateMonitors() {
    m_displayCombo->clear();
    const QList<QScreen*> qtScreens = QGuiApplication::screens();
    const QList<X11MonitorInfo> x11Monitors = WineManager::listX11Monitors();

    // Prefer xrandr --listmonitors order when available: on Wayland, QGuiApplication::primaryScreen()
    // just returns screens().first() (connector order) instead of the real KDE/compositor Primary display,
    // whereas XWayland's xrandr matches the exact monitor numbering Wine & Unity see!
    if (!x11Monitors.isEmpty()) {
        for (int i = 0; i < x11Monitors.size(); ++i) {
            const X11MonitorInfo& xm = x11Monitors[i];
            QString resStr;
            for (QScreen* s : qtScreens) {
                if (s->name().compare(xm.name, Qt::CaseInsensitive) == 0) {
                    const int w = qRound(s->geometry().width() * s->devicePixelRatio());
                    const int h = qRound(s->geometry().height() * s->devicePixelRatio());
                    resStr = QStringLiteral(" (%1×%2)").arg(w).arg(h);
                    break;
                }
            }
            const QString suffix = xm.isPrimary ? QStringLiteral("  ★ Primary") : QString();
            m_displayCombo->addItem(
                QStringLiteral("Monitor %1 — %2%3%4").arg(i + 1).arg(xm.name, resStr, suffix),
                i);
        }
        return;
    }

    if (qtScreens.isEmpty()) {
        m_displayCombo->addItem(QStringLiteral("Monitor 1 (Primary)"), 0);
        return;
    }

    QList<QScreen*> screens = qtScreens;
    QScreen* primary = QGuiApplication::primaryScreen();
    if (primary && screens.contains(primary)) {
        screens.removeOne(primary);
        screens.prepend(primary);
    }

    for (int i = 0; i < screens.size(); ++i) {
        QScreen* s = screens[i];
        const int w = qRound(s->geometry().width() * s->devicePixelRatio());
        const int h = qRound(s->geometry().height() * s->devicePixelRatio());
        const QString suffix = (s == primary) ? QStringLiteral("  ★ Primary") : QString();
        m_displayCombo->addItem(
            QStringLiteral("Monitor %1 — %2 (%3×%4)%5").arg(i + 1).arg(s->name()).arg(w).arg(h).arg(suffix),
            i);
    }
}

void MainWindow::populateLanguages() {
    m_updatingUi = true;
    m_languageCombo->clear();

    const QStringList installed = WineManager::installedTranslationLanguages(m_game.directory);
    auto hasInstalled = [&](const QString& code) {
        for (const QString& dir : installed) {
            if (dir.compare(code, Qt::CaseInsensitive) == 0) return true;
        }
        return false;
    };

    const QList<QPair<QString, QString>> standardLangs = {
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

    QStringList addedCodes;
    for (const auto& pair : standardLangs) {
        QString label = pair.second;
        if (pair.first != QStringLiteral("ja") && hasInstalled(pair.first)) {
            label += QStringLiteral("  ✓");
        }
        m_languageCombo->addItem(label, pair.first);
        addedCodes << pair.first.toLower();
    }

    // Add any extra translation folders present in BepInEx/Translation/
    for (const QString& code : installed) {
        if (!addedCodes.contains(code.toLower())) {
            m_languageCombo->addItem(QStringLiteral("%1  ✓").arg(code), code);
            addedCodes << code.toLower();
        }
    }

    const QString currentLang = WineManager::readGameLanguage(m_game, m_setup);
    int matchIdx = -1;
    for (int i = 0; i < m_languageCombo->count(); ++i) {
        if (m_languageCombo->itemData(i).toString().compare(currentLang, Qt::CaseInsensitive) == 0) {
            matchIdx = i;
            break;
        }
    }
    if (matchIdx < 0 && !currentLang.isEmpty()) {
        m_languageCombo->addItem(currentLang, currentLang);
        matchIdx = m_languageCombo->count() - 1;
    }
    m_languageCombo->setCurrentIndex(matchIdx >= 0 ? matchIdx : 0);
    m_updatingUi = false;
}

void MainWindow::selectPresetForResolution(int w, int h) {
    m_updatingUi = true;
    int matchIdx = m_resPresetCombo->count() - 1; // Custom
    for (int i = 0; i < m_resPresetCombo->count() - 1; ++i) {
        const QSize sz = m_resPresetCombo->itemData(i).toSize();
        if (sz.width() == w && sz.height() == h) {
            matchIdx = i;
            break;
        }
    }
    m_resPresetCombo->setCurrentIndex(matchIdx);
    m_customResRow->setVisible(matchIdx == m_resPresetCombo->count() - 1);
    m_updatingUi = false;
}

void MainWindow::applyWindowMode(WindowMode mode) {
    m_updatingUi = true;
    m_windowedBtn->setChecked(mode == WindowMode::Windowed);
    m_borderlessBtn->setChecked(mode == WindowMode::Borderless);
    m_fullscreenBtn->setChecked(mode == WindowMode::Fullscreen);
    m_updatingUi = false;

    m_setup.fullScreen = (mode == WindowMode::Fullscreen);
    m_config.borderlessWindow = (mode == WindowMode::Borderless);
    syncSetupFromUi();
    m_config.save();
}

void MainWindow::loadGameDirectory(const QString& dir) {
    m_game = GameDetector::detect(dir);
    m_config = AppConfig::loadForGame(m_game.isValid() ? m_game.directory : dir);

    // Smart first-run prefix detection if no saved config exists yet for this game dir
    const QString cfgPath = AppConfig::gameConfigPath(m_game.directory);
    if (m_game.isValid() && !QFileInfo::exists(cfgPath)) {
        const QString dedicated = GameDetector::recommendedDedicatedPrefix(m_game.directory);
        const QString sysWine = QDir::homePath() + QStringLiteral("/.wine");
        if (!QFileInfo::exists(QDir(dedicated).filePath(QStringLiteral("drive_c"))) &&
            WineManager::isDxvkInstalledInPrefix(sysWine)) {
            m_config.prefixMode = PrefixMode::SystemDefault;
        }
    }

    if (m_game.isValid()) {
        AppConfig::saveLastGameDir(m_game.directory);
        // Remember setupCompleted=false when no config file exists yet (first-run trigger)
        if (!QFileInfo::exists(cfgPath)) {
            m_config.setupCompleted = false;
        }
        m_gameTitleLabel->setText(m_game.displayName);
        m_gameDirEdit->setText(m_game.directory);
        m_missingDirBtn->setVisible(false);

        m_iconLabel->setPixmap(QIcon(QStringLiteral(":/icons/koikatsu-launcher.png")).pixmap(46, 46));

        m_launchGameBtn->setText(QStringLiteral("▶  %1").arg(m_game.displayName));
        m_launchGameBtn->setEnabled(m_game.hasMainExe());
        m_launchStudioBtn->setText(QStringLiteral("🎬  CharaStudio"));
        m_launchStudioBtn->setEnabled(m_game.hasStudioExe());
        m_launchVrBtn->setVisible(m_game.hasVrExe());
        m_launchKKManagerBtn->setVisible(m_game.hasKKManager());
        if (m_game.hasKKManager()) {
            m_launchKKManagerBtn->setToolTip(m_game.kkManagerExePath);
        }

        QString xmlErr;
        if (SetupXml::load(m_game.setupXmlPath(), m_setup, &xmlErr)) {
            appendRuntimeLog(QStringLiteral("Loaded %1 (%2×%3, %4)")
                                 .arg(m_game.setupXmlPath())
                                 .arg(m_setup.width)
                                 .arg(m_setup.height)
                                 .arg(m_setup.fullScreen ? QStringLiteral("Fullscreen") : QStringLiteral("Windowed")));
        } else {
            m_setup = SetupSettings{};
            if (QScreen* primary = QGuiApplication::primaryScreen()) {
                m_setup.width = qRound(primary->geometry().width() * primary->devicePixelRatio());
                m_setup.height = qRound(primary->geometry().height() * primary->devicePixelRatio());
            }
            appendRuntimeLog(QStringLiteral("No existing setup.xml (%1) — defaults ready.").arg(xmlErr));
        }
    } else {
        m_gameTitleLabel->setText(QStringLiteral("Koikatsu Not Detected"));
        m_gameDirEdit->setText(dir);
        m_missingDirBtn->setVisible(true);
        m_iconLabel->setPixmap(QIcon(QStringLiteral(":/icons/koikatsu-launcher.png")).pixmap(46, 46));
        m_launchGameBtn->setText(QStringLiteral("▶  Koikatsu"));
        m_launchGameBtn->setEnabled(false);
        m_launchStudioBtn->setText(QStringLiteral("🎬  CharaStudio"));
        m_launchStudioBtn->setEnabled(false);
        m_launchVrBtn->setVisible(false);
        m_launchKKManagerBtn->setVisible(false);
    }

    syncUiFromSetup();
    populateLanguages();
    syncUiFromConfig();
    refreshEnvironmentStatus();
}

void MainWindow::syncUiFromSetup() {
    m_updatingUi = true;
    const WindowMode mode = m_setup.fullScreen
                                ? WindowMode::Fullscreen
                                : (m_config.borderlessWindow ? WindowMode::Borderless : WindowMode::Windowed);
    m_windowedBtn->setChecked(mode == WindowMode::Windowed);
    m_borderlessBtn->setChecked(mode == WindowMode::Borderless);
    m_fullscreenBtn->setChecked(mode == WindowMode::Fullscreen);

    m_widthSpin->setValue(m_setup.width);
    m_heightSpin->setValue(m_setup.height);
    m_updatingUi = false;

    selectPresetForResolution(m_setup.width, m_setup.height);

    m_updatingUi = true;
    const int qIdx = m_qualityCombo->findData(m_setup.quality);
    m_qualityCombo->setCurrentIndex(qIdx >= 0 ? qIdx : 1);

    if (m_setup.display >= 0 && m_setup.display < m_displayCombo->count()) {
        m_displayCombo->setCurrentIndex(m_setup.display);
    } else {
        m_displayCombo->setCurrentIndex(0);
    }
    m_updatingUi = false;
}

void MainWindow::syncSetupFromUi() {
    m_setup.fullScreen = m_fullscreenBtn->isChecked();
    m_setup.width = m_widthSpin->value();
    m_setup.height = m_heightSpin->value();
    m_setup.quality = m_qualityCombo->currentData().toInt();
    m_setup.display = m_displayCombo->currentData().toInt();

    if (m_game.isValid()) {
        QString err;
        if (!SetupXml::save(m_game.setupXmlPath(), m_setup, &err)) {
            appendRuntimeLog(QStringLiteral("[WARN] Failed to save setup.xml: ") + err);
        }
    }
}

void MainWindow::syncUiFromConfig() {
    m_updatingUi = true;
    const WindowMode mode = m_setup.fullScreen
                                ? WindowMode::Fullscreen
                                : (m_config.borderlessWindow ? WindowMode::Borderless : WindowMode::Windowed);
    m_windowedBtn->setChecked(mode == WindowMode::Windowed);
    m_borderlessBtn->setChecked(mode == WindowMode::Borderless);
    m_fullscreenBtn->setChecked(mode == WindowMode::Fullscreen);

    m_enableDxvkCheck->setChecked(m_config.enableDxvk);
    m_dxvkHudCombo->setEnabled(m_config.enableDxvk);
    const int hudIdx = m_dxvkHudCombo->findData(m_config.dxvkHud);
    m_dxvkHudCombo->setCurrentIndex(hudIdx >= 0 ? hudIdx : 0);

    m_enableBepInExCheck->setChecked(m_config.enableBepInEx);
    const int conIdx = m_bepinexConsoleCombo->findData(m_config.bepinexConsoleMode);
    m_bepinexConsoleCombo->setCurrentIndex(conIdx >= 0 ? conIdx : 0);
    m_closeOnLaunchCheck->setChecked(m_config.closeOnLaunch);
    m_wineWaylandCheck->setChecked(m_config.useWineWayland);
    m_gamescopeCheck->setChecked(m_config.useGamescope);

    m_prefixDedicatedRadio->setChecked(m_config.prefixMode == PrefixMode::Dedicated);
    m_prefixSystemRadio->setChecked(m_config.prefixMode == PrefixMode::SystemDefault);
    m_prefixCustomRadio->setChecked(m_config.prefixMode == PrefixMode::Custom);
    m_customPrefixEdit->setText(m_config.customPrefixPath);
    m_customPrefixEdit->setEnabled(m_config.prefixMode == PrefixMode::Custom);
    m_customPrefixBrowseBtn->setEnabled(m_config.prefixMode == PrefixMode::Custom);

    m_wineBinEdit->setText(m_config.wineExecutable);
    const int syncIdx = m_syncModeCombo->findData(m_config.syncMode);
    m_syncModeCombo->setCurrentIndex(syncIdx >= 0 ? syncIdx : 0);
    m_dxvkCacheCheck->setChecked(m_config.enableDxvkStateCache);
    m_laaCheck->setChecked(m_config.enableLargeAddressAware);
    m_passUnityArgsCheck->setChecked(m_config.passUnityScreenArgs);
    m_gameModeCheck->setChecked(m_config.useGameMode);
    m_mangoHudCheck->setChecked(m_config.useMangoHud);
    m_extraArgsEdit->setText(m_config.extraGameArgs);
    m_extraGamescopeArgsEdit->setText(m_config.extraGamescopeArgs);
    m_customEnvEdit->setPlainText(m_config.customEnvVars);
    m_updatingUi = false;
}

void MainWindow::syncConfigFromUi() {
    m_config.gameDir = m_game.directory;
    m_config.borderlessWindow = m_borderlessBtn->isChecked();
    m_config.enableDxvk = m_enableDxvkCheck->isChecked();
    m_config.dxvkHud = m_dxvkHudCombo->currentData().toString();
    m_config.enableBepInEx = m_enableBepInExCheck->isChecked();
    m_config.bepinexConsoleMode = m_bepinexConsoleCombo->currentData().toString();
    m_config.closeOnLaunch = m_closeOnLaunchCheck->isChecked();
    m_config.useWineWayland = m_wineWaylandCheck->isChecked();
    m_config.useGamescope = m_gamescopeCheck->isChecked();

    if (m_prefixSystemRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::SystemDefault;
    } else if (m_prefixCustomRadio->isChecked()) {
        m_config.prefixMode = PrefixMode::Custom;
    } else {
        m_config.prefixMode = PrefixMode::Dedicated;
    }
    m_config.customPrefixPath = m_customPrefixEdit->text().trimmed();

    m_config.wineExecutable = m_wineBinEdit->text().trimmed().isEmpty()
                                  ? QStringLiteral("wine")
                                  : m_wineBinEdit->text().trimmed();
    m_config.syncMode = m_syncModeCombo->currentData().toString();
    m_config.enableDxvkStateCache = m_dxvkCacheCheck->isChecked();
    m_config.enableLargeAddressAware = m_laaCheck->isChecked();
    m_config.passUnityScreenArgs = m_passUnityArgsCheck->isChecked();
    m_config.useGameMode = m_gameModeCheck->isChecked();
    m_config.useMangoHud = m_mangoHudCheck->isChecked();
    m_config.extraGameArgs = m_extraArgsEdit->text().trimmed();
    m_config.extraGamescopeArgs = m_extraGamescopeArgsEdit->text().trimmed();
    m_config.customEnvVars = m_customEnvEdit->toPlainText();
}

void MainWindow::refreshEnvironmentStatus() {
    m_wineStatus = WineManager::inspect(m_config);

    // Single compact status pill on the minimalist Launch header
    if (!m_game.isValid()) {
        setPillStyle(m_statusBadge, QStringLiteral("Drop into Koikatsu folder or select folder"), QStringLiteral("warn"));
    } else if (!m_wineStatus.wineFound) {
        setPillStyle(m_statusBadge, QStringLiteral("Wine not found"), QStringLiteral("err"));
    } else if (m_wineStatus.dxvkInstalled) {
        QString text = QStringLiteral("Ready  •  DXVK %1").arg(m_wineStatus.dxvkVersion);
        if (m_config.useGamescope && m_wineStatus.gamescopeFound) {
            text += QStringLiteral("  •  Gamescope");
        } else if (m_config.useWineWayland && m_wineStatus.waylandSessionActive) {
            text += QStringLiteral("  •  Wayland");
        }
        setPillStyle(m_statusBadge, text, QStringLiteral("ok"));
    } else {
        setPillStyle(m_statusBadge, QStringLiteral("DXVK not installed"), QStringLiteral("warn"));
    }

    // First-run setup nudge banner on Launch tab
    const bool needsSetup = m_game.isValid() && (!m_wineStatus.prefixExists || !m_wineStatus.dxvkInstalled || !m_wineStatus.wineFound);
    m_nudgeBanner->setVisible(needsSetup);
    if (!m_wineStatus.wineFound) {
        m_nudgeLabel->setText(QStringLiteral("Wine was not found. Install Wine or choose a custom Wine binary in Settings."));
    } else if (!m_wineStatus.prefixExists) {
        m_nudgeLabel->setText(QStringLiteral("Wine prefix isn't initialized yet. Click 'Setup DXVK' to configure an ideal Koikatsu setup."));
    } else if (!m_wineStatus.dxvkInstalled) {
        m_nudgeLabel->setText(QStringLiteral("DXVK isn't installed in this prefix yet. Click 'Setup DXVK' to install and enable it automatically."));
    }

    // Settings -> Setup checklist
    m_chkGame->setText(m_game.isValid()
                           ? QStringLiteral("✓  %1%2").arg(m_game.displayName, m_game.hasStudioExe() ? QStringLiteral(" + CharaStudio") : QString())
                           : QStringLiteral("✕  Not detected"));
    m_chkGame->setStyleSheet(m_game.isValid() ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #f87171;"));

    m_chkWine->setText(m_wineStatus.wineFound
                           ? QStringLiteral("✓  %1").arg(m_wineStatus.wineVersion.isEmpty() ? m_wineStatus.winePath : m_wineStatus.wineVersion)
                           : QStringLiteral("✕  Not found"));
    m_chkWine->setStyleSheet(m_wineStatus.wineFound ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #f87171;"));

    m_chkPrefix->setText(m_wineStatus.prefixExists ? QStringLiteral("✓  Initialized") : QStringLiteral("⚠  Will be created during setup"));
    m_chkPrefix->setStyleSheet(m_wineStatus.prefixExists ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #fbbf24;"));

    m_chkDxvk->setText(m_wineStatus.dxvkInstalled
                           ? QStringLiteral("✓  Installed (%1)%2")
                                 .arg(m_wineStatus.dxvkVersion, m_wineStatus.dxvkOverrideRegistered ? QStringLiteral(" + Registry OK") : QString())
                           : QStringLiteral("⚠  Not installed yet"));
    m_chkDxvk->setStyleSheet(m_wineStatus.dxvkInstalled ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #fbbf24;"));

    if (m_game.hasBepInEx()) {
        m_chkBepInEx->setText(m_wineStatus.winHttpOverrideRegistered
                                  ? QStringLiteral("✓  Detected + winhttp registered")
                                  : QStringLiteral("✓  Detected (winhttp=n,b injected on launch)"));
        m_chkBepInEx->setStyleSheet(QStringLiteral("color: #4ade80;"));
    } else {
        m_chkBepInEx->setText(QStringLiteral("•  Not present in game folder"));
        m_chkBepInEx->setStyleSheet(QStringLiteral("color: #96a0b5;"));
    }

    m_chkVulkan->setText(m_wineStatus.vulkanIcdFound
                             ? QStringLiteral("✓  Vulkan driver detected%1").arg(m_wineStatus.ntsyncAvailable ? QStringLiteral(" • NTSync ready") : QString())
                             : QStringLiteral("⚠  No Vulkan ICD found in /usr/share/vulkan/icd.d"));
    m_chkVulkan->setStyleSheet(m_wineStatus.vulkanIcdFound ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #fbbf24;"));

    const bool shortcutsOk = DesktopInstaller::areShortcutsInstalled();
    m_chkShortcuts->setText(shortcutsOk ? QStringLiteral("✓  Installed in Start Menu") : QStringLiteral("•  Not installed yet"));
    m_chkShortcuts->setStyleSheet(shortcutsOk ? QStringLiteral("color: #4ade80;") : QStringLiteral("color: #96a0b5;"));

    QString prefixNote = QStringLiteral("Active prefix path: %1").arg(m_wineStatus.prefixPath);
    if (m_config.prefixMode == PrefixMode::Dedicated && !m_game.directory.isEmpty() && !GameDetector::isPosixFilesystem(m_game.directory)) {
        prefixNote += QStringLiteral("  (stored in ~/.local/share because game drive is non-POSIX)");
    }
    m_effectivePrefixLabel->setText(prefixNote);

    m_wineWaylandCheck->setEnabled(m_wineStatus.waylandSessionActive);
    m_wineWaylandCheck->setText(m_wineStatus.waylandSessionActive
                                    ? QStringLiteral("Native Wine Wayland (fixes mixed-DPI scaling)")
                                    : QStringLiteral("Native Wine Wayland (requires Wayland session)"));

    m_gamescopeCheck->setEnabled(m_wineStatus.gamescopeFound);
    m_gamescopeCheck->setText(m_wineStatus.gamescopeFound
                                  ? QStringLiteral("Use Gamescope")
                                  : QStringLiteral("Use Gamescope (not installed)"));

    m_gameModeCheck->setEnabled(m_wineStatus.gameModeFound);
    m_gameModeCheck->setText(m_wineStatus.gameModeFound
                                 ? QStringLiteral("Use GameMode (gamemoderun)")
                                 : QStringLiteral("Use GameMode (not installed)"));
    m_mangoHudCheck->setEnabled(m_wineStatus.mangoHudFound);
    m_mangoHudCheck->setText(m_wineStatus.mangoHudFound
                                 ? QStringLiteral("Use MangoHud")
                                 : QStringLiteral("Use MangoHud (not installed)"));

    refreshFolderButtons();
}

void MainWindow::refreshFolderButtons() {
    for (const FolderShortcut& item : m_folderShortcuts) {
        QString fullPath;
        if (item.relativePath == QStringLiteral("$PREFIX")) {
            fullPath = m_config.effectiveWinePrefix();
        } else if (item.relativePath == QStringLiteral("$BEPLOG")) {
            fullPath = m_game.directory.isEmpty() ? QString() : QDir(m_game.directory).filePath(QStringLiteral("BepInEx/LogOutput.log"));
        } else if (item.relativePath == QStringLiteral("$VIDEOEXPORT") && !m_game.directory.isEmpty()) {
            const QString outDir = QDir(m_game.directory).filePath(QStringLiteral("UserData/VideoExport/Output"));
            fullPath = QFileInfo::exists(outDir) ? outDir : QDir(m_game.directory).filePath(QStringLiteral("UserData/VideoExport"));
        } else if (!m_game.directory.isEmpty()) {
            fullPath = item.relativePath.isEmpty() ? m_game.directory : QDir(m_game.directory).filePath(item.relativePath);
        }

        const bool exists = !fullPath.isEmpty() && QFileInfo::exists(fullPath);
        item.button->setEnabled(exists);
        item.button->setToolTip(exists ? fullPath : QStringLiteral("Not found: %1").arg(fullPath.isEmpty() ? item.relativePath : fullPath));
    }
}

void MainWindow::launchTarget(const QString& targetLabel, const QString& exePath) {
    if (!m_game.isValid() || exePath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Cannot Launch"), QStringLiteral("Please select a valid Koikatsu installation folder first."));
        return;
    }

    syncSetupFromUi();
    syncConfigFromUi();
    m_config.save();

    const QString wineBin = WineManager::resolveWineBinary(m_config.wineExecutable);
    if (wineBin.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("Wine Not Found"),
                              QStringLiteral("Could not find Wine executable '%1'.\nInstall Wine or set its path in Settings.").arg(m_config.wineExecutable));
        return;
    }

    if (m_config.enableBepInEx && m_game.hasBepInEx()) {
        QString cfgMsg;
        WineManager::applyBepInExConsoleSetting(m_game.directory, m_config.bepinexConsoleMode, &cfgMsg);
        if (!cfgMsg.isEmpty()) {
            appendRuntimeLog(cfgMsg);
        }
    }

    if (m_config.useWineWayland && !m_config.useGamescope) {
        QString waylandRegMsg;
        WineManager::ensureWaylandDriverRegistered(m_config, &waylandRegMsg);
        if (!waylandRegMsg.isEmpty()) {
            appendRuntimeLog(waylandRegMsg);
        }
    }

    WineManager::syncUnityMonitorRegistry(m_config, m_game, m_setup.display);

    const LaunchCommand cmd = WineManager::buildLaunchCommand(m_config, m_game, m_setup, exePath);
    const QString backendLabel = (m_config.useGamescope && m_wineStatus.gamescopeFound)
                                     ? QStringLiteral("Gamescope")
                                     : (m_config.useWineWayland ? QStringLiteral("Wine Wayland") : QStringLiteral("XWayland/X11"));
    appendRuntimeLog(QStringLiteral("Launching %1: %2 %3").arg(targetLabel, cmd.program, cmd.arguments.join(QLatin1Char(' '))));
    appendRuntimeLog(QStringLiteral("  WINEPREFIX=%1  |  DXVK=%2  |  Backend=%3  |  %4×%5 (%6)")
                         .arg(cmd.environment.value(QStringLiteral("WINEPREFIX")),
                              m_config.enableDxvk ? QStringLiteral("ON") : QStringLiteral("OFF"),
                              backendLabel)
                         .arg(m_setup.width)
                         .arg(m_setup.height)
                         .arg(m_setup.fullScreen ? QStringLiteral("Fullscreen") : (m_config.borderlessWindow ? QStringLiteral("Borderless Window") : QStringLiteral("Windowed"))));

    const bool openNativeTerminal = m_config.enableBepInEx && m_game.hasBepInEx() &&
                                    (m_config.bepinexConsoleMode == QStringLiteral("terminal"));

    // Always launch detached so closing the launcher never terminates Koikatsu/Studio
    QProcess proc;
    proc.setProgram(cmd.program);
    proc.setArguments(cmd.arguments);
    proc.setWorkingDirectory(cmd.workingDirectory);
    proc.setProcessEnvironment(cmd.environment);
    qint64 pid = 0;
    if (!proc.startDetached(&pid)) {
        QMessageBox::critical(this, QStringLiteral("Launch Failed"), QStringLiteral("Failed to start %1.").arg(cmd.program));
        return;
    }

    appendRuntimeLog(QStringLiteral("Started %1 (PID %2, detached — safe to close launcher).").arg(targetLabel).arg(pid));

    QString placeMsg;
    WineManager::spawnX11WindowPlacer(m_config, m_setup, exePath, &placeMsg);
    if (!placeMsg.isEmpty()) {
        appendRuntimeLog(placeMsg);
    }

    if (openNativeTerminal) {
        QString termMsg;
        WineManager::launchBepInExTerminal(m_game.directory, targetLabel + QStringLiteral(" — BepInEx"), pid, &termMsg);
        if (!termMsg.isEmpty()) {
            appendRuntimeLog(termMsg);
        }
    }

    if (m_config.closeOnLaunch) {
        qApp->quit();
    }
}

void MainWindow::launchKKManager() {
    if (!m_game.hasKKManager()) {
        QMessageBox::warning(this, QStringLiteral("KKManager Not Found"),
                             QStringLiteral("KKManager.exe was not found in your Koikatsu folder."));
        return;
    }

    syncConfigFromUi();
    m_config.save();

    const QString wineBin = WineManager::resolveWineBinary(m_config.wineExecutable);
    if (wineBin.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("Wine Not Found"),
                              QStringLiteral("Could not find Wine executable '%1'.").arg(m_config.wineExecutable));
        return;
    }

    const LaunchCommand cmd = WineManager::buildUtilityCommand(m_config, m_game.kkManagerExePath);
    appendRuntimeLog(QStringLiteral("Launching KKManager: %1 %2").arg(cmd.program, cmd.arguments.join(QLatin1Char(' '))));

    QProcess proc;
    proc.setProgram(cmd.program);
    proc.setArguments(cmd.arguments);
    proc.setWorkingDirectory(cmd.workingDirectory);
    proc.setProcessEnvironment(cmd.environment);
    if (!proc.startDetached()) {
        QMessageBox::critical(this, QStringLiteral("Launch Failed"),
                              QStringLiteral("Failed to start KKManager (%1).").arg(m_game.kkManagerExePath));
    }
}

void MainWindow::openSetupWizard() {
    syncSetupFromUi();
    syncConfigFromUi();

    SetupWizard wizard(m_game, m_config, m_setup, this);
    const int res = wizard.exec();

    const GameInstallation newGame = wizard.resultGame();
    if (res == QDialog::Accepted) {
        loadGameDirectory(newGame.isValid() ? newGame.directory : m_game.directory);
        if (wizard.shouldLaunchGameAfterClose() && m_game.hasMainExe()) {
            launchTarget(m_game.displayName, m_game.mainExePath());
        }
    } else if (wizard.wasSkipped()) {
        m_config.setupCompleted = true;
        if (m_game.isValid()) {
            m_config.save();
        }
        refreshEnvironmentStatus();
    }
}

void MainWindow::runIdealSetup() {
    if (m_wineManager->isSetupRunning()) {
        m_wineManager->cancelSetup();
        m_runSetupBtn->setText(QStringLiteral("⚡  Run Ideal Linux Setup"));
        return;
    }

    syncConfigFromUi();
    m_config.save();

    SetupOptions opts;
    opts.initPrefix = m_optInitPrefix->isChecked();
    opts.installDxvk = m_optInstallDxvk->isChecked();
    opts.registerOverrides = m_optRegisterOverrides->isChecked();
    opts.linkSystemFonts = m_optLinkFonts->isChecked();
    opts.installDesktopShortcuts = m_optInstallShortcuts->isChecked();

    m_setupLogView->clear();
    m_setupProgress->setValue(2);
    m_runSetupBtn->setText(QStringLiteral("Cancel Setup"));
    m_wineManager->startSetup(m_config, m_game, opts);
}

void MainWindow::installShortcutsOnly() {
    if (!m_game.isValid()) {
        QMessageBox::warning(this, QStringLiteral("No Game Folder"), QStringLiteral("Please select a valid Koikatsu folder before installing shortcuts."));
        return;
    }
    syncConfigFromUi();
    m_config.save();

    QString err;
    if (DesktopInstaller::installShortcuts(m_game, true, true, &err)) {
        refreshEnvironmentStatus();
        appendRuntimeLog(QStringLiteral("Installed Start Menu shortcuts into ") + DesktopInstaller::applicationsDir());
        QMessageBox::information(this, QStringLiteral("Shortcuts Installed"),
                                 QStringLiteral("Start Menu shortcuts were installed into:\n%1\n\nYou can now launch %2, Studio, or this Launcher directly from your Start Menu.")
                                     .arg(DesktopInstaller::applicationsDir(), m_game.displayName));
    } else {
        QMessageBox::warning(this, QStringLiteral("Shortcut Error"), err);
    }
}

void MainWindow::openWineCfg() {
    syncConfigFromUi();
    const QString wineBin = WineManager::resolveWineBinary(m_config.wineExecutable);
    if (wineBin.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Wine Not Found"), QStringLiteral("Wine binary not found."));
        return;
    }
    QProcess proc;
    QProcessEnvironment env = WineManager::cleanHostEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), m_config.effectiveWinePrefix());
    proc.setProgram(wineBin);
    proc.setArguments({QStringLiteral("winecfg")});
    proc.setProcessEnvironment(env);
    proc.startDetached();
}

void MainWindow::openPathInHost(const QString& path) {
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return;
    }
    const QString xdgOpen = QStandardPaths::findExecutable(QStringLiteral("xdg-open"));
    if (!xdgOpen.isEmpty()) {
        QProcess proc;
        proc.setProgram(xdgOpen);
        proc.setArguments({path});
        proc.setProcessEnvironment(WineManager::cleanHostEnvironment());
        if (proc.startDetached()) {
            return;
        }
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::openGameFolder() {
    if (!m_game.directory.isEmpty()) {
        openPathInHost(m_game.directory);
    }
}

void MainWindow::openBepInExLog() {
    if (m_game.directory.isEmpty()) return;
    const QString logPath = QDir(m_game.directory).filePath(QStringLiteral("BepInEx/LogOutput.log"));
    if (QFileInfo::exists(logPath)) {
        openPathInHost(logPath);
    } else {
        QMessageBox::information(this, QStringLiteral("Log Not Found"), QStringLiteral("BepInEx/LogOutput.log does not exist yet in this folder."));
    }
}

void MainWindow::appendRuntimeLog(const QString& line) {
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    m_runtimeLogView->appendPlainText(QStringLiteral("[%1] %2").arg(ts, line));
}
