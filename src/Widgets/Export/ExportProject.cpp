#include "ExportProject.h"

#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Text/Utf8.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportScenes.h>

namespace BECore {

    namespace {

        constexpr StringView kForbiddenCharacters = "/\\:*?\"<>|";
        constexpr StringView kTrimmedAtTheEnds = " .";
        constexpr size_t kMaxNameCodePoints = 64;
        /// The per-user folders of the player, the editor and the shader cache, the editor's bundle and zip name, and the folder of the
        /// person's Android signing key (tools/export/android_signing.py)
        constexpr StringView kReservedNames[] = {"player", "editor", "shader-cache", "bagiengine", "android-signing"};

        constexpr StringView kBundleIdPrefix = "dev.bagiengine.";
        /// macOS would take an app with one of these ids for the editor or the player itself
        constexpr StringView kTakenBundleIds[] = {"dev.bagiengine.editor", "dev.bagiengine.player"};
        constexpr StringView kSlugDroppedPrefix = "bagi";
        constexpr StringView kSlugLetterPrefix = "game";
        constexpr uint32_t kFnvOffset = 0x811C9DC5u;
        constexpr uint32_t kFnvPrime = 0x01000193u;
        // The two characters outside ASCII whose lower case the script's language gives an ASCII letter
        constexpr char32_t kCapitalDottedI = 0x130;
        constexpr char32_t kKelvinSign = 0x212A;
        constexpr char32_t kFirstNonAscii = 0x80;

        constexpr StringView kConfigFolder = "config";
        /// Refused beside the sources of `kExportShaderSources`
        constexpr StringView kShaderExtension = ".shader";

        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";
        constexpr StringView kUsageKeyPrefixes[] = {"NS", "NFC"};
        constexpr StringView kUsageKeySuffix = "UsageDescription";

        constexpr StringView kEditorLayoutFile = "imgui.ini";
        constexpr StringView kSkippedSuffixes[] = {".artgen.json", ".blendsource.json"};
        constexpr size_t kMaxContentDepth = 32;

        bool IsAsciiSpace(char32_t code) {
            return code == U' ' || (code >= U'\t' && code <= U'\r');
        }

        bool IsControl(char32_t code) {
            return code < 0x20 || (code >= 0x7F && code < 0xA0);
        }

        bool IsAsciiLetter(char32_t code) {
            return code >= U'a' && code <= U'z';
        }

        bool IsAsciiDigit(char32_t code) {
            return code >= U'0' && code <= U'9';
        }

        char32_t AsciiLower(char32_t code) {
            return code >= U'A' && code <= U'Z' ? code - U'A' + U'a' : code;
        }

        String AsciiLowerText(StringView text) {
            String lower(text.data(), text.size());
            for (char& byte : lower) {
                byte = static_cast<char>(AsciiLower(static_cast<uint8_t>(byte)));
            }
            return lower;
        }

        /// Runs of ASCII white space as one space, none at the ends; control characters and those no file name takes are dropped
        String SingleSpaced(StringView name) {
            String result;
            bool wantsSpace = false;
            size_t pos = 0;
            while (pos < name.size()) {
                const char32_t code = Utf8::DecodeNext(name, pos);
                if (IsAsciiSpace(code)) {
                    wantsSpace = !result.empty();
                    continue;
                }
                if (IsControl(code) || (code < kFirstNonAscii && kForbiddenCharacters.find(static_cast<char>(code)) != StringView::npos)) {
                    continue;
                }
                if (wantsSpace) {
                    result.push_back(' ');
                    wantsSpace = false;
                }
                Utf8::Append(result, code);
            }
            return result;
        }

        StringView TrimSpacesAndDots(StringView text) {
            const size_t first = text.find_first_not_of(kTrimmedAtTheEnds.data(), 0, kTrimmedAtTheEnds.size());
            if (first == StringView::npos) {
                return {};
            }
            const size_t last = text.find_last_not_of(kTrimmedAtTheEnds.data(), StringView::npos, kTrimmedAtTheEnds.size());
            return text.substr(first, last - first + 1);
        }

        StringView CutToCodePoints(StringView text, size_t count) {
            size_t pos = 0;
            for (size_t taken = 0; taken < count && pos < text.size(); ++taken) {
                (void)Utf8::DecodeNext(text, pos);
            }
            return text.substr(0, pos);
        }

        uint32_t Fnv1a32(StringView bytes) {
            uint32_t value = kFnvOffset;
            for (const char byte : bytes) {
                value = (value ^ static_cast<uint8_t>(byte)) * kFnvPrime;
            }
            return value;
        }

        bool IsUsageKey(StringView key) {
            for (const StringView prefix : kUsageKeyPrefixes) {
                if (!key.starts_with(prefix) || key.size() < prefix.size() + kUsageKeySuffix.size() || !key.ends_with(kUsageKeySuffix)) {
                    continue;
                }
                const StringView middle = key.substr(prefix.size(), key.size() - prefix.size() - kUsageKeySuffix.size());
                for (const char byte : middle) {
                    const char32_t lower = AsciiLower(static_cast<uint8_t>(byte));
                    if (!IsAsciiLetter(lower) && !IsAsciiDigit(lower)) {
                        return false;
                    }
                }
                return true;
            }
            return false;
        }

        std::expected<Vector<ExportUsageText>, String> ParseUsage(const JsonView& top) {
            static constexpr StringView kTopKeys[] = {"android", "apple"};
            static constexpr StringView kAppleKeys[] = {"usage"};
            if (auto checked = CheckExportJsonObject(top, "the file", kTopKeys); !checked) {
                return std::unexpected(checked.error());
            }
            Vector<ExportUsageText> result;
            const Optional<JsonView> apple = top.Find("apple");
            if (!apple) {
                return result;
            }
            if (auto checked = CheckExportJsonObject(*apple, "apple", kAppleKeys); !checked) {
                return std::unexpected(checked.error());
            }
            const Optional<JsonView> usage = apple->Find("usage");
            if (!usage) {
                return result;
            }
            if (auto checked = CheckExportJsonObject(*usage, "apple.usage", {}); !checked) {
                return std::unexpected(checked.error());
            }
            for (const JsonMember member : usage->Members()) {
                ExportUsageText entry;
                (void)member.key.ReadText(entry.key);
                if (!IsUsageKey(entry.key)) {
                    return std::unexpected(Format("apple.usage has '{}', which is no usage key (NS...UsageDescription or NFC...UsageDescription)", entry.key));
                }
                if (!member.value.ReadText(entry.text) || !IsExportSettingText(entry.text)) {
                    return std::unexpected(Format("apple.usage.{} must be a text of one line that Info.plist can carry, not empty", entry.key));
                }
                result.push_back(eastl::move(entry));
            }
            return result;
        }

        /// The Android section is ExportAndroidProject's: it does not reach a macOS app
        std::expected<Vector<ExportUsageText>, String> ReadUsageTexts(const Path& folder) {
            const Path file = folder / kExportPermissionsFile;
            String text;
            JsonTape tape;
            const auto present = ReadExportJson(file, text, tape);
            if (!present) {
                return std::unexpected(present.error());
            }
            if (!*present) {
                return Vector<ExportUsageText>{};
            }
            auto usage = ParseUsage(JsonView(tape, 0));
            if (!usage) {
                return std::unexpected(Format("'{}': {}", file.View(), usage.error()));
            }
            return usage;
        }

        /// The package has no shader tools, so a shader of the project would reach it with nothing compiled
        std::expected<void, String> CheckNoShaders(const Path& config) {
            return WalkExportContent(config, [&config](const Path& relative, FileKind kind) -> std::expected<void, String> {
                const String lowered = AsciiLowerText(relative.View());
                const StringView name(lowered.data(), lowered.size());
                if (kind == FileKind::File && (PathExtension(name) == kShaderExtension || IsExportShaderSource(name))) {
                    return std::unexpected(
                        Format("'{}': this editor cannot export a project with shaders of its own, since its package has no shader compiler; a build of the engine can", (config / relative).View()));
                }
                return {};
            });
        }

        bool IsSkippedContent(StringView name) {
            if (name.starts_with(".") || name == kEditorLayoutFile) {
                return true;
            }
            for (const StringView suffix : kSkippedSuffixes) {
                if (name.ends_with(suffix)) {
                    return true;
                }
            }
            return false;
        }

        std::expected<void, String> WalkContentFolder(const Path& folder, const Path& relative, size_t depth, ExportContentVisitor visit) {
            if (depth > kMaxContentDepth) {
                return std::unexpected(Format("'{}' is nested more than {} folders deep: does a link there lead back?", folder.View(), kMaxContentDepth));
            }
            struct Entry {
                String name;
                FileKind kind = FileKind::Other;
            };
            Vector<Entry> entries;
            const auto listed = WalkDirectory(folder.View(), WalkMode::Folder, [&entries](StringView name, FileKind kind) {
                if (!IsSkippedContent(name)) {
                    entries.push_back(Entry{String(name.data(), name.size()), kind});
                }
                return true;
            });
            if (!listed) {
                return std::unexpected(listed.error());
            }
            for (const Entry& entry : entries) {
                const Path below = relative / entry.name;
                if (auto visited = visit(below, entry.kind); !visited) {
                    return visited;
                }
                if (entry.kind == FileKind::Directory) {
                    if (auto walked = WalkContentFolder(folder / entry.name, below, depth + 1, visit); !walked) {
                        return walked;
                    }
                }
            }
            return {};
        }

    }  // namespace

    bool IsExportBlank(char32_t code) {
        return IsAsciiSpace(code) || (code >= 0x1C && code <= 0x1F) || code == 0x85 || code == 0xA0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200A) || code == 0x2028 || code == 0x2029 ||
               code == 0x202F || code == 0x205F || code == 0x3000;
    }

    bool IsExportSettingText(StringView text) {
        bool blank = true;
        size_t pos = 0;
        while (pos < text.size()) {
            const char32_t code = Utf8::DecodeNext(text, pos);
            if (IsControl(code) || code == 0xFFFE || code == 0xFFFF) {
                return false;
            }
            blank = blank && IsExportBlank(code);
        }
        return !blank;
    }

    std::expected<bool, String> ReadExportJson(const Path& file, String& text, JsonTape& tape) {
        if (!GetFileInfo(file)) {
            return false;
        }
        auto read = ReadTextFile(file);
        if (!read) {
            return std::unexpected(read.error());
        }
        text = eastl::move(*read);
        StringView json(text.data(), text.size());
        if (json.starts_with(kUtf8Bom)) {
            json.remove_prefix(kUtf8Bom.size());
        }
        if (const auto parsed = tape.Parse(json); !parsed) {
            return std::unexpected(Format("'{}' cannot be read: {} at offset {}", file.View(), parsed.error().message, parsed.error().offset));
        }
        return true;
    }

    std::expected<void, String> CheckExportJsonObject(const JsonView& value, StringView where, Span<const StringView> keys) {
        if (!value.IsObject()) {
            return std::unexpected(Format("{} must be an object", where));
        }
        Vector<String> seen;
        String key;
        for (const JsonMember member : value.Members()) {
            (void)member.key.ReadText(key);
            if (eastl::find(seen.begin(), seen.end(), key) != seen.end()) {
                return std::unexpected(Format("the key '{}' is twice in {}", key, where));
            }
            if (!keys.empty() && eastl::find(keys.begin(), keys.end(), StringView(key.data(), key.size())) == keys.end()) {
                return std::unexpected(Format("unknown key '{}' in {}", key, where));
            }
            seen.push_back(key);
        }
        return {};
    }

    std::expected<String, String> ExportProgramName(StringView manifestName) {
        const String spaced = SingleSpaced(manifestName);
        const StringView trimmed = TrimSpacesAndDots(StringView(spaced.data(), spaced.size()));
        const StringView cut = TrimSpacesAndDots(CutToCodePoints(trimmed, kMaxNameCodePoints));
        if (cut.empty()) {
            return std::unexpected(Format("the project's name '{}' leaves no file name: give it letters or digits in {}", manifestName, kProjectManifestFile));
        }
        String name(cut.data(), cut.size());
        const String lower = AsciiLowerText(cut);
        for (const StringView reserved : kReservedNames) {
            if (StringView(lower.data(), lower.size()) == reserved) {
                return std::unexpected(Format("an app cannot be named '{}', which the engine's own programs use: rename the project in {}", name, kProjectManifestFile));
            }
        }
        const String id = ExportBundleId(name);
        for (const StringView taken : kTakenBundleIds) {
            if (StringView(id.data(), id.size()) == taken) {
                return std::unexpected(Format("an app cannot be named '{}': its bundle id {} is that of one of the engine's programs; rename the project in {}", name, id, kProjectManifestFile));
            }
        }
        return name;
    }

    String ExportBundleId(StringView programName) {
        String slug;
        bool ascii = true;
        size_t pos = 0;
        while (pos < programName.size()) {
            char32_t code = Utf8::DecodeNext(programName, pos);
            ascii = ascii && code < kFirstNonAscii;
            if (code == kCapitalDottedI) {
                code = U'i';
            } else if (code == kKelvinSign) {
                code = U'k';
            }
            code = AsciiLower(code);
            if (IsAsciiLetter(code) || IsAsciiDigit(code)) {
                slug.push_back(static_cast<char>(code));
            }
        }
        if (slug.size() > kSlugDroppedPrefix.size() && StringView(slug.data(), slug.size()).starts_with(kSlugDroppedPrefix)) {
            slug.erase(0, kSlugDroppedPrefix.size());
        }
        if (slug.empty() || !IsAsciiLetter(static_cast<uint8_t>(slug.front()))) {
            slug.insert(0, kSlugLetterPrefix.data(), kSlugLetterPrefix.size());
        }
        String id(kBundleIdPrefix.data(), kBundleIdPrefix.size());
        id += slug;
        // The slug drops every letter outside ASCII, so two such names would share one id
        if (!ascii) {
            id += Format("{:08x}", Fnv1a32(programName));
        }
        return id;
    }

    std::expected<ExportProject, String> ReadExportProject(const Path& folder) {
        const auto manifest = ReadProjectManifest(folder);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        auto canonical = CanonicalPath(folder.View());
        if (!canonical) {
            return std::unexpected(canonical.error());
        }
        ExportProject project;
        project.folder = Path(eastl::move(*canonical));
        const StringView startScene = manifest->_startScene.ToStringView();
        project.startScene.assign(startScene.data(), startScene.size());

        const Path config = project.folder / kConfigFolder;
        const Path sceneConfig = config / Format("{}.xml", kSceneConfigName);
        if (!GetFileInfo(sceneConfig)) {
            return std::unexpected(Format("'{}' is missing, so the project has no scene to start on", sceneConfig.View()));
        }
        const auto scenes = ReadExportScenes({&config, 1});
        if (!scenes) {
            return std::unexpected(Format("'{}': {}", sceneConfig.View(), scenes.error()));
        }
        if (eastl::find(scenes->begin(), scenes->end(), project.startScene) == scenes->end()) {
            return std::unexpected(Format("'{}': startScene '{}' is no scene of '{}'", (project.folder / kProjectManifestFile).View(), project.startScene, sceneConfig.View()));
        }

        if (auto checked = CheckNoShaders(config); !checked) {
            return std::unexpected(checked.error());
        }
        auto usage = ReadUsageTexts(project.folder);
        if (!usage) {
            return std::unexpected(usage.error());
        }
        project.usage = eastl::move(*usage);
        auto name = ExportProgramName(StringView(manifest->_name.data(), manifest->_name.size()));
        if (!name) {
            return std::unexpected(name.error());
        }
        project.name = eastl::move(*name);
        project.title = manifest->_name;
        return project;
    }

    std::expected<void, String> WalkExportContent(const Path& folder, ExportContentVisitor visit) {
        return WalkContentFolder(folder, {}, 0, visit);
    }

}  // namespace BECore
