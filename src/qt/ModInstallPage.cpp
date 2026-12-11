#include "ModInstallPage.h"

#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStyle>
#include <QTableWidget>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>
#include <utility>

#include "LauncherConfig.h"
#include "ModDependencies.h"
#include "SmapiDetector.h"

namespace {
using ModLoadPreferences::Membership;
using ModLoadPreferences::Preference;

/// @brief Checks whether the inventory resolves this ID to exactly one mod.
bool hasUniqueId(const QList<InstalledMod>& inventory, const QString& uniqueId) {
    return std::count_if(inventory.cbegin(), inventory.cend(),
                         [&uniqueId](const InstalledMod& mod) {
                             return mod.uniqueId.compare(uniqueId, Qt::CaseInsensitive) == 0;
                         }) == 1;
}

/// @brief Matches a selection to the same mod on disk, independent of its table position.
bool sameMod(const InstalledMod& first, const InstalledMod& second) {
    return first.directory == second.directory &&
           first.uniqueId.compare(second.uniqueId, Qt::CaseInsensitive) == 0;
}

/// @brief Loads instance preferences for a supported stable SMAPI 4.x installation.
ModLoadPreferences::Snapshot loadPreferences(const QString& game, const QString& mods) {
    const auto installation = SmapiDetector().inspect(game);
    ModLoadPreferences::Snapshot snapshot;
    if (!installation.isInstalled()) {
        snapshot.error = "Install SMAPI 4.x to edit load preferences.";
        return snapshot;
    }
    if (!installation.version || installation.version->major != 4 ||
        !installation.version->prerelease.isEmpty()) {
        snapshot.error = "Load preference editing requires a verified stable SMAPI 4.x version.";
        return snapshot;
    }
    const auto internal = QFileInfo(installation.executablePath).dir().filePath("smapi-internal");
    const QDir smapiConfig(internal);
    return ModLoadPreferences::load(mods, smapiConfig.filePath("config.user.json"),
                                    smapiConfig.filePath("config.json"));
}

/// @brief Revalidates the active installation and selected mod under the lock before writing.
QString writePreference(const QString& game, const QString& mods, const InstalledMod& selected,
                        Preference preference) {
    QString error;
    const auto lock = ModInstaller::lockInstance(mods, &error);
    if (!lock) return error;
    const auto inventory = ModInstaller::installed(game, mods);
    if (!inventory.succeeded()) return inventory.error;
    if (!inventory.warnings.isEmpty())
        return "Resolve these inventory warnings before saving a load preference:\n" +
               inventory.warnings.join("\n");
    const bool selectionPresent =
        std::any_of(inventory.mods.cbegin(), inventory.mods.cend(),
                    [&selected](const InstalledMod& mod) { return sameMod(selected, mod); });
    if (!selectionPresent || !hasUniqueId(inventory.mods, selected.uniqueId))
        return "The mod selection changed or has a duplicate ID. Refresh and try again.";
    const auto preferences = loadPreferences(game, mods);
    if (!preferences.error.isEmpty()) return preferences.error;
    return ModLoadPreferences::write(mods, selected.uniqueId, preference);
}

/// @brief Maps config membership to the local choice without including inherited settings.
Preference localPreference(const Membership& local) {
    if (local.early) return Preference::Early;
    if (local.late) return Preference::Late;
    return Preference::Default;
}

/// @brief Formats one advisory dependency issue without interpreting manifest text as markup.
QString dependencyMessage(const ModDependencyIssue& issue, const QString& selectedId) {
    QString message;
    switch (issue.kind) {
        case ModDependencyIssueKind::Missing:
            message = "%1 is not installed.";
            break;
        case ModDependencyIssueKind::Disabled:
            message = "%1 is disabled.";
            break;
        case ModDependencyIssueKind::Ambiguous:
            message = "%1 matches more than one installed mod.";
            break;
        case ModDependencyIssueKind::TooOld:
            message = QString("%1 needs version %2 or later (installed: %3).")
                          .arg(issue.uniqueId, issue.minimumVersion, issue.installedVersion);
            break;
        case ModDependencyIssueKind::VersionUnknown:
            message = "%1 version could not be verified.";
            break;
        case ModDependencyIssueKind::Cycle:
            message = "%1 is part of a dependency cycle.";
            break;
    }
    if (issue.kind != ModDependencyIssueKind::TooOld) message = message.arg(issue.uniqueId);
    if (!issue.dependentId.isEmpty() &&
        issue.dependentId.compare(selectedId, Qt::CaseInsensitive) != 0)
        message = QString("%1: %2").arg(issue.dependentId, message);
    return message;
}

/// @brief Asks for explicit approval before disabling a mod with enabled dependents.
bool confirmDisable(QWidget* parent, const QString& modName,
                    const QList<InstalledMod>& dependents) {
    QStringList names;
    for (const auto& dependent : dependents) names.append(dependent.name);
    const QPointer<QMessageBox> prompt(new QMessageBox(
        QMessageBox::Warning, "Disable required mod?", QString("Disable %1?").arg(modName),
        QMessageBox::Yes | QMessageBox::Cancel, parent));
    prompt->setTextFormat(Qt::PlainText);
    constexpr qsizetype previewLimit = 5;
    auto preview = names.first(qMin(previewLimit, names.size())).join("\n");
    if (names.size() > previewLimit) {
        preview += QString("\nAnd %1 more.").arg(names.size() - previewLimit);
        prompt->setDetailedText(names.join("\n"));
    }
    prompt->setInformativeText("These enabled mods require it and may not load:\n" + preview);
    prompt->button(QMessageBox::Yes)->setText("Disable mod");
    prompt->setDefaultButton(QMessageBox::Cancel);
    prompt->setEscapeButton(QMessageBox::Cancel);
    const int answer = prompt->exec();
    if (prompt) delete prompt.data();
    return answer == QMessageBox::Yes;
}

bool localDrop(const QMimeData* mime) {
    const auto urls = mime->urls();
    return !urls.isEmpty() && std::all_of(urls.begin(), urls.end(), [](const QUrl& url) {
        return url.isLocalFile() && !url.toLocalFile().isEmpty();
    });
}

QLabel* plainLabel(const QString& text, const QString& name, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
}  // namespace

ModInstallPage::ModInstallPage(LauncherConfig* config, QWidget* parent)
    : QWidget(parent), config_(config), gameDirectory_(config->gameDirectory()) {
    setObjectName("modInstallPage");
    setAcceptDrops(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 0, 16, 16);
    layout->setSpacing(12);
    auto* heading = new QHBoxLayout;
    heading->addWidget(plainLabel("Installed mods", "modsTitle", this), 1);
    refresh_ = new QPushButton("Refresh", this);
    refresh_->setObjectName("refreshInstalledMods");
    heading->addWidget(refresh_);
    layout->addLayout(heading);
    destination_ = plainLabel({}, "modInstallDestination", this);
    destination_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(destination_);

    dropZone_ = new QFrame(this);
    dropZone_->setObjectName("modDropZone");
    auto* dropLayout = new QVBoxLayout(dropZone_);
    dropLayout->setContentsMargins(16, 16, 16, 16);
    dropLayout->addWidget(plainLabel("Drop mod downloads here", "modDropTitle", dropZone_));
    dropLayout->addWidget(
        plainLabel("Folders, ZIP, 7z or RAR archives, or a file inside an extracted mod.",
                   "modDropHelp", dropZone_));
    auto* actions = new QHBoxLayout;
    files_ = new QPushButton("Choose files…", dropZone_);
    files_->setObjectName("installModFiles");
    folder_ = new QPushButton("Choose folder…", dropZone_);
    folder_->setObjectName("installModFolder");
    actions->addWidget(files_);
    actions->addWidget(folder_);
    actions->addStretch();
    dropLayout->addLayout(actions);
    layout->addWidget(dropZone_);

    status_ = plainLabel("Reading installed mods…", "modInstallStatus", this);
    layout->addWidget(status_);
    table_ = new QTableWidget(0, 4, this);
    table_->setObjectName("installedMods");
    table_->setAccessibleName("Installed Stardew Valley mods");
    table_->setHorizontalHeaderLabels({"Mod", "Version", "Unique ID", "State"});
    table_->horizontalHeaderItem(3)->setToolTip(
        "Enabled means the mod is in the active Mods folder. SMAPI still decides what loads.");
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setDragDropMode(QAbstractItemView::NoDragDrop);
    table_->setAcceptDrops(false);
    table_->viewport()->setAcceptDrops(false);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    layout->addWidget(table_, 1);
    auto* modActions = new QHBoxLayout;
    toggle_ = new QPushButton("Enable / Disable", this);
    toggle_->setObjectName("toggleInstalledMod");
    modActions->addWidget(toggle_);
    advanced_ = new QPushButton("Advanced", this);
    advanced_->setObjectName("modAdvanced");
    advanced_->setCheckable(true);
    modActions->addWidget(advanced_);
    mutationStatus_ = plainLabel({}, "modMutationStatus", this);
    modActions->addWidget(mutationStatus_, 1);
    layout->addLayout(modActions);
    diagnostics_ = new QPlainTextEdit(this);
    diagnostics_->setObjectName("modDependencyDiagnostics");
    diagnostics_->setAccessibleName("Mod dependency warnings");
    diagnostics_->setReadOnly(true);
    diagnostics_->setAcceptDrops(false);
    diagnostics_->viewport()->setAcceptDrops(false);
    diagnostics_->setMaximumHeight(68);
    diagnostics_->hide();
    layout->addWidget(diagnostics_);

    advancedDetails_ = createAdvancedDetails();
    advancedDetails_->hide();
    layout->addWidget(advancedDetails_);
    result_ = new QPlainTextEdit(this);
    result_->setObjectName("modInstallResult");
    result_->setAccessibleName("Mod installation result");
    result_->setReadOnly(true);
    result_->setAcceptDrops(false);
    result_->viewport()->setAcceptDrops(false);
    result_->setMaximumHeight(84);
    result_->hide();
    layout->addWidget(result_);
    layout->addWidget(plainLabel(
        "Quit the game before installing. SMAPI and required mods (such as Content Patcher) "
        "must be installed separately. Existing mods are never replaced.",
        "modInstallHelp", this));
    connect(refresh_, &QPushButton::clicked, this, &ModInstallPage::refresh);
    connect(toggle_, &QPushButton::clicked, this, &ModInstallPage::toggleSelectedMod);
    connect(table_, &QTableWidget::itemSelectionChanged, this,
            &ModInstallPage::showSelectedDetails);
    connect(advanced_, &QPushButton::toggled, this, &ModInstallPage::updateActions);
    connect(preference_, &QComboBox::currentIndexChanged, this,
            &ModInstallPage::updatePreferenceActions);
    connect(savePreference_, &QPushButton::clicked, this, &ModInstallPage::saveSelectedPreference);
    connect(files_, &QPushButton::clicked, this, [this] {
        const QPointer<ModInstallPage> page(this);
        const auto generation = bindingGeneration_;
        const auto gameDirectory = gameDirectory_;
        const auto paths = QFileDialog::getOpenFileNames(
            this, "Choose mod downloads", {}, "Mod archives (*.zip *.7z *.rar);;All files (*)");
        if (page && generation == bindingGeneration_ && gameDirectory == config_->gameDirectory())
            installSources(paths);
    });
    connect(folder_, &QPushButton::clicked, this, [this] {
        const QPointer<ModInstallPage> page(this);
        const auto generation = bindingGeneration_;
        const auto gameDirectory = gameDirectory_;
        const auto path = QFileDialog::getExistingDirectory(this, "Choose extracted mod folder");
        if (page && !path.isEmpty() && generation == bindingGeneration_ &&
            gameDirectory == config_->gameDirectory())
            installSources({path});
    });
    updateActions();
}

QWidget* ModInstallPage::createAdvancedDetails() {
    auto* details = new QWidget(this);
    auto* advancedLayout = new QVBoxLayout(details);
    advancedLayout->setContentsMargins(0, 0, 0, 0);
    auto* preferenceActions = new QHBoxLayout;
    auto* preferenceLabel = plainLabel("&Load preference", "modLoadPreferenceLabel", details);
    preference_ = new QComboBox(details);
    preference_->setObjectName("modLoadPreference");
    preference_->addItem("Default", static_cast<int>(Preference::Default));
    preference_->addItem("Prefer early", static_cast<int>(Preference::Early));
    preference_->addItem("Prefer late", static_cast<int>(Preference::Late));
    preferenceLabel->setBuddy(preference_);
    savePreference_ = new QPushButton("Save preference", details);
    savePreference_->setObjectName("saveModLoadPreference");
    auto* console = new QPushButton("Open Console", details);
    console->setObjectName("openModConsole");
    preferenceActions->addWidget(preferenceLabel);
    preferenceActions->addWidget(preference_);
    preferenceActions->addWidget(savePreference_);
    preferenceActions->addStretch();
    preferenceActions->addWidget(console);
    advancedLayout->addLayout(preferenceActions);
    preferenceStatus_ = plainLabel({}, "modLoadPreferenceStatus", details);
    advancedLayout->addWidget(preferenceStatus_);
    advancedLayout->addWidget(plainLabel(
        "SMAPI determines load order on the next modded launch. Content Patcher uses patch "
        "priority first; at equal priority, a non-exclusive replacement may win by going first. "
        "Changing order won’t fix two exclusive replacements. Check the Console, then try pack "
        "settings, a compatibility patch, or disabling one pack.",
        "modConflictHelp", details));
    connect(console, &QPushButton::clicked, this, &ModInstallPage::consoleRequested);
    return details;
}

ModInstallPage::~ModInstallPage() {
    // A close must not destroy a running filesystem transaction.
    if (worker_) worker_->wait();
}

void ModInstallPage::setModsDirectory(const QString& directory) {
    if (explicitDestination_ && modsDirectory_ == directory) {
        refresh();
        return;
    }
    explicitDestination_ = true;
    modsDirectory_ = directory;
    mutationBlocked_ = false;
    ++bindingGeneration_;
    clearView();
    refresh();
}

void ModInstallPage::setMutationBlocked(bool blocked) {
    mutationBlocked_ = blocked;
    if (blocked) setDropActive(false);
    updateActions();
}

void ModInstallPage::syncGameDirectory() {
    const auto currentDirectory = config_->gameDirectory();
    if (gameDirectory_ == currentDirectory) return;
    gameDirectory_ = currentDirectory;
    ++bindingGeneration_;
    clearView();
}

void ModInstallPage::clearView() {
    inventory_.clear();
    preferences_ = {};
    table_->setRowCount(0);
    result_->clear();
    result_->hide();
    destination_->clear();
    status_->setText("Reading installed mods…");
    showSelectedDetails();
}

void ModInstallPage::refresh() {
    syncGameDirectory();
    startOperation({});
}

void ModInstallPage::installSources(const QStringList& sources) {
    if (sources.isEmpty()) return;
    syncGameDirectory();
    startOperation({Operation::Install, sources, {}});
}

const InstalledMod* ModInstallPage::selectedMod() const {
    const auto rows = table_->selectionModel()->selectedRows();
    if (rows.isEmpty()) return nullptr;
    const int row = rows.first().row();
    return row >= 0 && row < inventory_.size() ? &inventory_.at(row) : nullptr;
}

bool ModInstallPage::canMutate() const {
    return !isBusy() && !mutationBlocked_ && (!explicitDestination_ || !modsDirectory_.isEmpty());
}

void ModInstallPage::updateActions() {
    const bool mutableDestination = canMutate();
    files_->setEnabled(mutableDestination);
    folder_->setEnabled(mutableDestination);
    refresh_->setEnabled(!isBusy());
    const auto* mod = selectedMod();
    toggle_->setVisible(explicitDestination_);
    const bool uniqueSelection = mod && hasUniqueId(inventory_, mod->uniqueId);
    toggle_->setEnabled(explicitDestination_ && mutableDestination && uniqueSelection);
    toggle_->setToolTip(
        mod && !uniqueSelection ? "Resolve the duplicate mod ID to change its state." : QString{});
    toggle_->setText(mod ? (mod->enabled ? "Disable" : "Enable") : "Enable / Disable");
    advanced_->setVisible(explicitDestination_);
    advanced_->setEnabled(mod != nullptr);
    advancedDetails_->setVisible(explicitDestination_ && mod && advanced_->isChecked());
    mutationStatus_->setText(mutationBlocked_ ? "Quit this instance’s game to change its mods."
                                              : "");
    mutationStatus_->setVisible(mutationBlocked_);
    updatePreferenceActions();
}

void ModInstallPage::showSelectedDetails() {
    const auto* mod = selectedMod();
    QStringList warnings;
    if (mod && explicitDestination_) {
        for (const auto& issue : ModDependencies::diagnose(inventory_, *mod))
            warnings.append(dependencyMessage(issue, mod->uniqueId));
    }
    diagnostics_->setPlainText(warnings.join("\n"));
    diagnostics_->setVisible(!warnings.isEmpty());

    const auto stored = mod ? preferences_.forMod(mod->uniqueId).local : Membership{};
    const QSignalBlocker blocker(preference_);
    preference_->setCurrentIndex(preference_->findData(static_cast<int>(localPreference(stored))));
    updateActions();
}

void ModInstallPage::updatePreferenceActions() {
    const auto* mod = selectedMod();
    if (!mod || !explicitDestination_) {
        preference_->setEnabled(false);
        savePreference_->setEnabled(false);
        preferenceStatus_->hide();
        return;
    }
    const auto stored = preferences_.forMod(mod->uniqueId);
    const bool uniqueSelection = hasUniqueId(inventory_, mod->uniqueId);
    if (!uniqueSelection || !stored.error.isEmpty()) {
        preference_->setEnabled(false);
        savePreference_->setEnabled(false);
        preferenceStatus_->setText(
            uniqueSelection ? stored.error
                            : "Resolve the duplicate mod ID before editing its preference.");
        preferenceStatus_->show();
        return;
    }

    const auto choice = static_cast<Preference>(preference_->currentData().toInt());
    const bool localConflict = stored.local.early && stored.local.late;
    QStringList notes;
    if (stored.inherited.early && stored.inherited.late)
        notes.append("Inherited: Prefer early and Prefer late.");
    else if (stored.inherited.early)
        notes.append("Inherited: Prefer early.");
    else if (stored.inherited.late)
        notes.append("Inherited: Prefer late.");
    if (localConflict)
        notes.append("This mod is on both local lists. Save to choose one or reset.");
    const bool early = choice == Preference::Early || stored.inherited.early;
    const bool late = choice == Preference::Late || stored.inherited.late;
    if (early && late) notes.append("When both apply, Prefer early takes precedence.");
    if (choice == Preference::Default && (stored.inherited.early || stored.inherited.late))
        notes.append("Default removes only this instance’s preference.");
    if (!mod->enabled && localPreference(stored.local) != Preference::Default)
        notes.append("The local preference is kept while this mod is disabled.");
    const auto message = notes.join(" ");
    preferenceStatus_->setText(message);
    preferenceStatus_->setVisible(!message.isEmpty());

    preference_->setEnabled(canMutate());
    const bool changed = localConflict || choice != localPreference(stored.local);
    savePreference_->setEnabled(canMutate() && changed);
}

void ModInstallPage::toggleSelectedMod() {
    syncGameDirectory();
    const auto* mod = selectedMod();
    if (!explicitDestination_ || !canMutate() || !mod || !hasUniqueId(inventory_, mod->uniqueId))
        return;
    const auto selection = *mod;
    Request request{Operation::Toggle, {}, selection};
    if (selection.enabled) {
        const auto dependents = ModDependencies::enabledDependents(inventory_, selection);
        if (!dependents.isEmpty()) {
            const auto generation = bindingGeneration_;
            const QPointer<ModInstallPage> page(this);
            if (!confirmDisable(this, selection.name, dependents) || !page) return;
            syncGameDirectory();
            const auto* current = selectedMod();
            if (generation != bindingGeneration_ || !canMutate() || !current ||
                !sameMod(selection, *current) || !current->enabled)
                return;
            for (const auto& dependent : dependents)
                request.confirmedDependents.append(dependent.uniqueId);
        }
    }
    startOperation(std::move(request));
}

void ModInstallPage::saveSelectedPreference() {
    syncGameDirectory();
    const auto* mod = selectedMod();
    if (!mod || !savePreference_->isEnabled()) return;
    const auto choice = static_cast<Preference>(preference_->currentData().toInt());
    startOperation({Operation::SavePreference, {}, *mod, choice});
}

void ModInstallPage::showInventory(const ModInstallResult& listing,
                                   const std::optional<InstalledMod>& selection) {
    const QSignalBlocker blocker(table_);
    inventory_ = listing.mods;
    table_->setRowCount(0);
    for (const auto& mod : inventory_) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        const QStringList values{mod.name, mod.version, mod.uniqueId,
                                 mod.enabled ? "Enabled" : "Disabled"};
        for (int column = 0; column < values.size(); ++column) {
            auto* item = new QTableWidgetItem(values.at(column));
            item->setToolTip(mod.directory);
            table_->setItem(row, column, item);
        }
        if (selection && sameMod(*selection, mod)) table_->selectRow(row);
    }
    if (!listing.succeeded()) {
        status_->setText(listing.error);
    } else if (inventory_.isEmpty()) {
        status_->setText("No mods installed. Drop a download or choose files to get started.");
    } else {
        status_->setText(QString("%1 installed mod(s)").arg(inventory_.size()));
    }
}

void ModInstallPage::startOperation(Request request) {
    if (isBusy()) return;
    const auto operation = request.operation;
    const bool mutation = operation != Operation::Refresh;
    if (mutation && mutationBlocked_) return;
    const auto directory = gameDirectory_;
    const auto modsDirectory = modsDirectory_;
    const auto generation = bindingGeneration_;
    if (explicitDestination_ && modsDirectory.isEmpty()) {
        destination_->setText("No instance destination selected.");
        status_->setText("Select an instance before installing mods.");
        updateActions();
        emit operationFinished(false);
        return;
    }
    const auto destination =
        modsDirectory.isEmpty() ? ModInstaller::modsDirectory(directory) : modsDirectory;
    destination_->setText("Installing to: " + destination);
    switch (operation) {
        case Operation::Install:
            status_->setText("Validating and installing mods…");
            break;
        case Operation::Toggle:
            status_->setText("Changing mod state…");
            break;
        case Operation::SavePreference:
            status_->setText("Saving load preference…");
            break;
        case Operation::Refresh:
            status_->setText("Reading installed mods…");
            break;
    }
    struct Work {
        ModInstallResult mutation;
        ModInstallResult listing;
        ModLoadPreferences::Snapshot preferences;
    };
    const auto work = std::make_shared<Work>();
    worker_ = QThread::create([request, directory, modsDirectory, work] {
        if (request.operation == Operation::Install)
            work->mutation = ModInstaller::install(request.sources, directory, modsDirectory);
        if (request.operation == Operation::Toggle) {
            const auto& mod = *request.selectedMod;
            work->mutation = ModInstaller::setEnabled(directory, modsDirectory, mod, !mod.enabled,
                                                      &request.confirmedDependents);
        }
        if (request.operation == Operation::SavePreference) {
            work->mutation.error =
                writePreference(directory, modsDirectory, *request.selectedMod, request.preference);
        }
        work->listing = ModInstaller::installed(directory, modsDirectory);
        if (!modsDirectory.isEmpty() && work->listing.succeeded())
            work->preferences = loadPreferences(directory, modsDirectory);
    });
    worker_->setParent(this);
    connect(worker_, &QThread::finished, this,
            [this, directory, destination, generation, mutation, request, work] {
                worker_->deleteLater();
                worker_ = nullptr;
                if (generation != bindingGeneration_ || directory != config_->gameDirectory()) {
                    refresh();
                    return;
                }
                std::optional<InstalledMod> selection;
                if (const auto* mod = selectedMod()) selection = *mod;
                QString message;
                if (request.operation == Operation::Install) {
                    QStringList names;
                    for (const auto& mod : work->mutation.mods) names.append(mod.name);
                    message = work->mutation.succeeded()
                                  ? QString("Installed %1 mod(s) into %2.\n%3")
                                        .arg(work->mutation.mods.size())
                                        .arg(destination, names.join(", "))
                                  : "Installation failed: " + work->mutation.error;
                } else if (request.operation == Operation::Toggle) {
                    if (work->mutation.succeeded()) {
                        const auto& updatedMod = work->mutation.mods.first();
                        if (selection && sameMod(*selection, *request.selectedMod))
                            selection = updatedMod;
                        message = QString("%1 %2.").arg(updatedMod.enabled ? "Enabled" : "Disabled",
                                                        updatedMod.name);
                    } else {
                        message = "Could not change mod state: " + work->mutation.error;
                    }
                } else if (request.operation == Operation::SavePreference) {
                    message = work->mutation.succeeded()
                                  ? "Load preference saved for the next modded launch."
                                  : "Could not save load preference: " + work->mutation.error;
                }
                showInventory(work->listing, selection);
                preferences_ = work->preferences;
                auto feedback = work->listing.warnings;
                if (!message.isEmpty()) feedback.prepend(message);
                result_->setPlainText(feedback.join("\n"));
                result_->setVisible(!feedback.isEmpty());
                showSelectedDetails();

                const QPointer<ModInstallPage> page(this);
                if (mutation) emit activity(message);
                if (page && generation == bindingGeneration_)
                    emit operationFinished(mutation ? work->mutation.succeeded()
                                                    : work->listing.succeeded());
            });
    updateActions();
    worker_->start();
}

void ModInstallPage::setDropActive(bool active) {
    dropZone_->setProperty("dropActive", active);
    dropZone_->style()->unpolish(dropZone_);
    dropZone_->style()->polish(dropZone_);
    dropZone_->update();
}

void ModInstallPage::dragEnterEvent(QDragEnterEvent* event) {
    if (canMutate() && localDrop(event->mimeData()) &&
        (event->possibleActions() & Qt::CopyAction)) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        setDropActive(true);
    }
}
void ModInstallPage::dragMoveEvent(QDragMoveEvent* event) {
    if (canMutate() && localDrop(event->mimeData()) &&
        (event->possibleActions() & Qt::CopyAction)) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}
void ModInstallPage::dragLeaveEvent(QDragLeaveEvent* event) {
    setDropActive(false);
    event->accept();
}
void ModInstallPage::dropEvent(QDropEvent* event) {
    setDropActive(false);
    if (!canMutate() || !localDrop(event->mimeData()) ||
        !(event->possibleActions() & Qt::CopyAction)) {
        event->ignore();
        return;
    }
    QStringList sources;
    for (const auto& url : event->mimeData()->urls()) sources.append(url.toLocalFile());
    event->setDropAction(Qt::CopyAction);
    event->accept();
    installSources(sources);
}
void ModInstallPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refresh();
}
