#include "InstanceWindow.h"

#include <QComboBox>
#include <QDir>
#include <QEventLoopLocker>
#include <QFileInfo>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStringDecoder>
#include <QTabWidget>

#include "LogWindow.h"
#include "ModInstallPage.h"
#include "ModInstaller.h"
#include "NexusPage.h"
#include "SmapiDetector.h"
#include "ui_InstanceWindow.h"

InstanceWindow::InstanceWindow(const QString& name, bool modded, LauncherConfig* config,
                               QWidget* parent)
    : QMainWindow(parent),
      config_(config),
      ui_(std::make_unique<Ui::InstanceWindow>()),
      logWindow_(new LogWindow(this)) {
    ui_->setupUi(this);
    setWindowFlag(Qt::Window, true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(960, 680);
    modTabs_ = new QTabWidget(ui_->modsPage);
    modTabs_->setObjectName("modViews");
    installedMods_ = new ModInstallPage(config_, modTabs_);
    mods_ = new NexusPage(*config_, modTabs_, false);
    modTabs_->addTab(installedMods_, "Installed");
    modTabs_->addTab(mods_, "Browse Nexus");
    ui_->modsLayout->addWidget(modTabs_);
    consoleNotice_ = new QLabel("Launch this instance to see its console output.", this);
    consoleNotice_->setWordWrap(true);
    consoleNotice_->hide();
    ui_->logsLayout->addWidget(consoleNotice_);
    ui_->logsLayout->addWidget(logWindow_);
    // Keep the sidebar compact so both mod panes fit at the minimum window size.
    ui_->navigation->setFixedWidth(120);
    ui_->rootLayout->setColumnStretch(1, 1);
    connectSignals();
    setInstance(name, modded);
}

InstanceWindow::~InstanceWindow() = default;

void InstanceWindow::connectSignals() {
    connect(ui_->navigation, &QListWidget::currentRowChanged, ui_->detailPages,
            &QStackedWidget::setCurrentIndex);
    connect(modTabs_, &QTabWidget::currentChanged, this, [this](int tab) {
        if (tab == 1 && !modsLoaded_) {
            modsLoaded_ = true;
            mods_->fetchMods();
        }
    });
    connect(installedMods_, &ModInstallPage::activity, logWindow_, [this](const QString& message) {
        if (!consoleInstanceDirectory_.isEmpty() && consoleInstanceDirectory_ != instanceDirectory_)
            return;
        logWindow_->appendMessage(message);
    });
    connect(installedMods_, &ModInstallPage::consoleRequested, this, [this] {
        if (consoleInstanceDirectory_ != instanceDirectory_) {
            statusBar()->showMessage("Launch this instance to inspect its SMAPI console.");
            return;
        }
        selectTab(ui_->detailPages->indexOf(ui_->logsPage));
    });
    connect(ui_->backToLibrary, &QPushButton::clicked, this, &QWidget::close);
    connect(ui_->playDetailInstance, &QPushButton::clicked, this, &InstanceWindow::launchGame);
    connect(ui_->openSettings, &QPushButton::clicked, this, &InstanceWindow::settingsRequested);
    connect(ui_->launchMode, &QComboBox::currentIndexChanged, this,
            [this](int index) { emit launchModeChanged(index == 1); });
}

void InstanceWindow::setInstance(const QString& name, bool modded) {
    instanceName_ = name;
    ui_->detailTitle->setText(name);
    setWindowTitle(name + " — Instance");
    {
        const QSignalBlocker blocker(ui_->launchMode);
        ui_->launchMode->setCurrentIndex(modded ? 1 : 0);
    }
    refreshPathStatus();
}

void InstanceWindow::setInstanceDirectory(const QString& directory) {
    explicitInstanceDirectory_ = true;
    instanceDirectory_ = directory.isEmpty() ? QString{} : QDir(directory).absolutePath();
    if (consoleInstanceDirectory_.isEmpty()) consoleInstanceDirectory_ = instanceDirectory_;
    installedMods_->setModsDirectory(
        instanceDirectory_.isEmpty() ? QString{} : QDir(instanceDirectory_).filePath("Mods"));
    refreshModMutationState();
    refreshConsoleVisibility();
}

void InstanceWindow::refreshModMutationState() {
    const auto mods = QDir(instanceDirectory_).filePath("Mods");
    installedMods_->setMutationBlocked(!runningModsDirectory_.isEmpty() &&
                                       runningModsDirectory_ == mods);
}

void InstanceWindow::refreshConsoleVisibility() {
    const bool otherInstance =
        !consoleInstanceDirectory_.isEmpty() && consoleInstanceDirectory_ != instanceDirectory_;
    logWindow_->setVisible(!otherInstance);
    consoleNotice_->setVisible(otherInstance);
}

QString InstanceWindow::instanceName() const { return instanceName_; }

void InstanceWindow::selectTab(int tab) {
    if (tab < 0 || tab >= ui_->navigation->count()) return;
    ui_->navigation->setCurrentRow(tab);
    if (tab == 0 && modTabs_->currentIndex() == 1 && !modsLoaded_) {
        modsLoaded_ = true;
        mods_->fetchMods();
    }
}

void InstanceWindow::refreshPathStatus() {
    const auto directory = config_->gameDirectory();
    const auto message =
        QFileInfo(directory).isDir()
            ? QString("Game folder exists. Play checks the selected executable.")
            : QString("Game folder not found. Set your installation path in launcher settings.");
    ui_->pathStatus->setText(directory + "\n" + message);
}

void InstanceWindow::refreshGameDirectory() {
    refreshPathStatus();
    installedMods_->refresh();
    logWindow_->appendMessage("Saved game directory: " + config_->gameDirectory());
    statusBar()->showMessage("Game path saved.");
}

void InstanceWindow::launchGame() {
    // Select before validation so duplicate attempts and launch failures share the console.
    selectTab(ui_->detailPages->indexOf(ui_->logsPage));
    if (process_ && process_->state() != QProcess::NotRunning) {
        const auto message = "A game is already running from this launcher.";
        if (consoleInstanceDirectory_ == instanceDirectory_)
            logWindow_->appendMessage(message, LogWindow::Severity::Warn);
        else
            statusBar()->showMessage(message);
        return;
    }
    if (consoleInstanceDirectory_ != instanceDirectory_) {
        logWindow_->clearHistory();
        consoleInstanceDirectory_ = instanceDirectory_;
        refreshConsoleVisibility();
    }
    const auto directory = config_->gameDirectory();
    const bool modded = ui_->launchMode->currentIndex() == 1;
    if (modded && explicitInstanceDirectory_) {
        const QFileInfo instance(instanceDirectory_);
        const QFileInfo mods(QDir(instanceDirectory_).filePath("Mods"));
        const bool regularInstance = !instanceDirectory_.isEmpty() && instance.isDir() &&
                                     !instance.isSymLink() &&
                                     instance.canonicalFilePath() == instance.absoluteFilePath();
        if (!regularInstance || !mods.isDir() || mods.isSymLink()) {
            logWindow_->appendMessage("The instance Mods folder is missing or contains a link.",
                                      LogWindow::Severity::Error);
            return;
        }
    }
    if (modded) {
        const auto smapi = SmapiDetector().inspect(directory);
        if (!smapi.isInstalled()) {
            const auto message = "SMAPI is not installed or incomplete.\n" + smapi.diagnostic;
            logWindow_->appendMessage(message, LogWindow::Severity::Error);
            QMessageBox::warning(this, "Unable to launch SMAPI", message);
            return;
        }
    }
#ifdef Q_OS_WIN
    const auto binary = modded ? "StardewModdingAPI.exe" : "Stardew Valley.exe";
#elif defined(Q_OS_MACOS)
    const auto binary =
        modded ? "Contents/MacOS/StardewModdingAPI" : "Contents/MacOS/StardewValley";
#else
    const auto binary = modded ? "StardewModdingAPI" : "StardewValley";
#endif
    auto executable = directory + "/" + binary;
#ifdef Q_OS_UNIX
    if (!modded) {
        // SMAPI replaces the Unix launcher and preserves the vanilla script with this suffix.
        const auto originalExecutable = executable + "-original";
        const QFileInfo original(originalExecutable);
        if (original.exists() || original.isSymLink()) executable = originalExecutable;
    }
#endif
    if (!QFileInfo(executable).isFile() || !QFileInfo(executable).isExecutable()) {
        const auto message = "Executable not found or not runnable:\n" + executable;
        logWindow_->appendMessage(message, LogWindow::Severity::Error);
        QMessageBox::warning(this, "Unable to launch",
                             message + "\n\nCheck your game path in Settings.");
        return;
    }

    QString modsDirectory;
    std::shared_ptr<QLockFile> instanceLock;
    if (modded && explicitInstanceDirectory_) {
        modsDirectory = QDir(instanceDirectory_).filePath("Mods");
        QString error;
        instanceLock = ModInstaller::lockInstance(modsDirectory, &error);
        if (!instanceLock) {
            logWindow_->appendMessage(error, LogWindow::Severity::Warn);
            return;
        }
    }

    // The process has no window parent: closing or destroying the UI must not kill the game.
    // The process drains its pipes independently and deletes itself when it exits.
    auto* child = new QProcess;
    process_ = child;
    runningModsDirectory_ = modsDirectory;
    refreshModMutationState();
    // Keep the launcher lock owner alive on last-window close until SMAPI exits.
    auto quitGuard = instanceLock ? std::make_shared<QEventLoopLocker>() : nullptr;
    connect(child, &QProcess::stateChanged, child,
            [instanceLock = std::move(instanceLock),
             quitGuard = std::move(quitGuard)](QProcess::ProcessState state) mutable {
                if (state != QProcess::NotRunning) return;
                instanceLock.reset();
                quitGuard.reset();
            });
    connect(child, &QProcess::stateChanged, this, [this](QProcess::ProcessState state) {
        if (state != QProcess::NotRunning) return;
        runningModsDirectory_.clear();
        refreshModMutationState();
    });
    child->setProgram(executable);
    child->setWorkingDirectory(directory);
    child->setProcessChannelMode(QProcess::MergedChannels);
    auto environment = QProcessEnvironment::systemEnvironment();
    if (modded) {
        environment.insert("SMAPI_USE_CURRENT_SHELL", "true");
        // SMAPI's supported developer output includes severity and trace records.
        // Ordinary console prefixes contain only the mod name, losing severity in pipes.
        QStringList arguments{"--developer-mode"};
        if (explicitInstanceDirectory_) arguments.append({"--mods-path", modsDirectory});
        child->setArguments(arguments);
    }
    child->setProcessEnvironment(environment);

    const QPointer<LogWindow> console(logWindow_);
    const auto decoder = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    const auto drainOutput = [child, console, decoder] {
        // Keep UTF-8 decoding state across fixed-size reads and readyRead events.
        constexpr qint64 outputChunkBytes = 16384;
        while (child->bytesAvailable() > 0) {
            const QByteArray bytes = child->read(outputChunkBytes);
            if (bytes.isEmpty()) break;
            const QString text = (*decoder)(bytes);
            if (console) console->appendOutput(text);
        }
    };
    connect(child, &QProcess::readyReadStandardOutput, child, drainOutput);
    connect(child, &QProcess::started, this, [this, console, executable] {
        if (console) console->appendMessage("Started " + executable);
        statusBar()->showMessage("Game launched.");
    });
    // Keep UI navigation bound to the window lifetime, while process cleanup stays independent.
    connect(child, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        selectTab(ui_->detailPages->indexOf(ui_->logsPage));
    });
    connect(child, &QProcess::errorOccurred, child, [child, console](QProcess::ProcessError error) {
        if (console) {
            console->flushOutput();
            console->appendMessage("Game process: " + child->errorString(),
                                   LogWindow::Severity::Error);
        }
        if (error == QProcess::FailedToStart) child->deleteLater();
    });
    connect(child, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int exitCode, QProcess::ExitStatus status) {
                if (status != QProcess::NormalExit || exitCode != 0) {
                    selectTab(ui_->detailPages->indexOf(ui_->logsPage));
                }
            });
    connect(child, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), child,
            [child, console, drainOutput](int exitCode, QProcess::ExitStatus status) {
                drainOutput();
                if (console) {
                    console->flushOutput();
                    const auto severity = status == QProcess::NormalExit && exitCode == 0
                                              ? LogWindow::Severity::Info
                                              : LogWindow::Severity::Error;
                    console->appendMessage(QString("Game exited with code %1.").arg(exitCode),
                                           severity);
                }
                child->deleteLater();
            });
    logWindow_->beginSession();
    logWindow_->appendMessage("Launching " + executable);
    child->start(QIODevice::ReadOnly);
}
