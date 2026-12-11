#pragma once

#include <QHash>
#include <QString>

namespace ModLoadPreferences {

enum class Preference { Default, Early, Late };

struct Membership {
    bool early = false;
    bool late = false;
};

struct ReadResult {
    Membership local;
    Membership inherited;
    QString error;
};

struct Snapshot {
    QHash<QString, Membership> local;
    QHash<QString, Membership> inherited;
    QString error;

    /// @brief Looks up one ID case-insensitively without reading the config files again.
    /// @return Separate memberships, or the configuration error if loading failed.
    ReadResult forMod(const QString& modId) const;
};

/// @brief Loads all memberships from the given instance's Mods folder and inherited SMAPI configs.
/// @param modsDirectory Absolute path to the validated instance's active Mods directory.
/// @param sharedConfigPath Optional absolute path to SMAPI's shared user config (config.user.json).
/// @param baseConfigPath Optional absolute path to SMAPI's base config (config.json).
/// @return Separate local and inherited memberships, or a path-specific configuration error.
/// The inherited result combines both shared files. Early takes precedence if an ID appears in
/// both lists. A missing file contributes no preferences.
Snapshot load(const QString& modsDirectory, const QString& sharedConfigPath = {},
              const QString& baseConfigPath = {});

/// @brief Reads local and inherited memberships for one ID, or reports a configuration error.
ReadResult read(const QString& modsDirectory, const QString& modId,
                const QString& sharedConfigPath = {});

/// @brief Atomically sets or removes one ID's local membership without changing shared settings.
/// @param modsDirectory Absolute path to the validated instance's active Mods directory. The
/// caller must hold that instance's mutation lock for the duration of this call.
/// @return Empty on success (including no change), or an error without replacing the config.
QString write(const QString& modsDirectory, const QString& modId, Preference preference);

}  // namespace ModLoadPreferences
