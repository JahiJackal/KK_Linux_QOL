#pragma once

#include <QString>

enum class GameEdition {
    Unknown,
    KoikatsuSunshine,
    Koikatsu,
    KoikatsuParty
};

struct GameInstallation {
    QString directory;
    GameEdition edition = GameEdition::Unknown;
    QString displayName;
    QString shortName;
    QString mainExeName;
    QString studioExeName;
    QString vrExeName;
    QString kkManagerExePath;
    QString mainIconPath;
    QString studioIconPath;
    bool hasWinHttpDll = false;
    bool hasBepInExDir = false;

    bool hasMainExe() const { return !mainExeName.isEmpty(); }
    bool hasStudioExe() const { return !studioExeName.isEmpty(); }
    bool hasVrExe() const { return !vrExeName.isEmpty(); }
    bool hasKKManager() const { return !kkManagerExePath.isEmpty(); }
    bool hasBepInEx() const { return hasWinHttpDll || hasBepInExDir; }
    bool isValid() const { return !directory.isEmpty() && (hasMainExe() || hasStudioExe()); }

    QString mainExePath() const;
    QString studioExePath() const;
    QString vrExePath() const;
    QString setupXmlPath() const;
};

class GameDetector {
public:
    static QString launcherExecutablePath();
    static QString launcherDirectoryPath();
    static bool isRunningAsAppImage();

    static GameInstallation detect(const QString& directory);
    static QString findInitialGameDirectory(const QString& cliOverride, const QString& savedDir);
    static bool isPosixFilesystem(const QString& directory);
    static QString recommendedDedicatedPrefix(const QString& gameDir);
};
