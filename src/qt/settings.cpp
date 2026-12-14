#include "settings.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QResource>
#include <QScrollArea>
#include <QSignalBlocker>
#include <utility>

#include "ChickPixDialog.h"
#include "LauncherConfig.h"
#include "ui_settings.h"

settings::settings(LauncherConfig* config, QWidget* parent, GameDirectoryDetector detector)
    : QWidget(parent, Qt::Window),
      config_(config),
      detector_(std::move(detector)),
      ui(new Ui::settings) {
    Q_INIT_RESOURCE(resources);
    ui->setupUi(this);
    auto* content = new QWidget(this);
    content->setMaximumWidth(520);
    ui->settingsWindowLayout->removeItem(ui->verticalLayout);
    ui->verticalLayout->setParent(nullptr);
    content->setLayout(ui->verticalLayout);
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    scrollArea->setWidget(content);
    ui->settingsWindowLayout->addWidget(scrollArea);
    chickPixDialog_ = new ChickPixDialog(config_, ui->chickPixContainer);
    chickPixDialog_->setWindowFlags(Qt::Widget);
    chickPixDialog_->setWindowModality(Qt::NonModal);
    ui->chickPixLayout->addWidget(chickPixDialog_);
    connect(chickPixDialog_, &ChickPixDialog::saved, this, &settings::chickPixChanged);
    QWidget* previous = ui->saveNexusApiKey;
    for (const auto* name : {"chickPixImage", "chickPixEnabled", "chickPixOpacity",
                             "chickPixAddImage", "chickPixRefresh", "chickPixSave"}) {
        auto* control = chickPixDialog_->findChild<QWidget*>(name);
        setTabOrder(previous, control);
        previous = control;
    }
    auto* buttons = chickPixDialog_->findChild<QDialogButtonBox*>();
    setTabOrder(previous, buttons->button(QDialogButtonBox::Cancel));
    ui->pathStatus->setTextFormat(Qt::PlainText);
    connect(ui->backLibrary, &QPushButton::clicked, this, [this] {
        close();
        emit backToLibraryRequested();
    });
    connect(ui->browseDirectory, &QPushButton::clicked, this, [this] {
        const auto directory = QFileDialog::getExistingDirectory(
            this, "Select Stardew Valley folder", ui->gameDirectoryValue->text());
        if (!directory.isEmpty()) ui->gameDirectoryValue->setText(directory);
    });
    connect(ui->savePath, &QPushButton::clicked, this, &settings::saveGameDirectory);
    connect(ui->darkModeToggle, &QPushButton::toggled, this, [this](bool enabled) {
        if (!config_->saveDarkModeEnabled(enabled)) {
            const QSignalBlocker blocker(ui->darkModeToggle);
            ui->darkModeToggle->setChecked(!enabled);
            ui->pathStatus->setText("Could not save Dark Mode setting.");
            return;
        }
        ui->darkModeToggle->setText(enabled ? tr("Light Mode") : tr("Dark Mode"));
        emit darkModeChanged(enabled);
    });
    connect(ui->detectDirectory, &QPushButton::clicked, this, &settings::detectGameDirectory);
    connect(ui->saveNexusApiKey, &QPushButton::clicked, this, &settings::saveNexusApiKey);
    connect(ui->nexusApiKey, &QLineEdit::returnPressed, this, &settings::saveNexusApiKey);
    connect(ui->nexusApiKey, &QLineEdit::textEdited, ui->nexusApiKeyStatus, &QLabel::clear);
    reload();
}

settings::~settings() { delete ui; }

void settings::reload() {
    chickPixDialog_->reload();
    reloadGameSettings();
    ui->nexusApiKey->setText(config_->savedNexusApiKey());
    ui->nexusApiKeyStatus->clear();
}

void settings::reloadGameSettings() {
    const QSignalBlocker blocker(ui->darkModeToggle);
    ui->darkModeToggle->setChecked(config_->darkModeEnabled());
    ui->darkModeToggle->setText(config_->darkModeEnabled() ? tr("Light Mode") : tr("Dark Mode"));
    const auto directory = config_->gameDirectory();
    ui->gameDirectoryValue->setText(directory);
    const auto message =
        QFileInfo(directory).isDir()
            ? QString("Game folder exists. Play checks the selected executable.")
            : QString("Game folder not found. Choose your installation directory.");
    ui->pathStatus->setText(message + "\nSettings file: " + config_->filePath());
}

void settings::detectGameDirectory() {
    const auto directory = detector_.detect(ui->gameDirectoryValue->text());
    if (directory.isEmpty()) {
        ui->pathStatus->setText(
            "Could not detect Stardew Valley. Choose your game folder with Browse.");
    } else {
        ui->gameDirectoryValue->setText(directory);
        ui->pathStatus->setText("Detected game directory. Select Save game path to use it.");
    }
}

void settings::saveGameDirectory() {
    if (!config_->saveGameDirectory(ui->gameDirectoryValue->text())) {
        ui->pathStatus->setText(
            "Could not save. Use an absolute path and a writable config location.");
        return;
    }
    reloadGameSettings();
    ui->pathStatus->setText("Saved game path.\n" + ui->pathStatus->text());
    emit gameDirectoryChanged(config_->gameDirectory());
}

void settings::saveNexusApiKey() {
    if (!config_->saveNexusApiKey(ui->nexusApiKey->text())) {
        ui->nexusApiKeyStatus->setText(
            tr("Could not save the Nexus API key. Check the key and settings folder permissions."));
        return;
    }
    const auto savedKey = ui->nexusApiKey->text().trimmed();
    ui->nexusApiKey->setText(savedKey);
    ui->nexusApiKeyStatus->setText(savedKey.isEmpty() ? tr("Saved Nexus API key cleared.")
                                                      : tr("Nexus API key saved."));
}
