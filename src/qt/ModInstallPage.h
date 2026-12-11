#pragma once

#include <QWidget>
#include <optional>

#include "ModInstaller.h"
#include "ModLoadPreferences.h"

class LauncherConfig;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QThread;

class ModInstallPage : public QWidget {
    Q_OBJECT
   public:
    /// @brief Builds the Installed view for the configured game and an optional instance.
    explicit ModInstallPage(LauncherConfig* config, QWidget* parent = nullptr);
    /// @brief Waits for an ongoing filesystem operation before destroying the page.
    ~ModInstallPage() override;
    /// @brief Binds an explicit mods folder and refreshes when the worker is available.
    /// Once selected, an empty destination is an error rather than a shared-game fallback.
    void setModsDirectory(const QString& directory);
    /// @brief Blocks disk mutations for the current binding without preventing inventory reads.
    /// The next distinct destination starts unblocked until its owner supplies the new state.
    void setMutationBlocked(bool blocked);
    /// @brief Refreshes inventory for the current destination when no operation is running.
    void refresh();
    /// @brief Installs local sources into the current destination if mutations are available.
    void installSources(const QStringList& sources);
    /// @brief Reports whether this page has a pending worker completion.
    [[nodiscard]] bool isBusy() const { return worker_ != nullptr; }

   signals:
    /// @brief Reports the result of a current request, not an obsolete binding's completion.
    void operationFinished(bool success);
    void activity(const QString& message);
    /// @brief Requests navigation to the current instance's Console.
    void consoleRequested();

   protected:
    /// @brief Accepts supported local drops only while installation is available.
    void dragEnterEvent(QDragEnterEvent* event) override;
    /// @brief Updates drop acceptance when an installation becomes available or blocked.
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    /// @brief Dispatches an accepted local drop to the current destination.
    void dropEvent(QDropEvent* event) override;
    void showEvent(QShowEvent* event) override;

   private:
    enum class Operation { Refresh, Install, Toggle, SavePreference };
    struct Request {
        Operation operation = Operation::Refresh;
        QStringList sources;
        std::optional<InstalledMod> selectedMod;
        ModLoadPreferences::Preference preference = ModLoadPreferences::Preference::Default;
        QStringList confirmedDependents{};
    };
    /// @brief Creates the collapsible preference editor and links it to the instance Console.
    QWidget* createAdvancedDetails();
    /// @brief Runs the requested operation and reads inventory using immutable worker inputs.
    void startOperation(Request request);
    /// @brief Refreshes the binding generation if the configured game path has changed.
    void syncGameDirectory();
    /// @brief Invalidates the prior view's selection and feedback immediately.
    void clearView();
    /// @brief Returns the highlighted inventory row, or null when no row is selected.
    [[nodiscard]] const InstalledMod* selectedMod() const;
    /// @brief Sets action availability from the selected row, worker, and running game.
    void updateActions();
    /// @brief Shows dependency warnings and the persisted local preference for the selected mod.
    void showSelectedDetails();
    /// @brief Updates preference availability, inheritance notice, and unsaved state.
    void updatePreferenceActions();
    /// @brief Replaces table rows and restores selection by mod identity and directory.
    void showInventory(const ModInstallResult& listing,
                       const std::optional<InstalledMod>& selection);
    /// @brief Requests the opposite enabled state for the currently selected instance mod.
    void toggleSelectedMod();
    /// @brief Saves the selected mod's explicit local preference using the mutation worker.
    void saveSelectedPreference();
    /// @brief Reports whether mutation controls may submit a request for this binding.
    [[nodiscard]] bool canMutate() const;
    void setDropActive(bool active);
    LauncherConfig* config_;
    QString gameDirectory_;
    QString modsDirectory_;
    quint64 bindingGeneration_ = 0;
    bool explicitDestination_ = false;
    bool mutationBlocked_ = false;
    QThread* worker_ = nullptr;
    QList<InstalledMod> inventory_;
    ModLoadPreferences::Snapshot preferences_;
    QWidget* dropZone_;
    QLabel* destination_;
    QLabel* status_;
    QPlainTextEdit* result_;
    QTableWidget* table_;
    QPushButton* files_;
    QPushButton* folder_;
    QPushButton* refresh_;
    QPushButton* toggle_;
    QLabel* mutationStatus_;
    QPlainTextEdit* diagnostics_;
    QPushButton* advanced_;
    QWidget* advancedDetails_;
    QComboBox* preference_;
    QPushButton* savePreference_;
    QLabel* preferenceStatus_;
};
