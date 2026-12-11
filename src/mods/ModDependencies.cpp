#include "ModDependencies.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <array>
#include <optional>

namespace {
struct Version {
    std::array<int, 3> numbers{};
    QStringList prerelease;
};

/// @brief Reads a comparable SMAPI manifest version, or returns no value for unsupported syntax.
std::optional<Version> parseVersion(const QString& input) {
    // Report unusually long strings as unverified rather than spending time matching them.
    constexpr qsizetype maxVersionLength = 1024;
    if (input.size() > maxVersionLength) return std::nullopt;

    // Mod manifests use SMAPI's standard mode: two or three numbers, with optional tags.
    // https://github.com/Pathoschild/SMAPI/blob/4.5.2/src/SMAPI.Toolkit/Framework/SemanticVersionReader.cs
    static const QRegularExpression pattern(
        QStringLiteral(R"(\A(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:\.(0|[1-9][0-9]*))?)"
                       R"((?:-([A-Za-z0-9]+(?:[.-][A-Za-z0-9]+)*[.-]?))?)"
                       R"((?:\+[A-Za-z0-9]+(?:[.-][A-Za-z0-9]+)*[.-]?)?\z)"));
    const auto match = pattern.match(input.trimmed());
    if (!match.hasMatch()) return std::nullopt;

    Version version;
    for (int part = 0; part < static_cast<int>(version.numbers.size()); ++part) {
        const auto digits = match.capturedView(part + 1);
        if (digits.isEmpty()) break;
        bool validNumber = false;
        version.numbers[part] = digits.toInt(&validNumber);
        if (!validNumber) return std::nullopt;
    }
    if (version.numbers == std::array<int, 3>{}) return std::nullopt;

    auto prerelease = match.captured(4);
    if (!prerelease.isEmpty()) {
        prerelease.replace('-', '.');
        version.prerelease = prerelease.split('.');
    }
    return version;
}

/// @brief Compares the precedence of two verified SMAPI versions, ignoring build metadata.
int compareVersions(const Version& left, const Version& right) {
    if (left.numbers != right.numbers) return left.numbers < right.numbers ? -1 : 1;
    if (left.prerelease == right.prerelease) return 0;
    if (left.prerelease.isEmpty()) return 1;
    if (right.prerelease.isEmpty()) return -1;

    // SMAPI gives "unofficial" the lowest precedence and compares a pair of numbers numerically.
    // https://github.com/Pathoschild/SMAPI/blob/4.5.2/src/SMAPI.Toolkit/SemanticVersion.cs
    const auto commonLength = qMin(left.prerelease.size(), right.prerelease.size());
    for (qsizetype index = 0; index < commonLength; ++index) {
        const auto& leftPart = left.prerelease.at(index);
        const auto& rightPart = right.prerelease.at(index);
        if (leftPart == rightPart) continue;
        if (rightPart.compare(QStringLiteral("unofficial"), Qt::CaseInsensitive) == 0) return 1;
        if (leftPart.compare(QStringLiteral("unofficial"), Qt::CaseInsensitive) == 0) return -1;

        bool validLeft = false;
        bool validRight = false;
        const int leftNumber = leftPart.toInt(&validLeft);
        const int rightNumber = rightPart.toInt(&validRight);
        if (validLeft && validRight) {
            if (leftNumber == rightNumber) return 0;
            return leftNumber < rightNumber ? -1 : 1;
        }
        return leftPart.compare(rightPart, Qt::CaseInsensitive);
    }
    return left.prerelease.size() < right.prerelease.size() ? -1 : 1;
}

struct IdMatch {
    const InstalledMod* firstEnabled = nullptr;
    qsizetype enabledCount = 0;
    bool hasDisabled = false;

    /// @brief Returns the enabled mod only when no other enabled mod has its ID.
    const InstalledMod* uniqueEnabled() const { return enabledCount == 1 ? firstEnabled : nullptr; }
};

using Inventory = QHash<QString, IdMatch>;

/// @brief Indexes one instance's inventory by case-insensitive ID without copying manifest rows.
Inventory indexInventory(const QList<InstalledMod>& installed) {
    Inventory byId;
    for (const auto& mod : installed) {
        auto& match = byId[mod.uniqueId.toCaseFolded()];
        if (!mod.enabled) {
            match.hasDisabled = true;
            continue;
        }
        if (match.enabledCount == 0) match.firstEnabled = &mod;
        ++match.enabledCount;
    }
    return byId;
}

/// @brief Reports the availability and minimum-version issue for a declared edge, if any.
std::optional<ModDependencyIssueKind> edgeIssue(const ModDependency& dependency,
                                                const IdMatch& match) {
    using Kind = ModDependencyIssueKind;
    if (match.enabledCount > 1) return Kind::Ambiguous;
    if (match.enabledCount == 0) {
        if (!dependency.required) return std::nullopt;
        return match.hasDisabled ? Kind::Disabled : Kind::Missing;
    }
    if (dependency.minimumVersion.isEmpty()) return std::nullopt;

    // An installed optional dependency is still subject to its minimum version.
    // https://github.com/Pathoschild/SMAPI/blob/4.5.2/src/SMAPI/Framework/ModLoading/ModResolver.cs#L317-L335
    const auto minimum = parseVersion(dependency.minimumVersion);
    const auto actual = parseVersion(match.firstEnabled->version);
    if (!minimum || !actual) return Kind::VersionUnknown;
    if (compareVersions(*minimum, *actual) > 0) return Kind::TooOld;
    return std::nullopt;
}

/// @brief Checks every mod reachable through required edges exactly once.
QList<ModDependencyIssue> requirementIssues(const Inventory& inventory, const InstalledMod& start) {
    QList<ModDependencyIssue> issues;
    QList<const InstalledMod*> pending{&start};
    QSet<const InstalledMod*> visited{&start};
    for (qsizetype index = 0; index < pending.size(); ++index) {
        const auto* mod = pending.at(index);
        for (const auto& dependency : mod->dependencies) {
            const auto match = inventory.value(dependency.uniqueId.toCaseFolded());
            const auto* target = match.uniqueEnabled();
            if (const auto issue = edgeIssue(dependency, match)) {
                const auto actualVersion = target ? target->version : QString{};
                issues.append({dependency.uniqueId, *issue, dependency.minimumVersion,
                               actualVersion, mod->uniqueId});
            }
            if (dependency.required && target && !visited.contains(target)) {
                visited.insert(target);
                pending.append(target);
            }
        }
    }
    return issues;
}

/// @brief Adds back edges reachable through enabled required or optional ordering dependencies.
void appendCycles(const Inventory& inventory, const InstalledMod& start,
                  QList<ModDependencyIssue>& issues) {
    struct Frame {
        const InstalledMod* mod;
        qsizetype nextEdge = 0;
    };

    // A separate iterative walk includes optional ordering edges without propagating missing
    // requirements from optional mods. The active path distinguishes cycles from shared targets.
    QList<Frame> stack{{&start}};
    QSet<const InstalledMod*> visited{&start};
    QSet<const InstalledMod*> active{&start};
    while (!stack.isEmpty()) {
        auto& frame = stack.last();
        if (frame.nextEdge == frame.mod->dependencies.size()) {
            active.remove(frame.mod);
            stack.removeLast();
            continue;
        }

        const auto& dependency = frame.mod->dependencies.at(frame.nextEdge++);
        const auto match = inventory.value(dependency.uniqueId.toCaseFolded());
        const auto* target = match.uniqueEnabled();
        if (!target) continue;
        if (active.contains(target)) {
            issues.append(
                {dependency.uniqueId, ModDependencyIssueKind::Cycle, {}, {}, frame.mod->uniqueId});
        } else if (!visited.contains(target)) {
            visited.insert(target);
            active.insert(target);
            stack.append({target});
        }
    }
}
}  // namespace

QList<ModDependencyIssue> ModDependencies::diagnose(const QList<InstalledMod>& installed,
                                                    const InstalledMod& mod) {
    const auto inventory = indexInventory(installed);
    const auto* resolved = inventory.value(mod.uniqueId.toCaseFolded()).uniqueEnabled();
    const auto& start =
        mod.enabled && resolved && resolved->directory == mod.directory ? *resolved : mod;
    auto issues = requirementIssues(inventory, start);
    appendCycles(inventory, start, issues);
    return issues;
}

QList<InstalledMod> ModDependencies::enabledDependents(const QList<InstalledMod>& installed,
                                                       const InstalledMod& mod) {
    if (!mod.enabled) return {};
    const auto inventory = indexInventory(installed);
    const auto* start = inventory.value(mod.uniqueId.toCaseFolded()).uniqueEnabled();
    if (!start || start->directory != mod.directory) return {};

    QHash<const InstalledMod*, QList<const InstalledMod*>> requiredBy;
    for (const auto& dependent : installed) {
        if (inventory.value(dependent.uniqueId.toCaseFolded()).uniqueEnabled() != &dependent) {
            continue;
        }
        for (const auto& dependency : dependent.dependencies) {
            if (!dependency.required) continue;
            const auto* target =
                inventory.value(dependency.uniqueId.toCaseFolded()).uniqueEnabled();
            if (target) requiredBy[target].append(&dependent);
        }
    }

    QList<const InstalledMod*> pending{start};
    QSet<const InstalledMod*> visited{start};
    QList<InstalledMod> dependents;
    for (qsizetype index = 0; index < pending.size(); ++index) {
        for (const auto* dependent : requiredBy.value(pending.at(index))) {
            if (visited.contains(dependent)) continue;
            visited.insert(dependent);
            pending.append(dependent);
            dependents.append(*dependent);
        }
    }
    return dependents;
}
