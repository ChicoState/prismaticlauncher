#pragma once

#include "ModInstaller.h"

enum class ModDependencyIssueKind {
    Missing,
    Disabled,
    Ambiguous,
    TooOld,
    VersionUnknown,
    Cycle,
};

struct ModDependencyIssue {
    QString uniqueId;
    ModDependencyIssueKind kind;
    QString minimumVersion;
    QString installedVersion;
    QString dependentId;
};

namespace ModDependencies {
/// @brief Reports advisory issues for the selected mod using only the supplied instance inventory.
/// Required paths carry transitive warnings. Enabled optional targets are checked for their
/// declared minimum version and participate in ordering cycles, but their unmet requirements do
/// not propagate to the selected mod.
[[nodiscard]] QList<ModDependencyIssue> diagnose(const QList<InstalledMod>& installed,
                                                 const InstalledMod& mod);

/// @brief Lists enabled mods that directly or transitively require the selected enabled mod.
/// Only uniquely resolved required edges in this instance count; the selected mod is excluded.
[[nodiscard]] QList<InstalledMod> enabledDependents(const QList<InstalledMod>& installed,
                                                    const InstalledMod& mod);
}  // namespace ModDependencies
