#ifndef SETTINGS_H
#define SETTINGS_H

#include <QPointer>
#include <QWidget>

#include "GameDirectoryDetector.h"

namespace Ui {
class settings;
}

class LauncherConfig;
class ChickPixDialog;

class settings : public QWidget {
    Q_OBJECT

   public:
    /// @brief Builds the game, appearance, and Nexus Mods settings using the supplied config.
    explicit settings(LauncherConfig* config, QWidget* parent = nullptr,
                      GameDirectoryDetector detector = GameDirectoryDetector());
    ~settings();
    /// @brief Reloads all saved controls and clears the Nexus save status.
    void reload();

   signals:
    /// @brief Announces that the ChickPix editor successfully synced its pending settings.
    void chickPixChanged();
    /// @brief Announces a successfully saved Dark Mode selection.
    void darkModeChanged(bool enabled);
    void gameDirectoryChanged(const QString& directory);
    void backToLibraryRequested();

   private:
    /// @brief Refreshes the saved game path and theme controls without changing ChickPix edits.
    void reloadGameSettings();
    void detectGameDirectory();
    void saveGameDirectory();
    /// @brief Saves or clears the Nexus key and reports the result without displaying the key.
    void saveNexusApiKey();

    LauncherConfig* config_;
    QPointer<ChickPixDialog> chickPixDialog_;
    GameDirectoryDetector detector_;
    Ui::settings* ui;
};

#endif  // SETTINGS_H
