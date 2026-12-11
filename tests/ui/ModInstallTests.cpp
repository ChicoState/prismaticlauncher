#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include "../SmapiFixtures.h"
#include "InstanceWindow.h"
#include "LauncherConfig.h"
#include "LogWindow.h"
#include "ModInstallPage.h"
#include "ModInstaller.h"

namespace {
void writeFile(const QString& path, const QByteArray& bytes) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}
void makeMod(const QString& directory) {
    writeFile(directory + "/manifest.json",
              R"({"Name":"Cozy farm","Author":"Test","Version":"1.2.0",
        "Description":"Fixture","UniqueID":"Test.Cozy","EntryDll":"Cozy.dll"})");
    writeFile(directory + "/Cozy.dll", "fixture");
}
}  // namespace

class ModInstallTests : public QObject {
    Q_OBJECT
   private slots:
    void initTestCase() {
        QFile style(":/ui/style.qss");
        QVERIFY(style.open(QIODevice::ReadOnly));
        qApp->setStyle("Fusion");
        qApp->setStyleSheet(style.readAll());
        qunsetenv("NEXUS_API_KEY");
    }

    void dropInstallsAndRefreshesLibrary() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(temp.filePath("Cozy"));
        ModInstallPage page(&config);
        QSignalSpy completed(&page, &ModInstallPage::operationFinished);
        page.show();
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        auto* table = page.findChild<QTableWidget*>("installedMods");
        QVERIFY(table);
        QCOMPARE(table->rowCount(), 0);
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(temp.filePath("Cozy"))});
        QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction | Qt::MoveAction, &mime,
                              Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&page, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(20, 20), Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton,
                        Qt::NoModifier);
        QApplication::sendEvent(&page, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(drop.dropAction(), Qt::CopyAction);
        QVERIFY(page.isBusy());
        QVERIFY(!page.findChild<QPushButton*>("installModFiles")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 0)->text(), "Cozy farm");
        QVERIFY(QFileInfo::exists(game + "/Mods/Cozy/Cozy.dll"));
        QVERIFY(QFileInfo::exists(temp.filePath("Cozy/Cozy.dll")));
        QVERIFY(page.findChild<QPlainTextEdit*>("modInstallResult")
                    ->toPlainText()
                    .contains("Installed"));
        QVERIFY(completed.last().first().toBool());

        page.installSources({temp.filePath("Cozy")});
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        QVERIFY(!completed.last().first().toBool());
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(page.findChild<QPlainTextEdit*>("modInstallResult")
                    ->toPlainText()
                    .contains("already installed"));
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            page.resize(640, 500);
            QVERIFY(page.grab().save(screenshots + "/local-mods.png"));
        }
    }

    void rejectsRemoteAndMixedDrops() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        ModInstallPage page(&config);
        QMimeData mime;
        mime.setUrls(
            {QUrl::fromLocalFile(temp.filePath("Mod")), QUrl("https://example.com/mod.zip")});
        QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &mime, Qt::LeftButton,
                              Qt::NoModifier);
        QApplication::sendEvent(&page, &enter);
        QVERIFY(!enter.isAccepted());
    }

    void invalidGameIsActionableAndPathChangesRefresh() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        ModInstallPage page(&config);
        page.show();
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        auto* status = page.findChild<QLabel*>("modInstallStatus");
        QVERIFY(status);
        QVERIFY(status->text().contains("Settings"));
        const auto game = temp.filePath("Game");
        writeFile(game + "/StardewValley.dll", "fixture");
        makeMod(game + "/Mods/Existing");
        QVERIFY(config.saveGameDirectory(game));
        page.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        QCOMPARE(page.findChild<QTableWidget*>("installedMods")->rowCount(), 1);
        QVERIFY(page.findChild<QLabel*>("modInstallDestination")->text().contains(game));
    }

    /// @brief Instance mods are installed in their named directory and remain isolated on
    /// switching.
    void instancesKeepSeparateModDirectories() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        const auto first = temp.filePath("instances/My cozy farm");
        const auto second = temp.filePath("instances/Other farm");
        QVERIFY(QDir().mkpath(first + "/Mods"));
        QVERIFY(QDir().mkpath(second + "/Mods"));
        makeMod(temp.filePath("Cozy"));
        InstanceWindow window("My cozy farm", true, &config);
        window.setInstanceDirectory(first);
        auto* page = window.findChild<ModInstallPage*>();
        QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        page->installSources({temp.filePath("Cozy")});
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        QVERIFY(QFileInfo::exists(first + "/Mods/Cozy/Cozy.dll"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/Cozy"));
        window.setInstance("Other farm", true);
        window.setInstanceDirectory(second);
        page->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        QCOMPARE(page->findChild<QTableWidget*>("installedMods")->rowCount(), 0);
        window.setInstance("My cozy farm", true);
        window.setInstanceDirectory(first);
        page->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        QCOMPARE(page->findChild<QTableWidget*>("installedMods")->rowCount(), 1);
        QCOMPARE(window.instanceName(), QString("My cozy farm"));
    }

    /// @brief Keyboard toggling persists across reopening and does not affect another instance.
    void togglePersistsAndReservesDisabledMod() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        const auto first = temp.filePath("First");
        const auto second = temp.filePath("Second");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(first + "/Mods/Visuals/Cozy");
        makeMod(second + "/Mods/Visuals/Cozy");
        makeMod(temp.filePath("Download"));

        {
            ModInstallPage page(&config);
            page.setModsDirectory(first + "/Mods");
            page.show();
            QTRY_VERIFY(!page.isBusy());
            auto* table = page.findChild<QTableWidget*>("installedMods");
            auto* toggle = page.findChild<QPushButton*>("toggleInstalledMod");
            QVERIFY(toggle);
            QVERIFY(!toggle->isEnabled());
            table->selectRow(0);
            QCOMPARE(table->item(0, 3)->text(), "Enabled");
            QVERIFY(toggle->isEnabled());
            toggle->setFocus();
            QTest::keyClick(toggle, Qt::Key_Space);
            QTRY_VERIFY(!page.isBusy());
            QCOMPARE(table->item(0, 3)->text(), "Disabled");
            QCOMPARE(toggle->text(), "Enable");
            QVERIFY(QFileInfo::exists(first + "/DisabledMods/Visuals/Cozy/Cozy.dll"));
            QVERIFY(QFileInfo::exists(second + "/Mods/Visuals/Cozy/Cozy.dll"));

            QSignalSpy completed(&page, &ModInstallPage::operationFinished);
            page.installSources({temp.filePath("Download")});
            QTRY_VERIFY(!page.isBusy());
            QCOMPARE(completed.size(), 1);
            QVERIFY(!completed.last().first().toBool());
            QCOMPARE(table->rowCount(), 1);
        }

        ModInstallPage reopened(&config);
        reopened.setModsDirectory(first + "/Mods");
        QTRY_VERIFY(!reopened.isBusy());
        auto* table = reopened.findChild<QTableWidget*>("installedMods");
        QCOMPARE(table->item(0, 3)->text(), "Disabled");
        table->selectRow(0);
        reopened.findChild<QPushButton*>("toggleInstalledMod")->click();
        QTRY_VERIFY(!reopened.isBusy());
        QCOMPARE(table->item(0, 3)->text(), "Enabled");
        QVERIFY(QFileInfo::exists(first + "/Mods/Visuals/Cozy/Cozy.dll"));
    }

    /// @brief An A-to-B-to-A rebind refreshes the disk state without showing old operation
    /// feedback.
    void rebindDiscardsToggleFeedback() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        const auto first = temp.filePath("First/Mods");
        const auto second = temp.filePath("Second/Mods");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(first + "/Cozy");
        makeMod(second + "/Cozy");
        ModInstallPage page(&config);
        page.setModsDirectory(first);
        QTRY_VERIFY(!page.isBusy());
        auto* table = page.findChild<QTableWidget*>("installedMods");
        auto* toggle = page.findChild<QPushButton*>("toggleInstalledMod");
        QVERIFY(toggle);
        table->selectRow(0);
        QSignalSpy activity(&page, &ModInstallPage::activity);
        toggle->click();
        QVERIFY(page.isBusy());
        page.setModsDirectory(second);
        page.setModsDirectory(first);
        QVERIFY(!toggle->isEnabled());
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 3)->text(), "Disabled");
        QVERIFY(QFileInfo::exists(second + "/Cozy/Cozy.dll"));
        QVERIFY(activity.isEmpty());
        QVERIFY(page.findChild<QPlainTextEdit*>("modInstallResult")->toPlainText().isEmpty());
    }

    /// @brief The running flag blocks changes, and a failed rename leaves the enabled row intact.
    void runningAndFailedToggleLeaveStateUnchanged() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        const auto instance = temp.filePath("Farm");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(instance + "/Mods/Cozy");
        writeFile(instance + "/DisabledMods/Cozy", "conflict");
        makeMod(temp.filePath("Download"));
        ModInstallPage page(&config);
        page.setModsDirectory(instance + "/Mods");
        QTRY_VERIFY(!page.isBusy());
        auto* table = page.findChild<QTableWidget*>("installedMods");
        auto* toggle = page.findChild<QPushButton*>("toggleInstalledMod");
        QVERIFY(toggle);
        table->selectRow(0);

        page.setMutationBlocked(true);
        QVERIFY(!toggle->isEnabled());
        QVERIFY(!page.findChild<QPushButton*>("installModFiles")->isEnabled());
        QVERIFY(page.findChild<QPushButton*>("refreshInstalledMods")->isEnabled());
        page.installSources({temp.filePath("Download")});
        QVERIFY(!page.isBusy());
        page.setMutationBlocked(false);
        QVERIFY(toggle->isEnabled());

        QSignalSpy completed(&page, &ModInstallPage::operationFinished);
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.last().first().toBool());
        QCOMPARE(table->item(0, 3)->text(), "Enabled");
        QCOMPARE(toggle->text(), "Disable");
        QVERIFY(QFileInfo::exists(instance + "/Mods/Cozy/Cozy.dll"));
        QVERIFY(page.findChild<QPlainTextEdit*>("modInstallResult")
                    ->toPlainText()
                    .contains("Could not change mod state"));
    }

    /// @brief A supported SMAPI can save and reset local preference without clearing inheritance.
    void preferenceShowsInheritanceAndSavesOnlyLocally() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        const auto mods = temp.filePath("Farm/Mods");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        QVERIFY(TestSmapi::createSmapiFixture(game, {4, 2, 0, {}}, {4, 2, 0, {}}));
        const auto basePath = game + "/smapi-internal/config.json";
        const QByteArray baseJson = R"({"ModsToLoadEarly":["Test.Cozy"]})";
        writeFile(basePath, baseJson);
        const auto sharedPath = game + "/smapi-internal/config.user.json";
        const QByteArray sharedJson = R"({"ModsToLoadLate":["Other.Mod"]})";
        writeFile(sharedPath, sharedJson);
        makeMod(mods + "/Cozy");
        ModInstallPage page(&config);
        page.setModsDirectory(mods);
        page.show();
        QTRY_VERIFY(!page.isBusy());
        auto* advanced = page.findChild<QPushButton*>("modAdvanced");
        QVERIFY(advanced);
        page.findChild<QTableWidget*>("installedMods")->selectRow(0);
        advanced->click();
        auto* preference = page.findChild<QComboBox*>("modLoadPreference");
        auto* save = page.findChild<QPushButton*>("saveModLoadPreference");
        auto* detail = page.findChild<QLabel*>("modLoadPreferenceStatus");
        QVERIFY(preference && save && detail);
        QCOMPARE(preference->currentText(), "Default");
        QVERIFY(detail->text().contains("Inherited: Prefer early"));
        preference->setCurrentIndex(preference->findText("Prefer late"));
        QVERIFY(detail->text().contains("takes precedence"));
        QVERIFY(save->isEnabled());

        {
            QString error;
            const auto competingLock = ModInstaller::lockInstance(mods, &error);
            QVERIFY2(competingLock != nullptr, qPrintable(error));
            QSignalSpy completed(&page, &ModInstallPage::operationFinished);
            save->click();
            QTRY_VERIFY(!page.isBusy());
            QCOMPARE(completed.size(), 1);
            QVERIFY(!completed.last().first().toBool());
            QCOMPARE(preference->currentText(), "Default");
            QVERIFY(!QFileInfo::exists(mods + "/SMAPI-config.json"));
        }

        // A skipped late-arriving manifest could conceal a second copy of the selected ID.
        const auto unverified = mods + "/Unverified";
        makeMod(unverified);
        writeFile(unverified + "/MaNiFeSt.JsOn", "{ invalid");
        preference->setCurrentIndex(preference->findText("Prefer late"));
        save->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(preference->currentText(), "Default");
        QVERIFY(!QFileInfo::exists(mods + "/SMAPI-config.json"));
        const auto failure = page.findChild<QPlainTextEdit*>("modInstallResult")->toPlainText();
        QVERIFY(failure.contains("Resolve these inventory warnings"));
        QVERIFY(failure.contains(unverified));
        QVERIFY(QDir(unverified).removeRecursively());

        preference->setCurrentIndex(preference->findText("Prefer late"));
        save->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(preference->currentText(), "Prefer late");
        QFile local(mods + "/SMAPI-config.json");
        QVERIFY(local.open(QIODevice::ReadOnly));
        QVERIFY(local.readAll().contains("Test.Cozy"));
        local.close();
        QFile shared(sharedPath);
        QVERIFY(shared.open(QIODevice::ReadOnly));
        QCOMPARE(shared.readAll(), sharedJson);
        QFile base(basePath);
        QVERIFY(base.open(QIODevice::ReadOnly));
        QCOMPARE(base.readAll(), baseJson);

        auto* toggle = page.findChild<QPushButton*>("toggleInstalledMod");
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(toggle->text(), "Enable");
        QCOMPARE(preference->currentText(), "Prefer late");
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(toggle->text(), "Disable");
        QCOMPARE(preference->currentText(), "Prefer late");

        preference->setCurrentIndex(preference->findText("Default"));
        save->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(preference->currentText(), "Default");
        QVERIFY(detail->text().contains("Inherited: Prefer early"));
        QSignalSpy console(&page, &ModInstallPage::consoleRequested);
        page.findChild<QPushButton*>("openModConsole")->click();
        QCOMPARE(console.size(), 1);
    }

    /// @brief A framework disable requires current approval and never cascades to dependents.
    void disableRequiredFrameworkWarnsAndDoesNotCascade() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        const auto mods = temp.filePath("Farm/Mods");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(mods + "/Cozy");
        ModInstallPage page(&config);
        page.setModsDirectory(mods);
        QTRY_VERIFY(!page.isBusy());
        auto* table = page.findChild<QTableWidget*>("installedMods");
        auto* toggle = page.findChild<QPushButton*>("toggleInstalledMod");
        QVERIFY(toggle);
        table->selectRow(0);

        // A dependent added after the table was read was never confirmed by the user.
        writeFile(mods + "/Pack/manifest.json",
                  R"({"Name":"Portrait pack","Author":"Test","Version":"1.0.0",
                    "Description":"Fixture","UniqueID":"Test.Pack",
                    "ContentPackFor":{"UniqueID":"Test.Cozy"}})");
        QSignalSpy completed(&page, &ModInstallPage::operationFinished);
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.last().first().toBool());
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 3)->text(), "Enabled");

        QString warning;
        QTimer::singleShot(0, &page, [&warning] {
            auto* prompt = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!prompt) return;
            warning = prompt->informativeText();
            prompt->button(QMessageBox::Cancel)->click();
        });
        toggle->click();
        QVERIFY(warning.contains("Portrait pack"));
        QVERIFY(!page.isBusy());
        QCOMPARE(table->item(0, 3)->text(), "Enabled");

        const auto otherMods = temp.filePath("Other/Mods");
        makeMod(otherMods + "/Cozy");
        QTimer::singleShot(0, &page, [&page, &mods, &otherMods] {
            auto* prompt = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!prompt) return;
            page.setModsDirectory(otherMods);
            page.setModsDirectory(mods);
            prompt->button(QMessageBox::Yes)->click();
        });
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(table->item(0, 3)->text(), "Enabled");
        QVERIFY(QFileInfo::exists(otherMods + "/Cozy/Cozy.dll"));
        table->selectRow(0);

        QTimer::singleShot(0, &page, [] {
            auto* prompt = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (prompt) prompt->button(QMessageBox::Yes)->click();
        });
        toggle->click();
        QTRY_VERIFY(!page.isBusy());
        QCOMPARE(table->item(0, 3)->text(), "Disabled");
        QCOMPARE(table->item(1, 3)->text(), "Enabled");
        table->selectRow(1);
        auto* diagnostics = page.findChild<QPlainTextEdit*>("modDependencyDiagnostics");
        QVERIFY(diagnostics);
        QVERIFY(diagnostics->toPlainText().contains("Test.Cozy"));
        QVERIFY(diagnostics->toPlainText().contains("disabled"));
    }

    /// @brief An invalid explicit destination never falls back to shared mods after a pending read.
    void emptyInstanceDestinationDoesNotShowSharedMods() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        writeFile(game + "/StardewValley.dll", "fixture");
        makeMod(game + "/Mods/Shared");
        QVERIFY(config.saveGameDirectory(game));
        ModInstallPage page(&config);
        page.refresh();
        page.setModsDirectory({});
        QTRY_VERIFY_WITH_TIMEOUT(!page.isBusy(), 5000);
        QCOMPARE(page.findChild<QTableWidget*>("installedMods")->rowCount(), 0);
        QVERIFY(page.findChild<QLabel*>("modInstallStatus")->text().contains("Select an instance"));
    }

    /// @brief Explicit instance destinations still require a real game and reject linked paths.
    void validatesInstanceDestinations() {
        QTemporaryDir temp;
        const auto game = temp.filePath("Game");
        const auto instance = temp.filePath("instances/My farm");
        const auto source = temp.filePath("Cozy");
        QVERIFY(QDir().mkpath(instance + "/Mods"));
        makeMod(source);
        QVERIFY(!ModInstaller::install({source}, game, instance + "/Mods").succeeded());
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(!ModInstaller::install({source}, game, "relative/Mods").succeeded());
#ifdef Q_OS_UNIX
        const auto linkedInstance = temp.filePath("Linked farm");
        QVERIFY(QFile::link(instance, linkedInstance));
        QVERIFY(!ModInstaller::install({source}, game, linkedInstance + "/Mods").succeeded());
        const auto linkedMods = temp.filePath("linkedMods");
        QVERIFY(QFile::link(instance + "/Mods", linkedMods));
        QVERIFY(!ModInstaller::install({source}, game, linkedMods).succeeded());
#endif
        QVERIFY(!QFileInfo::exists(instance + "/Mods/Cozy"));
        QVERIFY(!QFileInfo::exists(game + "/Mods"));
    }

    /// @brief Refreshing the shared path replaces the installed-mod list and destination.
    void instanceRefreshesModsAfterSharedPathChanges() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto firstGame = temp.filePath("FirstGame");
        const auto secondGame = temp.filePath("SecondGame");
        writeFile(firstGame + "/StardewValley.dll", "fixture");
        writeFile(secondGame + "/StardewValley.dll", "fixture");
        makeMod(firstGame + "/Mods/Cozy");
        QVERIFY(config.saveGameDirectory(firstGame));
        InstanceWindow window("Shared game", true, &config);
        window.show();
        auto* page = window.findChild<ModInstallPage*>();
        QVERIFY(page);
        page->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        auto* table = page->findChild<QTableWidget*>("installedMods");
        QVERIFY(table);
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(config.saveGameDirectory(secondGame));
        window.refreshGameDirectory();
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        QCOMPARE(table->rowCount(), 0);
        QVERIFY(page->findChild<QLabel*>("modInstallDestination")->text().contains(secondGame));
    }

    /// @brief Installs into the shared game and records the result in the embedded console.
    void instanceWindowUsesSharedGameAndLogsInstallation() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        const auto game = temp.filePath("Game");
        writeFile(game + "/StardewValley.dll", "fixture");
        QVERIFY(config.saveGameDirectory(game));
        makeMod(temp.filePath("Cozy"));
        InstanceWindow window("Shared game", true, &config);
        window.show();
        auto* views = window.findChild<QTabWidget*>("modViews");
        QVERIFY(views);
        QCOMPARE(views->currentIndex(), 0);
        auto* page = window.findChild<ModInstallPage*>();
        QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        page->installSources({temp.filePath("Cozy/Cozy.dll")});
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        auto* console = window.findChild<LogWindow*>();
        QVERIFY(console);
        auto* logs = console->findChild<QTableWidget*>("logs");
        QVERIFY(logs);
        bool installationLogged = false;
        for (int row = 0; row < logs->rowCount(); ++row) {
            if (logs->item(row, 3)->text().contains("Installed 1 mod")) {
                installationLogged = true;
                break;
            }
        }
        QVERIFY(installationLogged);
        window.setInstance("Another library entry", true);
        page->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page->isBusy(), 5000);
        QCOMPARE(page->findChild<QTableWidget*>("installedMods")->rowCount(), 1);
        window.resize(820, 600);
        QApplication::processEvents();
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/mod-install-window.png"));
        }
    }
};

QTEST_MAIN(ModInstallTests)
#include "ModInstallTests.moc"
