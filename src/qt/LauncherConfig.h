#pragma once

#include <QString>

class LauncherConfig {
   public:
    explicit LauncherConfig(QString filePath);
    [[nodiscard]] QString gameDirectory() const;
    [[nodiscard]] QString filePath() const;
    bool saveGameDirectory(const QString& directory);
    [[nodiscard]] bool farmPackEnabled() const;
    /// @brief Saves visibility while retaining image and opacity.
    /// @return True after syncing the settings, or false on write failure.
    bool saveFarmPackEnabled(bool enabled);
    [[nodiscard]] int farmPackOpacityPercent() const;
    /// @brief Saves opacity in 0–100 while retaining other values.
    /// @return True after syncing the settings, or false on invalid input or write failure.
    bool saveFarmPackOpacityPercent(int percent);
    /// @brief Returns the saved image identifier; an empty legacy value uses Default artwork.
    [[nodiscard]] QString farmPackImage() const;
    /// @brief Syncs all three ChickPix values and restores cached entries on write failure.
    /// @return True after syncing the settings, or false on invalid opacity or write failure.
    bool saveChickPix(const QString& image, int opacityPercent, bool enabled);
    /// @brief Returns whether Dark Mode is enabled, defaulting to false.
    [[nodiscard]] bool darkModeEnabled() const;
    /// @brief Persists Dark Mode and restores the previous value on write failure.
    /// @return True on successful sync, or false on failure.
    bool saveDarkModeEnabled(bool enabled);
    /// @brief Reads the user-saved Nexus API key, or returns empty when it is unavailable.
    [[nodiscard]] QString savedNexusApiKey() const;
    /// @brief Returns the saved Nexus API key or falls back to a valid NEXUS_API_KEY value.
    [[nodiscard]] QString nexusApiKey() const;
    /// @brief Saves a trimmed key beside the settings file or removes it for blank input.
    /// @return True when saved or cleared, or false for invalid input or a filesystem error.
    bool saveNexusApiKey(const QString& apiKey);
    static QString expandHome(const QString& path);

   private:
    /// @brief Returns the path used for the separate Nexus API key file.
    [[nodiscard]] QString nexusApiKeyFilePath() const;
    QString filePath_;
};
