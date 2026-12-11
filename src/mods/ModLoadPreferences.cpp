#include "ModLoadPreferences.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QList>
#include <QSaveFile>
#include <algorithm>
#include <optional>
#include <utility>

namespace ModLoadPreferences {
namespace {

constexpr qsizetype maxConfigBytes = 1024L * 1024L;
constexpr int maxConfigDepth = 64;
constexpr auto earlyKey = "ModsToLoadEarly";
constexpr auto lateKey = "ModsToLoadLate";
constexpr auto configName = "SMAPI-config.json";
constexpr QByteArrayView punctuation("{}[]:,");
constexpr QByteArrayView whitespace(" \t\r\n");

struct Span {
    qsizetype start = 0;
    qsizetype end = 0;
};

struct Entry {
    QString normalizedId;
    Span value;
    std::optional<Span> comma;
};

struct PreferenceArray {
    QList<Entry> entries;
    qsizetype close = 0;
};

struct Config {
    QByteArray bytes;
    std::optional<PreferenceArray> early;
    std::optional<PreferenceArray> late;
    qsizetype objectStart = 0;
    bool hasProperties = false;
    QString error;
};

struct Edit {
    Span span;
    QByteArray replacement;
};

/// @brief Returns the byte after a string, leaving JSON escape validation to Qt.
qsizetype endOfString(QByteArrayView bytes, qsizetype start) {
    for (qsizetype index = start + 1; index < bytes.size(); ++index) {
        if (bytes[index] == '"') return index + 1;
        if (bytes[index] == '\\') ++index;
    }
    return -1;
}

/// @brief Returns the byte after a comment, its start if absent, or -1 if unterminated.
qsizetype endOfComment(QByteArrayView bytes, qsizetype start) {
    const auto rest = bytes.sliced(start);
    if (rest.startsWith("//")) {
        qsizetype end = start + 2;
        while (end < bytes.size() && bytes[end] != '\n' && bytes[end] != '\r') ++end;
        return end;
    }
    if (rest.startsWith("/*")) {
        const qsizetype closing = bytes.indexOf("*/", start + 2);
        return closing < 0 ? -1 : closing + 2;
    }
    return start;
}

/// @brief Locates one significant token without validating primitive values or string escapes.
qsizetype endOfToken(QByteArrayView bytes, qsizetype start) {
    if (bytes[start] == '"') return endOfString(bytes, start);
    qsizetype end = start + 1;
    if (punctuation.contains(bytes[start])) return end;
    while (end < bytes.size() && !whitespace.contains(bytes[end]) &&
           !punctuation.contains(bytes[end]) && bytes[end] != '/' && bytes[end] != '"') {
        ++end;
    }
    return end;
}

/// @brief Masks a closing container's trailing comma, but never an empty container's lone comma.
void maskTrailingComma(QByteArrayView bytes, QByteArray& strictJson, const QList<Span>& tokens) {
    if (tokens.size() < 2 || bytes[tokens.last().start] != ',') return;
    const char preceding = bytes[tokens[tokens.size() - 2].start];
    if (preceding != '[' && preceding != '{') strictJson[tokens.last().start] = ' ';
}

/// @brief Keeps the bounds of JSON tokens while masking comments and trailing commas for Qt.
QString scanJson(QByteArrayView bytes, QByteArray& strictJson, QList<Span>& tokens) {
    qsizetype offset = bytes.startsWith("\xef\xbb\xbf") ? 3 : 0;
    int depth = 0;
    while (offset < bytes.size()) {
        const qsizetype start = offset++;
        const char first = bytes[start];
        if (whitespace.contains(first)) continue;
        if (first == '/') {
            const qsizetype commentEnd = endOfComment(bytes, start);
            if (commentEnd < 0) return QStringLiteral("Unterminated comment.");
            if (commentEnd != start) {
                std::fill(strictJson.begin() + start, strictJson.begin() + commentEnd, ' ');
                offset = commentEnd;
                continue;
            }
        }

        if (first == '{' || first == '[') {
            if (++depth > maxConfigDepth) return QStringLiteral("JSON is nested too deeply.");
        } else if (first == '}' || first == ']') {
            --depth;
            maskTrailingComma(bytes, strictJson, tokens);
        }
        offset = endOfToken(bytes, start);
        if (offset < 0) return QStringLiteral("Unterminated JSON string.");
        tokens.append({start, offset});
    }
    return {};
}

/// @brief Returns the index of the token after an already validated JSON value.
qsizetype afterValue(QByteArrayView bytes, const QList<Span>& tokens, qsizetype first) {
    const char opening = bytes[tokens[first].start];
    if (opening != '{' && opening != '[') return first + 1;

    int depth = 1;
    qsizetype index = first + 1;
    while (depth != 0) {
        const char token = bytes[tokens[index++].start];
        if (token == '{' || token == '[') ++depth;
        if (token == '}' || token == ']') --depth;
    }
    return index;
}

/// @brief Pairs validated string IDs with their byte ranges and optional following commas.
QString recordArray(const QString& key, QByteArrayView strictJson, const Config& config,
                    const QList<Span>& tokens, qsizetype arrayStart, qsizetype arrayEnd,
                    std::optional<PreferenceArray>& destination) {
    if (destination) return QStringLiteral("Duplicate preference setting: %1.").arg(key);
    const qsizetype start = tokens[arrayStart].start;
    if (config.bytes[start] != '[')
        return QStringLiteral("%1 must be an array of strings.").arg(key);

    PreferenceArray array;
    array.close = tokens[arrayEnd - 1].start;
    qsizetype index = arrayStart + 1;
    const auto slice = QByteArray::fromRawData(strictJson.data() + start, array.close - start + 1);
    const QJsonArray json = QJsonDocument::fromJson(slice).array();
    for (const auto entry : json) {
        if (!entry.isString()) return QStringLiteral("%1 must contain only strings.").arg(key);
        Entry item{entry.toString().toCaseFolded(), tokens[index++], {}};
        if (config.bytes[tokens[index].start] == ',') item.comma = tokens[index++];
        array.entries.append(std::move(item));
    }
    destination = std::move(array);
    return {};
}

/// @brief Parses a bounded SMAPI JSON object and locates its two top-level preference arrays.
void parse(Config& config) {
    if (!config.bytes.isValidUtf8()) {
        config.error = QStringLiteral("Configuration must be a UTF-8 JSON object.");
        return;
    }

    QByteArray strictJson = config.bytes;
    QList<Span> tokens;
    config.error = scanJson(config.bytes, strictJson, tokens);
    if (!config.error.isEmpty()) return;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(strictJson, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        config.error = QStringLiteral("Invalid JSON at byte %1: %2")
                           .arg(parseError.offset)
                           .arg(parseError.errorString());
        return;
    }
    if (!document.isObject()) {
        config.error = QStringLiteral("Configuration must be a JSON object.");
        return;
    }

    config.objectStart = tokens.first().start;
    config.hasProperties = tokens.size() > 2;
    for (qsizetype index = 1; index < tokens.size() - 1;) {
        const Span keyToken = tokens[index];
        const QByteArray quotedKey =
            config.bytes.mid(keyToken.start, keyToken.end - keyToken.start);
        const auto key = QJsonDocument::fromJson('[' + quotedKey + ']').array().at(0).toString();
        const qsizetype first = index + 2;  // Skip the property name and colon.
        const qsizetype end = afterValue(config.bytes, tokens, first);
        if (key.compare(QLatin1StringView(earlyKey), Qt::CaseInsensitive) == 0) {
            config.error = recordArray(key, strictJson, config, tokens, first, end, config.early);
        } else if (key.compare(QLatin1StringView(lateKey), Qt::CaseInsensitive) == 0) {
            config.error = recordArray(key, strictJson, config, tokens, first, end, config.late);
        }
        if (!config.error.isEmpty()) return;
        index = end;
        if (config.bytes[tokens[index].start] == ',') ++index;
    }
}

/// @brief Resolves only the native filename inside the explicit, non-linked Mods directory.
QString localConfigPath(const QString& modsDirectory) {
    const QFileInfo mods(QDir::cleanPath(modsDirectory));
    if (!mods.isAbsolute() || !mods.isDir() || mods.isSymLink() || mods.isJunction()) return {};
    return QDir(mods.absoluteFilePath()).filePath(QLatin1StringView(configName));
}

/// @brief Issues a path-specific error suitable for showing which configuration needs attention.
QString configError(const QString& path, const QString& reason) {
    return QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), reason);
}

/// @brief Reads a regular config file, treating an absent optional file as an empty object.
Config readConfig(const QString& path) {
    Config config;
    const QFileInfo info(path);
    if (!info.isAbsolute() || info.isSymLink() || info.isJunction() ||
        (info.exists() && !info.isFile())) {
        config.error = QStringLiteral("Expected a regular, non-linked config file.");
    } else if (!info.exists()) {
        config.bytes = "{\n}\n";
    } else {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            config.bytes = file.read(maxConfigBytes + 1);
            if (file.error() != QFileDevice::NoError) config.error = file.errorString();
        } else {
            config.error = file.errorString();
        }
    }

    if (config.error.isEmpty()) {
        if (config.bytes.size() > maxConfigBytes)
            config.error = QStringLiteral("Configuration exceeds the size limit.");
        else
            parse(config);
    }
    if (!config.error.isEmpty()) config.error = configError(path, config.error);
    return config;
}

/// @brief Adds a config layer's case-insensitive memberships without clearing existing ones.
void addMemberships(QHash<QString, Membership>& memberships, const Config& config) {
    if (config.early) {
        for (const auto& entry : config.early->entries)
            memberships[entry.normalizedId].early = true;
    }
    if (config.late) {
        for (const auto& entry : config.late->entries) memberships[entry.normalizedId].late = true;
    }
}

/// @brief Encodes a single JSON string, including any necessary quotation and escaping.
QByteArray quotedId(const QString& modId) {
    const QByteArray array = QJsonDocument(QJsonArray{modId}).toJson(QJsonDocument::Compact);
    return array.mid(1, array.size() - 2);
}

/// @brief Adds an edit to insert bytes without replacing any existing text.
void insert(QList<Edit>& edits, qsizetype offset, QByteArray text) {
    edits.append({{offset, offset}, std::move(text)});
}

/// @brief Appends an ID without moving existing values or their comments.
void appendId(QList<Edit>& edits, const PreferenceArray& array, const QByteArray& id) {
    if (array.entries.isEmpty()) {
        insert(edits, array.close, id);
        return;
    }

    const auto& last = array.entries.last();
    if (last.comma) {
        insert(edits, array.close, ' ' + id + ',');
    } else if (last.value.end == array.close) {
        insert(edits, array.close, ", " + id);
    } else {
        insert(edits, last.value.end, ",");
        insert(edits, array.close, ' ' + id);
    }
}

/// @brief Inserts a missing preference setting or adjusts just the requested ID's array entries.
void planArrayEdits(QList<Edit>& edits, const Config& config,
                    const std::optional<PreferenceArray>& array, const char* key,
                    const QString& modId, bool wanted) {
    if (!array) {
        if (wanted) {
            QByteArray member = "\n  \"";
            member += key;
            member += "\": [" + quotedId(modId) + ']';
            if (config.hasProperties) {
                member += ',';
            } else if (config.bytes[config.objectStart + 1] == '}') {
                member += '\n';
            }
            insert(edits, config.objectStart + 1, std::move(member));
        }
        return;
    }

    const QString normalizedId = modId.toCaseFolded();
    bool kept = false;
    for (const Entry& entry : array->entries) {
        if (entry.normalizedId != normalizedId) continue;
        if (wanted && !kept) {
            kept = true;
            continue;
        }

        // A retained preceding comma can become a legal trailing comma. Removing only
        // tokens avoids deleting the comments around either the value or the separator.
        edits.append({entry.value, {}});
        if (entry.comma) edits.append({*entry.comma, {}});
    }
    if (wanted && !kept) appendId(edits, *array, quotedId(modId));
}

}  // namespace

ReadResult Snapshot::forMod(const QString& modId) const {
    const QString normalizedId = modId.toCaseFolded();
    return {local.value(normalizedId), inherited.value(normalizedId), error};
}

Snapshot load(const QString& modsDirectory, const QString& sharedConfigPath,
              const QString& baseConfigPath) {
    const QString path = localConfigPath(modsDirectory);
    if (path.isEmpty()) {
        return {{},
                {},
                configError(modsDirectory,
                            QStringLiteral("Expected an absolute, non-linked Mods directory."))};
    }

    const Config local = readConfig(path);
    if (!local.error.isEmpty()) return {{}, {}, local.error};
    Snapshot snapshot;
    addMemberships(snapshot.local, local);
    for (const QString& inheritedPath : {baseConfigPath, sharedConfigPath}) {
        if (inheritedPath.isEmpty()) continue;
        const Config inherited = readConfig(inheritedPath);
        if (!inherited.error.isEmpty()) return {{}, {}, inherited.error};
        addMemberships(snapshot.inherited, inherited);
    }
    return snapshot;
}

ReadResult read(const QString& modsDirectory, const QString& modId,
                const QString& sharedConfigPath) {
    return load(modsDirectory, sharedConfigPath).forMod(modId);
}

QString write(const QString& modsDirectory, const QString& modId, Preference preference) {
    const QString path = localConfigPath(modsDirectory);
    if (path.isEmpty()) {
        return configError(modsDirectory,
                           QStringLiteral("Expected an absolute, non-linked Mods directory."));
    }
    if (modId.trimmed().isEmpty()) return QStringLiteral("A mod ID is required.");

    const Config config = readConfig(path);
    if (!config.error.isEmpty()) return config.error;
    QList<Edit> edits;
    planArrayEdits(edits, config, config.early, earlyKey, modId, preference == Preference::Early);
    planArrayEdits(edits, config, config.late, lateKey, modId, preference == Preference::Late);
    if (edits.isEmpty()) return {};

    // Copy the unchanged ranges once so many duplicate entries cannot cause repeated shifts.
    std::sort(edits.begin(), edits.end(), [](const Edit& left, const Edit& right) {
        return left.span.start < right.span.start;
    });
    const QByteArrayView original(config.bytes);
    QByteArray updated;
    updated.reserve(original.size());
    qsizetype copiedThrough = 0;
    for (const auto& edit : edits) {
        updated.append(original.sliced(copiedThrough, edit.span.start - copiedThrough));
        updated.append(edit.replacement);
        copiedThrough = edit.span.end;
    }
    updated.append(original.sliced(copiedThrough));
    if (updated.size() > maxConfigBytes)
        return configError(path, QStringLiteral("Configuration would exceed the size limit."));

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(updated) != updated.size() ||
        !file.commit()) {
        return configError(path, file.errorString());
    }
    return {};
}

}  // namespace ModLoadPreferences
