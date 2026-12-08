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
#include <QThread>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <dlfcn.h>
#include <algorithm>
#include <cstring>

// Lightweight X11/XWayland window placer helper (--place-window <exe> <x> <y> <w> <h> <fullscreen>).
// Loads libX11.so.6 dynamically at runtime so Wayland-only systems have zero hard X11 dependency.
static int runX11WindowPlacer(const QString& targetExe, int monX, int monY, int monW, int monH, bool wantFullscreen) {
    void* lib = dlopen("libX11.so.6", RTLD_LAZY);
    if (!lib) {
        return 0;
    }

    using FnOpenDisplay = Display* (*)(const char*);
    using FnCloseDisplay = int (*)(Display*);
    using FnInternAtom = Atom (*)(Display*, const char*, Bool);
    using FnGetWindowProperty = int (*)(Display*, Window, Atom, long, long, Bool, Atom, Atom*, int*, unsigned long*, unsigned long*, unsigned char**);
    using FnFree = int (*)(void*);
    using FnGetClassHint = Status (*)(Display*, Window, XClassHint*);
    using FnGetGeometry = Status (*)(Display*, Drawable, Window*, int*, int*, unsigned int*, unsigned int*, unsigned int*, unsigned int*);
    using FnTranslateCoordinates = Bool (*)(Display*, Window, Window, int, int, int*, int*, Window*);
    using FnSendEvent = Status (*)(Display*, Window, Bool, long, XEvent*);
    using FnMoveWindow = int (*)(Display*, Window, int, int);
    using FnFlush = int (*)(Display*);
    using FnSync = int (*)(Display*, Bool);
    using FnSetErrorHandler = XErrorHandler (*)(XErrorHandler);

    auto pOpenDisplay = reinterpret_cast<FnOpenDisplay>(dlsym(lib, "XOpenDisplay"));
    auto pCloseDisplay = reinterpret_cast<FnCloseDisplay>(dlsym(lib, "XCloseDisplay"));
    auto pInternAtom = reinterpret_cast<FnInternAtom>(dlsym(lib, "XInternAtom"));
    auto pGetWindowProperty = reinterpret_cast<FnGetWindowProperty>(dlsym(lib, "XGetWindowProperty"));
    auto pFree = reinterpret_cast<FnFree>(dlsym(lib, "XFree"));
    auto pGetClassHint = reinterpret_cast<FnGetClassHint>(dlsym(lib, "XGetClassHint"));
    auto pGetGeometry = reinterpret_cast<FnGetGeometry>(dlsym(lib, "XGetGeometry"));
    auto pTranslateCoordinates = reinterpret_cast<FnTranslateCoordinates>(dlsym(lib, "XTranslateCoordinates"));
    auto pSendEvent = reinterpret_cast<FnSendEvent>(dlsym(lib, "XSendEvent"));
    auto pMoveWindow = reinterpret_cast<FnMoveWindow>(dlsym(lib, "XMoveWindow"));
    auto pFlush = reinterpret_cast<FnFlush>(dlsym(lib, "XFlush"));
    auto pSync = reinterpret_cast<FnSync>(dlsym(lib, "XSync"));
    auto pSetErrorHandler = reinterpret_cast<FnSetErrorHandler>(dlsym(lib, "XSetErrorHandler"));

    if (!pOpenDisplay || !pCloseDisplay || !pInternAtom || !pGetWindowProperty || !pFree ||
        !pGetClassHint || !pGetGeometry || !pTranslateCoordinates || !pSendEvent ||
        !pMoveWindow || !pFlush || !pSync || !pSetErrorHandler) {
        dlclose(lib);
        return 0;
    }

    // Ignore transient BadWindow errors if a window closes mid-poll
    pSetErrorHandler([](Display*, XErrorEvent*) -> int { return 0; });

    Display* dpy = pOpenDisplay(nullptr);
    if (!dpy) {
        dlclose(lib);
        return 0;
    }

    const Window root = DefaultRootWindow(dpy);
    const Atom netClientList = pInternAtom(dpy, "_NET_CLIENT_LIST", False);
    const Atom netMoveResize = pInternAtom(dpy, "_NET_MOVERESIZE_WINDOW", False);
    const Atom netWmState = pInternAtom(dpy, "_NET_WM_STATE", False);
    const Atom netWmStateFullscreen = pInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);

    auto listClients = [&]() -> QList<Window> {
        QList<Window> out;
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nitems = 0;
        unsigned long bytesAfter = 0;
        unsigned char* prop = nullptr;
        if (pGetWindowProperty(dpy, root, netClientList, 0, 4096, False, XA_WINDOW,
                               &actualType, &actualFormat, &nitems, &bytesAfter, &prop) == Success &&
            prop) {
            const auto* wins = reinterpret_cast<const Window*>(prop);
            for (unsigned long i = 0; i < nitems; ++i) {
                out.append(wins[i]);
            }
            pFree(prop);
        }
        return out;
    };

    auto matchesTarget = [&](Window w) -> bool {
        XClassHint hint{};
        if (!pGetClassHint(dpy, w, &hint)) {
            return false;
        }
        const QString name = hint.res_name ? QString::fromLocal8Bit(hint.res_name) : QString();
        const QString cls = hint.res_class ? QString::fromLocal8Bit(hint.res_class) : QString();
        if (hint.res_name) pFree(hint.res_name);
        if (hint.res_class) pFree(hint.res_class);

        const QString lowerTarget = targetExe.toLower();
        return name.compare(lowerTarget, Qt::CaseInsensitive) == 0 ||
               cls.compare(lowerTarget, Qt::CaseInsensitive) == 0;
    };

    auto hasFullscreenState = [&](Window w) -> bool {
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nitems = 0;
        unsigned long bytesAfter = 0;
        unsigned char* prop = nullptr;
        bool fs = false;
        if (pGetWindowProperty(dpy, w, netWmState, 0, 64, False, XA_ATOM,
                               &actualType, &actualFormat, &nitems, &bytesAfter, &prop) == Success &&
            prop) {
            const auto* atoms = reinterpret_cast<const Atom*>(prop);
            for (unsigned long i = 0; i < nitems; ++i) {
                if (atoms[i] == netWmStateFullscreen) {
                    fs = true;
                    break;
                }
            }
            pFree(prop);
        }
        return fs;
    };

    auto setFullscreenState = [&](Window w, bool enable) {
        XEvent ev{};
        ev.xclient.type = ClientMessage;
        ev.xclient.window = w;
        ev.xclient.message_type = netWmState;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = enable ? 1 : 0; // _NET_WM_STATE_ADD / REMOVE
        ev.xclient.data.l[1] = static_cast<long>(netWmStateFullscreen);
        ev.xclient.data.l[2] = 0;
        ev.xclient.data.l[3] = 2; // source indication: pager/tool
        pSendEvent(dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
        pFlush(dpy);
    };

    auto moveWindowToMonitor = [&](Window w) {
        Window dummyRoot = None;
        int gx = 0, gy = 0;
        unsigned int gw = 0, gh = 0, bw = 0, depth = 0;
        if (!pGetGeometry(dpy, w, &dummyRoot, &gx, &gy, &gw, &gh, &bw, &depth)) {
            return;
        }
        int absX = 0, absY = 0;
        Window child = None;
        pTranslateCoordinates(dpy, w, root, 0, 0, &absX, &absY, &child);

        // Skip if center of window is already inside target monitor rect
        const int centerX = absX + static_cast<int>(gw / 2);
        const int centerY = absY + static_cast<int>(gh / 2);
        if (centerX >= monX && centerX < (monX + monW) &&
            centerY >= monY && centerY < (monY + monH)) {
            return;
        }

        const bool wasFs = hasFullscreenState(w);
        if (wasFs) {
            setFullscreenState(w, false);
            pSync(dpy, False);
            QThread::msleep(120);
        }

        int targetX = monX;
        int targetY = monY;
        if (!wantFullscreen && !wasFs && static_cast<int>(gw) < monW && static_cast<int>(gh) < monH) {
            targetX = monX + std::max(0, (monW - static_cast<int>(gw)) / 2);
            targetY = monY + std::max(0, (monH - static_cast<int>(gh)) / 2);
        }

        // Send EWMH _NET_MOVERESIZE_WINDOW (StaticGravity=10, X=1<<8, Y=1<<9, pager=2<<12)
        XEvent ev{};
        ev.xclient.type = ClientMessage;
        ev.xclient.window = w;
        ev.xclient.message_type = netMoveResize;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = StaticGravity | (1L << 8) | (1L << 9) | (2L << 12);
        ev.xclient.data.l[1] = targetX;
        ev.xclient.data.l[2] = targetY;
        ev.xclient.data.l[3] = 0;
        ev.xclient.data.l[4] = 0;
        pSendEvent(dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
        pMoveWindow(dpy, w, targetX, targetY);
        pSync(dpy, False);

        if (wasFs) {
            QThread::msleep(120);
            setFullscreenState(w, true);
            pSync(dpy, False);
        }
    };

    const QList<Window> initialClients = listClients();
    Window targetWin = None;

    // Poll up to 25 seconds for the newly launched game window to map on XWayland/X11
    for (int attempt = 0; attempt < 100 && targetWin == None; ++attempt) {
        const QList<Window> clients = listClients();
        for (Window w : clients) {
            if (!initialClients.contains(w) && matchesTarget(w)) {
                targetWin = w;
                break;
            }
        }
        if (targetWin == None) {
            QThread::msleep(250);
        }
    }

    if (targetWin != None) {
        moveWindowToMonitor(targetWin);
        // Re-check a couple of times over the next 3 seconds in case Unity repositions on setup.xml load
        for (int i = 0; i < 6; ++i) {
            QThread::msleep(500);
            moveWindowToMonitor(targetWin);
        }
    }

    pCloseDisplay(dpy);
    dlclose(lib);
    return 0;
}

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

    // 8. XRandR --listmonitors parser puts Primary (*) monitor at index 0 with output name
    const QString mockXrandr = QStringLiteral(
        "Monitors: 2\n"
        " 0: +DP-1 2560/480x1600/270+0+0  DP-1\n"
        " 1: +*HDMI-A-1 4800/1600x2700/900+2560+0  HDMI-A-1\n");
    const QList<X11MonitorInfo> mons = WineManager::parseXrandrMonitors(mockXrandr);
    check(mons.size() == 2 &&
              mons[0].name == QStringLiteral("HDMI-A-1") && mons[0].isPrimary && mons[0].rect == QRect(2560, 0, 4800, 2700) &&
              mons[1].name == QStringLiteral("DP-1") && !mons[1].isPrimary && mons[1].rect == QRect(0, 0, 2560, 1600),
          QStringLiteral("Parse xrandr --listmonitors with Primary monitor and connector names first"));

    out << (failures == 0 ? "ALL TESTS PASSED\n" : QStringLiteral("%1 TEST(S) FAILED\n").arg(failures));
    return failures == 0 ? 0 : 1;
}

int main(int argc, char* argv[]) {
    // Allow headless --self-test and --place-window without creating a Qt GUI window
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--self-test")) {
            QCoreApplication coreApp(argc, argv);
            return runSelfTests();
        }
        if (arg == QStringLiteral("--place-window") && (i + 6) < argc) {
            QCoreApplication coreApp(argc, argv);
            return runX11WindowPlacer(
                QString::fromLocal8Bit(argv[i + 1]),
                QString::fromLocal8Bit(argv[i + 2]).toInt(),
                QString::fromLocal8Bit(argv[i + 3]).toInt(),
                QString::fromLocal8Bit(argv[i + 4]).toInt(),
                QString::fromLocal8Bit(argv[i + 5]).toInt(),
                QString::fromLocal8Bit(argv[i + 6]).toInt() != 0);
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
                    WineManager::spawnX11WindowPlacer(cfg, setup, exePath);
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
