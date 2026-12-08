#include "WineManager.h"
#include "DesktopInstaller.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>

static QString findSystemDxvkDir() {
    const QStringList candidates = {
        QStringLiteral("/usr/share/dxvk"),
        QStringLiteral("/usr/lib/dxvk"),
        QStringLiteral("/usr/share/dxvk-bin")
    };
    for (const QString& dir : candidates) {
        if (QFileInfo::exists(dir + QStringLiteral("/x64/d3d11.dll"))) {
            return dir;
        }
    }
    return {};
}

static bool registryHasWaylandDriver(const QString& prefixPath) {
    QFile regFile(QDir(prefixPath).filePath(QStringLiteral("user.reg")));
    if (!regFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QString content = QString::fromUtf8(regFile.readAll());
    const int sectionIdx = content.indexOf(QStringLiteral("[Software\\\\Wine\\\\Drivers]"), 0, Qt::CaseInsensitive);
    if (sectionIdx < 0) {
        return false;
    }
    const int nextSection = content.indexOf(QStringLiteral("\n["), sectionIdx + 1);
    const QString section = (nextSection > sectionIdx)
                                ? content.mid(sectionIdx, nextSection - sectionIdx)
                                : content.mid(sectionIdx);

    static const QRegularExpression re(
        QStringLiteral("^\"Graphics\"=\"([^\"]*)\""),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    const auto match = re.match(section);
    return match.hasMatch() && match.captured(1).toLower().contains(QStringLiteral("wayland"));
}

static bool registryContainsOverride(const QString& prefixPath, const QString& dllName, bool requireNative) {
    QFile regFile(QDir(prefixPath).filePath(QStringLiteral("user.reg")));
    if (!regFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QString content = QString::fromUtf8(regFile.readAll());
    const int sectionIdx = content.indexOf(QStringLiteral("[Software\\\\Wine\\\\DllOverrides]"), 0, Qt::CaseInsensitive);
    if (sectionIdx < 0) {
        return false;
    }
    int nextSection = content.indexOf(QStringLiteral("\n["), sectionIdx + 1);
    const QString section = (nextSection > sectionIdx)
                                ? content.mid(sectionIdx, nextSection - sectionIdx)
                                : content.mid(sectionIdx);

    const QRegularExpression re(
        QStringLiteral("^\"%1\"=\"([^\"]*)\"").arg(QRegularExpression::escape(dllName)),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    const QRegularExpressionMatch match = re.match(section);
    if (!match.hasMatch()) {
        return false;
    }
    const QString value = match.captured(1).toLower();
    return requireNative ? value.contains(QStringLiteral("native")) : !value.isEmpty();
}

QProcessEnvironment WineManager::cleanHostEnvironment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (GameDetector::isRunningAsAppImage()) {
        // Strip AppImage runtime library overrides so host Wine / tools use system libraries
        const QString origLd = env.value(QStringLiteral("APPIMAGE_ORIG_LD_LIBRARY_PATH"));
        if (!origLd.isEmpty()) {
            env.insert(QStringLiteral("LD_LIBRARY_PATH"), origLd);
        } else {
            env.remove(QStringLiteral("LD_LIBRARY_PATH"));
        }
        env.remove(QStringLiteral("QT_PLUGIN_PATH"));
        env.remove(QStringLiteral("QML2_IMPORT_PATH"));
        env.remove(QStringLiteral("QT_QPA_PLATFORM_PLUGIN_PATH"));
        env.remove(QStringLiteral("PYTHONHOME"));
        env.remove(QStringLiteral("PYTHONPATH"));
    }
    return env;
}

QString WineManager::resolveWineBinary(const QString& configured) {
    const QString trimmed = configured.trimmed();
    const QString target = trimmed.isEmpty() ? QStringLiteral("wine") : trimmed;
    if (target.contains(QLatin1Char('/'))) {
        return QFileInfo::exists(target) ? QFileInfo(target).absoluteFilePath() : QString();
    }
    return QStandardPaths::findExecutable(target);
}

QString WineManager::resolveWineserverBinary(const QString& wineBinary) {
    if (!wineBinary.isEmpty()) {
        const QFileInfo fi(wineBinary);
        const QString sibling = fi.absolutePath() + QStringLiteral("/wineserver");
        if (QFileInfo::exists(sibling)) {
            return sibling;
        }
    }
    return QStandardPaths::findExecutable(QStringLiteral("wineserver"));
}

bool WineManager::isDxvkInstalledInPrefix(const QString& prefixPath, QString* versionOut) {
    if (prefixPath.isEmpty()) {
        return false;
    }

    QString recordedVersion;
    QFile stamp(QDir(prefixPath).filePath(QStringLiteral(".dxvk_version")));
    if (stamp.open(QIODevice::ReadOnly | QIODevice::Text)) {
        recordedVersion = QString::fromUtf8(stamp.readAll()).trimmed();
    }

    const QString d3d11Path = QDir(prefixPath).filePath(QStringLiteral("drive_c/windows/system32/d3d11.dll"));
    QFile dll(d3d11Path);
    if (!dll.exists() || !dll.open(QIODevice::ReadOnly)) {
        return false;
    }

    // Wine builtin stub DLLs contain "Wine builtin DLL" and are tiny; DXVK DLLs are real PE builds containing DXVK markers.
    const QByteArray bytes = dll.read(4 * 1024 * 1024);
    if (bytes.contains("Wine builtin DLL")) {
        return false;
    }
    const bool hasDxvkMarker = bytes.contains("DXVK") || bytes.contains("dxvk_") || bytes.contains("dxvk.conf");
    if (!hasDxvkMarker) {
        return false;
    }

    if (versionOut) {
        if (!recordedVersion.isEmpty()) {
            *versionOut = recordedVersion;
        } else {
            // Try to extract version string like "v2.5.3" or "2.6.1" if present
            static const QRegularExpression verRe(QStringLiteral("DXVK[_ /v-]+([0-9]+\\.[0-9]+(?:\\.[0-9]+)?)"));
            const QString ascii = QString::fromLatin1(bytes);
            const auto m = verRe.match(ascii);
            *versionOut = m.hasMatch() ? (QStringLiteral("v") + m.captured(1)) : QStringLiteral("Installed");
        }
    }
    return true;
}

WineStatus WineManager::inspect(const AppConfig& config) {
    WineStatus st;
    st.winePath = resolveWineBinary(config.wineExecutable);
    st.wineFound = !st.winePath.isEmpty();

    if (st.wineFound) {
        QProcess p;
        p.setProcessEnvironment(cleanHostEnvironment());
        p.start(st.winePath, {QStringLiteral("--version")});
        if (p.waitForFinished(2500)) {
            st.wineVersion = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
        }
    }

    st.winetricksFound = !QStandardPaths::findExecutable(QStringLiteral("winetricks")).isEmpty();
    st.gameModeFound = !QStandardPaths::findExecutable(QStringLiteral("gamemoderun")).isEmpty();
    st.mangoHudFound = !QStandardPaths::findExecutable(QStringLiteral("mangohud")).isEmpty();
    st.gamescopeFound = !QStandardPaths::findExecutable(QStringLiteral("gamescope")).isEmpty();
    st.waylandSessionActive = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty();
    st.ntsyncAvailable = QFileInfo::exists(QStringLiteral("/dev/ntsync"));

    const QStringList icdDirs = {
        QStringLiteral("/usr/share/vulkan/icd.d"),
        QStringLiteral("/etc/vulkan/icd.d")
    };
    for (const QString& d : icdDirs) {
        if (!QDir(d).entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty()) {
            st.vulkanIcdFound = true;
            break;
        }
    }

    st.prefixPath = config.effectiveWinePrefix();
    st.prefixExists = QFileInfo::exists(QDir(st.prefixPath).filePath(QStringLiteral("drive_c"))) &&
                      QFileInfo::exists(QDir(st.prefixPath).filePath(QStringLiteral("system.reg")));
    if (st.prefixExists) {
        st.dxvkInstalled = isDxvkInstalledInPrefix(st.prefixPath, &st.dxvkVersion);
        st.dxvkOverrideRegistered = registryContainsOverride(st.prefixPath, QStringLiteral("d3d11"), true) &&
                                    registryContainsOverride(st.prefixPath, QStringLiteral("dxgi"), true);
        st.winHttpOverrideRegistered = registryContainsOverride(st.prefixPath, QStringLiteral("winhttp"), true);
        st.waylandDriverRegistered = registryHasWaylandDriver(st.prefixPath);
    }
    st.systemDxvkDir = findSystemDxvkDir();
    return st;
}

bool WineManager::ensureWaylandDriverRegistered(const AppConfig& config, QString* logMessage) {
    const QString prefix = config.effectiveWinePrefix();
    if (registryHasWaylandDriver(prefix)) {
        return true;
    }

    const QString wineBin = resolveWineBinary(config.wineExecutable);
    if (wineBin.isEmpty()) {
        if (logMessage) *logMessage = QStringLiteral("Wine binary not found; cannot register Wayland driver.");
        return false;
    }

    QProcessEnvironment env = cleanHostEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), prefix);

    QProcess proc;
    proc.setProcessEnvironment(env);
    proc.start(wineBin, {
        QStringLiteral("reg"),
        QStringLiteral("add"),
        QStringLiteral("HKCU\\Software\\Wine\\Drivers"),
        QStringLiteral("/v"), QStringLiteral("Graphics"),
        QStringLiteral("/t"), QStringLiteral("REG_SZ"),
        QStringLiteral("/d"), QStringLiteral("x11,wayland"),
        QStringLiteral("/f")
    });
    const bool ok = proc.waitForFinished(10000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
    if (logMessage) {
        *logMessage = ok
                          ? QStringLiteral("Registered Wine Graphics drivers = x11,wayland in prefix registry.")
                          : QStringLiteral("Warning: failed to register Wine Wayland driver (exit %1).").arg(proc.exitCode());
    }
    return ok;
}

void WineManager::syncUnityMonitorRegistry(const AppConfig& config, const GameInstallation& game, int displayIndex) {
    if (displayIndex < 0) {
        return;
    }
    const QString wineBin = resolveWineBinary(config.wineExecutable);
    if (wineBin.isEmpty()) {
        return;
    }

    QStringList regKeys;
    if (game.edition == GameEdition::KoikatsuSunshine) {
        regKeys << QStringLiteral("HKCU\\Software\\illusion\\KoikatsuSunshine\\KoikatsuSunshine")
                << QStringLiteral("HKCU\\Software\\illusion\\KoikatsuSunshine\\CharaStudio");
    } else if (game.edition == GameEdition::KoikatsuParty) {
        regKeys << QStringLiteral("HKCU\\Software\\illusion\\Koikatsu Party\\Koikatsu Party")
                << QStringLiteral("HKCU\\Software\\illusion\\Koikatsu Party\\CharaStudio");
    } else {
        regKeys << QStringLiteral("HKCU\\Software\\illusion\\koikatu\\koikatu")
                << QStringLiteral("HKCU\\Software\\illusion\\koikatu\\CharaStudio");
    }

    QProcessEnvironment env = cleanHostEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), config.effectiveWinePrefix());

    for (const QString& key : regKeys) {
        QProcess proc;
        proc.setProcessEnvironment(env);
        proc.start(wineBin, {
            QStringLiteral("reg"), QStringLiteral("add"), key,
            QStringLiteral("/v"), QStringLiteral("UnitySelectMonitor_h17969598"),
            QStringLiteral("/t"), QStringLiteral("REG_DWORD"),
            QStringLiteral("/d"), QString::number(displayIndex),
            QStringLiteral("/f")
        });
        proc.waitForFinished(4000);
    }
}

QList<X11MonitorInfo> WineManager::parseXrandrMonitors(const QString& xrandrOutput) {
    QList<X11MonitorInfo> result;
    int primaryIdx = -1;

    static const QRegularExpression re(
        QStringLiteral("^\\s*\\d+:\\s+\\+(\\*?)(\\S+)\\s+(\\d+)/\\d+x(\\d+)/\\d+\\+(-?\\d+)\\+(-?\\d+)"));

    const QStringList lines = xrandrOutput.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const auto m = re.match(line);
        if (!m.hasMatch()) continue;
        const bool isPrimary = !m.captured(1).isEmpty();
        const QString name = m.captured(2);
        const int w = m.captured(3).toInt();
        const int h = m.captured(4).toInt();
        const int x = m.captured(5).toInt();
        const int y = m.captured(6).toInt();
        if (w > 0 && h > 0) {
            if (isPrimary) {
                primaryIdx = result.size();
            }
            result.append(X11MonitorInfo{name, isPrimary, QRect(x, y, w, h)});
        }
    }

    // Match Windows / Wine primary-first ordering (index 0 = Primary)
    if (primaryIdx > 0 && primaryIdx < result.size()) {
        const X11MonitorInfo pri = result.takeAt(primaryIdx);
        result.prepend(pri);
    }
    return result;
}

QList<X11MonitorInfo> WineManager::listX11Monitors() {
    if (qEnvironmentVariable("DISPLAY").isEmpty()) {
        return {};
    }
    const QString xrandr = QStandardPaths::findExecutable(QStringLiteral("xrandr"));
    if (xrandr.isEmpty()) {
        return {};
    }
    QProcess proc;
    proc.setProcessEnvironment(cleanHostEnvironment());
    proc.start(xrandr, {QStringLiteral("--listmonitors")});
    if (!proc.waitForFinished(2000) || proc.exitCode() != 0) {
        return {};
    }
    return parseXrandrMonitors(QString::fromUtf8(proc.readAllStandardOutput()));
}

bool WineManager::x11MonitorRect(int displayIndex, QRect& outRect) {
    if (displayIndex < 0) {
        return false;
    }
    const QList<X11MonitorInfo> monitors = listX11Monitors();
    if (monitors.size() < 2 || displayIndex >= monitors.size()) {
        return false;
    }
    outRect = monitors[displayIndex].rect;
    return true;
}

void WineManager::spawnX11WindowPlacer(const AppConfig& config, const SetupSettings& setup, const QString& exePath, QString* logMessage) {
    // Only needed on XWayland/X11 (Native Wayland & Gamescope manage their own Wayland surfaces)
    if (config.useWineWayland || config.useGamescope || qEnvironmentVariable("DISPLAY").isEmpty()) {
        return;
    }

    QRect monRect;
    if (!x11MonitorRect(setup.display, monRect)) {
        return;
    }

    const QString exeName = QFileInfo(exePath).fileName();
    QProcess helper;
    helper.setProgram(GameDetector::launcherExecutablePath());
    helper.setArguments({
        QStringLiteral("--place-window"),
        exeName,
        QString::number(monRect.x()),
        QString::number(monRect.y()),
        QString::number(monRect.width()),
        QString::number(monRect.height()),
        setup.fullScreen ? QStringLiteral("1") : QStringLiteral("0")
    });
    helper.setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    if (helper.startDetached() && logMessage) {
        *logMessage = QStringLiteral("Watching X11/XWayland to place %1 on Monitor %2 (%3×%4+%5+%6).")
                          .arg(exeName)
                          .arg(setup.display + 1)
                          .arg(monRect.width())
                          .arg(monRect.height())
                          .arg(monRect.x())
                          .arg(monRect.y());
    }
}

bool WineManager::applyBepInExConsoleSetting(const QString& gameDir, const QString& consoleMode, QString* logMessage) {
    const QString cfgPath = QDir(gameDir).filePath(QStringLiteral("BepInEx/config/BepInEx.cfg"));
    QFile file(cfgPath);
    if (!file.exists()) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (logMessage) *logMessage = QStringLiteral("Could not read %1").arg(cfgPath);
        return false;
    }
    const QByteArray raw = file.readAll();
    file.close();

    const QString text = QString::fromUtf8(raw);
    const QString lineEnding = text.contains(QStringLiteral("\r\n")) ? QStringLiteral("\r\n") : QStringLiteral("\n");
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QStringList lines = normalized.split(QLatin1Char('\n'));

    const bool wantWineConsole = (consoleMode == QStringLiteral("wine"));
    const QString desiredConsoleVal = wantWineConsole ? QStringLiteral("true") : QStringLiteral("false");

    QString currentSection;
    bool changed = false;

    for (QString& line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
            currentSection = trimmed.mid(1, trimmed.size() - 2).trimmed();
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('#')) || trimmed.isEmpty()) {
            continue;
        }

        const int eq = line.indexOf(QLatin1Char('='));
        if (eq < 0) continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();

        if (currentSection.compare(QStringLiteral("Logging.Console"), Qt::CaseInsensitive) == 0 &&
            key.compare(QStringLiteral("Enabled"), Qt::CaseInsensitive) == 0) {
            if (val.compare(desiredConsoleVal, Qt::CaseInsensitive) != 0) {
                line = QStringLiteral("Enabled = ") + desiredConsoleVal;
                changed = true;
            }
        } else if (!wantWineConsole &&
                   currentSection.compare(QStringLiteral("Logging.Disk"), Qt::CaseInsensitive) == 0 &&
                   key.compare(QStringLiteral("Enabled"), Qt::CaseInsensitive) == 0) {
            if (val.compare(QStringLiteral("true"), Qt::CaseInsensitive) != 0) {
                line = QStringLiteral("Enabled = true");
                changed = true;
            }
        } else if (!wantWineConsole &&
                   currentSection.compare(QStringLiteral("SplashScreen"), Qt::CaseInsensitive) == 0 &&
                   key.compare(QStringLiteral("Enabled"), Qt::CaseInsensitive) == 0) {
            if (val.compare(QStringLiteral("false"), Qt::CaseInsensitive) != 0) {
                line = QStringLiteral("Enabled = false");
                changed = true;
            }
        }
    }

    if (changed) {
        QSaveFile out(cfgPath);
        if (!out.open(QIODevice::WriteOnly)) {
            if (logMessage) *logMessage = QStringLiteral("Could not write %1: %2").arg(cfgPath, out.errorString());
            return false;
        }
        out.write(lines.join(lineEnding).toUtf8());
        if (!out.commit()) {
            if (logMessage) *logMessage = QStringLiteral("Failed to save %1").arg(cfgPath);
            return false;
        }

        if (logMessage) {
            *logMessage = wantWineConsole
                              ? QStringLiteral("Enabled BepInEx Wine console in BepInEx.cfg.")
                              : QStringLiteral("Disabled BepInEx Wine console in BepInEx.cfg (disk logging active).");
        }
    }

    // Also disable BepInEx.SplashScreen when Wine console is disabled:
    // SplashScreen defaults to OnlyNoConsole=true, so disabling Logging.Console wakes it up,
    // and its WinForms helper (BepInEx.SplashScreen.GUI.exe) throws an unhandled exception under Wine/Wayland.
    if (!wantWineConsole) {
        const QString splashCfgPath = QDir(gameDir).filePath(QStringLiteral("BepInEx/config/BepInEx.SplashScreen.cfg"));
        QFile splashFile(splashCfgPath);
        if (splashFile.exists() && splashFile.open(QIODevice::ReadOnly)) {
            const QString sText = QString::fromUtf8(splashFile.readAll());
            splashFile.close();

            const QString sEol = sText.contains(QStringLiteral("\r\n")) ? QStringLiteral("\r\n") : QStringLiteral("\n");
            QString sNorm = sText;
            sNorm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            QStringList sLines = sNorm.split(QLatin1Char('\n'));

            QString sSection;
            bool sChanged = false;
            for (QString& line : sLines) {
                const QString t = line.trimmed();
                if (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']'))) {
                    sSection = t.mid(1, t.size() - 2).trimmed();
                    continue;
                }
                if (sSection.compare(QStringLiteral("General"), Qt::CaseInsensitive) == 0 && !t.startsWith(QLatin1Char('#'))) {
                    const int eq = line.indexOf(QLatin1Char('='));
                    if (eq > 0 && line.left(eq).trimmed().compare(QStringLiteral("Enabled"), Qt::CaseInsensitive) == 0) {
                        if (line.mid(eq + 1).trimmed().compare(QStringLiteral("false"), Qt::CaseInsensitive) != 0) {
                            line = QStringLiteral("Enabled = false");
                            sChanged = true;
                        }
                        break;
                    }
                }
            }

            if (sChanged) {
                QSaveFile sOut(splashCfgPath);
                if (sOut.open(QIODevice::WriteOnly)) {
                    sOut.write(sLines.join(sEol).toUtf8());
                    if (sOut.commit() && logMessage) {
                        *logMessage += QStringLiteral(" Disabled BepInEx.SplashScreen to prevent Wine WinForms exception.");
                    }
                }
            }
        }
    }

    return true;
}

QString WineManager::detectLinuxTerminal() {
    const QString envTerm = qEnvironmentVariable("TERMINAL").trimmed();
    if (!envTerm.isEmpty()) {
        const QString resolved = envTerm.contains(QLatin1Char('/'))
                                     ? (QFileInfo::exists(envTerm) ? envTerm : QString())
                                     : QStandardPaths::findExecutable(envTerm);
        if (!resolved.isEmpty()) {
            return resolved;
        }
    }

    const QStringList candidates = {
        QStringLiteral("konsole"),
        QStringLiteral("kitty"),
        QStringLiteral("alacritty"),
        QStringLiteral("ghostty"),
        QStringLiteral("wezterm"),
        QStringLiteral("foot"),
        QStringLiteral("gnome-terminal"),
        QStringLiteral("xfce4-terminal"),
        QStringLiteral("xterm")
    };
    for (const QString& term : candidates) {
        const QString found = QStandardPaths::findExecutable(term);
        if (!found.isEmpty()) {
            return found;
        }
    }
    return {};
}

bool WineManager::launchBepInExTerminal(const QString& gameDir, const QString& windowTitle, qint64 gamePid, QString* logMessage) {
    const QString terminalBin = detectLinuxTerminal();
    if (terminalBin.isEmpty()) {
        if (logMessage) *logMessage = QStringLiteral("No native Linux terminal emulator found (konsole/alacritty/kitty/etc.).");
        return false;
    }

    const QString logPath = QDir(gameDir).filePath(QStringLiteral("BepInEx/LogOutput.log"));
    QDir().mkpath(QFileInfo(logPath).absolutePath());
    // Truncate stale log from a previous session (>2s old), or create empty file so tail -F starts cleanly
    const QFileInfo logFi(logPath);
    if (!logFi.exists() || logFi.lastModified().secsTo(QDateTime::currentDateTime()) > 2) {
        QFile truncateFile(logPath);
        if (truncateFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            truncateFile.close();
        }
    }

    const QString tailScript = QStringLiteral(
        "LOG=\"$1\"; GPID=\"$2\"; TITLE=\"$3\"; "
        "printf '\\033[1;36m=== %s (BepInEx Live Log) ===\\033[0m\\n' \"$TITLE\"; "
        "printf '\\033[0;90mClosing this terminal will NOT close the game.\\033[0m\\n\\n'; "
        "PID_OPT=\"\"; [ -n \"$GPID\" ] && [ \"$GPID\" -gt 0 ] 2>/dev/null && PID_OPT=\"--pid=$GPID\"; "
        "tail -n +1 -F $PID_OPT \"$LOG\" 2>/dev/null | awk '{"
        "  sub(/\\r$/, \"\");"
        "  if ($0 ~ /^\\[Fatal/)        printf \"\\033[1;97;41m%s\\033[0m\\n\", $0;"
        "  else if ($0 ~ /^\\[Error/)   printf \"\\033[1;31m%s\\033[0m\\n\", $0;"
        "  else if ($0 ~ /^\\[Warning/) printf \"\\033[0;33m%s\\033[0m\\n\", $0;"
        "  else if ($0 ~ /^\\[Message/) printf \"\\033[1;36m%s\\033[0m\\n\", $0;"
        "  else if ($0 ~ /^\\[Debug/)   printf \"\\033[0;90m%s\\033[0m\\n\", $0;"
        "  else                         print $0;"
        "  fflush();"
        "}'");

    const QString termName = QFileInfo(terminalBin).fileName().toLower();
    QStringList args;
    const QString pidStr = gamePid > 0 ? QString::number(gamePid) : QStringLiteral("0");

    if (termName == QStringLiteral("konsole")) {
        args << QStringLiteral("-p") << QStringLiteral("tabtitle=%1").arg(windowTitle)
             << QStringLiteral("-e") << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("alacritty")) {
        args << QStringLiteral("--title") << windowTitle
             << QStringLiteral("-e") << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("kitty")) {
        args << QStringLiteral("--title") << windowTitle
             << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("wezterm")) {
        args << QStringLiteral("start") << QStringLiteral("--")
             << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("gnome-terminal")) {
        args << QStringLiteral("--title=%1").arg(windowTitle)
             << QStringLiteral("--") << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("foot")) {
        args << QStringLiteral("-T") << windowTitle
             << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else if (termName == QStringLiteral("ghostty")) {
        args << QStringLiteral("-e") << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    } else {
        args << QStringLiteral("-T") << windowTitle
             << QStringLiteral("-e") << QStringLiteral("bash") << QStringLiteral("-c") << tailScript
             << QStringLiteral("_") << logPath << pidStr << windowTitle;
    }

    QProcess proc;
    proc.setProgram(terminalBin);
    proc.setArguments(args);
    proc.setWorkingDirectory(gameDir);
    proc.setProcessEnvironment(cleanHostEnvironment());
    const bool started = proc.startDetached();
    if (logMessage) {
        *logMessage = started
                          ? QStringLiteral("Opened live BepInEx log in native terminal (%1).").arg(termName)
                          : QStringLiteral("Failed to launch native terminal (%1).").arg(terminalBin);
    }
    return started;
}

LaunchCommand WineManager::buildLaunchCommand(
    const AppConfig& config,
    const GameInstallation& game,
    const SetupSettings& setup,
    const QString& exePath) {
    LaunchCommand cmd;
    cmd.workingDirectory = game.directory;
    cmd.environment = cleanHostEnvironment();

    const QString prefix = config.effectiveWinePrefix();
    if (!prefix.isEmpty()) {
        cmd.environment.insert(QStringLiteral("WINEPREFIX"), prefix);
    }

    // Build WINEDLLOVERRIDES
    QStringList overrides;
    const QString existingOverrides = cmd.environment.value(QStringLiteral("WINEDLLOVERRIDES")).trimmed();
    if (!existingOverrides.isEmpty()) {
        overrides << existingOverrides;
    }

    if (config.enableBepInEx) {
        overrides << QStringLiteral("winhttp=n,b");
    }
    if (config.enableDxvk) {
        overrides << QStringLiteral("d3d11=n,b")
                  << QStringLiteral("dxgi=n,b")
                  << QStringLiteral("d3d10core=n,b")
                  << QStringLiteral("d3d9=n,b")
                  << QStringLiteral("d3d8=n,b");
    } else {
        overrides << QStringLiteral("d3d11=b")
                  << QStringLiteral("dxgi=b")
                  << QStringLiteral("d3d10core=b")
                  << QStringLiteral("d3d9=b")
                  << QStringLiteral("d3d8=b");
    }
    cmd.environment.insert(QStringLiteral("WINEDLLOVERRIDES"), overrides.join(QLatin1Char(';')));

    // DXVK cache & HUD
    if (config.enableDxvk) {
        if (config.enableDxvkStateCache) {
            cmd.environment.insert(QStringLiteral("DXVK_STATE_CACHE"), QStringLiteral("1"));
            if (!game.directory.isEmpty()) {
                cmd.environment.insert(QStringLiteral("DXVK_STATE_CACHE_PATH"), game.directory);
            }
        }
        if (!config.dxvkHud.isEmpty() && config.dxvkHud != QStringLiteral("off")) {
            cmd.environment.insert(QStringLiteral("DXVK_HUD"), config.dxvkHud);
        }
    }

    // Wine synchronization mode
    const bool hasNtsync = QFileInfo::exists(QStringLiteral("/dev/ntsync"));
    if (config.syncMode == QStringLiteral("ntsync") ||
        (config.syncMode == QStringLiteral("auto") && hasNtsync)) {
        cmd.environment.insert(QStringLiteral("WINENTSYNC"), QStringLiteral("1"));
        cmd.environment.insert(QStringLiteral("PROTON_USE_NTSYNC"), QStringLiteral("1"));
    } else if (config.syncMode == QStringLiteral("fsync") || config.syncMode == QStringLiteral("auto")) {
        cmd.environment.insert(QStringLiteral("WINEFSYNC"), QStringLiteral("1"));
        cmd.environment.insert(QStringLiteral("WINEESYNC"), QStringLiteral("1"));
    } else if (config.syncMode == QStringLiteral("esync")) {
        cmd.environment.insert(QStringLiteral("WINEFSYNC"), QStringLiteral("0"));
        cmd.environment.insert(QStringLiteral("WINEESYNC"), QStringLiteral("1"));
    } else if (config.syncMode == QStringLiteral("none")) {
        cmd.environment.insert(QStringLiteral("WINEFSYNC"), QStringLiteral("0"));
        cmd.environment.insert(QStringLiteral("WINEESYNC"), QStringLiteral("0"));
        cmd.environment.insert(QStringLiteral("WINENTSYNC"), QStringLiteral("0"));
    }

    if (config.enableLargeAddressAware) {
        cmd.environment.insert(QStringLiteral("WINE_LARGE_ADDRESS_AWARE"), QStringLiteral("1"));
    }
    cmd.environment.insert(QStringLiteral("STAGING_SHARED_MEMORY"), QStringLiteral("1"));

    // Custom user env vars (KEY=VALUE lines)
    const QStringList lines = config.customEnvVars.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0) {
            const QString key = line.left(eq).trimmed();
            const QString val = line.mid(eq + 1).trimmed();
            if (!key.isEmpty()) {
                cmd.environment.insert(key, val);
            }
        }
    }

    // Native Wine Wayland mode: unset DISPLAY so Wine's "x11,wayland" driver list falls through to winewayland.drv.
    // Mutually exclusive with Gamescope (which needs an XWayland DISPLAY inside its own Wayland microcompositor).
    const bool enableWayland = config.useWineWayland && !config.useGamescope;
    if (enableWayland) {
        cmd.environment.remove(QStringLiteral("DISPLAY"));
    }

    // Build wrapper chain + optional Gamescope + Wine binary + game exe + Unity args
    QStringList chain;
    if (config.useGameMode) {
        const QString gm = QStandardPaths::findExecutable(QStringLiteral("gamemoderun"));
        if (!gm.isEmpty()) {
            chain << gm;
        }
    }

    const QString gamescopeBin = config.useGamescope ? QStandardPaths::findExecutable(QStringLiteral("gamescope")) : QString();
    const bool usingGamescope = !gamescopeBin.isEmpty();
    const QString mangoappBin = QStandardPaths::findExecutable(QStringLiteral("mangoapp"));

    if (usingGamescope) {
        chain << gamescopeBin;
        if (setup.width > 0 && setup.height > 0) {
            chain << QStringLiteral("-W") << QString::number(setup.width)
                  << QStringLiteral("-H") << QString::number(setup.height)
                  << QStringLiteral("-w") << QString::number(setup.width)
                  << QStringLiteral("-h") << QString::number(setup.height);
        }
        if (setup.fullScreen) {
            chain << QStringLiteral("-f");
        } else if (config.borderlessWindow) {
            chain << QStringLiteral("-b");
        }
        if (config.useMangoHud && !mangoappBin.isEmpty()) {
            chain << QStringLiteral("--mangoapp");
        }
        if (!config.extraGamescopeArgs.trimmed().isEmpty()) {
            chain.append(QProcess::splitCommand(config.extraGamescopeArgs));
        }
        chain << QStringLiteral("--");
    }

    if (config.useMangoHud && !(usingGamescope && !mangoappBin.isEmpty())) {
        const QString mh = QStandardPaths::findExecutable(QStringLiteral("mangohud"));
        if (!mh.isEmpty()) {
            chain << mh;
        }
    }

    const QString wineBin = resolveWineBinary(config.wineExecutable);
    chain << (wineBin.isEmpty() ? config.wineExecutable : wineBin);
    chain << exePath;

    if (config.passUnityScreenArgs) {
        chain << QStringLiteral("-screen-fullscreen") << (setup.fullScreen ? QStringLiteral("1") : QStringLiteral("0"));
        if (setup.width > 0 && setup.height > 0) {
            chain << QStringLiteral("-screen-width") << QString::number(setup.width);
            chain << QStringLiteral("-screen-height") << QString::number(setup.height);
        }
        if (setup.display >= 0) {
            // Unity's -monitor CLI flag is 1-indexed (1 = Display 0 / Primary, 2 = Display 1, etc.)
            chain << QStringLiteral("-monitor") << QString::number(setup.display + 1);
        }
        if (!setup.fullScreen && config.borderlessWindow) {
            chain << QStringLiteral("-popupwindow");
        }
    }

    if (!config.extraGameArgs.trimmed().isEmpty()) {
        chain.append(QProcess::splitCommand(config.extraGameArgs));
    }

    cmd.program = chain.takeFirst();
    cmd.arguments = chain;
    return cmd;
}

LaunchCommand WineManager::buildUtilityCommand(const AppConfig& config, const QString& exePath) {
    LaunchCommand cmd;
    cmd.workingDirectory = QFileInfo(exePath).absolutePath();
    cmd.environment = cleanHostEnvironment();

    const QString prefix = config.effectiveWinePrefix();
    if (!prefix.isEmpty()) {
        cmd.environment.insert(QStringLiteral("WINEPREFIX"), prefix);
    }

    const QString wineBin = resolveWineBinary(config.wineExecutable);
    cmd.program = wineBin.isEmpty() ? config.wineExecutable : wineBin;
    cmd.arguments = {exePath};
    return cmd;
}

static QString autoTranslatorConfigPath(const QString& gameDir) {
    return QDir(gameDir).filePath(QStringLiteral("BepInEx/config/AutoTranslatorConfig.ini"));
}

static int langCodeToSetupXmlIndex(const QString& langCode) {
    const QString lower = langCode.trimmed().toLower();
    if (lower == QStringLiteral("ja") || lower == QStringLiteral("jp")) return 0;
    if (lower == QStringLiteral("en")) return 1;
    if (lower == QStringLiteral("zh-cn") || lower == QStringLiteral("zh")) return 2;
    if (lower == QStringLiteral("zh-tw") || lower == QStringLiteral("zh-hk")) return 3;
    return 1;
}

static QString setupXmlIndexToLangCode(int idx) {
    switch (idx) {
    case 0: return QStringLiteral("ja");
    case 1: return QStringLiteral("en");
    case 2: return QStringLiteral("zh-CN");
    case 3: return QStringLiteral("zh-TW");
    default: return QStringLiteral("en");
    }
}

QString WineManager::readGameLanguage(const GameInstallation& game, const SetupSettings& setup) {
    if (!game.directory.isEmpty()) {
        QFile ini(autoTranslatorConfigPath(game.directory));
        if (ini.exists() && ini.open(QIODevice::ReadOnly)) {
            QString text = QString::fromUtf8(ini.readAll());
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            const QStringList lines = text.split(QLatin1Char('\n'));
            QString section;
            for (const QString& line : lines) {
                const QString t = line.trimmed();
                if (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']'))) {
                    section = t.mid(1, t.size() - 2).trimmed();
                    continue;
                }
                if (section.compare(QStringLiteral("General"), Qt::CaseInsensitive) == 0) {
                    const int eq = t.indexOf(QLatin1Char('='));
                    if (eq > 0 && t.left(eq).trimmed().compare(QStringLiteral("Language"), Qt::CaseInsensitive) == 0) {
                        const QString val = t.mid(eq + 1).trimmed();
                        if (!val.isEmpty()) {
                            return val;
                        }
                    }
                }
            }
        }
    }
    return setupXmlIndexToLangCode(setup.language);
}

QStringList WineManager::installedTranslationLanguages(const QString& gameDir) {
    QStringList langs;
    if (gameDir.isEmpty()) return langs;
    const QDir transDir(QDir(gameDir).filePath(QStringLiteral("BepInEx/Translation")));
    if (!transDir.exists()) return langs;
    const QStringList entries = transDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString& entry : entries) {
        if (!entry.startsWith(QLatin1Char('.'))) {
            langs << entry;
        }
    }
    return langs;
}

bool WineManager::writeGameLanguage(const GameInstallation& game, const QString& langCode, SetupSettings& setup, QString* logMessage) {
    if (game.directory.isEmpty() || langCode.trimmed().isEmpty()) {
        return false;
    }

    const QString code = langCode.trimmed();
    QStringList updatedTargets;

    // 1. Update BepInEx/config/AutoTranslatorConfig.ini if present (used by HF Patch / BetterRepack KK & KKS)
    const QString iniPath = autoTranslatorConfigPath(game.directory);
    const bool hasAutoTranslator = QFileInfo::exists(iniPath);
    if (hasAutoTranslator) {
        QFile file(iniPath);
        if (!file.open(QIODevice::ReadOnly)) {
            if (logMessage) *logMessage = QStringLiteral("Failed to read %1").arg(iniPath);
            return false;
        }
        const QString text = QString::fromUtf8(file.readAll());
        file.close();

        const QString lineEnding = text.contains(QStringLiteral("\r\n")) ? QStringLiteral("\r\n") : QStringLiteral("\n");
        QString normalized = text;
        normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        QStringList lines = normalized.split(QLatin1Char('\n'));

        QString section;
        bool updated = false;
        int generalSectionEndIdx = -1;

        for (int i = 0; i < lines.size(); ++i) {
            const QString t = lines[i].trimmed();
            if (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']'))) {
                if (section.compare(QStringLiteral("General"), Qt::CaseInsensitive) == 0 && generalSectionEndIdx < 0) {
                    generalSectionEndIdx = i;
                }
                section = t.mid(1, t.size() - 2).trimmed();
                continue;
            }
            if (section.compare(QStringLiteral("General"), Qt::CaseInsensitive) == 0 && !t.startsWith(QLatin1Char('#'))) {
                const int eq = lines[i].indexOf(QLatin1Char('='));
                if (eq > 0 && lines[i].left(eq).trimmed().compare(QStringLiteral("Language"), Qt::CaseInsensitive) == 0) {
                    lines[i] = QStringLiteral("Language=") + code;
                    updated = true;
                    break;
                }
            }
        }

        if (!updated) {
            if (generalSectionEndIdx >= 0) {
                lines.insert(generalSectionEndIdx, QStringLiteral("Language=") + code);
            } else {
                lines << QString() << QStringLiteral("[General]") << (QStringLiteral("Language=") + code);
            }
        }

        QSaveFile out(iniPath);
        if (!out.open(QIODevice::WriteOnly)) {
            if (logMessage) *logMessage = QStringLiteral("Failed to write %1").arg(iniPath);
            return false;
        }
        out.write(lines.join(lineEnding).toUtf8());
        if (!out.commit()) {
            if (logMessage) *logMessage = QStringLiteral("Failed to commit %1").arg(iniPath);
            return false;
        }
        updatedTargets << QStringLiteral("AutoTranslatorConfig.ini (Language=%1)").arg(code);
    }

    // 2. Update UserData/setup.xml <Language> for Koikatsu Party or non-AutoTranslator installs
    if (game.edition == GameEdition::KoikatsuParty || !hasAutoTranslator) {
        setup.language = langCodeToSetupXmlIndex(code);
        setup.hasLanguage = true;
        QString xmlErr;
        if (!SetupXml::save(game.setupXmlPath(), setup, &xmlErr)) {
            if (logMessage) *logMessage = QStringLiteral("Failed to save setup.xml: ") + xmlErr;
            return false;
        }
        updatedTargets << QStringLiteral("setup.xml (<Language>%1</Language>)").arg(setup.language);
    }

    if (logMessage && !updatedTargets.isEmpty()) {
        *logMessage = QStringLiteral("Game language set to '%1' via %2.").arg(code, updatedTargets.join(QStringLiteral(" + ")));
    }
    return true;
}

WineManager::WineManager(QObject* parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this)) {}

WineManager::~WineManager() {
    cancelSetup();
}

QProcessEnvironment WineManager::setupWineEnv(bool suppressMonoGecko) const {
    QProcessEnvironment env = cleanHostEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), m_prefix);
    env.insert(QStringLiteral("WINEARCH"), QStringLiteral("win64"));
    if (suppressMonoGecko) {
        env.insert(QStringLiteral("WINEDLLOVERRIDES"), QStringLiteral("mscoree,mshtml="));
    }
    return env;
}

void WineManager::cancelSetup() {
    m_cancelled = true;
    if (m_activeReply) {
        m_activeReply->abort();
        m_activeReply->deleteLater();
        m_activeReply = nullptr;
    }
    if (m_activeProcess) {
        m_activeProcess->kill();
        m_activeProcess->waitForFinished(1500);
        m_activeProcess->deleteLater();
        m_activeProcess = nullptr;
    }
    if (m_setupRunning) {
        m_setupRunning = false;
        emit setupLog(QStringLiteral("Setup cancelled by user."));
        emit setupFinished(false, QStringLiteral("Setup cancelled."));
    }
}

void WineManager::failSetup(const QString& reason) {
    m_setupRunning = false;
    emit setupLog(QStringLiteral("[ERROR] ") + reason);
    emit setupProgress(0, QStringLiteral("Setup failed"));
    emit setupFinished(false, reason);
}

void WineManager::finishSetup(const QString& summary) {
    m_setupRunning = false;
    emit setupProgress(100, QStringLiteral("Complete"));
    emit setupLog(QStringLiteral("=== ") + summary + QStringLiteral(" ==="));
    emit setupFinished(true, summary);
}

void WineManager::startSetup(const AppConfig& config, const GameInstallation& game, const SetupOptions& options) {
    if (m_setupRunning) {
        return;
    }

    m_setupRunning = true;
    m_cancelled = false;
    m_setupConfig = config;
    m_setupGame = game;
    m_setupOptions = options;
    m_prefix = config.effectiveWinePrefix();
    m_resolvedWine = resolveWineBinary(config.wineExecutable);
    m_resolvedWineserver = resolveWineserverBinary(m_resolvedWine);

    emit setupLog(QStringLiteral("=== Starting Ideal Linux Koikatsu Setup ==="));
    emit setupLog(QStringLiteral("Game Folder: %1").arg(game.directory));
    emit setupLog(QStringLiteral("Wine Binary: %1").arg(m_resolvedWine.isEmpty() ? QStringLiteral("(not found)") : m_resolvedWine));
    emit setupLog(QStringLiteral("Wine Prefix: %1").arg(m_prefix));

    if (m_resolvedWine.isEmpty()) {
        failSetup(QStringLiteral("Wine binary '%1' was not found. Please install Wine first (e.g. 'wine' package on your distro).").arg(config.wineExecutable));
        return;
    }

    if (m_setupOptions.initPrefix) {
        stepInitPrefix();
    } else if (m_setupOptions.installDxvk) {
        stepInstallDxvk();
    } else if (m_setupOptions.registerOverrides) {
        stepRegisterOverrides();
    } else if (m_setupOptions.linkSystemFonts) {
        stepLinkFonts();
    } else if (m_setupOptions.installDesktopShortcuts) {
        stepInstallShortcuts();
    } else {
        finishSetup(QStringLiteral("No setup actions were selected."));
    }
}

void WineManager::runWineserverWait(const std::function<void()>& onDone) {
    if (m_cancelled) return;
    if (m_resolvedWineserver.isEmpty()) {
        onDone();
        return;
    }
    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    proc->setProcessEnvironment(setupWineEnv(false));
    connect(proc, &QProcess::finished, this, [this, proc, onDone](int, QProcess::ExitStatus) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        proc->deleteLater();
        if (!m_cancelled) onDone();
    });
    proc->start(m_resolvedWineserver, {QStringLiteral("-w")});
}

void WineManager::stepInitPrefix() {
    if (m_cancelled) return;

    const bool alreadyExists = QFileInfo::exists(QDir(m_prefix).filePath(QStringLiteral("drive_c"))) &&
                               QFileInfo::exists(QDir(m_prefix).filePath(QStringLiteral("system.reg")));
    if (!QDir().mkpath(m_prefix)) {
        failSetup(QStringLiteral("Could not create Wine prefix directory: %1").arg(m_prefix));
        return;
    }

    emit setupProgress(12, alreadyExists ? QStringLiteral("Updating Wine prefix...") : QStringLiteral("Initializing 64-bit Wine prefix..."));
    emit setupLog(alreadyExists
                      ? QStringLiteral("[1/5] Updating existing Wine prefix (wineboot -u)...")
                      : QStringLiteral("[1/5] Creating fresh 64-bit Wine prefix (wineboot --init)..."));

    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    proc->setProcessEnvironment(setupWineEnv(true));
    proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        const QString text = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        if (!text.isEmpty()) emit setupLog(QStringLiteral("  ") + text);
    });
    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus status) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        proc->deleteLater();
        if (m_cancelled) return;
        if (status != QProcess::NormalExit || exitCode != 0) {
            emit setupLog(QStringLiteral("  Warning: wineboot returned exit code %1, continuing...").arg(exitCode));
        }
        runWineserverWait([this]() { stepSetWindows10(); });
    });

    proc->start(m_resolvedWine, {QStringLiteral("wineboot"), alreadyExists ? QStringLiteral("-u") : QStringLiteral("--init")});
}

void WineManager::stepSetWindows10() {
    if (m_cancelled) return;

    emit setupProgress(24, QStringLiteral("Configuring Windows 10 compatibility mode..."));
    emit setupLog(QStringLiteral("[1b/5] Setting Windows version to Windows 10 (winecfg /v win10)..."));

    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    proc->setProcessEnvironment(setupWineEnv(true));
    proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        proc->deleteLater();
        if (m_cancelled) return;
        if (exitCode == 0) {
            emit setupLog(QStringLiteral("  Windows version set to Windows 10."));
        } else {
            emit setupLog(QStringLiteral("  Note: winecfg /v win10 exited with %1 (continuing).").arg(exitCode));
        }
        runWineserverWait([this]() {
            if (m_setupOptions.installDxvk) {
                stepInstallDxvk();
            } else if (m_setupOptions.registerOverrides) {
                stepRegisterOverrides();
            } else if (m_setupOptions.linkSystemFonts) {
                stepLinkFonts();
            } else if (m_setupOptions.installDesktopShortcuts) {
                stepInstallShortcuts();
            } else {
                finishSetup(QStringLiteral("Wine prefix setup completed!"));
            }
        });
    });

    proc->start(m_resolvedWine, {QStringLiteral("winecfg"), QStringLiteral("/v"), QStringLiteral("win10")});
}

void WineManager::stepInstallDxvk() {
    if (m_cancelled) return;

    emit setupProgress(35, QStringLiteral("Preparing DXVK installation..."));
    emit setupLog(QStringLiteral("[2/5] Installing DXVK (Direct3D 9/10/11 -> Vulkan)..."));

    if (!m_setupOptions.forceRedownloadDxvk) {
        const QString sysDxvk = findSystemDxvkDir();
        if (!sysDxvk.isEmpty()) {
            emit setupLog(QStringLiteral("  Found system DXVK at %1").arg(sysDxvk));
            installDxvkFromDirectory(sysDxvk, QStringLiteral("system"));
            return;
        }

        // Check local cache for a previously downloaded tarball
        QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (cacheDir.isEmpty()) cacheDir = QDir::homePath() + QStringLiteral("/.cache/KoikatsuLauncher");
        const QDir d(cacheDir + QStringLiteral("/dxvk"));
        const QStringList cached = d.entryList({QStringLiteral("dxvk-*.tar.gz")}, QDir::Files, QDir::Time);
        if (!cached.isEmpty()) {
            const QString archive = d.filePath(cached.first());
            QString tag = cached.first();
            tag.remove(QStringLiteral("dxvk-"));
            tag.remove(QStringLiteral(".tar.gz"));
            if (!tag.startsWith(QLatin1Char('v'))) tag.prepend(QLatin1Char('v'));
            emit setupLog(QStringLiteral("  Using cached DXVK archive: %1").arg(archive));
            extractAndCopyDxvk(archive, tag);
            return;
        }
    }

    fetchLatestDxvkRelease();
}

void WineManager::fetchLatestDxvkRelease() {
    if (m_cancelled) return;

    emit setupProgress(40, QStringLiteral("Checking latest DXVK release on GitHub..."));
    emit setupLog(QStringLiteral("  Querying https://api.github.com/repos/doitsujin/dxvk/releases/latest ..."));

    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/doitsujin/dxvk/releases/latest")));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KoikatsuLinuxLauncher/1.0"));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = m_nam->get(req);
    m_activeReply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (m_activeReply == reply) m_activeReply = nullptr;
        reply->deleteLater();
        if (m_cancelled) return;

        if (reply->error() != QNetworkReply::NoError) {
            emit setupLog(QStringLiteral("  GitHub API request failed: %1").arg(reply->errorString()));
            fallbackWinetricksDxvk();
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject root = doc.object();
        const QString tag = root.value(QStringLiteral("tag_name")).toString();
        const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();

        QString downloadUrl;
        for (const QJsonValue& v : assets) {
            const QJsonObject asset = v.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString();
            if (name.startsWith(QStringLiteral("dxvk-")) && name.endsWith(QStringLiteral(".tar.gz")) && !name.contains(QStringLiteral("native"))) {
                downloadUrl = asset.value(QStringLiteral("browser_download_url")).toString();
                break;
            }
        }

        if (downloadUrl.isEmpty()) {
            emit setupLog(QStringLiteral("  Could not find dxvk-*.tar.gz asset in latest release."));
            fallbackWinetricksDxvk();
            return;
        }

        emit setupLog(QStringLiteral("  Latest DXVK release: %1").arg(tag));
        downloadDxvkArchive(downloadUrl, tag);
    });
}

void WineManager::downloadDxvkArchive(const QString& url, const QString& versionTag) {
    if (m_cancelled) return;

    emit setupProgress(45, QStringLiteral("Downloading DXVK %1...").arg(versionTag));
    emit setupLog(QStringLiteral("  Downloading %1 ...").arg(url));

    QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheDir.isEmpty()) cacheDir = QDir::homePath() + QStringLiteral("/.cache/KoikatsuLauncher");
    const QString dxvkCache = cacheDir + QStringLiteral("/dxvk");
    QDir().mkpath(dxvkCache);

    QString safeTag = versionTag;
    safeTag.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")));
    const QString destPath = QDir(dxvkCache).filePath(QStringLiteral("dxvk-%1.tar.gz").arg(safeTag));

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KoikatsuLinuxLauncher/1.0"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = m_nam->get(req);
    m_activeReply = reply;

    connect(reply, &QNetworkReply::downloadProgress, this, [this, versionTag](qint64 received, qint64 total) {
        if (total > 0) {
            const int pct = 45 + static_cast<int>((received * 20) / total);
            emit setupProgress(pct, QStringLiteral("Downloading DXVK %1 (%2 / %3 MB)...")
                                        .arg(versionTag)
                                        .arg(received / (1024.0 * 1024.0), 0, 'f', 1)
                                        .arg(total / (1024.0 * 1024.0), 0, 'f', 1));
        }
    });

    connect(reply, &QNetworkReply::finished, this, [this, reply, destPath, versionTag]() {
        if (m_activeReply == reply) m_activeReply = nullptr;
        reply->deleteLater();
        if (m_cancelled) return;

        if (reply->error() != QNetworkReply::NoError) {
            emit setupLog(QStringLiteral("  Download failed: %1").arg(reply->errorString()));
            fallbackWinetricksDxvk();
            return;
        }

        QSaveFile out(destPath);
        if (!out.open(QIODevice::WriteOnly)) {
            failSetup(QStringLiteral("Could not save DXVK archive to %1").arg(destPath));
            return;
        }
        out.write(reply->readAll());
        if (!out.commit()) {
            failSetup(QStringLiteral("Failed to commit downloaded DXVK archive: %1").arg(destPath));
            return;
        }

        emit setupLog(QStringLiteral("  Downloaded DXVK archive to %1").arg(destPath));
        extractAndCopyDxvk(destPath, versionTag);
    });
}

void WineManager::extractAndCopyDxvk(const QString& archivePath, const QString& versionTag) {
    if (m_cancelled) return;

    emit setupProgress(68, QStringLiteral("Extracting DXVK %1...").arg(versionTag));
    const QString extractRoot = QDir::tempPath() + QStringLiteral("/koikatsu-dxvk-extract-") + QString::number(QCoreApplication::applicationPid());
    QDir(extractRoot).removeRecursively();
    QDir().mkpath(extractRoot);

    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    proc->setProcessEnvironment(cleanHostEnvironment());
    proc->setProcessChannelMode(QProcess::MergedChannels);

    connect(proc, &QProcess::finished, this, [this, proc, extractRoot, versionTag](int exitCode, QProcess::ExitStatus status) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        proc->deleteLater();
        if (m_cancelled) {
            QDir(extractRoot).removeRecursively();
            return;
        }

        if (status != QProcess::NormalExit || exitCode != 0) {
            QDir(extractRoot).removeRecursively();
            emit setupLog(QStringLiteral("  tar extraction failed: %1").arg(out));
            fallbackWinetricksDxvk();
            return;
        }

        // Find the extracted folder containing x64/d3d11.dll
        QString dxvkRoot;
        QDirIterator it(extractRoot, {QStringLiteral("d3d11.dll")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo fi(it.next());
            if (fi.dir().dirName() == QStringLiteral("x64")) {
                dxvkRoot = fi.dir().absoluteFilePath(QStringLiteral(".."));
                break;
            }
        }

        if (dxvkRoot.isEmpty()) {
            QDir(extractRoot).removeRecursively();
            failSetup(QStringLiteral("Extracted DXVK archive did not contain x64/d3d11.dll."));
            return;
        }

        installDxvkFromDirectory(QDir(dxvkRoot).canonicalPath(), versionTag);
        QDir(extractRoot).removeRecursively();
    });

    proc->start(QStringLiteral("tar"), {QStringLiteral("-xf"), archivePath, QStringLiteral("-C"), extractRoot});
}

static bool copyDllSet(const QString& srcDir, const QString& dstDir, const QStringList& dlls, QStringList& copiedOut) {
    if (!QDir(srcDir).exists()) {
        return false;
    }
    QDir().mkpath(dstDir);
    bool anyCopied = false;
    for (const QString& dll : dlls) {
        const QString src = QDir(srcDir).filePath(dll);
        if (!QFileInfo::exists(src)) {
            continue;
        }
        const QString dst = QDir(dstDir).filePath(dll);
        if (QFileInfo::exists(dst)) {
            QFile::remove(dst);
        }
        if (QFile::copy(src, dst)) {
            copiedOut << dll;
            anyCopied = true;
        }
    }
    return anyCopied;
}

void WineManager::installDxvkFromDirectory(const QString& dxvkRootDir, const QString& versionTag) {
    if (m_cancelled) return;

    const QStringList dlls = {
        QStringLiteral("d3d8.dll"),
        QStringLiteral("d3d9.dll"),
        QStringLiteral("d3d10core.dll"),
        QStringLiteral("d3d11.dll"),
        QStringLiteral("dxgi.dll")
    };

    const QString sys32 = QDir(m_prefix).filePath(QStringLiteral("drive_c/windows/system32"));
    const QString syswow64 = QDir(m_prefix).filePath(QStringLiteral("drive_c/windows/syswow64"));

    QStringList copied64;
    QStringList copied32;
    const bool ok64 = copyDllSet(QDir(dxvkRootDir).filePath(QStringLiteral("x64")), sys32, dlls, copied64);
    copyDllSet(QDir(dxvkRootDir).filePath(QStringLiteral("x32")), syswow64, dlls, copied32);

    if (!ok64) {
        failSetup(QStringLiteral("Failed to copy 64-bit DXVK DLLs into %1").arg(sys32));
        return;
    }

    QFile stamp(QDir(m_prefix).filePath(QStringLiteral(".dxvk_version")));
    if (stamp.open(QIODevice::WriteOnly | QIODevice::Text)) {
        stamp.write(versionTag.toUtf8());
    }

    emit setupLog(QStringLiteral("  Installed 64-bit DXVK (%1): %2").arg(versionTag, copied64.join(QStringLiteral(", "))));
    if (!copied32.isEmpty()) {
        emit setupLog(QStringLiteral("  Installed 32-bit DXVK (%1): %2").arg(versionTag, copied32.join(QStringLiteral(", "))));
    }

    if (m_setupOptions.registerOverrides) {
        stepRegisterOverrides();
    } else if (m_setupOptions.linkSystemFonts) {
        stepLinkFonts();
    } else if (m_setupOptions.installDesktopShortcuts) {
        stepInstallShortcuts();
    } else {
        finishSetup(QStringLiteral("DXVK installation completed!"));
    }
}

void WineManager::fallbackWinetricksDxvk() {
    if (m_cancelled) return;

    const QString wt = QStandardPaths::findExecutable(QStringLiteral("winetricks"));
    if (wt.isEmpty()) {
        failSetup(QStringLiteral("Could not download DXVK from GitHub and 'winetricks' is not installed."));
        return;
    }

    emit setupProgress(55, QStringLiteral("Falling back to winetricks dxvk..."));
    emit setupLog(QStringLiteral("  Falling back to: winetricks -q dxvk"));

    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    QProcessEnvironment env = setupWineEnv(false);
    env.insert(QStringLiteral("WINE"), m_resolvedWine);
    proc->setProcessEnvironment(env);
    proc->setProcessChannelMode(QProcess::MergedChannels);

    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        const QString text = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        if (!text.isEmpty()) emit setupLog(QStringLiteral("  ") + text);
    });

    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus status) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        proc->deleteLater();
        if (m_cancelled) return;
        if (status != QProcess::NormalExit || exitCode != 0) {
            failSetup(QStringLiteral("winetricks dxvk exited with code %1.").arg(exitCode));
            return;
        }
        emit setupLog(QStringLiteral("  winetricks dxvk completed."));
        if (m_setupOptions.registerOverrides) {
            stepRegisterOverrides();
        } else if (m_setupOptions.linkSystemFonts) {
            stepLinkFonts();
        } else if (m_setupOptions.installDesktopShortcuts) {
            stepInstallShortcuts();
        } else {
            finishSetup(QStringLiteral("DXVK installed via winetricks!"));
        }
    });

    proc->start(wt, {QStringLiteral("-q"), QStringLiteral("dxvk")});
}

void WineManager::stepRegisterOverrides() {
    if (m_cancelled) return;

    emit setupProgress(76, QStringLiteral("Registering DXVK & BepInEx DLL overrides..."));
    emit setupLog(QStringLiteral("[3/5] Registering DLL overrides in Wine registry..."));

    m_pendingOverrides = {
        {QStringLiteral("d3d11"), QStringLiteral("native")},
        {QStringLiteral("dxgi"), QStringLiteral("native")},
        {QStringLiteral("d3d10core"), QStringLiteral("native")},
        {QStringLiteral("d3d9"), QStringLiteral("native")},
        {QStringLiteral("d3d8"), QStringLiteral("native")},
        {QStringLiteral("winhttp"), QStringLiteral("native,builtin")}
    };
    runNextOverrideCommand();
}

void WineManager::runNextOverrideCommand() {
    if (m_cancelled) return;
    if (m_pendingOverrides.isEmpty()) {
        // Also enable x11,wayland in Wine Drivers so Native Wayland toggle works cleanly when DISPLAY is unset
        auto* drvProc = new QProcess(this);
        m_activeProcess = drvProc;
        drvProc->setProcessEnvironment(setupWineEnv(false));
        connect(drvProc, &QProcess::finished, this, [this, drvProc](int exitCode, QProcess::ExitStatus) {
            if (m_activeProcess == drvProc) m_activeProcess = nullptr;
            drvProc->deleteLater();
            if (m_cancelled) return;
            if (exitCode == 0) {
                emit setupLog(QStringLiteral("  Registered Wine Graphics drivers = x11,wayland"));
            }
            runWineserverWait([this]() {
                if (m_setupOptions.linkSystemFonts) {
                    stepLinkFonts();
                } else if (m_setupOptions.installDesktopShortcuts) {
                    stepInstallShortcuts();
                } else {
                    finishSetup(QStringLiteral("Ideal Linux setup completed!"));
                }
            });
        });
        drvProc->start(m_resolvedWine, {
            QStringLiteral("reg"),
            QStringLiteral("add"),
            QStringLiteral("HKCU\\Software\\Wine\\Drivers"),
            QStringLiteral("/v"), QStringLiteral("Graphics"),
            QStringLiteral("/t"), QStringLiteral("REG_SZ"),
            QStringLiteral("/d"), QStringLiteral("x11,wayland"),
            QStringLiteral("/f")
        });
        return;
    }

    const auto item = m_pendingOverrides.takeFirst();
    auto* proc = new QProcess(this);
    m_activeProcess = proc;
    proc->setProcessEnvironment(setupWineEnv(false));
    proc->setProcessChannelMode(QProcess::MergedChannels);

    connect(proc, &QProcess::finished, this, [this, proc, item](int exitCode, QProcess::ExitStatus) {
        if (m_activeProcess == proc) m_activeProcess = nullptr;
        proc->deleteLater();
        if (m_cancelled) return;
        if (exitCode == 0) {
            emit setupLog(QStringLiteral("  Set %1 = %2").arg(item.first, item.second));
        } else {
            emit setupLog(QStringLiteral("  Warning: failed to set registry override for %1 (code %2)").arg(item.first).arg(exitCode));
        }
        runNextOverrideCommand();
    });

    proc->start(m_resolvedWine, {
        QStringLiteral("reg"),
        QStringLiteral("add"),
        QStringLiteral("HKCU\\Software\\Wine\\DllOverrides"),
        QStringLiteral("/v"), item.first,
        QStringLiteral("/t"), QStringLiteral("REG_SZ"),
        QStringLiteral("/d"), item.second,
        QStringLiteral("/f")
    });
}

void WineManager::stepLinkFonts() {
    if (m_cancelled) return;

    emit setupProgress(88, QStringLiteral("Linking system Latin & CJK fonts..."));
    emit setupLog(QStringLiteral("[4/5] Linking system Latin & Japanese (CJK) fonts into Wine prefix..."));

    const QString wineFontsDir = QDir(m_prefix).filePath(QStringLiteral("drive_c/windows/Fonts"));
    QDir().mkpath(wineFontsDir);

    const QStringList searchRoots = {
        QStringLiteral("/usr/share/fonts"),
        QDir::homePath() + QStringLiteral("/.local/share/fonts")
    };
    const QStringList keywords = {
        QStringLiteral("notosanscjk"),
        QStringLiteral("notoserifcjk"),
        QStringLiteral("notosansjp"),
        QStringLiteral("ipag"),
        QStringLiteral("ipam"),
        QStringLiteral("takao"),
        QStringLiteral("vlgothic"),
        QStringLiteral("liberation"),
        QStringLiteral("dejavusans")
    };

    int linkedCount = 0;
    for (const QString& root : searchRoots) {
        if (!QDir(root).exists()) continue;
        QDirIterator it(root, {QStringLiteral("*.ttf"), QStringLiteral("*.otf"), QStringLiteral("*.ttc")},
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString srcPath = it.next();
            const QFileInfo fi(srcPath);
            const QString lower = fi.fileName().toLower();
            bool matches = false;
            for (const QString& kw : keywords) {
                if (lower.contains(kw)) {
                    matches = true;
                    break;
                }
            }
            if (!matches) continue;

            const QString dstPath = QDir(wineFontsDir).filePath(fi.fileName());
            if (!QFileInfo::exists(dstPath)) {
                if (QFile::link(srcPath, dstPath)) {
                    ++linkedCount;
                }
            }
            if (linkedCount >= 40) break;
        }
    }

    emit setupLog(QStringLiteral("  Linked %1 system font file(s) into Wine Fonts.").arg(linkedCount));

    if (m_setupOptions.installDesktopShortcuts) {
        stepInstallShortcuts();
    } else {
        finishSetup(QStringLiteral("Ideal Linux Koikatsu setup completed!"));
    }
}

void WineManager::stepInstallShortcuts() {
    if (m_cancelled) return;

    emit setupProgress(95, QStringLiteral("Installing Start Menu shortcuts..."));
    emit setupLog(QStringLiteral("[5/5] Installing Start Menu (.desktop) shortcuts..."));

    QString err;
    if (DesktopInstaller::installShortcuts(
            m_setupGame,
            m_setupOptions.installDirectGameShortcut,
            m_setupOptions.installDirectStudioShortcut,
            &err,
            m_setupOptions.installLauncherShortcut)) {
        emit setupLog(QStringLiteral("  Start Menu shortcuts installed in %1").arg(DesktopInstaller::applicationsDir()));
    } else {
        emit setupLog(QStringLiteral("  Warning: could not install shortcuts: %1").arg(err));
    }

    finishSetup(QStringLiteral("Ideal Linux Koikatsu setup completed! DXVK & BepInEx are ready."));
}
