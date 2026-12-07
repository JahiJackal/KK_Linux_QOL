#pragma once

#include <QString>

enum class PrefixMode {
    Dedicated,
    SystemDefault,
    Custom
};

struct AppConfig {
    QString gameDir;
    PrefixMode prefixMode = PrefixMode::Dedicated;
    QString customPrefixPath;
    QString wineExecutable = QStringLiteral("wine");

    bool enableDxvk = true;
    bool enableBepInEx = true;
    bool borderlessWindow = false;
    bool passUnityScreenArgs = true;
    bool closeOnLaunch = false;
    bool enableDxvkStateCache = true;
    bool enableLargeAddressAware = true;
    bool useGameMode = false;
    bool useMangoHud = false;
    bool useWineWayland = false;
    bool useGamescope = false;
    bool setupCompleted = false;

    QString syncMode = QStringLiteral("auto"); // auto, ntsync, fsync, esync, none
    QString dxvkHud = QStringLiteral("off");   // off, fps, devinfo,fps, full
    QString bepinexConsoleMode = QStringLiteral("terminal"); // terminal, hidden, wine
    QString customEnvVars;
    QString extraGameArgs;
    QString extraGamescopeArgs;

    QString effectiveWinePrefix() const;

    static QString globalStatePath();
    static QString gameConfigPath(const QString& gameDir);

    static QString loadLastGameDir();
    static void saveLastGameDir(const QString& gameDir);

    static AppConfig loadForGame(const QString& gameDir);
    bool save() const;
};
