#include "AppConfig.h"
#include "GameDetector.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

static QString prefixModeToString(PrefixMode mode) {
    switch (mode) {
    case PrefixMode::Dedicated: return QStringLiteral("dedicated");
    case PrefixMode::SystemDefault: return QStringLiteral("system");
    case PrefixMode::Custom: return QStringLiteral("custom");
    }
    return QStringLiteral("dedicated");
}

static PrefixMode prefixModeFromString(const QString& value) {
    if (value == QStringLiteral("system")) return PrefixMode::SystemDefault;
    if (value == QStringLiteral("custom")) return PrefixMode::Custom;
    return PrefixMode::Dedicated;
}

QString AppConfig::effectiveWinePrefix() const {
    switch (prefixMode) {
    case PrefixMode::Dedicated:
        return GameDetector::recommendedDedicatedPrefix(gameDir);
    case PrefixMode::SystemDefault:
        return QDir::homePath() + QStringLiteral("/.wine");
    case PrefixMode::Custom:
        return customPrefixPath.isEmpty() ? (QDir::homePath() + QStringLiteral("/.wine")) : customPrefixPath;
    }
    return QDir::homePath() + QStringLiteral("/.wine");
}

QString AppConfig::globalStatePath() {
    QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if (cfgDir.isEmpty()) {
        cfgDir = QDir::homePath() + QStringLiteral("/.config");
    }
    return cfgDir + QStringLiteral("/KoikatsuLauncher/state.json");
}

QString AppConfig::gameConfigPath(const QString& gameDir) {
    if (!gameDir.isEmpty() && QFileInfo(gameDir).isWritable()) {
        return QDir(gameDir).filePath(QStringLiteral(".koikatsu-launcher.json"));
    }
    QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if (cfgDir.isEmpty()) {
        cfgDir = QDir::homePath() + QStringLiteral("/.config");
    }
    return cfgDir + QStringLiteral("/KoikatsuLauncher/config.json");
}

static QJsonObject readJsonFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

static bool writeJsonFile(const QString& path, const QJsonObject& obj) {
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) {
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size()) {
        f.cancelWriting();
        return false;
    }
    return f.commit();
}

QString AppConfig::loadLastGameDir() {
    return readJsonFile(globalStatePath()).value(QStringLiteral("lastGameDir")).toString();
}

void AppConfig::saveLastGameDir(const QString& gameDir) {
    if (gameDir.isEmpty()) {
        return;
    }
    QJsonObject obj = readJsonFile(globalStatePath());
    obj[QStringLiteral("lastGameDir")] = gameDir;
    writeJsonFile(globalStatePath(), obj);
}

AppConfig AppConfig::loadForGame(const QString& gameDir) {
    AppConfig cfg;
    cfg.gameDir = gameDir;

    QJsonObject obj = readJsonFile(gameConfigPath(gameDir));
    if (obj.isEmpty()) {
        // Smart first-run default: if a dedicated prefix doesn't exist yet,
        // keep Dedicated as default for fresh installs, UNLESS ~/.wine already
        // exists and has DXVK installed while no dedicated prefix exists —
        // let WineManager/UI show both options clearly!
        return cfg;
    }

    if (obj.contains(QStringLiteral("prefixMode"))) {
        cfg.prefixMode = prefixModeFromString(obj[QStringLiteral("prefixMode")].toString());
    }
    cfg.customPrefixPath = obj[QStringLiteral("customPrefixPath")].toString();
    if (obj.contains(QStringLiteral("wineExecutable"))) {
        const QString w = obj[QStringLiteral("wineExecutable")].toString().trimmed();
        if (!w.isEmpty()) cfg.wineExecutable = w;
    }

    cfg.enableDxvk = obj[QStringLiteral("enableDxvk")].toBool(true);
    cfg.enableBepInEx = obj[QStringLiteral("enableBepInEx")].toBool(true);
    cfg.borderlessWindow = obj[QStringLiteral("borderlessWindow")].toBool(false);
    cfg.passUnityScreenArgs = obj[QStringLiteral("passUnityScreenArgs")].toBool(true);
    cfg.closeOnLaunch = obj[QStringLiteral("closeOnLaunch")].toBool(false);
    cfg.enableDxvkStateCache = obj[QStringLiteral("enableDxvkStateCache")].toBool(true);
    cfg.enableLargeAddressAware = obj[QStringLiteral("enableLargeAddressAware")].toBool(true);
    cfg.useGameMode = obj[QStringLiteral("useGameMode")].toBool(false);
    cfg.useMangoHud = obj[QStringLiteral("useMangoHud")].toBool(false);
    cfg.useWineWayland = obj[QStringLiteral("useWineWayland")].toBool(false);
    cfg.useGamescope = obj[QStringLiteral("useGamescope")].toBool(false);
    if (cfg.useGamescope && cfg.useWineWayland) {
        cfg.useWineWayland = false;
    }
    // Existing config files saved before SetupWizard existed are treated as already configured
    cfg.setupCompleted = obj.contains(QStringLiteral("setupCompleted"))
                             ? obj[QStringLiteral("setupCompleted")].toBool(true)
                             : true;

    cfg.syncMode = obj[QStringLiteral("syncMode")].toString(QStringLiteral("auto"));
    cfg.dxvkHud = obj[QStringLiteral("dxvkHud")].toString(QStringLiteral("off"));
    cfg.bepinexConsoleMode = obj[QStringLiteral("bepinexConsoleMode")].toString(QStringLiteral("terminal"));
    cfg.customEnvVars = obj[QStringLiteral("customEnvVars")].toString();
    cfg.extraGameArgs = obj[QStringLiteral("extraGameArgs")].toString();
    cfg.extraGamescopeArgs = obj[QStringLiteral("extraGamescopeArgs")].toString();

    return cfg;
}

bool AppConfig::save() const {
    saveLastGameDir(gameDir);

    QJsonObject obj;
    obj[QStringLiteral("prefixMode")] = prefixModeToString(prefixMode);
    obj[QStringLiteral("customPrefixPath")] = customPrefixPath;
    obj[QStringLiteral("wineExecutable")] = wineExecutable;
    obj[QStringLiteral("enableDxvk")] = enableDxvk;
    obj[QStringLiteral("enableBepInEx")] = enableBepInEx;
    obj[QStringLiteral("borderlessWindow")] = borderlessWindow;
    obj[QStringLiteral("passUnityScreenArgs")] = passUnityScreenArgs;
    obj[QStringLiteral("closeOnLaunch")] = closeOnLaunch;
    obj[QStringLiteral("enableDxvkStateCache")] = enableDxvkStateCache;
    obj[QStringLiteral("enableLargeAddressAware")] = enableLargeAddressAware;
    obj[QStringLiteral("useGameMode")] = useGameMode;
    obj[QStringLiteral("useMangoHud")] = useMangoHud;
    obj[QStringLiteral("useWineWayland")] = useWineWayland;
    obj[QStringLiteral("useGamescope")] = useGamescope;
    obj[QStringLiteral("setupCompleted")] = setupCompleted;
    obj[QStringLiteral("syncMode")] = syncMode;
    obj[QStringLiteral("dxvkHud")] = dxvkHud;
    obj[QStringLiteral("bepinexConsoleMode")] = bepinexConsoleMode;
    obj[QStringLiteral("customEnvVars")] = customEnvVars;
    obj[QStringLiteral("extraGameArgs")] = extraGameArgs;
    obj[QStringLiteral("extraGamescopeArgs")] = extraGamescopeArgs;

    return writeJsonFile(gameConfigPath(gameDir), obj);
}
