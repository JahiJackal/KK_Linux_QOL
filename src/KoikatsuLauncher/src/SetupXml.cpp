#include "SetupXml.h"

#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringDecoder>
#include <QStringEncoder>
#include <numeric>

QString SetupXml::formatSizeString(int width, int height) {
    if (width <= 0 || height <= 0) {
        return QStringLiteral("1920 x 1080 (16 : 9)");
    }

    int aspectW = 0;
    int aspectH = 0;
    if ((width == 1366 && height == 768) || (width == 1360 && height == 768)) {
        aspectW = 16;
        aspectH = 9;
    } else if ((width == 2560 && height == 1080) || (width == 3440 && height == 1440) ||
               (width == 5120 && height == 2160)) {
        aspectW = 21;
        aspectH = 9;
    } else {
        const int g = std::gcd(width, height);
        aspectW = width / g;
        aspectH = height / g;
    }

    return QStringLiteral("%1 x %2 (%3 : %4)").arg(width).arg(height).arg(aspectW).arg(aspectH);
}

static QString decodeXmlBytes(const QByteArray& raw) {
    if (raw.size() >= 2) {
        const auto b0 = static_cast<unsigned char>(raw[0]);
        const auto b1 = static_cast<unsigned char>(raw[1]);
        if (b0 == 0xFF && b1 == 0xFE) {
            QStringDecoder decoder(QStringDecoder::Utf16LE);
            return decoder.decode(raw.mid(2));
        }
        if (b0 == 0xFE && b1 == 0xFF) {
            QStringDecoder decoder(QStringDecoder::Utf16BE);
            return decoder.decode(raw.mid(2));
        }
    }
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        return QString::fromUtf8(raw.mid(3));
    }

    // Heuristic for BOM-less UTF-16LE
    if (raw.size() >= 4 && raw[0] == '<' && raw[1] == '\0') {
        QStringDecoder decoder(QStringDecoder::Utf16LE);
        return decoder.decode(raw);
    }

    return QString::fromUtf8(raw);
}

bool SetupXml::load(const QString& path, SetupSettings& out, QString* errorMessage) {
    QFile file(path);
    if (!file.exists()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("setup.xml not found");
        }
        return false;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to open %1: %2").arg(path, file.errorString());
        }
        return false;
    }

    const QByteArray raw = file.readAll();
    file.close();

    const QString xmlText = decodeXmlBytes(raw);
    QDomDocument doc;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const QDomDocument::ParseResult parseRes = doc.setContent(xmlText);
    if (!parseRes) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to parse setup.xml (line %1, col %2): %3")
                                .arg(parseRes.errorLine)
                                .arg(parseRes.errorColumn)
                                .arg(parseRes.errorMessage);
        }
        return false;
    }
#else
    QString parseErr;
    int errLine = 0;
    int errCol = 0;
    if (!doc.setContent(xmlText, &parseErr, &errLine, &errCol)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to parse setup.xml (line %1, col %2): %3")
                                .arg(errLine)
                                .arg(errCol)
                                .arg(parseErr);
        }
        return false;
    }
#endif

    const QDomElement root = doc.documentElement();
    if (root.isNull() || root.tagName() != QStringLiteral("Setting")) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Unexpected root element in setup.xml");
        }
        return false;
    }

    out = SetupSettings{};
    out.hasLanguage = false;

    for (QDomNode node = root.firstChild(); !node.isNull(); node = node.nextSibling()) {
        if (!node.isElement()) {
            continue;
        }
        const QDomElement elem = node.toElement();
        const QString tag = elem.tagName();
        const QString val = elem.text().trimmed();

        if (tag == QStringLiteral("Width")) {
            bool ok = false;
            const int v = val.toInt(&ok);
            if (ok && v > 0) out.width = v;
        } else if (tag == QStringLiteral("Height")) {
            bool ok = false;
            const int v = val.toInt(&ok);
            if (ok && v > 0) out.height = v;
        } else if (tag == QStringLiteral("Quality")) {
            bool ok = false;
            const int v = val.toInt(&ok);
            if (ok && v >= 0 && v <= 2) out.quality = v;
        } else if (tag == QStringLiteral("FullScreen")) {
            out.fullScreen = (val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0 || val == QStringLiteral("1"));
        } else if (tag == QStringLiteral("Display")) {
            bool ok = false;
            const int v = val.toInt(&ok);
            if (ok && v >= 0) out.display = v;
        } else if (tag == QStringLiteral("Language")) {
            bool ok = false;
            const int v = val.toInt(&ok);
            if (ok) {
                out.language = v;
                out.hasLanguage = true;
            }
        } else if (tag == QStringLiteral("Size")) {
            // Recomputed on save from Width & Height
        } else {
            out.extraElements.append({tag, elem.text()});
        }
    }

    return true;
}

static QString escapeXmlText(const QString& input) {
    QString out = input;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    return out;
}

bool SetupXml::save(const QString& path, const SetupSettings& settings, QString* errorMessage) {
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not create directory: %1").arg(fi.absolutePath());
        }
        return false;
    }

    QString xml;
    xml += QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-16\"?>\r\n");
    xml += QStringLiteral("<Setting>\r\n");
    xml += QStringLiteral("  <Size>%1</Size>\r\n").arg(escapeXmlText(formatSizeString(settings.width, settings.height)));
    xml += QStringLiteral("  <Width>%1</Width>\r\n").arg(settings.width);
    xml += QStringLiteral("  <Height>%1</Height>\r\n").arg(settings.height);
    xml += QStringLiteral("  <Quality>%1</Quality>\r\n").arg(settings.quality);
    xml += QStringLiteral("  <FullScreen>%1</FullScreen>\r\n").arg(settings.fullScreen ? QStringLiteral("true") : QStringLiteral("false"));
    xml += QStringLiteral("  <Display>%1</Display>\r\n").arg(settings.display);
    if (settings.hasLanguage) {
        xml += QStringLiteral("  <Language>%1</Language>\r\n").arg(settings.language);
    }
    for (const auto& pair : settings.extraElements) {
        xml += QStringLiteral("  <%1>%2</%1>\r\n").arg(pair.first, escapeXmlText(pair.second));
    }
    xml += QStringLiteral("</Setting>\r\n");

    QStringEncoder encoder(QStringEncoder::Utf16LE);
    QByteArray bytes;
    bytes.append(static_cast<char>(0xFF));
    bytes.append(static_cast<char>(0xFE));
    bytes.append(encoder.encode(xml));

    QSaveFile saveFile(path);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to write %1: %2").arg(path, saveFile.errorString());
        }
        return false;
    }
    if (saveFile.write(bytes) != bytes.size()) {
        saveFile.cancelWriting();
        if (errorMessage) {
            *errorMessage = QStringLiteral("Short write while saving %1").arg(path);
        }
        return false;
    }
    if (!saveFile.commit()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to commit %1: %2").arg(path, saveFile.errorString());
        }
        return false;
    }

    return true;
}
