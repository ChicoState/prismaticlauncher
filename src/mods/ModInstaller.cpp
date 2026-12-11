#include "ModInstaller.h"

#include <archive.h>
#include <archive_entry.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <memory>
#include <nlohmann/json.hpp>

#include "ModDependencies.h"

namespace {
constexpr qint64 maxFileBytes = 512LL * 1024 * 1024;
constexpr qint64 maxTotalBytes = 2LL * 1024 * 1024 * 1024;
constexpr int maxEntries = 100000;
constexpr int maxDepth = 64;

[[noreturn]] void fail(const QString& message) { throw message; }

QString key(const QString& text) {
    return text.normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool safeName(const QString& name) {
    static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f])");
    static const QRegularExpression reserved(R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])($|\.))",
                                             QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && name != "." && name != ".." && !name.endsWith('.') &&
           !name.endsWith(' ') && !name.contains(invalid) && !reserved.match(name).hasMatch();
}

QString gameRoot(const QString& directory) {
    const auto bundle = QDir(directory).filePath("Contents/MacOS");
    return QDir(QFileInfo(bundle).isDir() ? bundle : directory).absolutePath();
}

/// @brief Requires an existing game folder containing a recognized Stardew Valley game file.
void validateGame(const QString& directory) {
    if (directory.isEmpty() || !QDir::isAbsolutePath(directory) || !QFileInfo(directory).isDir())
        fail("Choose an existing Stardew Valley game directory in Settings.");
    const QDir game(gameRoot(directory));
    const QStringList markers{"StardewValley.dll", "Stardew Valley.exe",    "StardewValley.exe",
                              "StardewValley",     "StardewModdingAPI.exe", "StardewModdingAPI"};
    if (std::none_of(markers.begin(), markers.end(), [&game](const QString& marker) {
            return QFileInfo(game.filePath(marker)).isFile();
        }))
        fail("This folder does not contain Stardew Valley. Choose the game directory in Settings.");
}

/// @brief Detects filesystem aliases that must not be traversed as instance data.
bool linked(const QFileInfo& info) { return info.isSymLink() || info.isJunction(); }

/// @brief Resolves a mods destination and rejects links, special files, or missing instance
/// parents.
QString destinationDirectory(const QString& gameDirectory, const QString& explicitDirectory) {
    const auto directory = explicitDirectory.isEmpty() ? ModInstaller::modsDirectory(gameDirectory)
                                                       : QDir::cleanPath(explicitDirectory);
    if (!QDir::isAbsolutePath(directory)) fail("The Mods destination must be an absolute path.");
    const QFileInfo mods(directory);
    if (linked(mods) || (mods.exists() && !mods.isDir()))
        fail("The Mods destination must be a regular directory, not a link or file.");
    if (!explicitDirectory.isEmpty()) {
        QDir ancestor = mods.absoluteDir();
        if (!ancestor.exists()) fail("The instance directory no longer exists.");
        do {
            if (linked(QFileInfo(ancestor.absolutePath())))
                fail("The instance destination cannot contain linked directories.");
        } while (ancestor.cdUp());
    }
    return directory;
}

struct Budget {
    int entries = 0;
    qint64 bytes = 0;
    /// @brief Rejects a folder beyond the supported traversal depth without consuming an entry.
    static void checkDepth(int depth) {
        if (depth > maxDepth) fail("The selection exceeds the 64-level folder limit.");
    }

    void entry(int depth) {
        if (++entries > maxEntries || depth > maxDepth)
            fail("The selection exceeds the 100,000-entry or 64-level folder limit.");
    }
    void data(qint64 count, qint64 fileBytes) {
        bytes += count;
        if (fileBytes > maxFileBytes || bytes > maxTotalBytes)
            fail("The selection exceeds the 512 MiB file or 2 GiB total size limit.");
    }
};

/// @brief Finds the one case-insensitive manifest in a folder and optionally returns its entries.
/// Counts all entries, including hidden and special files, before trusting the result.
QString findManifest(const QString& directory, Budget& budget, int depth,
                     QFileInfoList* entries = nullptr) {
    Budget::checkDepth(depth);
    const QFileInfo folder(directory);
    if (linked(folder)) fail("A mod folder cannot be a link: " + directory);
    if (!folder.exists()) return {};
    if (!folder.isDir() || !folder.isReadable()) fail("Cannot read mod folder: " + directory);

    QString manifestPath;
    QDirIterator listing(directory,
                         QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    while (listing.hasNext()) {
        budget.entry(depth);
        const auto entry = listing.nextFileInfo();
        if (entries) entries->append(entry);
        if (entry.fileName().compare(QStringLiteral("manifest.json"), Qt::CaseInsensitive) != 0)
            continue;
        if (!manifestPath.isEmpty())
            fail("Ambiguous manifest filenames; keep only one manifest.json in: " + directory);
        manifestPath = entry.filePath();
    }
    return manifestPath;
}

bool isArchive(const QFileInfo& info) {
    return info.isFile() && QStringList{"zip", "7z", "rar"}.contains(info.suffix().toLower());
}

void extractArchive(const QString& source, const QString& destination, Budget& budget) {
    using Reader = std::unique_ptr<archive, decltype(&archive_read_free)>;
    Reader reader(archive_read_new(), archive_read_free);
    if (!reader) fail("Cannot initialize archive reader.");
    // These formats handle their own compression. Outer filters can fall back to
    // spawning external tools, which a local mod import must never do.
    archive_read_support_filter_none(reader.get());
    archive_read_support_format_zip(reader.get());
    archive_read_support_format_7zip(reader.get());
    archive_read_support_format_rar(reader.get());
    archive_read_support_format_rar5(reader.get());
#ifdef Q_OS_WIN
    const auto opened =
        archive_read_open_filename_w(reader.get(), source.toStdWString().c_str(), 65536);
#else
    const auto opened =
        archive_read_open_filename(reader.get(), QFile::encodeName(source).constData(), 65536);
#endif
    if (opened != ARCHIVE_OK)
        fail("Cannot open archive; it may be corrupt or unsupported: " + source);
    QHash<QString, QString> spellings;
    QSet<QString> entries;
    archive_entry* entry = nullptr;
    int status = ARCHIVE_OK;
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK) {
        const auto* raw = archive_entry_pathname_utf8(entry);
        if (!raw) fail("Archive contains an unreadable filename.");
        auto path = QString::fromUtf8(raw);
        path.replace('\\', '/');
        if (path.startsWith('/')) fail("Archive contains an absolute path: " + path);
        auto parts = path.split('/', Qt::SkipEmptyParts);
        while (!parts.isEmpty() && parts.first() == ".") parts.removeFirst();
        budget.entry(static_cast<int>(parts.size()));
        if (parts.isEmpty()) {
            if (archive_entry_filetype(entry) == AE_IFDIR) continue;
            fail("Archive contains an empty filename.");
        }
        QString relative;
        for (const auto& part : parts) {
            if (!safeName(part)) fail("Archive contains an unsafe filename: " + path);
            if (!relative.isEmpty()) relative += '/';
            relative += part;
            const auto folded = key(relative);
            if (spellings.contains(folded) && spellings.value(folded) != relative)
                fail("Archive contains filenames that conflict across platforms: " + path);
            spellings.insert(folded, relative);
        }
        if (entries.contains(key(relative)))
            fail("Archive contains a duplicate entry: " + relative);
        entries.insert(key(relative));
        const auto type = archive_entry_filetype(entry);
        if (archive_entry_symlink(entry) || archive_entry_hardlink(entry) ||
            (type != AE_IFREG && type != AE_IFDIR))
            fail("Archive links and special files cannot be installed: " + relative);
        if (archive_entry_is_encrypted(entry) > 0) fail("Encrypted archives are not supported.");
        const auto target = QDir(destination).filePath(relative);
        if (type == AE_IFDIR) {
            if (!QDir().mkpath(target)) fail("Cannot create archive staging folder.");
            continue;
        }
        if (archive_entry_size(entry) > maxFileBytes)
            fail("An archive file exceeds the 512 MiB size limit.");
        if (!QDir().mkpath(QFileInfo(target).absolutePath()))
            fail("Cannot create archive staging folder.");
        QFile output(target);
        if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            fail("Cannot stage archive file: " + relative);
        std::array<char, 65536> buffer{};
        qint64 fileBytes = 0;
        la_ssize_t count = 0;
        while ((count = archive_read_data(reader.get(), buffer.data(), buffer.size())) > 0) {
            fileBytes += count;
            budget.data(count, fileBytes);
            if (output.write(buffer.data(), count) != count)
                fail("Cannot write archive staging file.");
        }
        if (count < 0) fail("Archive is corrupt or cannot be decoded: " + source);
        if (!output.flush()) fail("Cannot finish archive staging file.");
    }
    if (status != ARCHIVE_EOF || archive_read_close(reader.get()) != ARCHIVE_OK)
        fail("Archive is corrupt or cannot be fully read: " + source);
}

void copyTree(const QString& source, const QString& destination, Budget& budget, int depth = 0) {
    budget.entry(depth);
    const QFileInfo info(source);
    if (info.isSymLink() || (!info.isFile() && !info.isDir()))
        fail("Links and special files cannot be installed: " + source);
    if (!info.isReadable()) fail("Cannot read: " + source);
    if (info.isDir()) {
        if (!QDir().mkpath(destination)) fail("Cannot create staging folder: " + destination);
        QSet<QString> names;
        const auto entries = QDir(source).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot |
                                                        QDir::Hidden | QDir::System);
        for (const auto& child : entries) {
            const auto name = child.fileName();
            if (!safeName(name) || names.contains(key(name)))
                fail("Unsafe or conflicting filename: " + child.filePath());
            names.insert(key(name));
            copyTree(child.filePath(), QDir(destination).filePath(name), budget, depth + 1);
        }
        return;
    }
    if (info.size() > maxFileBytes) fail("A file exceeds the 512 MiB size limit: " + source);
    QFile input(source), output(destination);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        fail("Cannot stage file: " + source);
    qint64 fileBytes = 0;
    while (!input.atEnd()) {
        const auto block = input.read(64 * 1024);
        if (block.isEmpty() && input.error() != QFile::NoError) fail("Cannot read: " + source);
        fileBytes += block.size();
        budget.data(block.size(), fileBytes);
        if (output.write(block) != block.size()) fail("Cannot write staging file: " + destination);
    }
    if (!output.flush()) fail("Cannot finish staging file: " + destination);
}

const nlohmann::json* property(const nlohmann::json& json, const char* name) {
    const auto it = json.find(name);
    if (it != json.end()) return &*it;
    // SMAPI binds JSON properties without requiring exact capitalization; its
    // bundled mods use UniqueId while many downloaded mods use UniqueID.
    for (auto candidate = json.begin(); candidate != json.end(); ++candidate) {
        if (QString::fromStdString(candidate.key())
                .compare(QLatin1String(name), Qt::CaseInsensitive) == 0)
            return &candidate.value();
    }
    return nullptr;
}

QString field(const nlohmann::json& json, const char* name) {
    const auto* member = property(json, name);
    if (!member || !member->is_string()) return {};
    const auto value = member->get<std::string>();
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())).trimmed();
}

QByteArray normalizeManifest(QByteArray data) {
    // SMAPI's JSON reader accepts author comments and trailing commas. Preserve
    // quoted strings exactly, including URLs and text containing comma/braces.
    bool quoted = false;
    for (qsizetype i = 0; i < data.size(); ++i) {
        if (quoted) {
            if (data.at(i) == '\\')
                ++i;
            else if (data.at(i) == '"')
                quoted = false;
        } else if (data.at(i) == '"') {
            quoted = true;
        } else if (data.at(i) == '/' && i + 1 < data.size()) {
            const bool line = data.at(i + 1) == '/';
            const bool block = data.at(i + 1) == '*';
            if (!line && !block) continue;
            auto end = line ? data.indexOf('\n', i + 2) : data.indexOf("*/", i + 2);
            if (end < 0 && block) fail("Unterminated comment in mod manifest.");
            end = end < 0 ? data.size() : end + (block ? 2 : 0);
            while (i < end) data[i++] = ' ';
            --i;
        }
    }
    quoted = false;
    for (qsizetype i = 0; i < data.size(); ++i) {
        if (quoted) {
            if (data.at(i) == '\\')
                ++i;
            else if (data.at(i) == '"')
                quoted = false;
        } else if (data.at(i) == '"') {
            quoted = true;
        } else if (data.at(i) == ',') {
            auto next = i + 1;
            while (next < data.size() && QByteArray(" \t\r\n").contains(data.at(next))) ++next;
            if (next < data.size() && (data.at(next) == '}' || data.at(next) == ']')) data[i] = ' ';
        }
    }
    return data;
}

/// @brief Reads a mod's identity and dependency metadata, optionally validating its payload.
InstalledMod readMod(const QString& directory, const QString& manifest, bool checkPayload) {
    QFile file(manifest);
    const QFileInfo manifestInfo(manifest);
    if (linked(manifestInfo) || !manifestInfo.isFile() || !file.open(QIODevice::ReadOnly) ||
        file.size() > 1024LL * 1024)
        fail("Cannot read manifest (maximum 1 MiB): " + manifest);
    const auto data = normalizeManifest(file.read(1024LL * 1024 + 1));
    const auto limitNesting = [&manifest](int depth, nlohmann::json::parse_event_t,
                                          nlohmann::json&) {
        if (depth > maxDepth) fail("Manifest exceeds the 64-level JSON nesting limit: " + manifest);
        return true;
    };
    const auto json = nlohmann::json::parse(data.cbegin(), data.cend(), limitNesting, false);
    if (!json.is_object()) fail("Invalid JSON in manifest: " + manifest);
    InstalledMod mod{field(json, "Name"),
                     field(json, "Version"),
                     field(json, "UniqueID"),
                     directory,
                     true,
                     {},
                     false};
    if (mod.name.isEmpty() || mod.version.isEmpty() || mod.uniqueId.isEmpty() ||
        field(json, "Author").isEmpty() || field(json, "Description").isEmpty())
        fail("Manifest needs Name, Author, Version, Description and UniqueID: " + manifest);
    const auto* pack = property(json, "ContentPackFor");
    mod.contentPack = pack && pack->is_object() && !field(*pack, "UniqueID").isEmpty();
    if (mod.contentPack)
        mod.dependencies.append({field(*pack, "UniqueID"), field(*pack, "MinimumVersion"), true});
    if (const auto* dependencies = property(json, "Dependencies");
        dependencies && dependencies->is_array()) {
        for (const auto& dependency : *dependencies) {
            if (!dependency.is_object()) continue;
            const auto id = field(dependency, "UniqueID");
            const auto* required = property(dependency, "IsRequired");
            if (!id.isEmpty())
                mod.dependencies.append(
                    {id, field(dependency, "MinimumVersion"),
                     !required || !required->is_boolean() || required->get<bool>()});
        }
    }
    if (checkPayload) {
        const auto dll = field(json, "EntryDll");
        if ((!dll.isEmpty()) == mod.contentPack)
            fail("Manifest must specify EntryDll or ContentPackFor: " + manifest);
        if (!dll.isEmpty() &&
            (!safeName(dll) || !QFileInfo(QDir(directory).filePath(dll)).isFile()))
            fail("EntryDll is missing or unsafe: " + manifest);
    }
    return mod;
}

/// @brief Scans wrappers up to mod roots, optionally collecting errors for installed entries.
void discover(const QString& directory, QList<InstalledMod>& mods, Budget& budget,
              bool checkPayload, int depth = 0, QStringList* inventoryWarnings = nullptr) {
    QFileInfoList entries;
    const auto manifest = findManifest(directory, budget, depth, &entries);
    if (!manifest.isEmpty()) {
        if (inventoryWarnings && depth == 0)
            fail("Move the root manifest into a separate mod folder: " + directory);
        mods.append(readMod(directory, manifest, checkPayload));
        return;
    }
    for (const auto& child : entries) {
        // SMAPI ignores dot-prefixed folders; never scan an install in progress.
        if (child.fileName().startsWith('.')) continue;
        const bool brokenLink = child.isSymLink() && !child.exists();
        if (!child.isDir() && !child.isJunction() && !brokenLink) continue;
        try {
            discover(child.filePath(), mods, budget, checkPayload, depth + 1, inventoryWarnings);
        } catch (const QString& error) {
            if (!inventoryWarnings || budget.entries > maxEntries) throw;
            inventoryWarnings->append(error);
        }
    }
}

bool overlaps(const QString& first, const QString& second) {
    const auto a = key(QDir::cleanPath(first));
    const auto b = key(QDir::cleanPath(second));
    return a == b || a.startsWith(b + '/') || b.startsWith(a + '/');
}

/// @brief Resolves a selected directory or loose payload file to its canonical source folder.
QString sourceRoot(const QString& source) {
    QFileInfo info(source);
    if (!info.exists() || info.isSymLink()) fail("Source is missing or is a link: " + source);
    if (info.isDir()) return info.canonicalFilePath();
    QDir parent = info.absoluteDir();
    Budget budget;
    for (int depth = 0; depth <= maxDepth; ++depth) {
        const auto manifest = findManifest(parent.absolutePath(), budget, depth);
        if (!manifest.isEmpty()) return parent.canonicalPath();
        if (!parent.cdUp()) break;
    }
    fail("No manifest.json found for " + info.fileName() +
         ". Select a complete extracted SMAPI mod folder or download archive. "
         "Loose DLL/XNB files cannot be installed safely.");
}
}  // namespace

QString ModInstaller::modsDirectory(const QString& gameDirectory) {
    return QDir(gameRoot(gameDirectory)).filePath("Mods");
}

/// @brief Returns the sibling root where entire disabled mod folders are retained.
static QString disabledDirectory(const QString& mods) {
    return QFileInfo(mods).absoluteDir().filePath("DisabledMods");
}

/// @brief Scans one root and marks its entries according to whether SMAPI can discover them.
static void appendInstalled(const QString& root, bool enabled, ModInstallResult& result) {
    const QFileInfo info(root);
    if (linked(info) || (info.exists() && !info.isDir()))
        fail("Expected a regular mod directory: " + root);
    if (!info.exists()) return;
    Budget budget;
    const qsizetype first = result.mods.size();
    discover(root, result.mods, budget, false, 0, &result.warnings);
    for (qsizetype i = first; i < result.mods.size(); ++i) result.mods[i].enabled = enabled;
}

std::unique_ptr<QLockFile> ModInstaller::lockInstance(const QString& modsDirectory,
                                                      QString* error) {
    try {
        if (modsDirectory.isEmpty() || QFileInfo(modsDirectory).fileName() != "Mods")
            fail("Select a valid instance Mods directory.");
        const auto mods = destinationDirectory({}, modsDirectory);
        const auto instancePath = QFileInfo(mods).absoluteDir().canonicalPath();
        if (instancePath.isEmpty()) fail("The instance directory no longer exists.");
        const QDir instance(instancePath);
        const auto path = instance.filePath(".prismatic-mods.lock");
        const QFileInfo lockInfo(path);
        if (linked(lockInfo) || (lockInfo.exists() && !lockInfo.isFile()))
            fail("The instance lock is not an ordinary file.");
        auto lock = std::make_unique<QLockFile>(path);
        // A modded session can hold this lock for hours.
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0))
            fail("This instance is busy or cannot be locked. Close its game or try again.");
        return lock;
    } catch (const QString& message) {
        if (error) *error = message;
        return {};
    }
}

ModInstallResult ModInstaller::installed(const QString& gameDirectory,
                                         const QString& explicitModsDirectory) {
    ModInstallResult result;
    try {
        if (explicitModsDirectory.isEmpty()) validateGame(gameDirectory);
        const auto directory = destinationDirectory(gameDirectory, explicitModsDirectory);
        appendInstalled(directory, true, result);
        if (QFileInfo(directory).fileName() == "Mods" && !explicitModsDirectory.isEmpty())
            appendInstalled(disabledDirectory(directory), false, result);
        std::sort(result.mods.begin(), result.mods.end(), [](const auto& a, const auto& b) {
            return a.name.localeAwareCompare(b.name) < 0;
        });
    } catch (const QString& error) {
        result.error = error;
    }
    return result;
}

/// @brief Checks each destination component before creating wrappers or moving a mod.
static void prepareModDestination(const QString& root, const QString& relative) {
    const QFileInfo rootInfo(root);
    if (linked(rootInfo) || (rootInfo.exists() && !rootInfo.isDir()))
        fail("The mod destination root is not an ordinary directory: " + root);
    QString parent = root;
    const auto parts = relative.split('/');
    Budget budget;
    for (qsizetype index = 0; index < parts.size(); ++index) {
        const auto& part = parts[index];
        if (!safeName(part) || part.startsWith('.')) fail("Unsafe mod folder name: " + part);
        QFileInfoList entries;
        const auto manifest = findManifest(parent, budget, static_cast<int>(index), &entries);
        if (!manifest.isEmpty()) fail("The destination wrapper is now a mod folder: " + parent);
        for (const auto& entry : entries) {
            const auto name = entry.fileName();
            if (key(name) == key(part) && (name != part || index == parts.size() - 1))
                fail("The mod destination already exists: " + entry.filePath());
        }
        parent = QDir(parent).filePath(part);
        const QFileInfo info(parent);
        if (linked(info) || (info.exists() && !info.isDir()))
            fail("The mod destination contains a link or file: " + parent);
    }
    if (!QDir().mkpath(QFileInfo(parent).absolutePath()))
        fail("Could not create mod destination wrappers: " + parent);
}

/// @brief Checks whether the enablement warning still reflects the current enabled dependents.
static void verifyConfirmedDependents(const QList<InstalledMod>& inventory, const InstalledMod& mod,
                                      const QStringList& confirmedDependents) {
    QSet<QString> confirmedIds;
    for (const auto& id : confirmedDependents) confirmedIds.insert(key(id));

    QSet<QString> currentIds;
    for (const auto& dependent : ModDependencies::enabledDependents(inventory, mod)) {
        currentIds.insert(key(dependent.uniqueId));
    }
    if (currentIds != confirmedIds)
        fail("Enabled dependents changed. Refresh the mod list and try disabling this mod again.");
}

ModInstallResult ModInstaller::setEnabled(const QString& gameDirectory,
                                          const QString& explicitModsDirectory,
                                          const InstalledMod& mod, bool enabled,
                                          const QStringList* confirmedDependents) {
    try {
        QString error;
        const auto lock = lockInstance(explicitModsDirectory, &error);
        if (!lock) fail(error);
        const auto active = destinationDirectory({}, explicitModsDirectory);
        const auto disabled = disabledDirectory(active);
        const auto inventory = installed(gameDirectory, explicitModsDirectory);
        if (!inventory.succeeded()) fail(inventory.error);
        // An omitted mod could have the selected ID or be an unreported dependent.
        if (!inventory.warnings.isEmpty())
            fail(
                "Cannot verify mod IDs or dependents. Resolve these inventory warnings and refresh "
                "the list:\n" +
                inventory.warnings.join('\n'));
        const auto matchesId = [&mod](const InstalledMod& current) {
            return current.uniqueId.compare(mod.uniqueId, Qt::CaseInsensitive) == 0;
        };
        const auto current = std::find_if(inventory.mods.begin(), inventory.mods.end(), matchesId);
        if (current == inventory.mods.end())
            fail("This mod is no longer installed. Refresh the list.");
        if (std::count_if(inventory.mods.begin(), inventory.mods.end(), matchesId) != 1)
            fail("More than one mod has this ID. Resolve the duplicate before toggling it.");
        const auto selectedRoot = mod.enabled ? active : disabled;
        const auto relative = QDir(selectedRoot).relativeFilePath(mod.directory);
        const auto source = QDir(current->enabled ? active : disabled).filePath(relative);
        if (source != current->directory) fail("This mod's path changed. Refresh the list.");
        if (enabled == current->enabled) return {{*current}, {}, {}};
        if (!enabled && confirmedDependents)
            verifyConfirmedDependents(inventory.mods, *current, *confirmedDependents);

        const auto destinationRoot = enabled ? active : disabled;
        prepareModDestination(destinationRoot, relative);
        const auto destination = QDir(destinationRoot).filePath(relative);
        if (!QDir().rename(source, destination)) fail("Could not move the mod to: " + destination);
        auto updated = *current;
        updated.directory = destination;
        updated.enabled = enabled;
        return {{updated}, {}, {}};
    } catch (const QString& error) {
        return {{}, error, {}};
    }
}

ModInstallResult ModInstaller::install(const QStringList& sources, const QString& gameDirectory,
                                       const QString& explicitModsDirectory) {
    QStringList published;
    std::unique_ptr<QLockFile> lock;
    try {
        validateGame(gameDirectory);
        if (sources.isEmpty()) fail("Select at least one mod folder or file.");
        if (!explicitModsDirectory.isEmpty() &&
            QFileInfo(explicitModsDirectory).fileName() == "Mods") {
            QString error;
            lock = lockInstance(explicitModsDirectory, &error);
            if (!lock) fail(error);
        }
        const auto existing = installed(gameDirectory, explicitModsDirectory);
        if (!existing.succeeded()) fail(existing.error);
        if (!existing.warnings.isEmpty()) fail(existing.warnings.join("\n"));
        const auto game = QFileInfo(gameRoot(gameDirectory)).canonicalFilePath();
        const auto destination = destinationDirectory(gameDirectory, explicitModsDirectory);
        const auto installRoot = QFileInfo(destination).absolutePath();
        QTemporaryDir staging(QDir(installRoot).filePath(".prismatic-install-XXXXXX"));
        if (!staging.isValid()) fail("Cannot stage mods. Check destination write permissions.");
        Budget budget;
        QSet<QString> roots;
        QList<InstalledMod> candidates;
        for (const auto& source : sources) {
            const QFileInfo info(source);
            if (!info.exists() || info.isSymLink())
                fail("Source is missing or is a link: " + source);
            const bool archived = isArchive(info);
            const auto root = archived ? info.canonicalFilePath() : sourceRoot(source);
            if (overlaps(root, game)) fail("Select mod downloads outside the game directory.");
            if (overlaps(root, installRoot))
                fail("Select mod downloads outside the destination instance directory.");
            if (roots.contains(root)) continue;
            roots.insert(root);
            const auto package = QDir(staging.path()).filePath(QString::number(roots.size()));
            const auto name = archived ? QString("unpacked") : QFileInfo(root).fileName();
            if (!safeName(name) || name.startsWith('.')) fail("Unsafe mod folder name: " + name);
            const auto target = QDir(package).filePath(name);
            if (archived) {
                if (info.size() > maxFileBytes)
                    fail("The archive exceeds the 512 MiB input size limit.");
                extractArchive(root, target, budget);
            } else {
                copyTree(root, target, budget);
            }
            const auto before = candidates.size();
            Budget scan;
            discover(target, candidates, scan, true);
            if (candidates.size() == before) fail("No SMAPI mod manifests found in: " + source);
            if (archived && candidates.size() == before + 1 &&
                candidates.last().directory == target) {
                const auto folder = candidates.last().uniqueId;
                if (!safeName(folder) || folder.startsWith('.'))
                    fail("Unsafe mod UniqueID: " + folder);
                const auto renamed = QDir(package).filePath(folder);
                if (target != renamed && !QDir().rename(target, renamed))
                    fail("Cannot name staged mod folder.");
                candidates.last().directory = renamed;
            }
        }
        QSet<QString> ids, names;
        for (const auto& mod : existing.mods) {
            ids.insert(key(mod.uniqueId));
            if (!mod.enabled) {
                const auto relative =
                    QDir(disabledDirectory(destination)).relativeFilePath(mod.directory);
                names.insert(key(relative.section('/', 0, 0)));
            }
        }
        for (const auto& entry :
             QDir(destination)
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
            names.insert(key(entry));
        for (const auto& mod : candidates) {
            const auto name = QFileInfo(mod.directory).fileName();
            if (!safeName(name) || name.startsWith('.')) fail("Unsafe mod folder name: " + name);
            if (ids.contains(key(mod.uniqueId)))
                fail("Mod " + mod.uniqueId +
                     " is already installed or selected more than once. "
                     "Remove the existing copy before installing a replacement.");
            if (names.contains(key(name)))
                fail("A mod folder named " + name + " already exists or is selected twice.");
            ids.insert(key(mod.uniqueId));
            names.insert(key(name));
        }
        if (!QDir().mkpath(destination))
            fail("Cannot create Mods folder. Check write permissions.");
        ModInstallResult result;
        for (auto mod : candidates) {
            const auto target = QDir(destination).filePath(QFileInfo(mod.directory).fileName());
            if (!QDir().rename(mod.directory, target)) fail("Cannot install folder: " + target);
            published.append(target);
            mod.directory = target;
            result.mods.append(mod);
        }
        return result;
    } catch (const QString& error) {
        QString message = error;
        for (const auto& directory : published) {
            if (!QDir(directory).removeRecursively())
                message += "\nCould not roll back new folder; remove it manually: " + directory;
        }
        return {{}, message, {}};
    }
}
