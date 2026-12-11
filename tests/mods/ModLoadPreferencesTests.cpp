#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include "ModLoadPreferences.h"

namespace {
using namespace ModLoadPreferences;
const QString modId = QStringLiteral("Example.Target");
const QString configName = QStringLiteral("SMAPI-config.json");

/// @brief Writes the fixture bytes without performing newline conversion.
void writeFixture(const QString& path, const QByteArray& contents) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(contents), contents.size());
}

/// @brief Reads the stored bytes so preservation checks do not depend on the editor.
QByteArray storedBytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
}  // namespace

class ModLoadPreferencesTests : public QObject {
    Q_OBJECT

   private slots:
    /// @brief Changes only the chosen ID and preserves comments, other IDs, and nested settings.
    void editsOnlyTheTargetedArrays() {
        const QByteArray fixture =
            "{\n"
            "  // Keep this note.\n"
            "  \"mODsToLoAdE\\u0061rly\": [\n"
            "    \"Example.Keep\", /* keep next note */ \"EXAMPLE.Target\",\n"
            "    \"example.target\" // comment on former final value\n"
            "  ],\n"
            "  \"Extra\": {\"ModsToLoadLate\": [\"Example.Target\",], \"literal\": \"// not a "
            "comment\",},\n"
            "  \"ModsToLoadLate\": [\"Other.Keep\",],\n"
            "}";
        QTemporaryDir mods;
        QVERIFY(mods.isValid());
        const QString config = mods.filePath(configName);
        writeFixture(config, fixture);

        const auto before = read(mods.path(), modId);
        QVERIFY2(before.error.isEmpty(), qPrintable(before.error));
        QVERIFY(before.local.early);
        QVERIFY(!before.local.late);

        QCOMPARE(write(mods.path(), modId, Preference::Late), QString{});
        const QByteArray edited = storedBytes(config);
        QByteArray expected = fixture;
        expected.replace("\"EXAMPLE.Target\",", "");
        expected.replace("\"example.target\"", "");
        expected.replace("\"Other.Keep\",", "\"Other.Keep\", \"Example.Target\",");
        QCOMPARE(edited, expected);

        const auto snapshot = load(mods.path());
        QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
        QVERIFY(!snapshot.forMod(modId).local.early);
        QVERIFY(snapshot.forMod(modId).local.late);
        QVERIFY(snapshot.forMod(QStringLiteral("example.KEEP")).local.early);
        QVERIFY(snapshot.forMod(QStringLiteral("Other.Keep")).local.late);
        QCOMPARE(write(mods.path(), modId, Preference::Late), QString{});
        QCOMPARE(storedBytes(config), edited);

        QCOMPARE(write(mods.path(), modId, Preference::Default), QString{});
        const auto reset = read(mods.path(), modId);
        QVERIFY2(reset.error.isEmpty(), qPrintable(reset.error));
        QVERIFY(!reset.local.early);
        QVERIFY(!reset.local.late);
        QVERIFY(storedBytes(config).contains("// comment on former final value"));
    }

    /// @brief Checks missing-file creation rules and isolates the same ID in different instances.
    void createsOnlyNonDefaultAndIsolatesInstances() {
        QTemporaryDir first;
        QTemporaryDir second;
        QVERIFY(first.isValid());
        QVERIFY(second.isValid());

        const auto initial = read(first.path(), modId);
        QVERIFY2(initial.error.isEmpty(), qPrintable(initial.error));
        QVERIFY(!initial.local.early && !initial.local.late);
        QCOMPARE(write(first.path(), modId, Preference::Default), QString{});
        QVERIFY(!QFileInfo::exists(first.filePath(configName)));

        QCOMPARE(write(first.path(), modId, Preference::Early), QString{});
        const auto firstPreference = read(first.path(), modId);
        QVERIFY2(firstPreference.error.isEmpty(), qPrintable(firstPreference.error));
        QVERIFY(firstPreference.local.early);
        QVERIFY(!QFileInfo::exists(second.filePath(configName)));

        const QString secondConfig = second.filePath(configName);
        const QByteArray customSettings = "{/* root note */\"Other\": 2,}";
        writeFixture(secondConfig, customSettings);
        const QByteArray firstBytes = storedBytes(first.filePath(configName));
        QCOMPARE(write(second.path(), modId, Preference::Late), QString{});
        const auto secondPreference = read(second.path(), modId);
        QVERIFY2(secondPreference.error.isEmpty(), qPrintable(secondPreference.error));
        QVERIFY(secondPreference.local.late);
        QVERIFY(storedBytes(secondConfig).contains("/* root note */\"Other\": 2,}"));
        QCOMPARE(storedBytes(first.filePath(configName)), firstBytes);
    }

    /// @brief Keeps inherited collection entries even when a local preference conflicts or is
    /// reset.
    void reportsInheritedAndLocalMembershipIndependently() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString mods = root.filePath(QStringLiteral("Instance/Mods"));
        const QString sharedConfig =
            root.filePath(QStringLiteral("Game/smapi-internal/config.user.json"));
        const QByteArray sharedBytes =
            R"({"ModsToLoadEarly":["EXAMPLE.TARGET"],"ModsToLoadLate":["Other.Mod"]})";
        writeFixture(sharedConfig, sharedBytes);
        QVERIFY(QDir().mkpath(mods));

        QCOMPARE(write(mods, modId, Preference::Late), QString{});
        const auto snapshot = load(mods, sharedConfig);
        QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
        const auto result = snapshot.forMod(modId);
        QVERIFY(result.local.late);
        QVERIFY(!result.local.early);
        QVERIFY(result.inherited.early);
        QVERIFY(!result.inherited.late);
        QVERIFY(snapshot.forMod(QStringLiteral("other.mod")).inherited.late);

        QCOMPARE(write(mods, modId, Preference::Default), QString{});
        const auto reset = read(mods, modId, sharedConfig);
        QVERIFY2(reset.error.isEmpty(), qPrintable(reset.error));
        QVERIFY(!reset.local.late);
        QVERIFY(reset.inherited.early);
        QCOMPARE(storedBytes(sharedConfig), sharedBytes);
    }

    /// @brief Unions both inherited layers case-insensitively without changing local or shared
    /// files.
    void mergesBaseAndSharedMemberships() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString mods = root.filePath(QStringLiteral("Instance/Mods"));
        const QString base = root.filePath(QStringLiteral("Game/smapi-internal/config.json"));
        const QString shared =
            root.filePath(QStringLiteral("Game/smapi-internal/config.user.json"));
        const QByteArray baseBytes = R"({"ModsToLoadEarly":["example.target","Base.Only"]})";
        const QByteArray sharedBytes = R"({"ModsToLoadLate":["EXAMPLE.TARGET","Shared.Only"]})";
        writeFixture(base, baseBytes);
        writeFixture(shared, sharedBytes);
        QVERIFY(QDir().mkpath(mods));

        const auto snapshot = load(mods, shared, base);
        QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
        const auto target = snapshot.forMod(modId);
        QVERIFY(target.inherited.early);
        QVERIFY(target.inherited.late);
        QVERIFY(!target.local.early && !target.local.late);
        QVERIFY(snapshot.forMod(QStringLiteral("base.only")).inherited.early);
        QVERIFY(snapshot.forMod(QStringLiteral("shared.only")).inherited.late);
        QCOMPARE(storedBytes(base), baseBytes);
        QCOMPARE(storedBytes(shared), sharedBytes);
        QVERIFY(!QFileInfo::exists(QDir(mods).filePath(configName)));
    }

    /// @brief Reports the malformed inherited layer's path without changing either config.
    void rejectsMalformedInheritedLayer() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString base = root.filePath(QStringLiteral("base.json"));
        const QString shared = root.filePath(QStringLiteral("user.json"));
        const QByteArray malformed = R"({"ModsToLoadEarly":false})";
        const QByteArray valid = R"({"ModsToLoadLate":["Example.Target"]})";

        writeFixture(base, malformed);
        writeFixture(shared, valid);
        const auto badBase = load(root.path(), shared, base);
        QVERIFY(badBase.error.contains(QDir::toNativeSeparators(base)));
        QCOMPARE(badBase.forMod(modId).error, badBase.error);
        QCOMPARE(storedBytes(base), malformed);
        QCOMPARE(storedBytes(shared), valid);

        writeFixture(base, valid);
        writeFixture(shared, malformed);
        const auto badShared = load(root.path(), shared, base);
        QVERIFY(badShared.error.contains(QDir::toNativeSeparators(shared)));
        QCOMPARE(badShared.forMod(modId).error, badShared.error);
        QCOMPARE(storedBytes(base), valid);
        QCOMPARE(storedBytes(shared), malformed);
    }

    /// @brief Supplies invalid configurations that must be rejected without rewriting them.
    void rejectsInvalidConfigurations_data() {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("empty") << QByteArray{};
        QTest::newRow("non-object") << QByteArray("[]");
        QTest::newRow("unterminated comment") << QByteArray("{ /*");
        QTest::newRow("malformed-comma") << QByteArray("{\"ModsToLoadEarly\":[,]}");
        QTest::newRow("wrong-type") << QByteArray("{\"ModsToLoadEarly\":\"Example.Target\"}");
        QTest::newRow("null") << QByteArray("{\"ModsToLoadEarly\":null}");
        QTest::newRow("invalid-entry") << QByteArray("{\"ModsToLoadEarly\":[true]}");
        QTest::newRow("ambiguous-key")
            << QByteArray(R"({"ModsToLoadEarly":[],"modstoloade\u0061rly":[]})");
        QTest::newRow("duplicate-key-different-types")
            << QByteArray(R"({"ModsToLoadEarly":42,"ModsToLoadEarly":["Example.Target","Other"]})");
        QTest::newRow("excessive-nesting")
            << (QByteArray("{\"Other\":") + QByteArray(64, '[') + "0" + QByteArray(64, ']') + "}");
        QTest::newRow("incomplete-utf8-in-comment") << QByteArray("{ } // \xc2");
        QTest::newRow("excessive-bytes") << QByteArray(1024 * 1024 + 1, ' ');
    }

    /// @brief Fails read and write without replacing a malformed or ambiguous configuration.
    void rejectsInvalidConfigurations() {
        QFETCH(QByteArray, contents);
        QTemporaryDir mods;
        QVERIFY(mods.isValid());
        const QString config = mods.filePath(configName);
        writeFixture(config, contents);
        QVERIFY(!read(mods.path(), modId).error.isEmpty());
        QVERIFY(!write(mods.path(), modId, Preference::Early).isEmpty());
        QVERIFY(QFileInfo::exists(config));
        QCOMPARE(storedBytes(config), contents);
    }

    /// @brief Rejects a linked config and leaves its target untouched.
    void rejectsLinkedConfiguration() {
#ifdef Q_OS_WIN
        QSKIP("QFile::link creates a shortcut rather than a filesystem symlink on Windows.");
#else
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString mods = temp.filePath(QStringLiteral("Mods"));
        QVERIFY(QDir().mkpath(mods));
        const QString target = temp.filePath(QStringLiteral("outside.json"));
        writeFixture(target, "{}");
        const QString config = QDir(mods).filePath(configName);
        QVERIFY(QFile::link(target, config));
        QVERIFY(!read(mods, modId).error.isEmpty());
        QVERIFY(!write(mods, modId, Preference::Early).isEmpty());
        QVERIFY(QFileInfo(config).isSymLink());
        QCOMPARE(storedBytes(target), QByteArray("{}"));
#endif
    }

    /// @brief Leaves readable config bytes unchanged when atomic replacement cannot start.
    void failedAtomicSaveLeavesOriginalBytes() {
#ifdef Q_OS_WIN
        QSKIP("This fixture exercises Unix directory permissions.");
#else
        QTemporaryDir mods;
        QVERIFY(mods.isValid());
        const QString config = mods.filePath(configName);
        const QByteArray original = "{ /* original */ }";
        writeFixture(config, original);
        const auto permissions = QFile::permissions(mods.path());
        QVERIFY(QFile::setPermissions(mods.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const bool canWrite = QFileInfo(mods.path()).isWritable();
        const QString error = canWrite ? QString{} : write(mods.path(), modId, Preference::Early);
        QVERIFY(QFile::setPermissions(mods.path(), permissions));
        if (canWrite)
            QSKIP("The test process can write through the restricted directory permissions.");
        QVERIFY(!error.isEmpty());
        QCOMPARE(storedBytes(config), original);
#endif
    }
};

QTEST_APPLESS_MAIN(ModLoadPreferencesTests)
#include "ModLoadPreferencesTests.moc"
