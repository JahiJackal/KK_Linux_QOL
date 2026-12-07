#pragma once

#include "GameDetector.h"

#include <QString>

class DesktopInstaller {
public:
    static QString applicationsDir();
    static bool areShortcutsInstalled();

    static bool installShortcuts(
        const GameInstallation& game,
        bool includeDirectGameShortcut,
        bool includeDirectStudioShortcut,
        QString* errorMessage = nullptr,
        bool includeLauncherShortcut = true);

    static bool uninstallShortcuts(QString* errorMessage = nullptr);

private:
    static QString ensureInstalledIcon(const QString& resourcePath, const QString& iconName);
    static void refreshDesktopDatabase();
};
