#include "DesktopInstaller.h"
#include "WineManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

QString DesktopInstaller::applicationsDir() {
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + QStringLiteral("/.local/share");
    }
    return dataDir + QStringLiteral("/applications");
}

bool DesktopInstaller::areShortcutsInstalled() {
    return QFileInfo::exists(QDir(applicationsDir()).filePath(QStringLiteral("koikatsu-linux-launcher.desktop")));
}

QString DesktopInstaller::ensureInstalledIcon(const QString& resourcePath, const QString& iconName) {
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + QStringLiteral("/.local/share");
    }
    const bool isPng = resourcePath.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive);
    const QString subDir = isPng ? QStringLiteral("/icons/hicolor/256x256/apps") : QStringLiteral("/icons/hicolor/scalable/apps");
    const QString ext = isPng ? QStringLiteral(".png") : QStringLiteral(".svg");
    const QString iconsDir = dataDir + subDir;
    QDir().mkpath(iconsDir);

    const QString targetPath = QDir(iconsDir).filePath(iconName + ext);
    QFile res(resourcePath);
    if (res.open(QIODevice::ReadOnly)) {
        QSaveFile out(targetPath);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(res.readAll());
            out.commit();
            return targetPath;
        }
    }
    return iconName;
}

static QString quoteDesktopArg(QString arg) {
    arg.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    arg.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + arg + QLatin1Char('"');
}

static bool writeDesktopFile(const QString& path, const QString& content, QString* errorMessage) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to open %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    f.write(content.toUtf8());
    if (!f.commit()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to save %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                    QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                                    QFileDevice::ReadOther | QFileDevice::ExeOther);
    return true;
}

bool DesktopInstaller::installShortcuts(
    const GameInstallation& game,
    bool includeDirectGameShortcut,
    bool includeDirectStudioShortcut,
    QString* errorMessage,
    bool includeLauncherShortcut) {
    const QString appDir = applicationsDir();
    const QString launcherExe = GameDetector::launcherExecutablePath();
    const QString fallbackLauncherIcon = ensureInstalledIcon(QStringLiteral(":/icons/koikatsu-launcher.png"), QStringLiteral("koikatsu-linux-launcher"));
    const QString fallbackStudioIcon = ensureInstalledIcon(QStringLiteral(":/icons/koikatsu-studio.svg"), QStringLiteral("koikatsu-linux-studio"));

    const QString mainIcon = !game.mainIconPath.isEmpty() ? game.mainIconPath : fallbackLauncherIcon;
    const QString studioIcon = !game.studioIconPath.isEmpty() ? game.studioIconPath : fallbackStudioIcon;
    const QString gameName = game.displayName.isEmpty() ? QStringLiteral("Koikatsu") : game.displayName;
    const QString gameDirArg = game.directory.isEmpty() ? QString() : (QStringLiteral(" --game-dir ") + quoteDesktopArg(game.directory));

    // 1. Main Launcher GUI shortcut (always uses the dedicated Launcher SVG icon so it is distinct from the game)
    if (includeLauncherShortcut) {
        QString desktop;
        desktop += QStringLiteral("[Desktop Entry]\n");
        desktop += QStringLiteral("Type=Application\n");
        desktop += QStringLiteral("Name=%1 Launcher\n").arg(gameName);
        desktop += QStringLiteral("Comment=Launch %1 / CharaStudio on Linux with DXVK and resolution controls\n").arg(gameName);
        desktop += QStringLiteral("Exec=%1%2\n").arg(quoteDesktopArg(launcherExe), gameDirArg);
        if (!game.directory.isEmpty()) {
            desktop += QStringLiteral("Path=%1\n").arg(game.directory);
        }
        desktop += QStringLiteral("Icon=%1\n").arg(fallbackLauncherIcon);
        desktop += QStringLiteral("Categories=Game;\n");
        desktop += QStringLiteral("Terminal=false\n");
        desktop += QStringLiteral("StartupWMClass=KoikatsuLauncher\n");

        if (!writeDesktopFile(QDir(appDir).filePath(QStringLiteral("koikatsu-linux-launcher.desktop")), desktop, errorMessage)) {
            return false;
        }
    }

    // 2. Direct Game shortcut (launches via launcher CLI so DXVK + prefix + setup.xml are always applied)
    if (includeDirectGameShortcut && game.hasMainExe()) {
        QString desktop;
        desktop += QStringLiteral("[Desktop Entry]\n");
        desktop += QStringLiteral("Type=Application\n");
        desktop += QStringLiteral("Name=%1\n").arg(gameName);
        desktop += QStringLiteral("Comment=Start %1 directly with Linux DXVK launcher settings\n").arg(gameName);
        desktop += QStringLiteral("Exec=%1%2 --launch game\n").arg(quoteDesktopArg(launcherExe), gameDirArg);
        desktop += QStringLiteral("Path=%1\n").arg(game.directory);
        desktop += QStringLiteral("Icon=%1\n").arg(mainIcon);
        desktop += QStringLiteral("Categories=Game;\n");
        desktop += QStringLiteral("Terminal=false\n");

        if (!writeDesktopFile(QDir(appDir).filePath(QStringLiteral("koikatsu-linux-game.desktop")), desktop, errorMessage)) {
            return false;
        }
    }

    // 3. Direct Studio shortcut
    if (includeDirectStudioShortcut && game.hasStudioExe()) {
        QString desktop;
        desktop += QStringLiteral("[Desktop Entry]\n");
        desktop += QStringLiteral("Type=Application\n");
        desktop += QStringLiteral("Name=%1 Studio\n").arg(gameName);
        desktop += QStringLiteral("Comment=Start CharaStudio directly with Linux DXVK launcher settings\n");
        desktop += QStringLiteral("Exec=%1%2 --launch studio\n").arg(quoteDesktopArg(launcherExe), gameDirArg);
        desktop += QStringLiteral("Path=%1\n").arg(game.directory);
        desktop += QStringLiteral("Icon=%1\n").arg(studioIcon);
        desktop += QStringLiteral("Categories=Game;Graphics;\n");
        desktop += QStringLiteral("Terminal=false\n");

        if (!writeDesktopFile(QDir(appDir).filePath(QStringLiteral("koikatsu-linux-studio.desktop")), desktop, errorMessage)) {
            return false;
        }
    }

    refreshDesktopDatabase();
    return true;
}

bool DesktopInstaller::uninstallShortcuts(QString* errorMessage) {
    const QString appDir = applicationsDir();
    const QStringList files = {
        QStringLiteral("koikatsu-linux-launcher.desktop"),
        QStringLiteral("koikatsu-linux-game.desktop"),
        QStringLiteral("koikatsu-linux-studio.desktop")
    };
    for (const QString& f : files) {
        const QString full = QDir(appDir).filePath(f);
        if (QFileInfo::exists(full) && !QFile::remove(full)) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Could not remove %1").arg(full);
            }
            return false;
        }
    }
    refreshDesktopDatabase();
    return true;
}

void DesktopInstaller::refreshDesktopDatabase() {
    const QProcessEnvironment env = WineManager::cleanHostEnvironment();

    const QString updateDb = QStandardPaths::findExecutable(QStringLiteral("update-desktop-database"));
    if (!updateDb.isEmpty()) {
        QProcess p;
        p.setProcessEnvironment(env);
        p.start(updateDb, {applicationsDir()});
        p.waitForFinished(2500);
    }

    const QString kbuild = QStandardPaths::findExecutable(QStringLiteral("kbuildsycoca6"));
    if (!kbuild.isEmpty()) {
        QProcess p;
        p.setProcessEnvironment(env);
        p.start(kbuild, {});
        p.waitForFinished(2500);
    }
}
