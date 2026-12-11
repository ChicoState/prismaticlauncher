#include <archive.h>
#include <archive_entry.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>

#include "ModDependencies.h"
#include "ModInstaller.h"

namespace {
void writeFile(const QString& path, const QByteArray& data) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

void makeMod(const QString& path, const QString& id = "Test.Mod", bool pack = false) {
    QJsonObject manifest{{"Name", "Test mod"},
                         {"Author", "Test"},
                         {"Version", "1.0.0"},
                         {"Description", "Fixture"},
                         {"UniqueID", id}};
    if (pack)
        manifest["ContentPackFor"] = QJsonObject{{"UniqueID", "Pathoschild.ContentPatcher"}};
    else
        manifest["EntryDll"] = "Test.dll";
    writeFile(path + "/manifest.json", QJsonDocument(manifest).toJson());
    writeFile(path + (pack ? "/content.json" : "/Test.dll"), "fixture");
    writeFile(path + "/assets/sprite.png", "asset bytes");
}

QByteArray manifestBytes(const QString& directory) {
    QFile file(directory + "/manifest.json");
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

/// @brief Checks that a fixture file exists and contains the expected bytes.
void verifyFileContents(const QString& path, const QByteArray& expected) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
    QCOMPARE(file.readAll(), expected);
}

/// @brief Creates an in-memory manifest row for dependency graph tests.
InstalledMod dependencyFixture(const QString& id, const QList<ModDependency>& dependencies = {},
                               bool enabled = true) {
    InstalledMod mod;
    mod.uniqueId = id;
    mod.version = QStringLiteral("1.0");
    mod.enabled = enabled;
    mod.dependencies = dependencies;
    return mod;
}

void makeArchive(const QString& path, const QList<QPair<QString, QByteArray>>& files,
                 const QString& link = {}) {
    auto* writer = archive_write_new();
    if (path.endsWith(".7z"))
        QCOMPARE(archive_write_set_format_7zip(writer), ARCHIVE_OK);
    else
        QCOMPARE(archive_write_set_format_zip(writer), ARCHIVE_OK);
    QCOMPARE(archive_write_open_filename(writer, QFile::encodeName(path).constData()), ARCHIVE_OK);
    for (const auto& [name, data] : files) {
        auto* entry = archive_entry_new();
        archive_entry_set_pathname_utf8(entry, name.toUtf8().constData());
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_size(entry, data.size());
        QCOMPARE(archive_write_header(writer, entry), ARCHIVE_OK);
        QCOMPARE(archive_write_data(writer, data.constData(), data.size()), data.size());
        archive_entry_free(entry);
    }
    if (!link.isEmpty()) {
        auto* entry = archive_entry_new();
        archive_entry_set_pathname(entry, "Mod/link");
        archive_entry_set_filetype(entry, AE_IFLNK);
        archive_entry_set_symlink_utf8(entry, link.toUtf8().constData());
        archive_entry_set_size(entry, 0);
        QCOMPARE(archive_write_header(writer, entry), ARCHIVE_OK);
        archive_entry_free(entry);
    }
    QCOMPARE(archive_write_close(writer), ARCHIVE_OK);
    QCOMPARE(archive_write_free(writer), ARCHIVE_OK);
}

QString makeGame(QTemporaryDir& temp) {
    const auto game = temp.filePath("Game with spaces");
    writeFile(game + "/StardewValley.dll", "fixture");
    return game;
}
}  // namespace

class ModInstallerTests : public QObject {
    Q_OBJECT
   private slots:
    /// @brief Lists active and parked mods together without reading the shared game's mods.
    void listsEnabledAndDisabledModsForExplicitInstance() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto active = mods + "/Active";
        const auto disabled = temp.filePath("Instance/DisabledMods/Visuals/Parked");
        makeMod(game + "/Mods/Shared", "Test.Shared");
        makeMod(active, "Test.Active");
        makeMod(disabled, "Test.Parked");

        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 2);

        const auto activeMod =
            std::ranges::find(listing.mods, QStringLiteral("Test.Active"), &InstalledMod::uniqueId);
        QVERIFY(activeMod != listing.mods.end());
        QVERIFY(activeMod->enabled);
        QCOMPARE(activeMod->directory, active);

        const auto parkedMod =
            std::ranges::find(listing.mods, QStringLiteral("Test.Parked"), &InstalledMod::uniqueId);
        QVERIFY(parkedMod != listing.mods.end());
        QVERIFY(!parkedMod->enabled);
        QCOMPARE(parkedMod->directory, disabled);
    }

    /// @brief Moves a nested mod intact in both directions without changing another instance.
    void roundTripsNestedModIndependentlyOfAnotherInstance() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto firstMods = temp.filePath("First Instance/Mods");
        const auto secondMods = temp.filePath("Second Instance/Mods");
        const auto relativeMod = QStringLiteral("Visuals/Portraits");
        const auto firstActive = firstMods + '/' + relativeMod;
        const auto secondActive = secondMods + '/' + relativeMod;
        const auto firstDisabled = temp.filePath("First Instance/DisabledMods/") + relativeMod;
        const auto secondDisabled = temp.filePath("Second Instance/DisabledMods/") + relativeMod;
        makeMod(firstActive);
        makeMod(secondActive);
        const QByteArray configBytes("{\"theme\": \"one\"}\n");
        const QByteArray otherConfigBytes("{\"theme\": \"two\"}\n");
        const auto configPath = QStringLiteral("/config.json");
        writeFile(firstActive + configPath, configBytes);
        writeFile(secondActive + configPath, otherConfigBytes);
        const auto originalManifest = manifestBytes(firstActive);
        QVERIFY(!originalManifest.isEmpty());

        const auto before = ModInstaller::installed(game, firstMods);
        QVERIFY2(before.succeeded(), qPrintable(before.error));
        QCOMPARE(before.mods.size(), 1);
        QVERIFY(before.mods.first().enabled);
        const auto disable = ModInstaller::setEnabled(game, firstMods, before.mods.first(), false);
        QVERIFY2(disable.succeeded(), qPrintable(disable.error));
        QVERIFY(!QFileInfo::exists(firstActive));
        QCOMPARE(manifestBytes(firstDisabled), originalManifest);
        verifyFileContents(firstDisabled + "/assets/sprite.png", "asset bytes");

        const auto parked = ModInstaller::installed(game, firstMods);
        QVERIFY2(parked.succeeded(), qPrintable(parked.error));
        QCOMPARE(parked.mods.size(), 1);
        QCOMPARE(parked.mods.first().uniqueId, before.mods.first().uniqueId);
        QCOMPARE(parked.mods.first().directory, firstDisabled);
        QVERIFY(!parked.mods.first().enabled);
        const auto repeat = ModInstaller::setEnabled(game, firstMods, parked.mods.first(), false);
        QVERIFY2(repeat.succeeded(), qPrintable(repeat.error));
        QVERIFY(!QFileInfo::exists(firstActive));
        verifyFileContents(firstDisabled + configPath, configBytes);

        const auto other = ModInstaller::installed(game, secondMods);
        QVERIFY2(other.succeeded(), qPrintable(other.error));
        QCOMPARE(other.mods.size(), 1);
        QCOMPARE(other.mods.first().uniqueId, parked.mods.first().uniqueId);
        QCOMPARE(other.mods.first().directory, secondActive);
        QVERIFY(other.mods.first().enabled);
        QVERIFY(!QFileInfo::exists(secondDisabled));
        verifyFileContents(secondActive + configPath, otherConfigBytes);

        const auto restore = ModInstaller::setEnabled(game, firstMods, parked.mods.first(), true);
        QVERIFY2(restore.succeeded(), qPrintable(restore.error));
        QVERIFY(!QFileInfo::exists(firstDisabled));
        const auto restored = ModInstaller::installed(game, firstMods);
        QVERIFY2(restored.succeeded(), qPrintable(restored.error));
        QCOMPARE(restored.mods.size(), 1);
        QCOMPARE(restored.mods.first().directory, firstActive);
        QVERIFY(restored.mods.first().enabled);
        QCOMPARE(manifestBytes(firstActive), originalManifest);
        verifyFileContents(firstActive + "/assets/sprite.png", "asset bytes");
        verifyFileContents(firstActive + configPath, configBytes);
    }

    /// @brief Exercises empty and populated destinations in both directions.
    void refusesToOverwriteToggleDestination_data() {
        QTest::addColumn<bool>("enable");
        QTest::addColumn<bool>("emptyDestination");
        QTest::newRow("disable-into-empty") << false << true;
        QTest::newRow("disable-into-populated") << false << false;
        QTest::newRow("restore-into-empty") << true << true;
        QTest::newRow("restore-into-populated") << true << false;
    }

    /// @brief Leaves both directories untouched when the mirror destination already exists.
    void refusesToOverwriteToggleDestination() {
        QFETCH(bool, enable);
        QFETCH(bool, emptyDestination);
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto active = mods + "/Visuals/Portraits";
        const auto disabled = temp.filePath("Instance/DisabledMods/Visuals/Portraits");
        const auto source = enable ? disabled : active;
        const auto destination = enable ? active : disabled;
        makeMod(source);
        const auto originalManifest = manifestBytes(source);
        QVERIFY(!originalManifest.isEmpty());

        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        QCOMPARE(listing.mods.first().enabled, !enable);
        QVERIFY(QDir().mkpath(destination));
        const auto destinationFile = destination + "/keep.txt";
        if (!emptyDestination) {
            writeFile(destinationFile, "existing destination bytes");
        }

        const auto result = ModInstaller::setEnabled(game, mods, listing.mods.first(), enable);
        QVERIFY(!result.succeeded());
        QCOMPARE(manifestBytes(source), originalManifest);
        QVERIFY(QFileInfo::exists(source + "/assets/sprite.png"));
        const QDir destinationDirectory(destination);
        QVERIFY(destinationDirectory.exists());
        const auto entries =
            destinationDirectory.entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        if (emptyDestination) {
            QVERIFY(entries.isEmpty());
        } else {
            QCOMPARE(entries, QStringList{"keep.txt"});
            verifyFileContents(destinationFile, "existing destination bytes");
        }
    }

    /// @brief Exercises a disabled mod's ID and reserved active path independently.
    void rejectsDuplicateInstallWhileDisabled_data() {
        QTest::addColumn<QString>("sourceFolder");
        QTest::addColumn<QString>("sourceId");
        QTest::newRow("case-insensitive-id")
            << QStringLiteral("DifferentFolder") << QStringLiteral("test.parked");
        QTest::newRow("reserved-path") << QStringLiteral("Parked") << QStringLiteral("Test.New");
    }

    /// @brief Rejects reinstalling a reserved ID or path without disturbing the parked mod.
    void rejectsDuplicateInstallWhileDisabled() {
        QFETCH(QString, sourceFolder);
        QFETCH(QString, sourceId);
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto parked = temp.filePath("Instance/DisabledMods/Parked");
        const auto source = temp.filePath("Downloads/") + sourceFolder;
        // Start with a parked mod on disk so this test does not depend on the toggle operation.
        makeMod(parked, "Test.Parked");
        const auto originalManifest = manifestBytes(parked);
        QVERIFY(!originalManifest.isEmpty());
        makeMod(source, sourceId);

        const auto result = ModInstaller::install({source}, game, mods);
        QVERIFY(!result.succeeded());
        QVERIFY(!QFileInfo::exists(mods + '/' + sourceFolder));
        QCOMPARE(manifestBytes(parked), originalManifest);
        QVERIFY(QFileInfo::exists(parked + "/assets/sprite.png"));
    }

    /// @brief Finds mixed-case manifests in both roots and reserves a disabled mod's ID.
    void discoversMixedCaseManifestsAndReservesTheirIds() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto active = mods + "/Live";
        const auto disabled = temp.filePath("Instance/DisabledMods/Parked");
        for (const auto& directory : {active, disabled}) {
            const auto id = QFileInfo(directory).fileName();
            makeMod(directory, id);
            const auto data = manifestBytes(directory);
            QVERIFY(!data.isEmpty());
            QVERIFY(QFile::remove(directory + "/manifest.json"));
            writeFile(directory + "/Manifest.JSON", data);
        }

        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 2);
        const auto parked = std::ranges::find(listing.mods, false, &InstalledMod::enabled);
        QVERIFY(parked != listing.mods.end());
        QCOMPARE(parked->uniqueId, "Parked");

        const auto duplicate = temp.filePath("Downloads/Copy");
        makeMod(duplicate, "parked");
        const auto result = ModInstaller::install({duplicate}, game, mods);
        QVERIFY(!result.succeeded());
        QVERIFY(result.error.contains("already installed"));
        QVERIFY(!QFileInfo::exists(mods + "/Copy"));
    }

    /// @brief Resolves a loose payload selection to its mixed-case manifest before installing it.
    void resolvesSourceFolderWithMixedCaseManifest() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("Download");
        makeMod(source);
        const auto data = manifestBytes(source);
        QVERIFY(!data.isEmpty());
        QVERIFY(QFile::remove(source + "/manifest.json"));
        writeFile(source + "/MANIFEST.JSON", data);

        const auto result = ModInstaller::install({source + "/assets/sprite.png"}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        verifyFileContents(game + "/Mods/Download/MANIFEST.JSON", data);
    }

    /// @brief Refuses to restore a nested mod into a wrapper that now has a mixed-case manifest.
    void refusesRestoreIntoMixedCaseManifestWrapper() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto parked = temp.filePath("Instance/DisabledMods/Visuals/Portraits");
        makeMod(parked, "Test.Portraits");
        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        const auto wrapper = mods + "/Visuals";
        makeMod(wrapper, "Test.Wrapper");
        const auto wrapperManifest = manifestBytes(wrapper);
        QVERIFY(!wrapperManifest.isEmpty());
        QVERIFY(QFile::remove(wrapper + "/manifest.json"));
        writeFile(wrapper + "/Manifest.JSON", wrapperManifest);

        const auto restore = ModInstaller::setEnabled(game, mods, listing.mods.first(), true);
        QVERIFY(!restore.succeeded());
        QVERIFY(restore.error.contains("wrapper"));
        verifyFileContents(wrapper + "/Manifest.JSON", wrapperManifest);
        QVERIFY(QFileInfo::exists(parked + "/manifest.json"));
        QVERIFY(!QFileInfo::exists(wrapper + "/Portraits"));
    }

    /// @brief Keeps healthy rows visible but blocks changes when ambiguity could hide a duplicate.
    void reportsAmbiguousManifestNames() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto ambiguous = mods + "/Ambiguous";
        makeMod(ambiguous, "Test.Healthy");
        if (QFileInfo::exists(ambiguous + "/MANIFEST.JSON"))
            QSKIP("This filesystem cannot store case-distinct manifest names.");
        writeFile(ambiguous + "/MANIFEST.JSON", manifestBytes(ambiguous));
        makeMod(ambiguous + "/Nested", "Test.Nested");
        makeMod(mods + "/Healthy", "Test.Healthy");

        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        QCOMPARE(listing.mods.first().uniqueId, "Test.Healthy");
        QCOMPARE(listing.warnings.size(), 1);
        QVERIFY(listing.warnings.first().contains("ambiguous", Qt::CaseInsensitive));
        QVERIFY(listing.warnings.first().contains(ambiguous));

        const auto toggle = ModInstaller::setEnabled(game, mods, listing.mods.first(), false);
        QVERIFY(!toggle.succeeded());
        QVERIFY(toggle.error.contains(ambiguous));
        QVERIFY(QFileInfo::exists(mods + "/Healthy/manifest.json"));
        QVERIFY(!QFileInfo::exists(temp.filePath("Instance/DisabledMods/Healthy")));

        const auto source = temp.filePath("Download");
        makeMod(source, "Test.New");
        QVERIFY(!ModInstaller::install({source}, game, mods).succeeded());
        QVERIFY(!QFileInfo::exists(mods + "/Download"));
    }

    /// @brief Rejects stale dependent confirmations and accepts the refreshed, normalized IDs.
    void rejectsChangedDependentsBeforeDisabling() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto framework = mods + "/Framework";
        const auto parked = temp.filePath("Instance/DisabledMods/Framework");
        makeMod(framework, "Pathoschild.ContentPatcher");
        const auto manifest = manifestBytes(framework);
        QVERIFY(!manifest.isEmpty());
        const auto listing = ModInstaller::installed(game, mods);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        const auto selected = listing.mods.first();

        makeMod(mods + "/NewPack", "Test.NewPack", true);
        const QStringList noDependents;
        const QStringList previousDependents{"Test.DeletedPack"};
        for (const auto& expected : {noDependents, previousDependents}) {
            const auto result = ModInstaller::setEnabled(game, mods, selected, false, &expected);
            QVERIFY(!result.succeeded());
            QVERIFY(result.error.contains("dependents", Qt::CaseInsensitive));
            QVERIFY(result.error.contains("refresh", Qt::CaseInsensitive));
            QCOMPARE(manifestBytes(framework), manifest);
            QVERIFY(!QFileInfo::exists(parked));
        }

        const QStringList confirmed{"TEST.NEWPACK", "test.newpack"};
        const auto result = ModInstaller::setEnabled(game, mods, selected, false, &confirmed);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(manifestBytes(parked), manifest);
        QVERIFY(!QFileInfo::exists(framework));
        QVERIFY(QFileInfo::exists(mods + "/NewPack/manifest.json"));
    }

    /// @brief Distinguishes missing, disabled and ambiguous required mods, ignoring absent
    /// optionals.
    void diagnosesUnresolvedDependencies() {
        const auto selected =
            dependencyFixture("Test.Selected", {{"Test.Missing", {}},
                                                {"TEST.DISABLED", {}},
                                                {"TEST.DUPLICATE", {}},
                                                {"Test.Available", {}},
                                                {"Test.NotInstalled", "1.0", false},
                                                {"Test.Disabled", "4.0", false}});
        const QList<InstalledMod> installed{selected,
                                            dependencyFixture("Test.Disabled", {}, false),
                                            dependencyFixture("Test.Duplicate"),
                                            dependencyFixture("test.duplicate"),
                                            dependencyFixture("test.available"),
                                            dependencyFixture("TEST.AVAILABLE", {}, false)};
        const auto issues = ModDependencies::diagnose(installed, selected);
        QCOMPARE(issues.size(), 3);
        QCOMPARE(issues.at(0).uniqueId, "Test.Missing");
        QCOMPARE(issues.at(0).kind, ModDependencyIssueKind::Missing);
        QCOMPARE(issues.at(1).uniqueId, "TEST.DISABLED");
        QCOMPARE(issues.at(1).kind, ModDependencyIssueKind::Disabled);
        QCOMPARE(issues.at(2).uniqueId, "TEST.DUPLICATE");
        QCOMPARE(issues.at(2).kind, ModDependencyIssueKind::Ambiguous);
    }

    /// @brief Supplies SMAPI-style versions for minimum checks on an installed optional dependency.
    void checksOptionalDependencyMinimums_data() {
        QTest::addColumn<QString>("actual");
        QTest::addColumn<QString>("minimum");
        QTest::addColumn<int>("issueCount");
        QTest::addColumn<ModDependencyIssueKind>("issueKind");
        using Kind = ModDependencyIssueKind;
        // Based on SMAPI 4.5.2's SemanticVersion precedence fixtures.
        // https://github.com/Pathoschild/SMAPI/blob/4.5.2/src/SMAPI.Tests/Utilities/SemanticVersionTests.cs
        QTest::newRow("short-and-build-metadata")
            << QStringLiteral("1.2+aaa") << QStringLiteral("1.2.0+zzz") << 0 << Kind::TooOld;
        QTest::newRow("hyphen-and-dot")
            << QStringLiteral("1.2-rc-2") << QStringLiteral("1.2.0-rc.2") << 0 << Kind::TooOld;
        QTest::newRow("numeric-prerelease")
            << QStringLiteral("1.2-rc.2") << QStringLiteral("1.2-rc.10") << 1 << Kind::TooOld;
        QTest::newRow("unofficial-lower-than-beta")
            << QStringLiteral("1.2-unofficial.99") << QStringLiteral("1.2-beta") << 1
            << Kind::TooOld;
        QTest::newRow("stable-newer-than-prerelease")
            << QStringLiteral("1.2.0") << QStringLiteral("1.2-rc.1") << 0 << Kind::TooOld;
        QTest::newRow("unsupported-installed-version")
            << QStringLiteral("v2.0") << QStringLiteral("1.2") << 1 << Kind::VersionUnknown;
        QTest::newRow("unsupported-minimum")
            << QStringLiteral("2.0") << QStringLiteral("latest") << 1 << Kind::VersionUnknown;
        QTest::newRow("overflowing-version-component")
            << QStringLiteral("2147483648.0") << QStringLiteral("1.2") << 1 << Kind::VersionUnknown;
    }

    /// @brief Checks installed optional minimums and reports unverified versions without guessing.
    void checksOptionalDependencyMinimums() {
        QFETCH(QString, actual);
        QFETCH(QString, minimum);
        QFETCH(int, issueCount);
        QFETCH(ModDependencyIssueKind, issueKind);
        const auto selected =
            dependencyFixture("Test.Selected", {{"test.optional", minimum, false}});
        auto optional = dependencyFixture("Test.Optional", {{"Test.OptionalRequirement", {}}});
        optional.version = actual;
        const auto issues = ModDependencies::diagnose({selected, optional}, selected);
        QCOMPARE(issues.size(), issueCount);
        if (issueCount == 0) return;
        QCOMPARE(issues.first().kind, issueKind);
        QCOMPARE(issues.first().uniqueId, "test.optional");
        QCOMPARE(issues.first().minimumVersion, minimum);
        QCOMPARE(issues.first().installedVersion, actual);
        QCOMPARE(issues.first().dependentId, selected.uniqueId);
    }

    /// @brief Reports transitive required failures and an ordering cycle through a present
    /// optional.
    void diagnosesTransitiveRequirementsAndCycles() {
        const auto selected = dependencyFixture("Test.Selected", {{"Test.Middle", {}}});
        const auto middle =
            dependencyFixture("Test.Middle", {{"Test.Missing", {}}, {"Test.Loop", {}, false}});
        const auto loop = dependencyFixture("Test.Loop", {{"test.selected", {}}});
        const auto issues = ModDependencies::diagnose({selected, middle, loop}, selected);
        QCOMPARE(issues.size(), 2);
        QCOMPARE(issues.first().uniqueId, "Test.Missing");
        QCOMPARE(issues.first().kind, ModDependencyIssueKind::Missing);
        QCOMPARE(issues.first().dependentId, "Test.Middle");
        QCOMPARE(issues.last().uniqueId, "test.selected");
        QCOMPARE(issues.last().kind, ModDependencyIssueKind::Cycle);
    }

    /// @brief Resolves parsed content pack requirements against the opened instance only.
    void diagnosesContentPackFrameworkPerInstance() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto firstMods = temp.filePath("First/Mods");
        const auto secondMods = temp.filePath("Second/Mods");
        makeMod(firstMods + "/Pack", "Test.Pack", true);
        makeMod(secondMods + "/Pack", "Test.Pack", true);
        makeMod(temp.filePath("First/DisabledMods/Framework"), "pathoschild.contentpatcher");
        makeMod(secondMods + "/Framework", "pathoschild.contentpatcher");

        const auto first = ModInstaller::installed(game, firstMods);
        const auto second = ModInstaller::installed(game, secondMods);
        QVERIFY2(first.succeeded(), qPrintable(first.error));
        QVERIFY2(second.succeeded(), qPrintable(second.error));
        const auto firstPack = std::ranges::find(first.mods, true, &InstalledMod::contentPack);
        const auto secondPack = std::ranges::find(second.mods, true, &InstalledMod::contentPack);
        QVERIFY(firstPack != first.mods.end());
        QVERIFY(secondPack != second.mods.end());
        const auto issues = ModDependencies::diagnose(first.mods, *firstPack);
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues.first().uniqueId, "Pathoschild.ContentPatcher");
        QCOMPARE(issues.first().kind, ModDependencyIssueKind::Disabled);
        QVERIFY(ModDependencies::diagnose(second.mods, *secondPack).isEmpty());
        const auto secondFramework =
            std::ranges::find(second.mods, false, &InstalledMod::contentPack);
        QVERIFY(secondFramework != second.mods.end());
        const auto dependents = ModDependencies::enabledDependents(second.mods, *secondFramework);
        QCOMPARE(dependents.size(), 1);
        QCOMPARE(dependents.first().directory, secondPack->directory);
        QVERIFY(ModDependencies::enabledDependents(first.mods, *secondFramework).isEmpty());
    }

    /// @brief Diagnoses parsed manifest edges, including default-required and explicit optional.
    void diagnosesManifestDependencyDeclarations() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto mods = temp.filePath("Instance/Mods");
        const auto selected = mods + "/Selected";
        makeMod(selected, "Test.Selected");
        auto manifest = QJsonDocument::fromJson(manifestBytes(selected)).object();
        manifest.insert("dEpEnDeNcIeS",
                        QJsonArray{
                            QJsonObject{{"uNiQuEiD", "TEST.REQUIRED"}},
                            QJsonObject{{"UniqueID", "Test.Optional"}, {"IsRequired", false}},
                            QJsonObject{{"UniqueID", "TEST.OLD"}, {"mInImUmVeRsIoN", "2.0"}},
                        });
        writeFile(selected + "/manifest.json", QJsonDocument(manifest).toJson());
        makeMod(mods + "/Old", "Test.Old");

        const auto inventory = ModInstaller::installed(game, mods);
        QVERIFY2(inventory.succeeded(), qPrintable(inventory.error));
        const auto row = std::ranges::find(inventory.mods, QStringLiteral("Test.Selected"),
                                           &InstalledMod::uniqueId);
        QVERIFY(row != inventory.mods.end());
        const auto issues = ModDependencies::diagnose(inventory.mods, *row);
        QCOMPARE(issues.size(), 2);
        QCOMPARE(issues.at(0).uniqueId, "TEST.REQUIRED");
        QCOMPARE(issues.at(0).kind, ModDependencyIssueKind::Missing);
        QCOMPARE(issues.at(1).uniqueId, "TEST.OLD");
        QCOMPARE(issues.at(1).kind, ModDependencyIssueKind::TooOld);
    }

    /// @brief Checks a long shared dependency path once without reporting a false cycle.
    void walksDeepSharedDependencyPaths() {
        constexpr int pathLength = 4096;
        const auto selected =
            dependencyFixture("Test.Selected", {{"Test.First", {}}, {"Test.Second", {}}});
        QList<InstalledMod> installed{selected, dependencyFixture("Test.First", {{"Test.0", {}}}),
                                      dependencyFixture("Test.Second", {{"Test.0", {}}})};
        for (int index = 0; index < pathLength; ++index) {
            installed.append(dependencyFixture(QStringLiteral("Test.%1").arg(index),
                                               {{QStringLiteral("Test.%1").arg(index + 1), {}}}));
        }
        const auto issues = ModDependencies::diagnose(installed, selected);
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues.first().kind, ModDependencyIssueKind::Missing);
        QCOMPARE(issues.first().uniqueId, QStringLiteral("Test.%1").arg(pathLength));
    }

    /// @brief Finds enabled dependents through required edges without cascading through optionals.
    void findsEnabledRequiredDependents() {
        const auto framework = dependencyFixture("Test.Framework", {{"Test.Top", {}}});
        const auto pack = dependencyFixture("Test.Pack", {{"test.framework", {}}});
        const auto top = dependencyFixture("Test.Top", {{"test.pack", {}}});
        const auto optional = dependencyFixture("Test.Optional", {{"Test.Framework", {}, false}});
        const auto disabled = dependencyFixture("Test.Disabled", {{"Test.Framework", {}}}, false);
        const auto viaDisabled = dependencyFixture("Test.ViaDisabled", {{"Test.Disabled", {}}});
        const QList<InstalledMod> installed{framework, pack, top, optional, disabled, viaDisabled};
        const auto dependents = ModDependencies::enabledDependents(installed, framework);
        QCOMPARE(dependents.size(), 2);
        QCOMPARE(dependents.at(0).uniqueId, "Test.Pack");
        QCOMPARE(dependents.at(1).uniqueId, "Test.Top");
        QVERIFY(ModDependencies::enabledDependents(installed, disabled).isEmpty());
    }

    void bundledSmapiManifestDoesNotBlockInstallation() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto console = game + "/Mods/ConsoleCommands";
        const QByteArray manifest = R"({
            "Name": "Console Commands",
            "Author": "SMAPI",
            "Version": "4.5.2",
            "Description": "Adds SMAPI console commands that let you manipulate the game.",
            "UniqueId": "SMAPI.ConsoleCommands",
            "EntryDll": "ConsoleCommands.dll",
            "MinimumApiVersion": "4.5.2"
        })";
        writeFile(console + "/manifest.json", manifest);
        writeFile(console + "/ConsoleCommands.dll", "fixture");
        const auto listing = ModInstaller::installed(game);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        QCOMPARE(listing.mods.first().uniqueId, "SMAPI.ConsoleCommands");

        makeMod(temp.filePath("NewMod"));
        const auto result = ModInstaller::install({temp.filePath("NewMod")}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QVERIFY(QFileInfo::exists(game + "/Mods/NewMod/Test.dll"));
        QCOMPARE(manifestBytes(console), manifest);

        makeMod(temp.filePath("Duplicate"), "SMAPI.ConsoleCommands");
        const auto duplicate = ModInstaller::install({temp.filePath("Duplicate")}, game);
        QVERIFY(!duplicate.succeeded());
        QVERIFY(duplicate.error.contains("already installed"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/Duplicate"));
    }

    void manifestFieldNamesAreCaseInsensitive_data() {
        QTest::addColumn<bool>("pack");
        QTest::newRow("code-mod") << false;
        QTest::newRow("content-pack") << true;
    }

    void manifestFieldNamesAreCaseInsensitive() {
        QFETCH(bool, pack);
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("MixedCase");
        makeMod(source, "Test.MixedCase", pack);
        const auto original = QJsonDocument::fromJson(manifestBytes(source)).object();
        QJsonObject lowercase;
        for (auto it = original.begin(); it != original.end(); ++it) {
            lowercase.insert(it.key().toLower(), it.value());
        }
        if (pack) {
            lowercase["contentpackfor"] = QJsonObject{{"uniqueId", "Pathoschild.ContentPatcher"}};
        }
        writeFile(source + "/manifest.json", QJsonDocument(lowercase).toJson());
        const auto result = ModInstaller::install({source}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.size(), 1);
        QCOMPARE(result.mods.first().uniqueId, "Test.MixedCase");
        const auto listing = ModInstaller::installed(game);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.first().uniqueId, "Test.MixedCase");
    }

    void installsCompleteFolderAndListsFromDisk() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("download/MyMod");
        makeMod(source);
        const auto result = ModInstaller::install({source}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.size(), 1);
        QVERIFY(QFileInfo::exists(game + "/Mods/MyMod/assets/sprite.png"));
        QVERIFY(QFileInfo::exists(source + "/Test.dll"));
        const auto listing = ModInstaller::installed(game);
        QVERIFY2(listing.succeeded(), qPrintable(listing.error));
        QCOMPARE(listing.mods.size(), 1);
        QCOMPARE(listing.mods.first().uniqueId, "Test.Mod");
    }

    void findsModsInsideDownloadWrappers() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("download-123-456/Mods");
        makeMod(source + "/Code", "Test.Code");
        makeMod(source + "/[CP] Pack", "Test.Pack", true);
        writeFile(source + "/README.txt", "ignored wrapper documentation");
        const auto result = ModInstaller::install({QFileInfo(source).absolutePath()}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.size(), 2);
        QVERIFY(QFileInfo::exists(game + "/Mods/[CP] Pack/content.json"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/README.txt"));
    }

    void individualFileResolvesItsModFolder() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("download/Pack");
        makeMod(source, "Test.Pack", true);
        const auto result = ModInstaller::install({source + "/assets/sprite.png"}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QVERIFY(QFileInfo::exists(game + "/Mods/Pack/manifest.json"));
        QVERIFY(QFileInfo::exists(game + "/Mods/Pack/content.json"));
    }

    void repeatedFilesFromOneModAreDeduplicated() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        const auto source = temp.filePath("download/Mod");
        makeMod(source);
        const auto result =
            ModInstaller::install({source + "/manifest.json", source + "/Test.dll"}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.size(), 1);
    }

    void rejectsDuplicateIdentityInDifferentFolderWithoutOverwriting() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(game + "/Mods/Group/AlreadyInstalled");
        const auto source = temp.filePath("download/DifferentName");
        makeMod(source);
        const auto result = ModInstaller::install({source}, game);
        QVERIFY(!result.succeeded());
        QVERIFY(result.error.contains("Test.Mod"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/DifferentName"));
        QVERIFY(QFileInfo::exists(game + "/Mods/Group/AlreadyInstalled/Test.dll"));
    }

    void validatesWholeBatchBeforeInstalling() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Good"));
        writeFile(temp.filePath("loose.xnb"), "not a SMAPI package");
        const auto result =
            ModInstaller::install({temp.filePath("Good"), temp.filePath("loose.xnb")}, game);
        QVERIFY(!result.succeeded());
        QVERIFY(!QFileInfo::exists(game + "/Mods/Good"));
    }

    void rejectsMissingEntryDll() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Broken"));
        QVERIFY(QFile::remove(temp.filePath("Broken/Test.dll")));
        const auto result = ModInstaller::install({temp.filePath("Broken")}, game);
        QVERIFY(!result.succeeded());
        QVERIFY(!QFileInfo::exists(game + "/Mods/Broken"));
    }

    void rejectsInvalidGame() {
        QTemporaryDir temp;
        makeMod(temp.filePath("Mod"));
        const auto result = ModInstaller::install({temp.filePath("Mod")}, temp.path());
        QVERIFY(!result.succeeded());
        QVERIFY(!QFileInfo::exists(temp.filePath("Mods")));
    }

    void installsArchives_data() {
        QTest::addColumn<QString>("extension");
        QTest::addColumn<QString>("prefix");
        QTest::newRow("nexus-zip") << ".zip" << "download-123/Mod/";
        QTest::newRow("7zip") << ".7z" << "Mod/";
        QTest::newRow("root-manifest") << ".zip" << "";
        QTest::newRow("windows-separators") << ".zip" << "download\\Mod\\";
    }

    void installsArchives() {
        QFETCH(QString, extension);
        QFETCH(QString, prefix);
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Fixture"));
        const auto archive = temp.filePath("Nexus-123-1-0" + extension);
        makeArchive(archive, {{prefix + "manifest.json", manifestBytes(temp.filePath("Fixture"))},
                              {prefix + "Test.dll", "DLL"},
                              {prefix + "assets/sprite.png", "sprite"}});
        const auto result = ModInstaller::install({archive}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.size(), 1);
        const auto folder = prefix.isEmpty() ? "Test.Mod" : "Mod";
        QVERIFY(QFileInfo::exists(game + "/Mods/" + folder + "/assets/sprite.png"));
        QVERIFY(QFileInfo::exists(archive));
    }

    void rejectsUnsafeArchiveEntries_data() {
        QTest::addColumn<QString>("path");
        QTest::newRow("traversal") << "../outside.txt";
        QTest::newRow("absolute") << "/tmp/outside.txt";
        QTest::newRow("drive") << "C:/outside.txt";
        QTest::newRow("backslash-traversal") << "Mod\\..\\..\\outside.txt";
        QTest::newRow("windows-device") << "Mod/CON.txt";
        QTest::newRow("alternate-stream") << "Mod/file:stream";
    }

    void rejectsUnsafeArchiveEntries() {
        QFETCH(QString, path);
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Fixture"));
        makeArchive(temp.filePath("bad.zip"),
                    {{"Mod/manifest.json", manifestBytes(temp.filePath("Fixture"))},
                     {"Mod/Test.dll", "fixture"},
                     {path, "malicious"}});
        const auto result = ModInstaller::install({temp.filePath("bad.zip")}, game);
        QVERIFY(!result.succeeded());
        QVERIFY(!QFileInfo::exists(game + "/Mods/Mod"));
        QVERIFY(!QFileInfo::exists(temp.filePath("outside.txt")));
    }

    void rejectsArchiveLinksAndCaseCollisions() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Fixture"));
        const QList<QPair<QString, QByteArray>> files{
            {"Mod/manifest.json", manifestBytes(temp.filePath("Fixture"))},
            {"Mod/Test.dll", "fixture"}};
        makeArchive(temp.filePath("link.zip"), files, temp.path());
        QVERIFY(!ModInstaller::install({temp.filePath("link.zip")}, game).succeeded());
        auto conflicting = files;
        conflicting.append(QPair<QString, QByteArray>{"Mod/TEST.dll", "collision"});
        makeArchive(temp.filePath("case.zip"), conflicting);
        QVERIFY(!ModInstaller::install({temp.filePath("case.zip")}, game).succeeded());
        QVERIFY(!QFileInfo::exists(game + "/Mods/Mod"));
    }

    void rejectsCorruptArchive() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        writeFile(temp.filePath("corrupt.zip"), "not an archive");
        QVERIFY(!ModInstaller::install({temp.filePath("corrupt.zip")}, game).succeeded());
    }

    void rejectsLinkedSourceAndDestination() {
#ifdef Q_OS_UNIX
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Mod"));
        QVERIFY(QFile::link(temp.filePath("Mod/Test.dll"), temp.filePath("Mod/linked.dll")));
        QVERIFY(!ModInstaller::install({temp.filePath("Mod")}, game).succeeded());
        QVERIFY(QFile::remove(temp.filePath("Mod/linked.dll")));
        QVERIFY(QDir().mkdir(temp.filePath("Elsewhere")));
        QVERIFY(QFile::link(temp.filePath("Elsewhere"), game + "/Mods"));
        QVERIFY(!ModInstaller::install({temp.filePath("Mod")}, game).succeeded());
        QVERIFY(QDir(temp.filePath("Elsewhere")).isEmpty());
#endif
    }

    void resolvesMacBundleRoot() {
        QTemporaryDir temp;
        const auto game = temp.filePath("Stardew Valley.app");
        writeFile(game + "/Contents/MacOS/StardewValley.dll", "fixture");
        makeMod(temp.filePath("Mod"));
        const auto result = ModInstaller::install({temp.filePath("Mod")}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QVERIFY(QFileInfo::exists(game + "/Contents/MacOS/Mods/Mod/manifest.json"));
    }

    void rejectsCollidingFoldersAndBatchIdentities() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(game + "/Mods/Cozy", "Existing.Cozy");
        makeMod(temp.filePath("download/cozy"), "New.Cozy");
        QVERIFY(!ModInstaller::install({temp.filePath("download/cozy")}, game).succeeded());
        makeMod(temp.filePath("First"), "Same.Identity");
        makeMod(temp.filePath("Second"), "Same.Identity");
        QVERIFY(!ModInstaller::install({temp.filePath("First"), temp.filePath("Second")}, game)
                     .succeeded());
        QVERIFY(!QFileInfo::exists(game + "/Mods/First"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/Second"));
    }

    void rejectsOversizedFilesAndDeepFolders() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Big"));
        QFile big(temp.filePath("Big/large.bin"));
        QVERIFY(big.open(QIODevice::WriteOnly));
        QVERIFY(big.resize(513LL * 1024 * 1024));
        big.close();
        const auto oversized = ModInstaller::install({temp.filePath("Big")}, game);
        QVERIFY(!oversized.succeeded());
        QVERIFY(oversized.error.contains("512 MiB"));
        auto deep = temp.filePath("Deep");
        for (int i = 0; i < 66; ++i) deep += "/d";
        makeMod(deep);
        const auto nested = ModInstaller::install({temp.filePath("Deep")}, game);
        QVERIFY(!nested.succeeded());
        QVERIFY(nested.error.contains("64-level"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/Big"));
        QVERIFY(!QFileInfo::exists(game + "/Mods/Mod"));
        QVERIFY(
            QDir(game).entryList({".prismatic-install-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }

    void rejectsMalformedManifestAndAcceptsComments() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("Bad"));
        writeFile(temp.filePath("Bad/manifest.json"), "{broken json}");
        QVERIFY(!ModInstaller::install({temp.filePath("Bad")}, game).succeeded());
        makeMod(temp.filePath("Commented"));
        const auto original = manifestBytes(temp.filePath("Commented"));
        writeFile(temp.filePath("Commented/manifest.json"), "// Mod author comment\n" + original);
        const auto result = ModInstaller::install({temp.filePath("Commented")}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
    }

    void rejectsExcessiveManifestNesting() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("DeepJson"));
        QByteArray data = manifestBytes(temp.filePath("DeepJson"));
        const auto end = data.lastIndexOf('}');
        data.insert(end, ",\"Extra\":" + QByteArray(80, '[') + "0" + QByteArray(80, ']'));
        writeFile(temp.filePath("DeepJson/manifest.json"), data);
        const auto result = ModInstaller::install({temp.filePath("DeepJson")}, game);
        QVERIFY(!result.succeeded());
        QVERIFY(result.error.contains("nesting"));
    }

    void acceptsSmapiStyleTrailingCommasWithoutChangingStrings() {
        QTemporaryDir temp;
        const auto game = makeGame(temp);
        makeMod(temp.filePath("RelaxedJson"));
        writeFile(
            temp.filePath("RelaxedJson/manifest.json"),
            "{\"Name\":\"Literal ,} and ,] strings\", \"Author\":\"Test\", \"Version\":\"1.0.0\","
            "\"Description\":\"https://example.com/a//b\", \"UniqueID\":\"Test.Relaxed\","
            "\"EntryDll\":\"Test.dll\", \"UpdateKeys\":[\"Nexus:123\", /* comment */],}");
        const auto result = ModInstaller::install({temp.filePath("RelaxedJson")}, game);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.mods.first().name, "Literal ,} and ,] strings");
    }
};

QTEST_GUILESS_MAIN(ModInstallerTests)
#include "ModInstallerTests.moc"
