#pragma once

#include "AppConfig.h"
#include "GameDetector.h"
#include "SetupXml.h"
#include "WineManager.h"

#include <QMainWindow>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTabWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(const QString& initialGameDir, bool openSetupTab = false, QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    enum class WindowMode {
        Windowed,
        Borderless,
        Fullscreen
    };

    void buildUi();
    QWidget* buildLaunchTab();
    QWidget* buildFoldersTab();
    QWidget* buildSettingsTab();
    QWidget* buildGeneralSettingsPage();
    QWidget* buildSetupPage();
    QWidget* buildLogsPage();

    void loadGameDirectory(const QString& dir);
    void populateResolutions();
    void populateMonitors();
    void populateLanguages();
    void syncUiFromSetup();
    void syncSetupFromUi();
    void syncUiFromConfig();
    void syncConfigFromUi();
    void refreshEnvironmentStatus();
    void refreshFolderButtons();

    void selectPresetForResolution(int w, int h);
    void applyWindowMode(WindowMode mode);
    void browseGameDirectory();

    void launchTarget(const QString& targetLabel, const QString& exePath);
    void launchKKManager();
    void openSetupWizard();
    void runIdealSetup();
    void installShortcutsOnly();
    void openWineCfg();
    void openGameFolder();
    void openBepInExLog();
    void openPathInHost(const QString& path);
    void appendRuntimeLog(const QString& line);

    struct FolderShortcut {
        QPushButton* button = nullptr;
        QString relativePath; // empty = game root; "$PREFIX" = wine prefix; "$BEPLOG" = BepInEx/LogOutput.log
    };

    WineManager* m_wineManager = nullptr;
    GameInstallation m_game;
    SetupSettings m_setup;
    AppConfig m_config;
    WineStatus m_wineStatus;
    bool m_updatingUi = false;

    // Main tabs & Settings sub-tabs
    QTabWidget* m_tabs = nullptr;
    QWidget* m_settingsTab = nullptr;
    QTabWidget* m_settingsTabs = nullptr;
    QList<FolderShortcut> m_folderShortcuts;

    // Launch tab (minimalist primary view)
    QLabel* m_iconLabel = nullptr;
    QLabel* m_gameTitleLabel = nullptr;
    QLabel* m_statusBadge = nullptr;
    QPushButton* m_missingDirBtn = nullptr;

    QFrame* m_nudgeBanner = nullptr;
    QLabel* m_nudgeLabel = nullptr;

    QPushButton* m_windowedBtn = nullptr;
    QPushButton* m_borderlessBtn = nullptr;
    QPushButton* m_fullscreenBtn = nullptr;

    QComboBox* m_resPresetCombo = nullptr;
    QWidget* m_customResRow = nullptr;
    QSpinBox* m_widthSpin = nullptr;
    QSpinBox* m_heightSpin = nullptr;

    QPushButton* m_launchGameBtn = nullptr;
    QPushButton* m_launchStudioBtn = nullptr;
    QPushButton* m_launchVrBtn = nullptr;
    QPushButton* m_launchKKManagerBtn = nullptr;

    // Settings -> General & Wine
    QLineEdit* m_gameDirEdit = nullptr;
    QComboBox* m_qualityCombo = nullptr;
    QComboBox* m_displayCombo = nullptr;
    QComboBox* m_languageCombo = nullptr;
    QCheckBox* m_enableDxvkCheck = nullptr;
    QComboBox* m_dxvkHudCombo = nullptr;
    QCheckBox* m_enableBepInExCheck = nullptr;
    QComboBox* m_bepinexConsoleCombo = nullptr;
    QCheckBox* m_closeOnLaunchCheck = nullptr;
    QCheckBox* m_wineWaylandCheck = nullptr;
    QCheckBox* m_gamescopeCheck = nullptr;

    QLineEdit* m_wineBinEdit = nullptr;
    QComboBox* m_syncModeCombo = nullptr;
    QCheckBox* m_dxvkCacheCheck = nullptr;
    QCheckBox* m_laaCheck = nullptr;
    QCheckBox* m_passUnityArgsCheck = nullptr;
    QCheckBox* m_gameModeCheck = nullptr;
    QCheckBox* m_mangoHudCheck = nullptr;
    QLineEdit* m_extraArgsEdit = nullptr;
    QLineEdit* m_extraGamescopeArgsEdit = nullptr;
    QPlainTextEdit* m_customEnvEdit = nullptr;

    // Settings -> Setup & DXVK
    QLabel* m_chkGame = nullptr;
    QLabel* m_chkWine = nullptr;
    QLabel* m_chkPrefix = nullptr;
    QLabel* m_chkDxvk = nullptr;
    QLabel* m_chkBepInEx = nullptr;
    QLabel* m_chkVulkan = nullptr;
    QLabel* m_chkShortcuts = nullptr;

    QRadioButton* m_prefixDedicatedRadio = nullptr;
    QRadioButton* m_prefixSystemRadio = nullptr;
    QRadioButton* m_prefixCustomRadio = nullptr;
    QLineEdit* m_customPrefixEdit = nullptr;
    QPushButton* m_customPrefixBrowseBtn = nullptr;
    QLabel* m_effectivePrefixLabel = nullptr;

    QCheckBox* m_optInitPrefix = nullptr;
    QCheckBox* m_optInstallDxvk = nullptr;
    QCheckBox* m_optRegisterOverrides = nullptr;
    QCheckBox* m_optLinkFonts = nullptr;
    QCheckBox* m_optInstallShortcuts = nullptr;

    QPushButton* m_runSetupBtn = nullptr;
    QPushButton* m_installShortcutsBtn = nullptr;
    QPushButton* m_wineCfgBtn = nullptr;
    QProgressBar* m_setupProgress = nullptr;
    QLabel* m_setupStageLabel = nullptr;
    QPlainTextEdit* m_setupLogView = nullptr;

    // Settings -> Logs
    QPlainTextEdit* m_runtimeLogView = nullptr;
};
