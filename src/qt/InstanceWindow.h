#pragma once

#include <QMainWindow>
#include <QPointer>
#include <memory>

#include "LauncherConfig.h"

class LogWindow;
class QLabel;
class NexusPage;
class ModInstallPage;
class QTabWidget;
class QProcess;

namespace Ui {
class InstanceWindow;
}

class InstanceWindow : public QMainWindow {
    Q_OBJECT

   public:
    /// @brief Builds the instance window with aligned header and content columns and mod views.
    explicit InstanceWindow(const QString& name, bool modded, LauncherConfig* config,
                            QWidget* parent = nullptr);
    /// @brief Destroys the instance UI while independently owned game processes keep running.
    ~InstanceWindow() override;

    /// @brief Updates the instance title, launch mode, and shared game path without emitting a mode
    /// change.
    void setInstance(const QString& name, bool modded);
    /// @brief Selects the instance directory used for installing and launching its mods.
    /// An invalid or empty directory blocks mod operations instead of using shared game mods.
    void setInstanceDirectory(const QString& directory);
    /// @brief Returns the name currently displayed by the detail window.
    [[nodiscard]] QString instanceName() const;
    /// @brief Selects a valid instance page and lazily loads mods on their first selection.
    void selectTab(int tab);
    /// @brief Refreshes the shared game path and installed mods, and logs the saved directory in
    /// the embedded console.
    void refreshGameDirectory();
    /// @brief Selects Console, validates the selected launcher, and captures output asynchronously.
    /// Unix vanilla launches prefer SMAPI's preserved original launcher; modded launches validate
    /// SMAPI and use the explicit instance Mods folder when selected. The game process outlives
    /// this window; UTF-8 fragments retain decoder state until process exit.
    void launchGame();

   signals:
    /// @brief Announces a user-selected launch mode; true means modded and false means vanilla.
    void launchModeChanged(bool modded);
    /// @brief Requests that the owner open launcher settings for the shared game directory.
    void settingsRequested();

   private:
    /// @brief Connects instance controls to navigation, launching, logs, and shared settings.
    void connectSignals();
    /// @brief Displays the configured game folder and whether that directory currently exists.
    void refreshPathStatus();
    /// @brief Blocks mutations only when the currently displayed instance is running.
    void refreshModMutationState();
    /// @brief Hides another instance's console without interrupting its output capture.
    void refreshConsoleVisibility();

    NexusPage* mods_;
    ModInstallPage* installedMods_;
    QTabWidget* modTabs_;
    bool modsLoaded_ = false;
    QString instanceName_;
    QString instanceDirectory_;
    bool explicitInstanceDirectory_ = false;
    LauncherConfig* config_;
    std::unique_ptr<Ui::InstanceWindow> ui_;
    LogWindow* logWindow_;
    QLabel* consoleNotice_;
    QPointer<QProcess> process_;
    QString runningModsDirectory_;
    QString consoleInstanceDirectory_;
};
