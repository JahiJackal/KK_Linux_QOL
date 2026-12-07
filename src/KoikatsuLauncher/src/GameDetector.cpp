#include "GameDetector.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTextStream>

QString GameInstallation::mainExePath() const {
    return hasMainExe() ? QDir(directory).filePath(mainExeName) : QString();
}

QString GameInstallation::studioExePath() const {
    return hasStudioExe() ? QDir(directory).filePath(studioExeName) : QString();
}

QString GameInstallation::vrExePath() const {
    return hasVrExe() ? QDir(directory).filePath(vrExeName) : QString();
}

QString GameInstallation::setupXmlPath() const {
    return QDir(directory).filePath(QStringLiteral("UserData/setup.xml"));
}

bool GameDetector::isRunningAsAppImage() {
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    return !appImage.isEmpty() && QFileInfo::exists(appImage);
}

QString GameDetector::launcherExecutablePath() {
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    if (!appImage.isEmpty() && QFileInfo::exists(appImage)) {
        return QFileInfo(appImage).absoluteFilePath();
    }
    return QCoreApplication::applicationFilePath();
}

QString GameDetector::launcherDirectoryPath() {
    return QFileInfo(launcherExecutablePath()).absolutePath();
}

static QString findFileCaseInsensitive(const QDir& dir, const QStringList& candidates) {
    for (const QString& name : candidates) {
        if (dir.exists(name)) {
            return name;
        }
    }
    const QStringList entries = dir.entryList(QDir::Files);
    for (const QString& candidate : candidates) {
        for (const QString& entry : entries) {
            if (entry.compare(candidate, Qt::CaseInsensitive) == 0) {
                return entry;
            }
        }
    }
    return {};
}

GameInstallation GameDetector::detect(const QString& directory) {
    GameInstallation info;
    if (directory.isEmpty()) {
        return info;
    }

    QDir dir(directory);
    if (!dir.exists()) {
        return info;
    }

    info.directory = dir.absolutePath();

    const QString kksExe = findFileCaseInsensitive(dir, {QStringLiteral("KoikatsuSunshine.exe")});
    const QString kkExe = findFileCaseInsensitive(dir, {QStringLiteral("Koikatu.exe")});
    const QString kkpExe = findFileCaseInsensitive(dir, {QStringLiteral("Koikatsu Party.exe")});

    if (!kksExe.isEmpty()) {
        info.edition = GameEdition::KoikatsuSunshine;
        info.displayName = QStringLiteral("Koikatsu Sunshine");
        info.shortName = QStringLiteral("KKS");
        info.mainExeName = kksExe;
        info.vrExeName = findFileCaseInsensitive(dir, {QStringLiteral("KoikatsuSunshine_VR.exe")});
    } else if (!kkExe.isEmpty()) {
        info.edition = GameEdition::Koikatsu;
        info.displayName = QStringLiteral("Koikatsu");
        info.shortName = QStringLiteral("KK");
        info.mainExeName = kkExe;
        info.vrExeName = findFileCaseInsensitive(dir, {QStringLiteral("KoikatuVR.exe")});
    } else if (!kkpExe.isEmpty()) {
        info.edition = GameEdition::KoikatsuParty;
        info.displayName = QStringLiteral("Koikatsu Party");
        info.shortName = QStringLiteral("KKP");
        info.mainExeName = kkpExe;
        info.vrExeName = findFileCaseInsensitive(dir, {QStringLiteral("KoikatuVR.exe")});
    }

    info.studioExeName = findFileCaseInsensitive(dir, {QStringLiteral("CharaStudio.exe")});
    if (info.edition == GameEdition::Unknown && !info.studioExeName.isEmpty()) {
        info.displayName = QStringLiteral("Koikatsu Studio");
        info.shortName = QStringLiteral("Studio");
    }

    info.hasWinHttpDll = !findFileCaseInsensitive(dir, {QStringLiteral("winhttp.dll")}).isEmpty();
    info.hasBepInExDir = dir.exists(QStringLiteral("BepInEx"));

    // Detect KKManager inside the Koikatsu directory (standard HF Patch / BetterRepack & common locations)
    const QStringList kkManagerSubdirs = {
        QStringLiteral("[UTILITY] KKManager"),
        QStringLiteral("KKManager"),
        QStringLiteral(".")
    };
    for (const QString& sub : kkManagerSubdirs) {
        const QDir subDir(sub == QStringLiteral(".") ? dir.absolutePath() : dir.filePath(sub));
        if (!subDir.exists()) continue;
        const QString exe = findFileCaseInsensitive(subDir, {QStringLiteral("KKManager.exe")});
        if (!exe.isEmpty()) {
            info.kkManagerExePath = subDir.filePath(exe);
            break;
        }
    }
    if (info.kkManagerExePath.isEmpty()) {
        // Fallback: scan any direct subfolder containing "kkmanager"
        const QStringList subdirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& sub : subdirs) {
            if (!sub.contains(QStringLiteral("kkmanager"), Qt::CaseInsensitive)) continue;
            const QDir subDir(dir.filePath(sub));
            const QString exe = findFileCaseInsensitive(subDir, {QStringLiteral("KKManager.exe")});
            if (!exe.isEmpty()) {
                info.kkManagerExePath = subDir.filePath(exe);
                break;
            }
        }
    }

    const QString mainIcon = findFileCaseInsensitive(
        dir, {QStringLiteral("koi.png"), QStringLiteral("koi_icon.jpg"), QStringLiteral("koi_icon.png"), QStringLiteral("icon.png")});
    if (!mainIcon.isEmpty()) {
        info.mainIconPath = dir.filePath(mainIcon);
    }

    const QString studioIcon = findFileCaseInsensitive(
        dir, {QStringLiteral("koi_studio.png"), QStringLiteral("studio_icon.jpg"), QStringLiteral("studio_icon.png")});
    if (!studioIcon.isEmpty()) {
        info.studioIconPath = dir.filePath(studioIcon);
    }

    return info;
}

QString GameDetector::findInitialGameDirectory(const QString& cliOverride, const QString& savedDir) {
    if (!cliOverride.isEmpty() && QDir(cliOverride).exists()) {
        return QDir(cliOverride).absolutePath();
    }

    // Drag-and-drop priority: if this launcher sits inside a Koikatsu folder, pick it immediately.
    const QString localDir = launcherDirectoryPath();
    if (detect(localDir).isValid()) {
        return localDir;
    }

    if (!savedDir.isEmpty() && detect(savedDir).isValid()) {
        return QDir(savedDir).absolutePath();
    }

    const QString home = QDir::homePath();
    const QStringList commonDirs = {
        home + QStringLiteral("/Koikatsu"),
        home + QStringLiteral("/KoikatsuSunshine"),
        home + QStringLiteral("/Games/Koikatsu"),
        home + QStringLiteral("/Games/KoikatsuSunshine"),
        home + QStringLiteral("/Games/Koikatsu Party")
    };
    for (const QString& candidate : commonDirs) {
        if (detect(candidate).isValid()) {
            return QDir(candidate).absolutePath();
        }
    }

    return savedDir;
}

bool GameDetector::isPosixFilesystem(const QString& directory) {
    if (directory.isEmpty()) {
        return true;
    }
    const QString absPath = QFileInfo(directory).canonicalFilePath();
    const QString checkPath = absPath.isEmpty() ? QFileInfo(directory).absoluteFilePath() : absPath;

    QFile mounts(QStringLiteral("/proc/mounts"));
    if (!mounts.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return true;
    }

    QString bestMount;
    QString bestFsType;
    QTextStream in(&mounts);
    while (!in.atEnd()) {
        const QString line = in.readLine();
        const QStringList parts = line.split(' ', Qt::SkipEmptyParts);
        if (parts.size() < 3) {
            continue;
        }
        QString mountPoint = parts[1];
        mountPoint.replace(QStringLiteral("\\040"), QStringLiteral(" "));
        const QString fsType = parts[2].toLower();

        const bool matches = (mountPoint == QStringLiteral("/")) ||
                             (checkPath == mountPoint) ||
                             checkPath.startsWith(mountPoint + QLatin1Char('/'));
        if (matches && mountPoint.size() >= bestMount.size()) {
            bestMount = mountPoint;
            bestFsType = fsType;
        }
    }

    static const QStringList nonPosixFs = {
        QStringLiteral("ntfs"),
        QStringLiteral("ntfs3"),
        QStringLiteral("fuseblk"),
        QStringLiteral("vfat"),
        QStringLiteral("exfat"),
        QStringLiteral("msdos"),
        QStringLiteral("cifs"),
        QStringLiteral("smb3")
    };
    return !nonPosixFs.contains(bestFsType);
}

QString GameDetector::recommendedDedicatedPrefix(const QString& gameDir) {
    if (!gameDir.isEmpty() && isPosixFilesystem(gameDir)) {
        return QDir(gameDir).filePath(QStringLiteral(".wineprefix"));
    }
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + QStringLiteral("/.local/share");
    }
    QString suffix = QStringLiteral("default");
    if (!gameDir.isEmpty()) {
        const QByteArray hash = QCryptographicHash::hash(gameDir.toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
        suffix = QString::fromLatin1(hash);
    }
    return dataDir + QStringLiteral("/koikatsu-launcher/prefixes/") + suffix;
}
