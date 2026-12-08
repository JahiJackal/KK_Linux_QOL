#include "AppConfig.h"
#include "GameDetector.h"
#include "MainWindow.h"
#include "SetupXml.h"
#include "WineManager.h"

#include <QApplication>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTextStream>

// Prevent mouse-wheel scrolling over dropdowns/spinboxes from accidentally changing settings
class NoWheelComboSpinFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::Wheel) {
            if (qobject_cast<QComboBox*>(obj) || qobject_cast<QSpinBox*>(obj)) {
                event->ignore();
                return true;
            }
        }
        return QObject::eventFilter(obj, event);
    }
};

static int runSelfTests() {
    QTextStream out(stdout);
    int failures = 0;

    auto check = [&](bool cond, const QString& name) {
        if (cond) {
            out << "[PASS] " << name << "\n";
        } else {
            out << "[FAIL] " << name << "\n";
            ++failures;
        }
    };

    // 1. Aspect ratio formatting matches InitSetting.exe
    check(SetupXml::formatSizeString(3840, 2160) == QStringLiteral("3840 x 2160 (16 : 9)"), QStringLiteral("Size string 4K 16:9"));
    check(SetupXml::formatSizeString(1920, 1080) == QStringLiteral("1920 x 1080 (16 : 9)"), QStringLiteral("Size string 1080p 16:9"));
    check(SetupXml::formatSizeString(2560, 1440) == QStringLiteral("2560 x 1440 (16 : 9)"), QStringLiteral("Size string 1440p 16:9"));
    check(SetupXml::formatSizeString(3440, 1440) == QStringLiteral("3440 x 1440 (21 : 9)"), QStringLiteral("Size string ultrawide 21:9"));
    check(SetupXml::formatSizeString(1366, 768) == QStringLiteral("1366 x 768 (16 : 9)"), QStringLiteral("Size string 1366x768 16:9"));

    // 2. UTF-16LE round-trip save & load of UserData/setup.xml
    QTemporaryDir tmp;
    check(tmp.isValid(), QStringLiteral("Create temp test dir"));
    const QString xmlPath = tmp.filePath(QStringLiteral("UserData/setup.xml"));

    SetupSettings s;
    s.width = 2560;
    s.height = 1440;
    s.quality = 2;
    s.fullScreen = true;
    s.display = 1;
    s.language = 0;
    s.hasLanguage = true;
    s.extraElements.append({QStringLiteral("CustomTag"), QStringLiteral("KeepMe")});

    QString err;
    check(SetupXml::save(xmlPath, s, &err), QStringLiteral("Save setup.xml UTF-16LE"));

    QFile rawFile(xmlPath);
    check(rawFile.open(QIODevice::ReadOnly), QStringLiteral("Open saved setup.xml"));
    const QByteArray rawBytes = rawFile.readAll();
    rawFile.close();
    check(rawBytes.size() >= 2 &&
              static_cast<unsigned char>(rawBytes[0]) == 0xFF &&
              static_cast<unsigned char>(rawBytes[1]) == 0xFE,
          QStringLiteral("UTF-16LE BOM present"));

    SetupSettings loaded;
    check(SetupXml::load(xmlPath, loaded, &err), QStringLiteral("Load saved setup.xml"));
    check(loaded.width == 2560 && loaded.height == 1440, QStringLiteral("Width/Height preserved"));
    check(loaded.quality == 2 && loaded.fullScreen && loaded.display == 1, QStringLiteral("Quality/FullScreen/Display preserved"));
    check(loaded.hasLanguage && loaded.language == 0, QStringLiteral("Language preserved"));
    check(loaded.extraElements.size() == 1 && loaded.extraElements[0].first == QStringLiteral("CustomTag") &&
              loaded.extraElements[0].second == QStringLiteral("KeepMe"),
          QStringLiteral("Extra XML tags preserved"));

    // 3. GameDetector detection for KK & KKS
    auto touchFile = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::WriteOnly);
    };
    QDir(tmp.path()).mkdir(QStringLiteral("kks"));
    check(touchFile(tmp.filePath(QStringLiteral("kks/KoikatsuSunshine.exe"))), QStringLiteral("Create mock KKS exe"));
    check(touchFile(tmp.filePath(QStringLiteral("kks/CharaStudio.exe"))), QStringLiteral("Create mock Studio exe"));
    check(touchFile(tmp.filePath(QStringLiteral("kks/winhttp.dll"))), QStringLiteral("Create mock winhttp.dll"));

    const GameInstallation kks = GameDetector::detect(tmp.filePath(QStringLiteral("kks")));
    check(kks.isValid() && kks.edition == GameEdition::KoikatsuSunshine && kks.hasMainExe() && kks.hasStudioExe() && kks.hasBepInEx(),
          QStringLiteral("Detect KKS + Studio + BepInEx"));

    QDir(tmp.path()).mkdir(QStringLiteral("kk"));
    check(touchFile(tmp.filePath(QStringLiteral("kk/Koikatu.exe"))), QStringLiteral("Create mock KK exe"));
    const GameInstallation kk = GameDetector::detect(tmp.filePath(QStringLiteral("kk")));
    check(kk.isValid() && kk.edition == GameEdition::Koikatsu && kk.hasMainExe() && !kk.hasStudioExe(),
          QStringLiteral("Detect KK without Studio"));

    // 4. LaunchCommand generation (DXVK + winhttp + Unity screen flags)
    AppConfig cfg;
    cfg.gameDir = kks.directory;
    cfg.enableDxvk = true;
    cfg.enableBepInEx = true;
    cfg.borderlessWindow = true;
    cfg.passUnityScreenArgs = true;
    cfg.dxvkHud = QStringLiteral("fps");
    s.fullScreen = false;

    const LaunchCommand cmd = WineManager::buildLaunchCommand(cfg, kks, s, kks.mainExePath());
    const QString overrides = cmd.environment.value(QStringLiteral("WINEDLLOVERRIDES"));
    check(overrides.contains(QStringLiteral("winhttp=n,b")) && overrides.contains(QStringLiteral("d3d11=n,b")),
          QStringLiteral("WINEDLLOVERRIDES includes winhttp & DXVK"));
    check(cmd.environment.value(QStringLiteral("DXVK_HUD")) == QStringLiteral("fps"), QStringLiteral("DXVK_HUD applied"));
    check(cmd.arguments.contains(QStringLiteral("-popupwindow")) &&
              cmd.arguments.contains(QStringLiteral("-screen-width")) &&
              cmd.arguments.contains(QStringLiteral("-monitor")),
          QStringLiteral("Unity borderless, screen, and -monitor CLI flags applied"));

    // 5. Native Wine Wayland strips DISPLAY cleanly
    cfg.useWineWayland = true;
    cfg.useGamescope = false;
    const LaunchCommand waylandCmd = WineManager::buildLaunchCommand(cfg, kks, s, kks.mainExePath());
    check(!waylandCmd.environment.contains(QStringLiteral("DISPLAY")),
          QStringLiteral("Native Wine Wayland unsets DISPLAY"));

    // 6. BepInEx.cfg console toggle preserves comments & disk logging
    QDir(kks.directory).mkpath(QStringLiteral("BepInEx/config"));
    const QString bepCfg = QDir(kks.directory).filePath(QStringLiteral("BepInEx/config/BepInEx.cfg"));
    {
        QFile f(bepCfg);
        check(f.open(QIODevice::WriteOnly), QStringLiteral("Create mock BepInEx.cfg"));
        f.write("[Logging.Console]\r\n# comment\r\nEnabled = true\r\n\r\n[Logging.Disk]\r\nEnabled = false\r\n\r\n[SplashScreen]\r\nEnabled = true\r\n");
    }
    const QString splashCfg = QDir(kks.directory).filePath(QStringLiteral("BepInEx/config/BepInEx.SplashScreen.cfg"));
    {
        QFile f(splashCfg);
        check(f.open(QIODevice::WriteOnly), QStringLiteral("Create mock BepInEx.SplashScreen.cfg"));
        f.write("[General]\r\nEnabled = true\r\nOnlyNoConsole = true\r\n");
    }
    check(WineManager::applyBepInExConsoleSetting(kks.directory, QStringLiteral("terminal")),
          QStringLiteral("Apply terminal mode to BepInEx.cfg"));
    {
        QFile f(bepCfg);
        check(f.open(QIODevice::ReadOnly), QStringLiteral("Read updated BepInEx.cfg"));
        const QString updated = QString::fromUtf8(f.readAll());
        check(updated.contains(QStringLiteral("[Logging.Console]\r\n# comment\r\nEnabled = false")) &&
                  updated.contains(QStringLiteral("[Logging.Disk]\r\nEnabled = true")) &&
                  updated.contains(QStringLiteral("[SplashScreen]\r\nEnabled = false")),
              QStringLiteral("BepInEx.cfg disables Wine console, ensures disk logging, and disables v2 SplashScreen"));
    }
    {
        QFile f(splashCfg);
        check(f.open(QIODevice::ReadOnly), QStringLiteral("Read updated BepInEx.SplashScreen.cfg"));
        const QString updated = QString::fromUtf8(f.readAll());
        check(updated.contains(QStringLiteral("Enabled = false")),
              QStringLiteral("BepInEx.SplashScreen.cfg disabled to prevent Wine WinForms exception"));
    }

    QDir(kks.directory).mkpath(QStringLiteral("[UTILITY] KKManager"));
    check(touchFile(QDir(kks.directory).filePath(QStringLiteral("[UTILITY] KKManager/KKManager.exe"))),
          QStringLiteral("Create mock KKManager.exe"));
    const GameInstallation kksWithMgr = GameDetector::detect(kks.directory);
    check(kksWithMgr.hasKKManager() && kksWithMgr.kkManagerExePath.endsWith(QStringLiteral("KKManager.exe")),
          QStringLiteral("Detect [UTILITY] KKManager/KKManager.exe"));

    // 7. Language read/write via AutoTranslatorConfig.ini
    const QString atIni = QDir(kks.directory).filePath(QStringLiteral("BepInEx/config/AutoTranslatorConfig.ini"));
    {
        QFile f(atIni);
        check(f.open(QIODevice::WriteOnly), QStringLiteral("Create mock AutoTranslatorConfig.ini"));
        f.write("[Service]\r\nEndpoint=GoogleTranslate\r\n\r\n[General]\r\nLanguage=en\r\nFromLanguage=ja\r\n");
    }
    check(WineManager::readGameLanguage(kksWithMgr, s) == QStringLiteral("en"), QStringLiteral("Read language from AutoTranslatorConfig.ini"));
    check(WineManager::writeGameLanguage(kksWithMgr, QStringLiteral("ja"), s), QStringLiteral("Write language to AutoTranslatorConfig.ini"));
    check(WineManager::readGameLanguage(kksWithMgr, s) == QStringLiteral("ja"), QStringLiteral("Verify updated language in AutoTranslatorConfig.ini"));

    out << (failures == 0 ? "ALL TESTS PASSED\n" : QStringLiteral("%1 TEST(S) FAILED\n").arg(failures));
    return failures == 0 ? 0 : 1;
}

int main(int argc, char* argv[]) {
    // Allow headless --self-test without an X11/Wayland display
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--self-test")) {
            QCoreApplication coreApp(argc, argv);
            return runSelfTests();
        }
    }

    QApplication app(argc, argv);
    NoWheelComboSpinFilter wheelFilter(&app);
    app.installEventFilter(&wheelFilter);
    app.setApplicationName(QStringLiteral("KoikatsuLauncher"));
    app.setApplicationDisplayName(QStringLiteral("Koikatsu Linux Launcher"));
    app.setOrganizationName(QStringLiteral("KoikatsuLinuxQOL"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));
    app.setDesktopFileName(QStringLiteral("koikatsu-linux-launcher"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Native Linux Launcher & DXVK Installer for Koikatsu / Koikatsu Sunshine"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption gameDirOpt({QStringLiteral("g"), QStringLiteral("game-dir")},
                                  QStringLiteral("Path to Koikatsu installation directory."),
                                  QStringLiteral("dir"));
    QCommandLineOption launchOpt({QStringLiteral("l"), QStringLiteral("launch")},
                                 QStringLiteral("Directly launch target without opening the UI: game, studio, vr, or kkmanager."),
                                 QStringLiteral("target"));
    QCommandLineOption setupOpt(QStringLiteral("setup"),
                                QStringLiteral("Open directly on the Setup & Installer tab."));
    QCommandLineOption testOpt(QStringLiteral("self-test"),
                               QStringLiteral("Run built-in self-tests and exit."));

    parser.addOption(gameDirOpt);
    parser.addOption(launchOpt);
    parser.addOption(setupOpt);
    parser.addOption(testOpt);
    parser.process(app);

    const QString initialDir = GameDetector::findInitialGameDirectory(
        parser.value(gameDirOpt), AppConfig::loadLastGameDir());

    // Direct CLI launch mode (used by Start Menu direct shortcuts)
    if (parser.isSet(launchOpt)) {
        const QString target = parser.value(launchOpt).trimmed().toLower();
        const GameInstallation game = GameDetector::detect(initialDir);
        if (!game.isValid()) {
            QMessageBox::warning(nullptr, QStringLiteral("Koikatsu Not Found"),
                                 QStringLiteral("Could not find a Koikatsu installation in:\n%1\n\nOpening the launcher so you can select your folder.").arg(initialDir));
        } else {
            if (target == QStringLiteral("kkmanager")) {
                if (!game.hasKKManager()) {
                    QMessageBox::warning(nullptr, QStringLiteral("KKManager Not Found"),
                                         QStringLiteral("KKManager.exe was not found in %1.").arg(game.directory));
                } else {
                    const AppConfig cfg = AppConfig::loadForGame(game.directory);
                    const LaunchCommand cmd = WineManager::buildUtilityCommand(cfg, game.kkManagerExePath);
                    QProcess proc;
                    proc.setProgram(cmd.program);
                    proc.setArguments(cmd.arguments);
                    proc.setWorkingDirectory(cmd.workingDirectory);
                    proc.setProcessEnvironment(cmd.environment);
                    if (proc.startDetached()) {
                        return 0;
                    }
                    QMessageBox::critical(nullptr, QStringLiteral("Launch Failed"),
                                          QStringLiteral("Failed to start KKManager (%1).").arg(game.kkManagerExePath));
                }
            }

            QString exePath;
            if (target == QStringLiteral("studio") || target == QStringLiteral("charastudio")) {
                exePath = game.studioExePath();
            } else if (target == QStringLiteral("vr")) {
                exePath = game.vrExePath();
            } else {
                exePath = game.mainExePath();
            }

            if (exePath.isEmpty()) {
                QMessageBox::warning(nullptr, QStringLiteral("Executable Not Found"),
                                     QStringLiteral("Target '%1' was not found in %2.").arg(target, game.directory));
            } else {
                const AppConfig cfg = AppConfig::loadForGame(game.directory);
                if (cfg.enableBepInEx && game.hasBepInEx()) {
                    WineManager::applyBepInExConsoleSetting(game.directory, cfg.bepinexConsoleMode);
                }
                if (cfg.useWineWayland && !cfg.useGamescope) {
                    WineManager::ensureWaylandDriverRegistered(cfg);
                }
                SetupSettings setup;
                SetupXml::load(game.setupXmlPath(), setup);
                WineManager::syncUnityMonitorRegistry(cfg, game, setup.display);
                const LaunchCommand cmd = WineManager::buildLaunchCommand(cfg, game, setup, exePath);

                QProcess proc;
                proc.setProgram(cmd.program);
                proc.setArguments(cmd.arguments);
                proc.setWorkingDirectory(cmd.workingDirectory);
                proc.setProcessEnvironment(cmd.environment);
                qint64 pid = 0;
                if (proc.startDetached(&pid)) {
                    if (cfg.enableBepInEx && game.hasBepInEx() && cfg.bepinexConsoleMode == QStringLiteral("terminal")) {
                        const QString title = (target == QStringLiteral("studio") || target == QStringLiteral("charastudio"))
                                                  ? QStringLiteral("CharaStudio — BepInEx")
                                                  : (game.displayName + QStringLiteral(" — BepInEx"));
                        WineManager::launchBepInExTerminal(game.directory, title, pid);
                    }
                    return 0;
                }
                QMessageBox::critical(nullptr, QStringLiteral("Launch Failed"),
                                      QStringLiteral("Failed to start %1 %2").arg(cmd.program, cmd.arguments.join(QLatin1Char(' '))));
            }
        }
    }

    MainWindow win(initialDir, parser.isSet(setupOpt));
    win.show();
    return app.exec();
}
