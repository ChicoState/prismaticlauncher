#include <QBitmap>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRegion>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include "../smapi/SmapiFixture.h"
#include "InstanceWindow.h"
#include "LauncherConfig.h"
#include "LauncherWindow.h"
#include "LogWindow.h"
#include "ModBrowser.h"
#include "SmapiWindow.h"
#include "settings.h"

namespace {
/// @brief Reconstructs the visible level/source/message text for retained console assertions.
QString consoleText(const QTableWidget* logs) {
    QStringList lines;
    for (int row = 0; row < logs->rowCount(); ++row) {
        if (logs->isRowHidden(row)) continue;
        lines << QString("[%1] [%2] %3")
                     .arg(logs->item(row, 1)->text(), logs->item(row, 2)->text(),
                          logs->item(row, 3)->text());
    }
    return lines.join('\n');
}
}  // namespace

namespace {
QVector<NexusModSummary> sampleMods() {
    return {{2400,
             "Seasonal farm buildings",
             "A fresh look for every season.",
             "2.4.0",
             "Valley Workshop",
             {},
             {},
             1420},
            {2401,
             "Better artisan goods",
             "Thoughtful details for your farm's produce.",
             "1.8.2",
             "Juniper",
             {},
             {},
             892},
            {2402,
             "Quiet mornings",
             "A slower start to life in the valley.",
             "1.2.0",
             "Fern",
             {},
             {},
             312}};
}
}  // namespace

class UrlReceiver : public QObject {
    Q_OBJECT
   public:
    QUrl url;
   public slots:
    void open(const QUrl& value) { url = value; }
};

class LauncherTests : public QObject {
    Q_OBJECT
   private slots:
    void initTestCase() {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        qunsetenv("NEXUS_API_KEY");  // Tests never make live Nexus requests.
        QFile style(":/ui/style.qss");
        QVERIFY(style.open(QIODevice::ReadOnly));
        qApp->setStyle("Fusion");
        qApp->setStyleSheet(style.readAll());
    }

    /// @brief The instance Logs tab contains the live console without a standalone log window.
    void consoleIsEmbeddedInInstanceTab() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.show();
        window.findChild<QPushButton*>("editInstance")->click();
        auto* instance = window.findChild<InstanceWindow*>();
        QVERIFY(instance);
        auto* navigation = instance->findChild<QListWidget*>("navigation");
        QVERIFY(navigation);
        const auto logsItems = navigation->findItems("Logs", Qt::MatchExactly);
        QCOMPARE(logsItems.size(), 1);
        navigation->setCurrentItem(logsItems.first());
        auto* console = instance->findChild<LogWindow*>();
        QVERIFY(console);
        QVERIFY2(!console->isWindow(), "Console must be embedded rather than a standalone window.");
        auto* logsPage = instance->findChild<QWidget*>("logsPage");
        QVERIFY(logsPage && logsPage->isAncestorOf(console));
        QVERIFY(console->isVisible());
        QVERIFY(console->findChild<QTableWidget*>("logs"));
        QVERIFY(console->findChild<QSlider*>("severitySlider"));
        QVERIFY(console->findChild<QLineEdit*>("logFilter"));
        QVERIFY(console->findChild<QPushButton*>("clearLogs"));
        QVERIFY(!instance->findChild<QPushButton*>("openLogs"));
        console->appendMessage("retained across navigation");
        navigation->setCurrentRow(0);
        navigation->setCurrentItem(logsItems.first());
        QCOMPARE(console->findChild<QTableWidget*>("logs")->rowCount(), 1);
    }

    /// @brief Directs users without a Nexus key to Settings and preserves paging controls.
    void browseNexusMods() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.show();
        auto* browse = window.findChild<QPushButton*>("browseNexusMods");
        QVERIFY(browse);
        browse->click();
        auto* pages = window.findChild<QStackedWidget*>("pages");
        auto* page = pages->currentWidget();
        QCOMPARE(page->objectName(), QString("nexusPage"));
        auto* browser = page->findChild<ModBrowser*>();
        QVERIFY(browser);
        auto* status = browser->findChild<QLabel*>("modListStatus");
        auto* refresh = browser->findChild<QPushButton*>("modRefresh");
        auto* list = browser->findChild<QListWidget*>("modList");
        auto* download = browser->findChild<QPushButton*>("modDownload");
        auto* client = page->findChild<NexusModClient*>("nexusListClient");
        QVERIFY(status && refresh && list && download && client);
        QVERIFY(status->text().contains("Settings"));
        QVERIFY(status->text().contains("API key"));
        QVERIFY(refresh->isEnabled());
        QVERIFY(!download->isEnabled());
        const auto mods = NexusModClient::parseModListResponse(
            R"([{"mod_id":42,"name":"<b>Valley Expanded</b>","author":"A farmer","version":"1.2","summary":"More places to explore."}])");
        QVERIFY(mods.has_value());
        emit client->modPageFetched({*mods, mods->size(), 0});
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("<b>Valley Expanded</b>"));
        list->setCurrentRow(0);
        QCOMPARE(browser->findChild<QLabel*>("modTitle")->text(), list->item(0)->text());
        QVERIFY(browser->findChild<QLabel*>("modAuthor")->text().contains("A farmer"));
        QVERIFY(browser->findChild<QLabel*>("modMetadata")->text().contains("1.2"));
        QCOMPARE(browser->findChild<QLabel*>("modSummary")->text(),
                 QString("More places to explore."));
        QVERIFY(download->isEnabled());
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QTest::qWait(40);
            QVERIFY(window.grab().save(screenshots + "/nexus-selected-sample.png"));
        }
        window.resize(820, 600);
        QTest::qWait(40);
        QCOMPARE(window.size(), QSize(820, 600));
        QVERIFY(download->isVisible());
        QVERIFY(window.rect().contains(
            QRect(download->mapTo(&window, QPoint(0, 0)), download->size())));
        if (!screenshots.isEmpty()) {
            QVERIFY(window.grab().save(screenshots + "/nexus-minimum-sample.png"));
        }
        emit client->modPageFetched({{}, 0, 0});
        QCOMPARE(list->count(), 0);
        QVERIFY(status->text().contains("No mods"));
        QVERIFY(!download->isEnabled());
        emit client->requestFailed({"Unavailable", 503});
        QVERIFY(status->text().contains("503"));
        QVERIFY(refresh->isEnabled());
        refresh->click();
        QVERIFY(status->text().contains("Settings"));
        page->findChild<QPushButton*>("backFromNexus")->click();
        QCOMPARE(pages->currentIndex(), 0);
        QCOMPARE(window.focusWidget(), browse);
        browse->click();
        QCOMPARE(pages->currentWidget(), page);
        QVERIFY(status->text().contains("Settings"));
    }

    /// @brief Masks the API key, preserves it on invalid edits, and clears it on an empty save.
    void nexusApiKeySettingsPersistsAndClears() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto configPath = temp.filePath("launcher.ini");
        const QString fixtureKey = "saved-fixture-key";
        {
            LauncherWindow window(configPath);
            window.show();
            auto* openSettings = window.findChild<QPushButton*>("settings");
            QVERIFY(openSettings);
            openSettings->click();
            auto* settingsWindow = window.findChild<settings*>();
            QVERIFY(settingsWindow);
            auto* field = settingsWindow->findChild<QLineEdit*>("nexusApiKey");
            auto* save = settingsWindow->findChild<QPushButton*>("saveNexusApiKey");
            QVERIFY(field && save);
            QCOMPARE(field->echoMode(), QLineEdit::Password);
            QVERIFY(field->text().isEmpty());
            field->setText("  " + fixtureKey + "  ");
            save->click();
            QCOMPARE(field->text(), fixtureKey);
            QVERIFY(!field->displayText().contains(fixtureKey));
#ifdef Q_OS_UNIX
            const auto keyPermissions = QFile::permissions(configPath + ".nexus-api.key");
            const auto ownerAccess = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
            const auto sharedAccess = QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                      QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                      QFileDevice::WriteOther | QFileDevice::ExeOther;
            QCOMPARE(keyPermissions & ownerAccess, ownerAccess);
            QVERIFY(!(keyPermissions & sharedAccess));
#endif

            field->setText("invalid fixture key");
            save->click();
        }

        LauncherWindow reopened(configPath);
        reopened.show();
        auto* openSettings = reopened.findChild<QPushButton*>("settings");
        QVERIFY(openSettings);
        openSettings->click();
        auto* settingsWindow = reopened.findChild<settings*>();
        QVERIFY(settingsWindow);
        auto* field = settingsWindow->findChild<QLineEdit*>("nexusApiKey");
        auto* save = settingsWindow->findChild<QPushButton*>("saveNexusApiKey");
        QVERIFY(field && save);
        QCOMPARE(field->text(), fixtureKey);
        QCOMPARE(field->echoMode(), QLineEdit::Password);
        field->clear();
        save->click();
        settingsWindow->close();
        openSettings->click();
        QVERIFY(field->text().isEmpty());
        QVERIFY(LauncherConfig(configPath).savedNexusApiKey().isEmpty());
    }

    /// @brief Reports a blocked credential write and keeps the unsaved key out of status text.
    void nexusApiKeySettingsReportsWriteFailure() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QFile blocker(temp.filePath("blocked"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        LauncherConfig config(temp.filePath("blocked/launcher.ini"));
        settings settingsWindow(&config);
        auto* field = settingsWindow.findChild<QLineEdit*>("nexusApiKey");
        auto* save = settingsWindow.findChild<QPushButton*>("saveNexusApiKey");
        auto* status = settingsWindow.findChild<QLabel*>("nexusApiKeyStatus");
        QVERIFY(field && save && status);
        const QString fixtureKey = "unsaved-fixture-key";
        field->setText(fixtureKey);
        save->click();
        QVERIFY(status->text().contains("Could not save"));
        QVERIFY(!status->text().contains(fixtureKey));
        QVERIFY(config.savedNexusApiKey().isEmpty());
    }

    void modSelectionAndDownload() {
        ModBrowser browser;
        browser.resize(900, 560);
        browser.show();
        browser.setMods(sampleMods());
        auto* list = browser.findChild<QListWidget*>("modList");
        auto* title = browser.findChild<QLabel*>("modTitle");
        auto* download = browser.findChild<QPushButton*>("modDownload");
        QVERIFY(list && title && download);
        QCOMPARE(list->count(), 3);
        QCOMPARE(list->item(0)->text(), QString("Seasonal farm buildings"));
        QVERIFY(!download->isEnabled());
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                          list->visualItemRect(list->item(1)).center());
        QCOMPARE(title->text(), QString("Better artisan goods"));
        QVERIFY(download->isEnabled());
        UrlReceiver receiver;
        QDesktopServices::setUrlHandler("https", &receiver, "open");
        download->click();
        QDesktopServices::unsetUrlHandler("https");
        QCOMPARE(receiver.url, QUrl("https://www.nexusmods.com/stardewvalley/mods/2401?tab=files"));
        list->setFocus();
        QTest::keyClick(list, Qt::Key_Down);
        QCOMPARE(title->text(), QString("Quiet mornings"));
    }

    void modSearchClearsHiddenSelection() {
        ModBrowser browser;
        browser.setMods(sampleMods());
        auto* list = browser.findChild<QListWidget*>("modList");
        auto* search = browser.findChild<QLineEdit*>("modSearch");
        auto* download = browser.findChild<QPushButton*>("modDownload");
        list->setCurrentRow(0);
        search->setText("Juniper");
        QCOMPARE(list->count(), 1);
        QVERIFY(!download->isEnabled());
        list->setCurrentRow(0);
        search->setText("no matches");
        QCOMPARE(list->count(), 0);
        QVERIFY(!download->isEnabled());
        QVERIFY(browser.findChild<QLabel*>("modListStatus")->text().contains("No matching"));
        search->clear();
        QCOMPARE(list->count(), 3);
        QVERIFY(!download->isEnabled());
    }

    void modLoadingErrorAndEmptyStates() {
        ModBrowser browser;
        browser.setMods(sampleMods());
        browser.findChild<QListWidget*>("modList")->setCurrentRow(0);
        browser.beginLoading();
        QVERIFY(!browser.findChild<QPushButton*>("modDownload")->isEnabled());
        QVERIFY(!browser.findChild<QPushButton*>("modRefresh")->isEnabled());
        browser.setListError("Connection unavailable. Try again.");
        QVERIFY(browser.findChild<QLabel*>("modListStatus")->text().contains("Connection"));
        QVERIFY(!browser.findChild<QLineEdit*>("modSearch")->isEnabled());
        QVERIFY(browser.findChild<QPushButton*>("modRefresh")->isEnabled());
        browser.setMods({});
        QVERIFY(browser.findChild<QLabel*>("modListStatus")->text().contains("No mods"));
        QVERIFY(!browser.findChild<QPushButton*>("modDownload")->isEnabled());
    }

    void modDescriptionReadableText_data() {
        QTest::addColumn<QString>("description");
        QTest::addColumn<QString>("expected");
        QTest::newRow("html") << "<p><b>Seasonal</b> &amp; cozy</p><p>Install:<br>Copy to Mods.</p>"
                              << "Seasonal & cozy\nInstall:\nCopy to Mods.";
        QTest::newRow("plain") << "First line\n\nSecond line: 1 < 2 & 3 > 2."
                               << "First line\n\nSecond line: 1 < 2 & 3 > 2.";
        QTest::newRow("escaped-tags") << "<p>Use &lt;b&gt; for bold.</p>"
                                      << "Use <b> for bold.";
        QTest::newRow("empty") << "" << "No additional description provided.";
        QTest::newRow("bbcode")
            << "[center][size=5][b]Seasonal farm[/b][/size][/center]\n"
               "[color=#ffffff]Install[/color]\n[list][*]Copy to Mods.[*]Launch.[/list]\n"
               "[url=https://example.com]Requirements[/url]"
            << "Seasonal farm\nInstall\n\n• Copy to Mods.\n• Launch.\n\nRequirements";
        QTest::newRow("literal-brackets") << "Requires [CP] and [some mod]."
                                          << "Requires [CP] and [some mod].";
        QTest::newRow("mixed-nexus-markup")
            << "[size=4][b]Description[/b][/size]\n"
               "<br />I didn't see a recolor for the Update Tracker Mod to match the Overgrown "
               "Flowery Interface mod so this is what this does! I have Recolored the Update "
               "Tracker buttons to match Overgrown Flowery Interface!\n<br />"
            << "Description \nI didn't see a recolor for the Update Tracker Mod to match the "
               "Overgrown Flowery Interface mod so this is what this does! I have Recolored "
               "the Update Tracker buttons to match Overgrown Flowery Interface! \n";
    }

    void modDescriptionReadableText() {
        QFETCH(QString, description);
        QFETCH(QString, expected);
        ModBrowser browser;
        browser.setMods(sampleMods());
        browser.findChild<QListWidget*>("modList")->setCurrentRow(0);
        NexusModDetails details;
        static_cast<NexusModSummary&>(details) = sampleMods().first();
        details.description = description;
        browser.setModDetails(details);
        auto* label = browser.findChild<QLabel*>("modDescription");
        QCOMPARE(label->text(), expected);
        QCOMPARE(label->textFormat(), Qt::PlainText);
    }

    void staleDetailsAndUnavailableMods() {
        ModBrowser browser;
        browser.setMods(sampleMods());
        auto* list = browser.findChild<QListWidget*>("modList");
        list->setCurrentRow(0);
        list->setCurrentRow(1);
        NexusModDetails stale;
        static_cast<NexusModSummary&>(stale) = sampleMods().at(0);
        stale.description = "Old response";
        stale.available = true;
        browser.setModDetails(stale);
        QCOMPARE(browser.findChild<QLabel*>("modTitle")->text(), QString("Better artisan goods"));
        NexusModDetails current;
        static_cast<NexusModSummary&>(current) = sampleMods().at(1);
        current.description = "<b>Plain text, not HTML</b>";
        current.available = false;
        browser.setModDetails(current);
        QVERIFY(!browser.findChild<QPushButton*>("modDownload")->isEnabled());
        QCOMPARE(browser.findChild<QLabel*>("modDescription")->textFormat(), Qt::PlainText);
        browser.findChild<QLineEdit*>("modSearch")->setText("artisan");
        QCOMPARE(list->count(), 1);
        QCOMPARE(browser.findChild<QLabel*>("modTitle")->text(), QString("Better artisan goods"));
        QVERIFY(!browser.findChild<QPushButton*>("modDownload")->isEnabled());
    }

    void populatedModPreviewAndNavigation() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.show();
        window.findChild<QPushButton*>("editInstance")->click();
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        instanceWindow->findChild<QTabWidget*>("modViews")->setCurrentIndex(1);
        auto* browser = instanceWindow->findChild<ModBrowser*>();
        QVERIFY(browser);
        browser->setMods(sampleMods());
        browser->setPagination(0, 3, 3, false);
        browser->findChild<QListWidget*>("modList")->setCurrentRow(0);
        NexusModDetails details;
        static_cast<NexusModSummary&>(details) = sampleMods().first();
        details.description =
            "Give your farm a new look throughout the year. This sample mod "
            "pairs seasonal textures with thoughtful details for a cozy valley.\n\n"
            "Visit the Files tab on Nexus Mods for requirements, compatibility "
            "notes and installation instructions.";
        details.available = true;
        details.downloadCount = 28540;
        browser->setModDetails(details);
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QTest::qWait(40);
            QVERIFY(instanceWindow->grab().save(screenshots + "/mods-selected-sample.png"));
        }
        window.findChild<QPushButton*>("backToLibrary")->click();
        window.findChild<QPushButton*>("editInstance")->click();
        QCOMPARE(browser->findChild<QLabel*>("modTitle")->text(),
                 QString("Seasonal farm buildings"));
        instanceWindow->resize(820, 600);
        QTest::qWait(40);
        QCOMPARE(instanceWindow->size(), QSize(820, 600));
        auto* download = browser->findChild<QPushButton*>("modDownload");
        QVERIFY(download->isVisible());
        const auto buttonRect =
            QRect(download->mapTo(instanceWindow, QPoint(0, 0)), download->size());
        QVERIFY(instanceWindow->rect().contains(buttonRect));
        if (!screenshots.isEmpty()) {
            QVERIFY(instanceWindow->grab().save(screenshots + "/mods-minimum-sample.png"));
        }
    }

    void changingModCancelsPreviousDetailsRequest() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.findChild<QPushButton*>("editInstance")->click();
        const auto browsers = window.findChildren<ModBrowser*>();
        QCOMPARE(browsers.size(), 2);
        for (auto* browser : browsers) {
            const auto initialClients =
                browser->findChildren<NexusModClient*>(QString(), Qt::FindDirectChildrenOnly)
                    .size();
            browser->setMods(sampleMods());
            browser->setPagination(0, 3, 3, false);
            auto* list = browser->findChild<QListWidget*>("modList");
            list->setCurrentRow(0);
            auto clients =
                browser->findChildren<NexusModClient*>(QString(), Qt::FindDirectChildrenOnly);
            QCOMPARE(clients.size(), initialClients + 1);
            QPointer<NexusModClient> previousDetails = clients.last();
            list->setCurrentRow(1);
            QVERIFY(previousDetails.isNull());
            QCOMPARE(browser->findChildren<NexusModClient*>(QString(), Qt::FindDirectChildrenOnly)
                         .size(),
                     initialClients + 1);
            browser->beginLoading();
            QCOMPARE(browser->findChildren<NexusModClient*>(QString(), Qt::FindDirectChildrenOnly)
                         .size(),
                     initialClients);
        }
    }
    void defaultPath() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QCOMPARE(config.gameDirectory(),
                 QDir::homePath() + "/.local/share/Steam/steamapps/common/Stardew Valley");
        QVERIFY(!QFileInfo::exists(config.filePath()));
        QVERIFY(config.farmPackEnabled());
    }

    void persistPath() {
        QTemporaryDir temp;
        const auto file = temp.filePath("nested/launcher.ini");
        LauncherConfig config(file);
        QVERIFY(!config.saveGameDirectory("   "));
        QVERIFY(!config.saveGameDirectory("relative/game"));
        QVERIFY(config.saveGameDirectory(temp.filePath("Game with spaces")));
        QCOMPARE(LauncherConfig(file).gameDirectory(), temp.filePath("Game with spaces"));
        QCOMPARE(LauncherConfig::expandHome("~/Games"), QDir::homePath() + "/Games");
    }

    void persistFarmPackToggle() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveFarmPackEnabled(false));
        QVERIFY(!LauncherConfig(config.filePath()).farmPackEnabled());
        QVERIFY(config.saveFarmPackEnabled(true));
        QVERIFY(LauncherConfig(config.filePath()).farmPackEnabled());
    }

    void persistFarmPackOpacity() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QCOMPARE(config.farmPackOpacityPercent(), 75);
        QVERIFY(config.saveFarmPackOpacityPercent(42));
        QCOMPARE(LauncherConfig(config.filePath()).farmPackOpacityPercent(), 42);
    }

    void invalidConfigDoesNotUseWorkingDirectory() {
        QTemporaryDir temp;
        const auto file = temp.filePath("launcher.ini");
        QSettings settings(file, QSettings::IniFormat);
        settings.setValue("game/directory", "relative/game");
        settings.sync();
        QCOMPARE(LauncherConfig(file).gameDirectory(),
                 QDir::homePath() + "/.local/share/Steam/steamapps/common/Stardew Valley");
    }

    /// @brief Creating an instance saves its folder and opens the selected detail window.
    void createSavedInstance() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        QTimer::singleShot(0, &window, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                dialog->findChild<QLineEdit*>()->setText("Test farm");
                dialog->findChild<QDialogButtonBox*>("buttons")
                    ->button(QDialogButtonBox::Ok)
                    ->click();
            }
        });
        auto* addButton = window.findChild<QPushButton*>("addInstance");
        QVERIFY(addButton);
        addButton->click();
        auto* instances = window.findChild<QListWidget*>("instances");
        QCOMPARE(instances->count(), 2);
        QCOMPARE(instances->currentItem()->data(Qt::UserRole).toString(), QString("Test farm"));
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        QVERIFY(instanceWindow->isVisible());
        QCOMPARE(instanceWindow->findChild<QLabel*>("detailTitle")->text(), QString("Test farm"));
    }

    /// @brief Cancel and window dismissal retain the selected instance and its detail window.
    void cancelInstanceDeletionPreservesInstance_data() {
        QTest::addColumn<bool>("dismiss");
        QTest::newRow("cancel") << false;
        QTest::newRow("dismiss") << true;
    }

    /// @brief A named confirmation defaults to Cancel and leaves instance state intact on
    /// rejection.
    void cancelInstanceDeletionPreservesInstance() {
        QFETCH(bool, dismiss);
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        auto* instances = window.findChild<QListWidget*>("instances");
        auto* selected = instances->currentItem();
        window.findChild<QPushButton*>("editInstance")->click();
        QPointer<InstanceWindow> detail = window.findChild<InstanceWindow*>();
        bool confirmationShown = false;
        bool namedInstance = false;
        bool cancelDefault = false;
        QTimer::singleShot(0, &window, [&] {
            auto* confirmation = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!confirmation) return;
            confirmationShown = true;
            namedInstance = confirmation->text().contains(selected->data(Qt::UserRole).toString());
            cancelDefault =
                confirmation->defaultButton() == confirmation->button(QMessageBox::Cancel);
            if (dismiss) {
                confirmation->reject();
            } else {
                confirmation->button(QMessageBox::Cancel)->click();
            }
        });
        window.findChild<QPushButton*>("deleteInstance")->click();
        QApplication::processEvents();
        QVERIFY(confirmationShown);
        QVERIFY(namedInstance);
        QVERIFY(cancelDefault);
        QCOMPARE(instances->count(), 1);
        QCOMPARE(instances->currentItem(), selected);
        QVERIFY(detail);
        QVERIFY(detail->isVisible());
    }

    /// @brief Confirmed deletion removes only the selected instance and invalidates stale details.
    void confirmInstanceDeletionRemovesSelectedInstance() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        auto* instances = window.findChild<QListWidget*>("instances");
        auto* remaining = instances->currentItem();
        auto* selected = new QListWidgetItem("Delete farm\nModded", instances);
        selected->setData(Qt::UserRole, "Delete farm");
        selected->setData(Qt::UserRole + 1, true);
        instances->setCurrentItem(selected);
        window.findChild<QPushButton*>("editInstance")->click();
        QPointer<InstanceWindow> detail = window.findChild<InstanceWindow*>();
        QVERIFY(detail);
        bool confirmationShown = false;
        QTimer::singleShot(0, &window, [&] {
            auto* confirmation = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!confirmation) return;
            confirmationShown = true;
            for (auto* button : confirmation->buttons()) {
                if (confirmation->buttonRole(button) == QMessageBox::DestructiveRole ||
                    confirmation->standardButton(button) == QMessageBox::Yes) {
                    button->click();
                    return;
                }
            }
            confirmation->reject();
        });
        window.findChild<QPushButton*>("deleteInstance")->click();
        QApplication::processEvents();
        QVERIFY(confirmationShown);
        QCOMPARE(instances->count(), 1);
        QCOMPARE(instances->item(0), remaining);
        QTRY_VERIFY(detail.isNull());
        window.findChild<QPushButton*>("editInstance")->click();
        auto* reopened = window.findChild<InstanceWindow*>();
        QVERIFY(reopened);
        QCOMPARE(reopened->findChild<QLabel*>("detailTitle")->text(), QString("Stardew Valley"));
        QTimer::singleShot(0, &window, [] {
            if (auto* confirmation =
                    qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                confirmation->button(QMessageBox::Yes)->click();
            }
        });
        window.findChild<QPushButton*>("deleteInstance")->click();
        QCOMPARE(instances->count(), 0);
        QVERIFY(!instances->currentItem());
        window.findChild<QPushButton*>("editInstance")->click();
        window.findChild<QPushButton*>("playInstance")->click();
        QVERIFY(!window.findChild<InstanceWindow*>());
    }

    /// @brief Missing and filtered-out selections cannot trigger confirmation or deletion.
    void deleteInstanceRequiresVisibleSelection() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        auto* instances = window.findChild<QListWidget*>("instances");
        auto* selected = instances->currentItem();
        auto* deleteButton = window.findChild<QPushButton*>("deleteInstance");
        bool confirmationShown = false;
        QTimer modalGuard;
        connect(&modalGuard, &QTimer::timeout, &window, [&] {
            if (auto* confirmation =
                    qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                confirmationShown = true;
                confirmation->reject();
            }
        });
        modalGuard.start(0);
        instances->setCurrentItem(nullptr);
        deleteButton->click();
        QApplication::processEvents();
        QCOMPARE(instances->count(), 1);
        instances->setCurrentItem(selected);
        window.findChild<QLineEdit*>("instanceSearch")->setText("No matching instance");
        QVERIFY(selected->isHidden());
        deleteButton->click();
        QApplication::processEvents();
        QCOMPARE(instances->count(), 1);
        QVERIFY(!confirmationShown);
    }

    void navigateAndFilter() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.show();
        auto* instances = window.findChild<QListWidget*>("instances");
        auto* search = window.findChild<QLineEdit*>("instanceSearch");
        QVERIFY(instances && search);
        QCOMPARE(instances->count(), 1);
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QTest::qWait(40);
            QApplication::processEvents();
            QVERIFY(window.grab().save(screenshots + "/library.png"));
        }
        search->setText("does not exist");
        QVERIFY(instances->item(0)->isHidden());
        search->clear();
        QVERIFY(!instances->item(0)->isHidden());
        window.findChild<QPushButton*>("editInstance")->click();
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        QVERIFY(instanceWindow->isVisible());
        if (!screenshots.isEmpty()) {
            QTest::qWait(40);
            QApplication::processEvents();
            QVERIFY(instanceWindow->grab().save(screenshots + "/mods.png"));
        }
        instanceWindow->findChild<QPushButton*>("backToLibrary")->click();
        QVERIFY(!instanceWindow->isVisible());
    }

    /// @brief Shows the persistent ChickPix icon and label directly after Browse Nexus Mods.
    void farmPackToggleIsAvailableAndPersistent() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto configFile = temp.filePath("launcher.ini");
        LauncherConfig config(configFile);
        QVERIFY(config.saveFarmPackOpacityPercent(42));
        LauncherWindow window(configFile);
        window.show();
        QApplication::processEvents();
        auto* toggle = window.findChild<QPushButton*>("farmPackToggle");
        auto* overlay = window.findChild<QLabel*>("farmPackOverlay");
        const auto* toolbar = window.findChild<QLayout*>("libraryToolbar");
        const auto* browse = window.findChild<QPushButton*>("browseNexusMods");
        const auto* search = window.findChild<QLineEdit*>("instanceSearch");
        QVERIFY(toggle && toolbar && browse && search);
        QVERIFY(overlay);
        QCOMPARE(toggle->text(), QString(" ChickPix"));
        QCOMPARE(toggle->accessibleName(), QString("Toggle ChickPix artwork"));
        QCOMPARE(toggle->iconSize(), QSize(14, 14));
        const auto icon = toggle->icon().pixmap(toggle->iconSize()).toImage();
        QVERIFY(!icon.isNull());
        const auto mask = QBitmap::fromImage(icon.createAlphaMask(Qt::ThresholdDither));
        const QRegion artwork(mask);
        QCOMPARE(artwork.boundingRect().height(), toggle->iconSize().height());
        const int browseIndex = toolbar->indexOf(browse);
        QVERIFY(browseIndex >= 0);
        QCOMPARE(toolbar->indexOf(toggle), browseIndex + 1);
        QVERIFY(toggle->geometry().right() < search->geometry().left());
        QVERIFY(!window.findChild<QSlider*>("farmPackOpacity"));
        QVERIFY(!window.findChild<QLabel*>("farmPackOpacityLabel"));
        QVERIFY(toggle->isCheckable());
        QVERIFY(toggle->isEnabled());
        QVERIFY(toggle->isChecked());
        QCOMPARE(config.farmPackOpacityPercent(), 42);
        QVERIFY(!overlay->pixmap().isNull());
        QVERIFY(overlay->isVisible());
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/chickpix-library.png"));
        }

        toggle->click();
        QVERIFY(!toggle->isChecked());
        QVERIFY(!overlay->isVisible());
        QVERIFY(!config.farmPackEnabled());
        LauncherWindow reopened(configFile);
        QVERIFY(!reopened.findChild<QPushButton*>("farmPackToggle")->isChecked());

        toggle->click();
        QVERIFY(overlay->isVisible());
        QVERIFY(config.farmPackEnabled());
        QCOMPARE(config.farmPackOpacityPercent(), 42);
    }

    /// @brief Updates the library mode and emits one notification when the instance mode changes.
    void instanceWindowUpdatesLibraryMode() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        auto* item = window.findChild<QListWidget*>("instances")->currentItem();

        window.findChild<QPushButton*>("editInstance")->click();
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        QSignalSpy modeChanges(instanceWindow, &InstanceWindow::launchModeChanged);
        instanceWindow->findChild<QComboBox*>("launchMode")->setCurrentIndex(1);

        QCOMPARE(modeChanges.count(), 1);
        QCOMPARE(item->data(Qt::UserRole + 1).toBool(), true);
        QCOMPARE(item->text(), QString("Stardew Valley\nModded"));
    }

    void launcherSettingsOpensSeparateWindow() {
        QTemporaryDir temp;
        LauncherWindow window(temp.filePath("launcher.ini"));
        window.show();
        window.findChild<QListWidget*>("instances")->setCurrentRow(-1);

        auto* button = window.findChild<QPushButton*>("settings");
        QVERIFY(button);
        button->click();
        auto* settingsWindow = window.findChild<settings*>();
        QVERIFY(settingsWindow);
        QVERIFY(settingsWindow->isWindow());
        QVERIFY(settingsWindow->isVisible());
        QVERIFY(!window.findChild<InstanceWindow*>());
        auto* path = settingsWindow->findChild<QLineEdit*>("gameDirectoryValue");
        QVERIFY(path);
        QCOMPARE(path->text(), LauncherConfig(temp.filePath("launcher.ini")).gameDirectory());
        path->setText("unsaved edit");
        button->click();
        QCOMPARE(window.findChildren<settings*>().size(), 1);
        QCOMPARE(path->text(), QString("unsaved edit"));
        settingsWindow->findChild<QPushButton*>("backLibrary")->click();
        QVERIFY(!settingsWindow->isVisible());
        QVERIFY(window.isVisible());
        button->click();
        QCOMPARE(path->text(), LauncherConfig(temp.filePath("launcher.ini")).gameDirectory());
    }

    void smapiButtonOpensSmapiWindow() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        LauncherWindow window(config.filePath());

        auto* smapiButton = window.findChild<QPushButton*>("smapi");
        QVERIFY(smapiButton);
        smapiButton->click();
        auto* smapiWindow = window.findChild<SmapiWindow*>();
        QVERIFY(smapiWindow);
        QVERIFY(smapiWindow->isVisible());
        QCOMPARE(smapiWindow->windowTitle(), QString("SMAPI Settings"));
        QVERIFY(smapiWindow->findChild<QLabel*>("stateLabel")
                    ->text()
                    .contains("not installed", Qt::CaseInsensitive));
    }

    /// @brief Shows a valid installation in the SMAPI window and rechecks it on reopening.
    void smapiWindowDetectsSavedInstallation() {
        QTemporaryDir temp;
        const auto gameDirectory = temp.filePath("Stardew Valley");
#ifdef Q_OS_MACOS
        const auto executableDirectory = QDir(gameDirectory).filePath("Contents/MacOS");
#else
        const auto executableDirectory = gameDirectory;
#endif
        QVERIFY(SmapiTestFixtures::createSmapiFixture(executableDirectory, {4, 5, 2}, {4, 5, 2},
                                                      "{ /* SMAPI metadata */ \"Mods\": {} }"));
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(gameDirectory));
        LauncherWindow window(config.filePath());
        auto* button = window.findChild<QPushButton*>("smapi");
        QVERIFY(button);
        button->click();
        auto* smapiWindow = window.findChild<SmapiWindow*>();
        QVERIFY(smapiWindow);
        auto* status = smapiWindow->findChild<QLabel*>("stateLabel");
        QVERIFY(status);
        QCOMPARE(status->text(), QString("SMAPI installed\nVersion 4.5.2"));

        QVERIFY(QFile::remove(QDir(executableDirectory).filePath("StardewModdingAPI.dll")));
        smapiWindow->close();
        button->click();
        QVERIFY(status->text().contains("incomplete"));
        QVERIFY(status->text().contains("StardewModdingAPI.dll"));

        QVERIFY(SmapiTestFixtures::writeEmptyFile(
            QDir(executableDirectory).filePath("StardewModdingAPI.dll")));
        smapiWindow->close();
        button->click();
        QCOMPARE(status->text(), QString("SMAPI installed\nVersion 4.5.2"));
    }

    void missingExecutable() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        LauncherWindow window(config.filePath());
        bool warningShown = false;
        QTimer::singleShot(0, &window, [&warningShown] {
            if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                warningShown = warning->text().contains("Executable not found");
                warning->accept();
            }
        });
        for (auto* button : window.findChildren<QPushButton*>()) {
            if (button->text() == "▶  Play") button->click();
        }
        QVERIFY(warningShown);
    }

    /// @brief Rejects a library launch without SMAPI and records the error in its console.
    void moddedLibraryLaunchRequiresSmapi() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        LauncherWindow window(config.filePath());
        auto* item = window.findChild<QListWidget*>("instances")->currentItem();
        item->setData(Qt::UserRole + 1, true);

        bool warningShown = false;
        QTimer::singleShot(0, &window, [&warningShown] {
            if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                warningShown = warning->text().contains("SMAPI is not installed");
                warning->accept();
            }
        });
        for (auto* button : window.findChildren<QPushButton*>()) {
            if (button->text() == "▶  Play") button->click();
        }
        QVERIFY(warningShown);
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        auto* console = instanceWindow->findChild<LogWindow*>();
        QVERIFY(console);
        auto* logs = console->findChild<QTableWidget*>();
        QVERIFY(logs);
        QVERIFY(consoleText(logs).contains("SMAPI is not installed"));
    }

    /// @brief Rejects an instance launch without SMAPI and records the error in its console.
    void moddedInstanceLaunchRequiresSmapi() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        LauncherWindow window(config.filePath());
        window.findChild<QPushButton*>("editInstance")->click();
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        instanceWindow->findChild<QComboBox*>("launchMode")->setCurrentIndex(1);

        bool warningShown = false;
        QTimer::singleShot(0, instanceWindow, [&warningShown] {
            if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                warningShown = warning->text().contains("SMAPI is not installed");
                warning->accept();
            }
        });
        instanceWindow->findChild<QPushButton*>("playDetailInstance")->click();
        QVERIFY(warningShown);
        auto* console = instanceWindow->findChild<LogWindow*>();
        QVERIFY(console);
        auto* logs = console->findChild<QTableWidget*>();
        QVERIFY(logs);
        QVERIFY(consoleText(logs).contains("SMAPI is not installed"));
    }

    /// @brief Saves the shared game path, updates the instance, and records it in the log window.
    void saveSettings() {
        QTemporaryDir temp;
        const auto file = temp.filePath("launcher.ini");
        LauncherWindow window(file);
        window.findChild<QPushButton*>("editInstance")->click();
        auto* instanceWindow = window.findChild<InstanceWindow*>();
        QVERIFY(instanceWindow);
        instanceWindow->findChild<QListWidget*>("navigation")->setCurrentRow(2);
        auto* openSettings = instanceWindow->findChild<QPushButton*>("openSettings");
        QVERIFY(openSettings);
        openSettings->click();
        auto* settingsWindow = window.findChild<settings*>();
        QVERIFY(settingsWindow);
        QVERIFY(settingsWindow->isVisible());
        auto* path = settingsWindow->findChild<QLineEdit*>("gameDirectoryValue");
        QVERIFY(path);
        path->setText(temp.path());
        auto* save = settingsWindow->findChild<QPushButton*>("savePath");
        QVERIFY(save);
        save->click();
        QCOMPARE(LauncherConfig(file).gameDirectory(), temp.path());
        QVERIFY(instanceWindow->findChild<QLabel*>("pathStatus")->text().contains(temp.path()));
        auto* console = instanceWindow->findChild<LogWindow*>();
        QVERIFY(console);
        auto* logs = console->findChild<QTableWidget*>("logs");
        QVERIFY(logs);
        const auto savedMessage = "Saved game directory: " + temp.path();
        QCOMPARE(consoleText(logs).count(savedMessage), 1);
        auto* status = settingsWindow->findChild<QLabel*>("pathStatus");
        QVERIFY(status);
        QVERIFY(status->text().contains("Saved"));
        const auto screenshots = qEnvironmentVariable("PRISMATIC_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QTest::qWait(40);
            QVERIFY(settingsWindow->grab().save(screenshots + "/settings-window.png"));
        }
        settingsWindow->findChild<QPushButton*>("backLibrary")->click();
        QVERIFY(!instanceWindow->isVisible());
        LauncherWindow reopened(file);
        reopened.findChild<QPushButton*>("settings")->click();
        QCOMPARE(
            reopened.findChild<settings*>()->findChild<QLineEdit*>("gameDirectoryValue")->text(),
            temp.path());
    }

    /// @brief Places the game status below the directory field and shows the saved config path.
    void gameStatusAppearsBelowGameDirectory() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        settings window(&config);
        window.show();
        QCoreApplication::processEvents();

        auto* directory = window.findChild<QLineEdit*>("gameDirectoryValue");
        auto* status = window.findChild<QLabel*>("pathStatus");
        auto* save = window.findChild<QPushButton*>("savePath");
        QVERIFY(directory && status && save);
        QVERIFY(status->geometry().top() >= directory->geometry().bottom());
        QVERIFY(status->geometry().bottom() <= save->geometry().top());
        QVERIFY(status->font().pixelSize() < directory->font().pixelSize());
        QVERIFY(status->text().contains("Game folder exists. Play checks the selected executable."));
        QVERIFY(status->text().contains("Settings file: " + config.filePath()));
    }

    void invalidSettingsPathIsNotSaved_data() {
        QTest::addColumn<QString>("path");
        QTest::newRow("empty") << QString();
        QTest::newRow("blank") << QString("   ");
        QTest::newRow("relative") << QString("relative/game");
    }

    void invalidSettingsPathIsNotSaved() {
        QFETCH(QString, path);
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        QVERIFY(config.saveGameDirectory(temp.path()));
        settings settingsWindow(&config);
        settingsWindow.findChild<QLineEdit*>("gameDirectoryValue")->setText(path);
        settingsWindow.findChild<QPushButton*>("savePath")->click();
        QCOMPARE(config.gameDirectory(), temp.path());
        QVERIFY(settingsWindow.findChild<QLabel*>("pathStatus")->text().contains("absolute path"));
    }

    void settingsReportsUnwritableConfig() {
        QTemporaryDir temp;
        QFile blocker(temp.filePath("blocked"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        LauncherConfig config(temp.filePath("blocked/launcher.ini"));
        settings settingsWindow(&config);
        settingsWindow.findChild<QLineEdit*>("gameDirectoryValue")->setText(temp.path());
        settingsWindow.findChild<QPushButton*>("savePath")->click();
        QVERIFY(settingsWindow.findChild<QLabel*>("pathStatus")->text().contains("Could not save"));
        QVERIFY(!QFileInfo::exists(config.filePath()));
    }

    void browseSettingsDirectory() {
        QTemporaryDir temp;
        LauncherConfig config(temp.filePath("launcher.ini"));
        settings settingsWindow(&config);
        settingsWindow.show();
        bool dialogSeen = false;
        QTimer::singleShot(0, &settingsWindow, [&] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialogSeen = true;
                dialog->setDirectory(temp.path());
                dialog->selectFile(temp.path());
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
            }
        });
        settingsWindow.findChild<QPushButton*>("browseDirectory")->click();
        QVERIFY(dialogSeen);
        const auto selected = settingsWindow.findChild<QLineEdit*>("gameDirectoryValue")->text();
        QCOMPARE(QFileInfo(selected).canonicalFilePath(),
                 QFileInfo(temp.path()).canonicalFilePath());
        QVERIFY(!QFileInfo::exists(config.filePath()));
        QTimer::singleShot(0, &settingsWindow, [] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialog->reject();
            }
        });
        settingsWindow.findChild<QPushButton*>("browseDirectory")->click();
        QCOMPARE(settingsWindow.findChild<QLineEdit*>("gameDirectoryValue")->text(), selected);
    }
};

QTEST_MAIN(LauncherTests)
#include "LauncherTests.moc"
