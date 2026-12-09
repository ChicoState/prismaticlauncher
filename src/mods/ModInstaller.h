#pragma once

#include <QList>
#include <QStringList>
#include <memory>

class QLockFile;

struct ModDependency {
    QString uniqueId;
    QString minimumVersion;
    bool required = true;
};

struct InstalledMod {
    QString name;
    QString version;
    QString uniqueId;
    QString directory;
    bool enabled = true;
    QList<ModDependency> dependencies;
    bool contentPack = false;
};

struct ModInstallResult {
    QList<InstalledMod> mods;
    QString error;
    QStringList warnings;
    [[nodiscard]] bool succeeded() const { return error.isEmpty(); }
};

class ModInstaller {
   public:
    // Resolves a configured macOS bundle root to Contents/MacOS when present.
    [[nodiscard]] static QString modsDirectory(const QString& gameDirectory);
    /// @brief Lists enabled and disabled mods in an instance, or active mods in the shared folder.
    /// Individual malformed entries are reported separately so healthy mods remain visible.
    [[nodiscard]] static ModInstallResult installed(const QString& gameDirectory,
                                                    const QString& explicitModsDirectory = {});
    /// @brief Validates and stages sources before publishing to the explicit or shared mods folder.
    /// Never executes sources or replaces existing mods; failures roll back newly published
    /// folders.
    [[nodiscard]] static ModInstallResult install(const QStringList& sources,
                                                  const QString& gameDirectory,
                                                  const QString& explicitModsDirectory = {});
    /// @brief Moves one verified instance mod between active and disabled storage without copying
    /// it.
    /// An incomplete inventory prevents verification and leaves the mod unchanged.
    /// @param confirmedDependents When provided for a disable, the confirmed dependent IDs must
    /// match the current set under the lock. An empty list confirms no enabled dependents.
    [[nodiscard]] static ModInstallResult setEnabled(
        const QString& gameDirectory, const QString& explicitModsDirectory, const InstalledMod& mod,
        bool enabled, const QStringList* confirmedDependents = nullptr);
    /// @brief Locks an explicit instance against mutations and modded launches until released.
    /// @return The held lock on success, or null with a diagnostic on failure.
    [[nodiscard]] static std::unique_ptr<QLockFile> lockInstance(const QString& modsDirectory,
                                                                 QString* error);
};
