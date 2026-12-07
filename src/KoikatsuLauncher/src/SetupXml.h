#pragma once

#include <QList>
#include <QPair>
#include <QString>

struct SetupSettings {
    int width = 1920;
    int height = 1080;
    int quality = 1; // 0 = Performance, 1 = Normal, 2 = Quality
    bool fullScreen = false;
    int display = 0;
    int language = 0;
    bool hasLanguage = true;
    QList<QPair<QString, QString>> extraElements;
};

class SetupXml {
public:
    static QString formatSizeString(int width, int height);
    static bool load(const QString& path, SetupSettings& out, QString* errorMessage = nullptr);
    static bool save(const QString& path, const SetupSettings& settings, QString* errorMessage = nullptr);
};
