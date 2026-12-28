#include "StringReferences.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>

namespace BECore {

    namespace {

        /// The table itself: its texts are what `{#key}` is replaced with, never a use of a key
        constexpr StringView kStringTableFile = "UIStrings.xml";
        constexpr StringView kXmlExtension = ".xml";
        constexpr Array<StringView, 2> kScreenSuffixes = {".ui.xml", ".ui.html"};
        constexpr Array<StringView, 1> kConfigExtensions = {kXmlExtension};
        constexpr Array<StringView, 3> kAssetExtensions = {kXmlExtension, ".html", kScriptExtension};

        struct ContentFile {
            PoolString mount;
            StringView virtualPath;
            Path file;
            String text;
        };

        void ForEachContentFile(const FileSystem& files, FunctionRef<void(const ContentFile&)> visit) {
            const auto walk = [&](PoolString mount, Span<const StringView> extensions) {
                for (const PoolString virtualPath : files.EnumerateFiles(mount, extensions)) {
                    if (mount == MountPoints::config && PathFilename(virtualPath.ToStringView()) == kStringTableFile) {
                        continue;
                    }
                    ContentFile content{mount, virtualPath.ToStringView(), files.ResolvePath(virtualPath.ToStringView()), {}};
                    std::expected<String, String> text = ReadTextFile(content.file.View());
                    if (!text) {
                        LOG_WARNING("[StringReferences] {} is not searched: {}", content.virtualPath, text.error());
                        continue;
                    }
                    content.text = eastl::move(*text);
                    visit(content);
                }
            };
            walk(MountPoints::config, kConfigExtensions);
            walk(MountPoints::assets, kAssetExtensions);
        }

        /// A node file or a screen that is the game's own: a lower root is not edited from here, nor is a scene file, since a
        /// write of the program loads no scene again and the live one, with the old text, can be saved over the rewrite
        bool IsRewritable(const FileSystem& files, const ContentFile& content, pugi::xml_node root) {
            const Path& overlay = files.GetContentOverlay();
            if (!content.file.IsUnder(files.GetRootPath() / content.mount.ToStringView()) && (overlay.Empty() || !content.file.IsUnder(overlay))) {
                return false;
            }
            if (eastl::any_of(kScreenSuffixes.begin(), kScreenSuffixes.end(), [&content](StringView suffix) { return AsciiText::EndsWithIgnoreCase(content.virtualPath, suffix); })) {
                return true;
            }
            return StringView{root.name()} == kNodeFileRootName;
        }

        bool HasAttributeValue(const pugi::xml_document& document, StringView value) {
            return static_cast<bool>(document.find_node([value](const pugi::xml_node& node) {
                for (const pugi::xml_attribute attribute : node.attributes()) {
                    if (value == StringView{attribute.value()}) {
                        return true;
                    }
                }
                return false;
            }));
        }

        /// Appends the uses of @p keys in one file
        void AppendUses(const FileSystem& files, const ContentFile& content, Span<const StringView> keys, Vector<StringUse>& out) {
            const StringView text = content.text;
            if (eastl::none_of(keys.begin(), keys.end(), [text](StringView key) { return text.find(key) != StringView::npos; })) {
                return;
            }
            // A file that does not parse has no root and no attributes: its `{#key}` are still found. A script is never read
            // as markup, or a string in it that looks like a node file would have a rename write the script
            pugi::xml_document document;
            if (AsciiText::EndsWithIgnoreCase(content.virtualPath, kScriptExtension) || !document.load_buffer(text.data(), text.size())) {
                document.reset();
            }
            const StringUseMark mark = IsRewritable(files, content, document.document_element()) ? StringUseMark::Rewritten : StringUseMark::Listed;
            for (const StringView key : keys) {
                bool referenced = false;
                for (auto reference = UIStrings::FindReference(text); reference && !referenced; reference = UIStrings::FindReference(text, reference->end)) {
                    referenced = reference->key == key;
                }
                if (referenced) {
                    out.push_back({String{content.virtualPath}, String{key}, mark, {}});
                }
                if (HasAttributeValue(document, key)) {
                    out.push_back({String{content.virtualPath}, String{key}, StringUseMark::BareValue, {}});
                }
            }
        }

        /// @p text with every reference to a `from` naming its `to`, in one pass: two keys may swap their names
        String RenameInText(StringView text, Span<const StringTableDocument::Rename> renames) {
            String result;
            result.reserve(text.size());
            size_t copied = 0;
            while (const auto reference = UIStrings::FindReference(text, copied)) {
                const auto rename = eastl::find_if(renames.begin(), renames.end(), [&reference](const StringTableDocument::Rename& item) { return StringView{item.from} == reference->key; });
                result.append(text.data() + copied, reference->begin - copied);
                if (rename != renames.end()) {
                    result.append("{#");
                    result.append(rename->to);
                    if (!reference->parameter.empty()) {
                        result.push_back('|');
                        result.append(reference->parameter.data(), reference->parameter.size());
                    }
                    result.push_back('}');
                } else {
                    result.append(text.data() + reference->begin, reference->end - reference->begin);
                }
                copied = reference->end;
            }
            result.append(text.data() + copied, text.size() - copied);
            return result;
        }

        /// @return why the file was not written, empty when it was
        String WriteContentFile(const FileSystem& files, ConfigManager& configs, const ContentFile& content, StringView text) {
            const StringView stem = PathStem(content.virtualPath);
            if (content.mount == MountPoints::config && configs.HasConfig(stem)) {
                const PoolString name = PoolString::Intern(stem);
                if (configs.GetConfigFilePath(name) == content.file) {
                    return configs.SaveConfigText(name, text) ? String{} : String{"the config was not saved, the log says why"};
                }
            }
            const Path written = files.WriteTarget(content.file);
            const std::expected<void, String> saved = WriteFileAtomicallyThroughLink(written.View(), text);
            if (!saved) {
                return saved.error();
            }
            NoteProjectFileWritten(files, written);
            return String{};
        }

    }  // namespace

    Vector<StringUse> FindStringUses(const FileSystem& files, StringView key) {
        BE_PROFILE_SCOPE("FindStringUses");
        Vector<StringUse> uses;
        const Array<StringView, 1> keys = {key};
        ForEachContentFile(files, [&](const ContentFile& content) { AppendUses(files, content, keys, uses); });
        return uses;
    }

    Vector<StringUse> RenameStringReferences(const FileSystem& files, ConfigManager& configs, Span<const StringTableDocument::Rename> renames, FunctionRef<bool(StringView virtualPath)> isHeld) {
        BE_PROFILE_SCOPE("RenameStringReferences");
        Vector<StringView> keys;
        keys.reserve(renames.size());
        for (const StringTableDocument::Rename& rename : renames) {
            keys.push_back(rename.from);
        }

        Vector<StringUse> uses;
        if (keys.empty()) {
            return uses;
        }
        ForEachContentFile(files, [&](const ContentFile& content) {
            const size_t first = uses.size();
            AppendUses(files, content, keys, uses);
            const auto isRewritten = [](const StringUse& use) { return use.mark == StringUseMark::Rewritten; };
            if (eastl::none_of(uses.begin() + first, uses.end(), isRewritten)) {
                return;
            }
            const String problem = isHeld(content.virtualPath) ? String{"it has unsaved edits"} : WriteContentFile(files, configs, content, RenameInText(content.text, renames));
            if (problem.empty()) {
                return;
            }
            for (size_t i = first; i < uses.size(); ++i) {
                if (isRewritten(uses[i])) {
                    uses[i].mark = StringUseMark::Listed;
                    uses[i].problem = problem;
                }
            }
        });
        return uses;
    }

}  // namespace BECore
