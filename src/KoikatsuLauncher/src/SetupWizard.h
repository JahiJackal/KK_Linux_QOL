#pragma once

#include "AppConfig.h"
#include "GameDetector.h"
#include "SetupXml.h"
#include "WineManager.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QStackedWidget;

class SetupWizard : public QDialog {
    Q_OBJECT

public:
    explicit SetupWizard(
        const GameInstallation& game,
        const AppConfig& config,
        const SetupSettings& setup,
        QWidget* parent = nullptr);
    ~SetupWizard() override;

    GameInstallation resultGame() const { return m_game; }
    AppConfig resultConfig() const { return m_config; }
    SetupSettings resultSetup() const { return m_setup; }
    bool wasSkipped() const { return m_skipped; }
    bool shouldLaunchGameAfterClose() const { return m_launchGameAfterClose; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    QWidget* buildWelcomePage();
    QWidget* buildWineDxvkPage();
    QWidget* buildPreferencesPage();
    QWidget* buildProgressPage();
    QWidget* buildDonePage();

    void goToPage(int index);
    void updateStepIndicators(int activeIndex);
    void refreshDetectedGame(const QString& dir);
    void refreshPrefixStatus();
    void populateResolutions();
    void populateLanguages();
    void syncPreferencesFromState();
    void applyChoicesToState();
    void startInstall();
    void populateSummary();

    WineManager* m_wineManager = nullptr;
    GameInstallation m_game;
    AppConfig m_config;
    SetupSettings m_setup;
    WineStatus m_wineStatus;
    QString m_selectedLanguage;

    bool m_updatingUi = false;
    bool m_skipped = false;
    bool m_launchGameAfterClose = false;
    bool m_installSucceeded = false;

    QList<QLabel*> m_stepPills;
    QStackedWidget* m_stack = nullptr;

    // Navigation footer
    QPushButton* m_backBtn = nullptr;
    QPushButton* m_skipBtn = nullptr;
    QPushButton* m_nextBtn = nullptr;

    // Page 0: Welcome
    QLabel* m_welcomeIcon = nullptr;
    QLabel* m_welcomeTitle = nullptr;
    QLabel* m_welcomePath = nullptr;
    QLabel* m_welcomeDetails = nullptr;
    QLabel* m_sysWineLabel = nullptr;
    QLabel* m_sysVulkanLabel = nullptr;
    QLabel* m_sysSessionLabel = nullptr;

    // Page 1: Wine & DXVK
    QRadioButton* m_prefixDedicatedRadio = nullptr;
    QRadioButton* m_prefixSystemRadio = nullptr;
    QRadioButton* m_prefixCustomRadio = nullptr;
    QLineEdit* m_customPrefixEdit = nullptr;
    QPushButton* m_customPrefixBrowseBtn = nullptr;
    QLabel* m_prefixInfoLabel = nullptr;
    QLabel* m_dxvkStatusPill = nullptr;

    QCheckBox* m_optInitPrefix = nullptr;
    QCheckBox* m_optInstallDxvk = nullptr;
    QCheckBox* m_optRegisterOverrides = nullptr;
    QCheckBox* m_optLinkFonts = nullptr;

    // Page 2: Preferences
    QPushButton* m_modeWindowedBtn = nullptr;
    QPushButton* m_modeBorderlessBtn = nullptr;
    QPushButton* m_modeFullscreenBtn = nullptr;
    QComboBox* m_resCombo = nullptr;
    QComboBox* m_langCombo = nullptr;
    QCheckBox* m_waylandCheck = nullptr;
    QCheckBox* m_gamescopeCheck = nullptr;
    QComboBox* m_consoleCombo = nullptr;

    QCheckBox* m_optShortcutsMaster = nullptr;
    QCheckBox* m_optShortcutLauncher = nullptr;
    QCheckBox* m_optShortcutGame = nullptr;
    QCheckBox* m_optShortcutStudio = nullptr;

    // Page 3: Progress
    QLabel* m_stageLabel = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QPlainTextEdit* m_logView = nullptr;

    // Page 4: Done
    QLabel* m_doneTitle = nullptr;
    QLabel* m_doneSummary = nullptr;
    QPushButton* m_doneLaunchGameBtn = nullptr;
};
