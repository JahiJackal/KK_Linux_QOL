#pragma once

#include "AppConfig.h"
#include "GameDetector.h"
#include "SetupXml.h"

#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRect>
#include <QString>
#include <QStringList>

class QNetworkAccessManager;
class QNetworkReply;

struct WineStatus {
    bool wineFound = false;
    QString winePath;
    QString wineVersion;

    bool winetricksFound = false;
    bool gameModeFound = false;
    bool mangoHudFound = false;
    bool gamescopeFound = false;
    bool waylandSessionActive = false;
    bool ntsyncAvailable = false;
    bool vulkanIcdFound = false;

    QString prefixPath;
    bool prefixExists = false;
    bool dxvkInstalled = false;
    QString dxvkVersion;
    bool dxvkOverrideRegistered = false;
    bool winHttpOverrideRegistered = false;
    bool waylandDriverRegistered = false;
    QString systemDxvkDir;
};

struct SetupOptions {
    bool initPrefix = true;
    bool installDxvk = true;
    bool registerOverrides = true;
    bool linkSystemFonts = true;
    bool installDesktopShortcuts = true;
    bool installLauncherShortcut = true;
    bool installDirectGameShortcut = true;
    bool installDirectStudioShortcut = true;
    bool forceRedownloadDxvk = false;
};

struct X11MonitorInfo {
    QString name;
    bool isPrimary = false;
    QRect rect;
};

struct LaunchCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QProcessEnvironment environment;
};

class WineManager : public QObject {
    Q_OBJECT

public:
    explicit WineManager(QObject* parent = nullptr);
    ~WineManager() override;

    static QProcessEnvironment cleanHostEnvironment();
    static QString resolveWineBinary(const QString& configured);
    static QString resolveWineserverBinary(const QString& wineBinary);
    static WineStatus inspect(const AppConfig& config);
    static bool isDxvkInstalledInPrefix(const QString& prefixPath, QString* versionOut = nullptr);
    static bool ensureWaylandDriverRegistered(const AppConfig& config, QString* logMessage = nullptr);
    static void syncUnityMonitorRegistry(const AppConfig& config, const GameInstallation& game, int displayIndex);
    static QList<X11MonitorInfo> parseXrandrMonitors(const QString& xrandrOutput);
    static QList<X11MonitorInfo> listX11Monitors();
    static bool x11MonitorRect(int displayIndex, QRect& outRect);
    static void spawnX11WindowPlacer(const AppConfig& config, const SetupSettings& setup, const QString& exePath, QString* logMessage = nullptr);
    static bool applyBepInExConsoleSetting(const QString& gameDir, const QString& consoleMode, QString* logMessage = nullptr);
    static QString detectLinuxTerminal();
    static bool launchBepInExTerminal(const QString& gameDir, const QString& windowTitle, qint64 gamePid, QString* logMessage = nullptr);

    static LaunchCommand buildLaunchCommand(
        const AppConfig& config,
        const GameInstallation& game,
        const SetupSettings& setup,
        const QString& exePath);

    static LaunchCommand buildUtilityCommand(
        const AppConfig& config,
        const QString& exePath);

    static QString readGameLanguage(const GameInstallation& game, const SetupSettings& setup);
    static QStringList installedTranslationLanguages(const QString& gameDir);
    static bool writeGameLanguage(const GameInstallation& game, const QString& langCode, SetupSettings& setup, QString* logMessage = nullptr);

    bool isSetupRunning() const { return m_setupRunning; }
    void startSetup(const AppConfig& config, const GameInstallation& game, const SetupOptions& options);
    void cancelSetup();

signals:
    void setupLog(const QString& message);
    void setupProgress(int percent, const QString& stage);
    void setupFinished(bool success, const QString& summary);

private:
    void failSetup(const QString& reason);
    void finishSetup(const QString& summary);

    void stepInitPrefix();
    void stepSetWindows10();
    void stepInstallDxvk();
    void fetchLatestDxvkRelease();
    void downloadDxvkArchive(const QString& url, const QString& versionTag);
    void extractAndCopyDxvk(const QString& archivePath, const QString& versionTag);
    void installDxvkFromDirectory(const QString& dxvkRootDir, const QString& versionTag);
    void fallbackWinetricksDxvk();
    void stepRegisterOverrides();
    void runNextOverrideCommand();
    void stepLinkFonts();
    void stepInstallShortcuts();
    void runWineserverWait(const std::function<void()>& onDone);

    QProcessEnvironment setupWineEnv(bool suppressMonoGecko = false) const;

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply* m_activeReply = nullptr;
    QProcess* m_activeProcess = nullptr;

    bool m_setupRunning = false;
    bool m_cancelled = false;
    AppConfig m_setupConfig;
    GameInstallation m_setupGame;
    SetupOptions m_setupOptions;
    QString m_resolvedWine;
    QString m_resolvedWineserver;
    QString m_prefix;
    QList<QPair<QString, QString>> m_pendingOverrides;
};
