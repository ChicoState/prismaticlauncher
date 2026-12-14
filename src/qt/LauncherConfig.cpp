#include "LauncherConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <algorithm>
#include <utility>

namespace {
constexpr qsizetype maxNexusApiKeyLength = 4096;

/// @brief Checks that a trimmed API key is nonempty and can be sent as a single header value.
/// @return True for a bounded, printable ASCII token, or false otherwise.
bool isValidNexusApiKey(QStringView apiKey) {
    return !apiKey.isEmpty() && apiKey.size() <= maxNexusApiKeyLength &&
           std::ranges::all_of(apiKey, [](QChar character) {
               return character.unicode() >= '!' && character.unicode() <= '~';
           });
}
}  // namespace

LauncherConfig::LauncherConfig(QString filePath) : filePath_(std::move(filePath)) {}

QString LauncherConfig::expandHome(const QString& path) {
    return path.startsWith("~/") ? QDir::homePath() + path.mid(1) : path;
}

QString LauncherConfig::gameDirectory() const {
    QSettings defaults(":/ui/config/defaults.ini", QSettings::IniFormat);
    QSettings settings(filePath_, QSettings::IniFormat);
    const auto fallback = expandHome(defaults.value("game/directory").toString());
    const auto path = expandHome(settings.value("game/directory", fallback).toString().trimmed());
    return QDir::cleanPath(QDir::isAbsolutePath(path) ? path : fallback);
}

QString LauncherConfig::filePath() const { return filePath_; }

bool LauncherConfig::saveGameDirectory(const QString& directory) {
    const auto path = expandHome(directory.trimmed());
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) return false;
    if (!QDir().mkpath(QFileInfo(filePath_).absolutePath())) return false;
    QSettings settings(filePath_, QSettings::IniFormat);
    settings.setValue("game/directory", QDir::cleanPath(path));
    settings.sync();
    return settings.status() == QSettings::NoError;
}

bool LauncherConfig::farmPackEnabled() const {
    QSettings settings(filePath_, QSettings::IniFormat);
    return settings.value("appearance/farm-pack-enabled", true).toBool();
}

bool LauncherConfig::saveFarmPackEnabled(bool enabled) {
    return saveChickPix(farmPackImage(), farmPackOpacityPercent(), enabled);
}

int LauncherConfig::farmPackOpacityPercent() const {
    QSettings settings(filePath_, QSettings::IniFormat);
    return qBound(0, settings.value("appearance/farm-pack-opacity", 75).toInt(), 100);
}

bool LauncherConfig::saveFarmPackOpacityPercent(int percent) {
    return saveChickPix(farmPackImage(), percent, farmPackEnabled());
}

QString LauncherConfig::farmPackImage() const {
    QSettings settings(filePath_, QSettings::IniFormat);
    return settings.value("appearance/farm-pack-image").toString();
}

bool LauncherConfig::saveChickPix(const QString& image, int opacityPercent, bool enabled) {
    if (opacityPercent < 0 || opacityPercent > 100) return false;
    if (!QDir().mkpath(QFileInfo(filePath_).absolutePath())) return false;
    QSettings settings(filePath_, QSettings::IniFormat);
    const QStringList keys = {"appearance/farm-pack-image", "appearance/farm-pack-opacity",
                              "appearance/farm-pack-enabled"};
    QList<QVariant> previousValues;
    for (const auto& key : keys) previousValues.append(settings.value(key));
    settings.setValue("appearance/farm-pack-image", image);
    settings.setValue("appearance/farm-pack-opacity", opacityPercent);
    settings.setValue("appearance/farm-pack-enabled", enabled);
    settings.sync();
    if (settings.status() == QSettings::NoError) return true;
    // Failed syncs can leave pending values visible through other QSettings instances.
    for (qsizetype index = 0; index < keys.size(); ++index) {
        if (previousValues.at(index).isValid()) {
            settings.setValue(keys.at(index), previousValues.at(index));
        } else {
            settings.remove(keys.at(index));
        }
    }
    settings.sync();
    return false;
}

bool LauncherConfig::darkModeEnabled() const {
    QSettings settings(filePath_, QSettings::IniFormat);
    return settings.value("appearance/dark-mode", false).toBool();
}

bool LauncherConfig::saveDarkModeEnabled(bool enabled) {
    if (!QDir().mkpath(QFileInfo(filePath_).absolutePath())) return false;
    QSettings settings(filePath_, QSettings::IniFormat);
    const auto previous = settings.value("appearance/dark-mode");
    settings.setValue("appearance/dark-mode", enabled);
    settings.sync();
    if (settings.status() == QSettings::NoError) return true;
    if (previous.isValid()) settings.setValue("appearance/dark-mode", previous);
    else settings.remove("appearance/dark-mode");
    settings.sync();
    return false;
}

QString LauncherConfig::nexusApiKeyFilePath() const {
    return filePath_ + QStringLiteral(".nexus-api.key");
}

QString LauncherConfig::savedNexusApiKey() const {
    const QFileInfo keyFile(nexusApiKeyFilePath());
    if (keyFile.isSymLink() || !keyFile.isFile()) return {};

    QFile file(keyFile.filePath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto apiKey = QString::fromLatin1(file.read(maxNexusApiKeyLength + 1));
    if (file.error() != QFileDevice::NoError || !isValidNexusApiKey(apiKey)) return {};
    return apiKey;
}

QString LauncherConfig::nexusApiKey() const {
    const auto savedKey = savedNexusApiKey();
    if (!savedKey.isEmpty()) return savedKey;
    const auto environmentKey = qEnvironmentVariable("NEXUS_API_KEY").trimmed();
    return isValidNexusApiKey(environmentKey) ? environmentKey : QString{};
}

bool LauncherConfig::saveNexusApiKey(const QString& apiKey) {
    const auto trimmedKey = apiKey.trimmed();
    if (!trimmedKey.isEmpty() && !isValidNexusApiKey(trimmedKey)) return false;

    const QFileInfo keyFile(nexusApiKeyFilePath());
    if (keyFile.isSymLink() || (keyFile.exists() && !keyFile.isFile())) return false;
    if (trimmedKey.isEmpty()) {
        return !keyFile.exists() || QFile::remove(keyFile.filePath());
    }
    if (!QDir().mkpath(keyFile.absolutePath())) return false;

    QSaveFile file(keyFile.filePath());
    if (!file.open(QIODevice::WriteOnly)) return false;
#ifdef Q_OS_UNIX
    // Restrict the temporary file before writing the key or replacing the previous file.
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) return false;
#endif
    const auto encodedKey = trimmedKey.toLatin1();
    if (file.write(encodedKey) != encodedKey.size()) return false;
    return file.commit();
}
