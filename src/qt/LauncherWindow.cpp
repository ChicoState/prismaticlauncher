#include "LauncherWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QResource>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>

#include "ChickPixImages.h"
#include "InstanceWindow.h"
#include "NexusPage.h"
#include "SmapiDetector.h"
#include "SmapiWindow.h"
#include "settings.h"
#include "ui_AddInstanceDialog.h"
#include "ui_LauncherWindow.h"

const int INSTANCE_WIDTH = 146;
const int INSTANCE_HEIGHT = 162;

namespace {
QIcon instanceIcon(const QString& imagePath = {}) {
    QPixmap art(160, 160);
    art.fill(QColor("#253e39"));
    QPainter painter(&art);
    painter.setRenderHint(QPainter::Antialiasing);
    const QPixmap packImage(imagePath);
    if (!packImage.isNull()) {
        const auto image =
            packImage.scaled(144, 144, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        painter.drawPixmap((art.width() - image.width()) / 2, (art.height() - image.height()) / 2,
                           image);
        return QIcon(art);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#72c7ab"));
    painter.drawEllipse(75, 32, 40, 40);
    painter.setBrush(QColor("#3c6655"));
    painter.drawPolygon(QPolygon{{0, 115}, {55, 60}, {110, 115}});
    painter.setBrush(QColor("#527b5f"));
    painter.drawPolygon(QPolygon{{55, 140}, {120, 65}, {180, 140}});
    painter.setBrush(QColor("#d8c495"));
    painter.drawRoundedRect(48, 101, 40, 32, 2, 2);
    painter.setBrush(QColor("#b97656"));
    painter.drawPolygon(QPolygon{{40, 102}, {68, 78}, {96, 102}});
    painter.setBrush(QColor("#253e39"));
    painter.drawRect(64, 113, 10, 20);
    return QIcon(art);
}
}  // namespace

LauncherWindow::LauncherWindow(const QString& configFile, QWidget* parent)
    : QMainWindow(parent), config_(configFile), ui_(std::make_unique<Ui::LauncherWindow>()) {
    Q_INIT_RESOURCE(resources);
    ui_->setupUi(this);
    auto* library = takeCentralWidget();
    auto* pages = new QStackedWidget;
    pages->setObjectName("pages");
    pages->addWidget(library);
    auto* nexus = new NexusPage;
    pages->addWidget(nexus);
    setCentralWidget(pages);
    auto* browse = new QPushButton("Browse Nexus mods", library);
    browse->setObjectName("browseNexusMods");
    ui_->libraryToolbar->insertWidget(4, browse);
    connect(browse, &QPushButton::clicked, this, [pages, nexus] {
        pages->setCurrentWidget(nexus);
        nexus->fetchMods();
    });
    connect(nexus, &NexusPage::backRequested, this, [pages, library, browse] {
        pages->setCurrentWidget(library);
        browse->setFocus();
    });
    resize(1120, 760);
    setWindowIcon(QIcon(":/resources/logo.png"));
    statusBar()->showMessage("Local launcher  /  UI preview");

    farmPackOverlay_ = new QLabel(ui_->centralWidget);
    farmPackOverlay_->setObjectName("farmPackOverlay");
    farmPackOverlay_->setAttribute(Qt::WA_TransparentForMouseEvents);
    farmPackOverlay_->setStyleSheet("background: transparent;");
    farmPackOpacityEffect_ = new QGraphicsOpacityEffect(farmPackOverlay_);
    farmPackOverlay_->setGraphicsEffect(farmPackOpacityEffect_);
    ui_->centralWidget->installEventFilter(this);

    reloadChickPix();

    connectSignals();
    populateInstances();
    refreshFarmPackOverlay();
}

LauncherWindow::~LauncherWindow() = default;

void LauncherWindow::connectSignals() {
    connect(ui_->settings, &QPushButton::clicked, this, &LauncherWindow::openSettingsWindow);
    connect(ui_->instanceSearch, &QLineEdit::textChanged, this, &LauncherWindow::filterInstances);
    connect(ui_->smapi, &QPushButton::clicked, this, &LauncherWindow::openSmapiWindow);
    connect(ui_->instanceSearch, &QLineEdit::textChanged, this, &LauncherWindow::filterInstances);
    connect(ui_->addInstance, &QPushButton::clicked, this, &LauncherWindow::addInstance);
    connect(ui_->deleteInstance, &QPushButton::clicked, this, &LauncherWindow::deleteInstance);
    connect(ui_->editInstance, &QPushButton::clicked, this, [this] { openInstanceWindow(); });
    connect(ui_->farmPackToggle, &QPushButton::toggled, this, [this](bool enabled) {
        if (!config_.saveFarmPackEnabled(enabled)) {
            const QSignalBlocker blocker(ui_->farmPackToggle);
            ui_->farmPackToggle->setChecked(farmPackEnabled_);
            statusBar()->showMessage("Could not save ChickPix setting.");
            return;
        }
        farmPackEnabled_ = enabled;
        refreshFarmPackOverlay();
        statusBar()->showMessage(enabled ? "ChickPix artwork enabled."
                                         : "ChickPix artwork disabled.");
    });
    connect(ui_->playInstance, &QPushButton::clicked, this, &LauncherWindow::launchGame);
    connect(ui_->instances, &QListWidget::itemActivated, this, [this] { openInstanceWindow(); });
    connect(ui_->instances, &QListWidget::itemDoubleClicked, this,
            [this] { openInstanceWindow(); });
}

void LauncherWindow::openSmapiWindow() {
    if (!smapiWindow_) {
        smapiWindow_ = new SmapiWindow(config_.gameDirectory(), this);
    } else {
        smapiWindow_->setGameDirectory(config_.gameDirectory());
    }
    smapiWindow_->show();
    smapiWindow_->raise();
    smapiWindow_->activateWindow();
}

void LauncherWindow::populateInstances() {
    auto* item = new QListWidgetItem(instanceIcon(), "Stardew Valley\nVanilla", ui_->instances);
    item->setSizeHint(QSize(INSTANCE_WIDTH, INSTANCE_HEIGHT));
    item->setData(Qt::UserRole, "Stardew Valley");
    item->setData(Qt::UserRole + 1, false);
    ui_->instances->setCurrentItem(item);
}

void LauncherWindow::reloadChickPix() {
    const ChickPixImages images(config_.filePath());
    const auto selection = images.resolveSelection(config_.farmPackImage(), images.catalog());
    auto image = images.load(selection);
    if (image.isNull()) image = images.load(ChickPixImages::defaultImage());
    farmPackImage_ = QPixmap::fromImage(image);
    farmPackLoaded_ = !farmPackImage_.isNull();
    farmPackEnabled_ = config_.farmPackEnabled();
    const QSignalBlocker toggleBlocker(ui_->farmPackToggle);
    ui_->farmPackToggle->setChecked(farmPackEnabled_);
    ui_->farmPackToggle->setEnabled(farmPackLoaded_);
    farmPackOpacityEffect_->setOpacity(config_.farmPackOpacityPercent() / 100.0);
    refreshFarmPackOverlay();
}

void LauncherWindow::refreshFarmPackOverlay() {
    if (!farmPackLoaded_ || !farmPackEnabled_) {
        farmPackOverlay_->hide();
        return;
    }

    const auto* central = ui_->centralWidget;
    const int targetWidth = qBound(220, central->width() * 30 / 100, 420);
    const int targetHeight = qMax(220, central->height() * 55 / 100);
    const auto image = farmPackImage_.scaled(targetWidth, targetHeight, Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);
    farmPackOverlay_->setPixmap(image);
    farmPackOverlay_->adjustSize();
    farmPackOverlay_->move(central->width() - farmPackOverlay_->width() - 20,
                           central->height() - farmPackOverlay_->height() - 20);
    farmPackOverlay_->raise();
    farmPackOverlay_->show();
}

void LauncherWindow::filterInstances(const QString& query) {
    for (int index = 0; index < ui_->instances->count(); ++index) {
        auto* item = ui_->instances->item(index);
        item->setHidden(!item->text().contains(query, Qt::CaseInsensitive));
    }
}

void LauncherWindow::addInstance() {
    QDialog dialog(this);
    Ui::AddInstanceDialog dialogUi;
    dialogUi.setupUi(&dialog);
    dialogUi.buttons->button(QDialogButtonBox::Ok)->setText("Create instance");
    dialogUi.buttons->button(QDialogButtonBox::Ok)
        ->setEnabled(!dialogUi.name->text().trimmed().isEmpty());
    connect(dialogUi.name, &QLineEdit::textChanged, &dialog, [&dialogUi](const QString& value) {
        dialogUi.buttons->button(QDialogButtonBox::Ok)->setEnabled(!value.trimmed().isEmpty());
    });

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const bool modded = dialogUi.mode->currentIndex() == 1;
    auto* item = new QListWidgetItem(
        instanceIcon(), dialogUi.name->text().trimmed() + (modded ? "\nModded" : "\nVanilla"),
        ui_->instances);
    item->setSizeHint(QSize(INSTANCE_WIDTH, INSTANCE_HEIGHT));
    item->setData(Qt::UserRole, dialogUi.name->text().trimmed());
    item->setData(Qt::UserRole + 1, modded);
    ui_->instanceSearch->clear();
    filterInstances({});
    ui_->instances->setCurrentItem(item);
    openInstanceWindow();
}

void LauncherWindow::deleteInstance() {
    auto* item = ui_->instances->currentItem();
    if (!item || item->isHidden()) {
        statusBar()->showMessage("Select an instance first.");
        return;
    }

    const auto name = item->data(Qt::UserRole).toString();
    QMessageBox confirmation(QMessageBox::Warning, "Delete instance",
                             QString("Delete instance \"%1\"?").arg(name),
                             QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.button(QMessageBox::Yes)->setText("Delete");
    confirmation.setDefaultButton(QMessageBox::Cancel);
    confirmation.setEscapeButton(QMessageBox::Cancel);
    if (confirmation.exec() != QMessageBox::Yes) {
        return;
    }

    // Discard cached controls before selection changes so they cannot act on a removed instance.
    delete instanceWindow_.data();
    delete ui_->instances->takeItem(ui_->instances->row(item));
    statusBar()->showMessage(QString("Deleted instance \"%1\".").arg(name));
}

void LauncherWindow::openInstanceWindow(int tab) {
    auto* item = ui_->instances->currentItem();
    if (!item || item->isHidden()) {
        statusBar()->showMessage("Select an instance first.");
        return;
    }

    const auto name = item->data(Qt::UserRole).toString();
    const auto modded = item->data(Qt::UserRole + 1).toBool();
    if (!instanceWindow_) {
        instanceWindow_ = new InstanceWindow(name, modded, &config_, this);
        connect(instanceWindow_, &InstanceWindow::settingsRequested, this,
                &LauncherWindow::openSettingsWindow);
        connect(instanceWindow_, &InstanceWindow::launchModeChanged, this, [this](bool enabled) {
            if (auto* current = ui_->instances->currentItem()) {
                current->setData(Qt::UserRole + 1, enabled);
                current->setText(current->data(Qt::UserRole).toString() +
                                 (enabled ? "\nModded" : "\nVanilla"));
            }
        });
    } else {
        instanceWindow_->setInstance(name, modded);
    }
    instanceWindow_->selectTab(tab);
    instanceWindow_->show();
    instanceWindow_->raise();
    instanceWindow_->activateWindow();
}

void LauncherWindow::openSettingsWindow() {
    if (!settingsWindow_) {
        settingsWindow_ = new settings(&config_, this);
        connect(settingsWindow_, &settings::chickPixChanged, this, &LauncherWindow::reloadChickPix);
        connect(settingsWindow_, &settings::gameDirectoryChanged, this, [this] {
            if (instanceWindow_) instanceWindow_->refreshGameDirectory();
            statusBar()->showMessage("Game path saved.");
        });
        connect(settingsWindow_, &settings::backToLibraryRequested, this, [this] {
            if (instanceWindow_) instanceWindow_->hide();
            show();
            raise();
            activateWindow();
            ui_->settings->setFocus();
        });
    }
    if (!settingsWindow_->isVisible()) settingsWindow_->reload();
    settingsWindow_->show();
    settingsWindow_->raise();
    settingsWindow_->activateWindow();
}

void LauncherWindow::launchGame() {
    auto* item = ui_->instances->currentItem();
    if (!item || item->isHidden()) {
        statusBar()->showMessage("Select an instance first.");
        return;
    }
    openInstanceWindow(1);
    instanceWindow_->launchGame();
}

bool LauncherWindow::eventFilter(QObject* watched, QEvent* event) {
    if (farmPackOverlay_ && watched == ui_->centralWidget &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        // The library gets its actual geometry after the main window's resize event.
        refreshFarmPackOverlay();
    }
    return QMainWindow::eventFilter(watched, event);
}
