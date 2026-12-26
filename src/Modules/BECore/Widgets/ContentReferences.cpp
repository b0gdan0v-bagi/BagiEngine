#include "ContentReferences.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/UI/UIListItemScope.h>

namespace BECore {

    namespace {

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr int kFamilyCheckWeight = 400;

        bool IsFileAt(const FileSystem& files, StringView virtualPath) {
            const Path file = files.ResolvePath(virtualPath);
            if (file.Empty()) {
                return false;
            }
            const Optional<FileInfo> info = GetFileInfo(file);
            return info && info->kind == FileKind::File;
        }

        /// A reference as `<node ref>` writes it, which an `asset(Node)` field takes besides a path
        bool IsNodeFileOfRef(const FileSystem& files, StringView ref) {
            if (!IsValidNodeRef(ref)) {
                return false;
            }
            return IsFileAt(files, Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension)) || IsFileAt(files, Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeBinaryExtension));
        }

        constexpr StringView kDoesNotExist = "does not exist";
        constexpr StringView kOutsideContent = "is outside the content: it is a path of this machine; bring the file in with asset_import and name its path under assets/";

        /// A path only this machine has: an absolute one, and a drive or UNC one on every platform (a content path has no colon or backslash, so
        /// the same file is judged the same wherever the check runs). It is judged before the disk is asked, since `ResolvePath` returns an existing absolute path as it is
        bool IsOutsideContent(StringView path) {
            if (PathIsAbsolute(path)) {
                return true;
            }
            const bool isDrivePath = path.size() >= 3 && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
            return isDrivePath || path.starts_with("\\\\");
        }

        /// The tail of the sentence about a texture file that cannot be used, empty when it can
        StringView TextureProblem(const FileSystem& files, PoolString texturePath) {
            const StringView path = texturePath.ToStringView();
            if (IsOutsideContent(path)) {
                return kOutsideContent;
            }
            return !path.empty() && ContentFileExists(files, path) ? StringView{} : kDoesNotExist;
        }

        /// Reads the reference fields of an object and keeps the property path of the place it is at; changes nothing
        class ReferenceVisitor final : public IPropertyVisitor {
        public:
            ReferenceVisitor(const ContentReferenceSources& sources, BrokenReferenceFn report) : _sources(sources), _report(report) {}

            bool Visit(StringView /*name*/, bool& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, float& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, double& /*value*/) override {
                return false;
            }
            bool Visit(StringView name, PoolString& value) override {
                if (value.Empty() || _fields.empty()) {
                    return false;
                }
                const StringView drawer = _fields.back()->drawer;
                if (drawer == kSpriteDrawerName) {
                    CheckSprite(name, value);
                } else if (drawer == kFontFamilyDrawerName) {
                    CheckFontFamily(name, value);
                } else if (drawer == kConfigDrawerName) {
                    CheckConfig(name, value);
                } else {
                    CheckAsset(name, value.ToStringView(), _fields.back()->asset);
                }
                return false;
            }
            bool Visit(StringView name, String& value) override {
                if (!value.empty() && !_fields.empty()) {
                    CheckAsset(name, StringView(value), _fields.back()->asset);
                }
                return false;
            }

            // A node or component reference is judged against the tree it stands in (FindReferenceProblems), not here
            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                if (info.target == ReferenceTarget::Asset && !text.Empty()) {
                    CheckAsset(name, text.ToStringView(), info.assetKind);
                }
                return false;
            }

            bool BeginCompound(StringView name) override {
                _places.push_back(_place.size());
                Append(_place, name);
                return true;
            }

            void EndCompound() override {
                _place.resize(_places.back());
                _places.pop_back();
            }

            void BeginField(const FieldAttributes& attributes) override {
                _fields.push_back(&attributes);
            }

            void EndField() override {
                _fields.pop_back();
            }

            // A hidden field is saved like any other, so its reference counts
            bool ShowsHidden() const override {
                return true;
            }

        private:
            /// A list element is labelled `[i]` and takes no dot
            static void Append(String& path, StringView name) {
                if (!path.empty() && !name.starts_with('[')) {
                    path.push_back('.');
                }
                path.append(name.data(), name.size());
            }

            void Report(StringView name, StringView message) {
                String path = _place;
                Append(path, name);
                _report(StringView(path), message);
            }

            void CheckSprite(StringView name, PoolString sprite) {
                if (_sources.library == nullptr || UIListItemScope::IsDataToken(sprite)) {
                    return;
                }
                const SpriteEntry* const entry = _sources.library->GetSprite(sprite);
                if (entry == nullptr) {
                    Report(name, Format("the sprite '{}' is not in the TextureLibrary", ShownClientText(sprite.ToStringView())));
                } else if (const StringView problem = _sources.files != nullptr ? TextureProblem(*_sources.files, entry->texturePath) : StringView{}; !problem.empty()) {
                    Report(name, Format("the texture file '{}' of the sprite '{}' {}", ShownClientText(entry->texturePath.ToStringView()), ShownClientText(sprite.ToStringView()), problem));
                }
            }

            void CheckFontFamily(StringView name, PoolString family) {
                if (_sources.text == nullptr) {
                    return;
                }
                // The rule a draw uses, so that the check never disagrees with it; the weight does not decide whether the family is known
                bool known = true;
                static_cast<void>(_sources.text->ResolveFontPath(family, kFamilyCheckWeight, &known));
                if (!known) {
                    Report(name, Format("the font family '{}' is not in the families of TextConfig.xml", ShownClientText(family.ToStringView())));
                }
            }

            void CheckConfig(StringView name, PoolString config) {
                if (_sources.configs != nullptr && !_sources.configs->HasConfig(config)) {
                    Report(name, Format("the config '{}' does not exist", ShownClientText(config.ToStringView())));
                }
            }

            void CheckAsset(StringView name, StringView value, AssetKind kind) {
                if (kind == AssetKind::None || _sources.files == nullptr) {
                    return;
                }
                const bool outside = IsOutsideContent(value);
                if (!outside && (ContentFileExists(*_sources.files, value) || (kind == AssetKind::Node && IsNodeFileOfRef(*_sources.files, value)))) {
                    return;
                }
                // `Other` is the kind of a resource class of no kind of its own, which says nothing to a reader
                const StringView kindName = kind == AssetKind::Other ? StringView("asset") : EnumUtils<AssetKind>::ToString(kind);
                Report(name, Format("the {} file '{}' {}", kindName, ShownClientText(value), outside ? kOutsideContent : kDoesNotExist));
            }

            const ContentReferenceSources& _sources;
            BrokenReferenceFn _report;
            SmallVector<const FieldAttributes*, 8> _fields;  // of the open fields, the innermost last
            SmallVector<size_t, 8> _places;                  // the length of _place before each open compound
            String _place;
        };

    }  // namespace

    bool ContentFileExists(const FileSystem& files, StringView virtualPath) {
        if (IsFileAt(files, virtualPath)) {
            return true;
        }
        const StringView mount = PoolString(MountPoints::config).ToStringView();
        if (!virtualPath.starts_with(mount) || !virtualPath.substr(mount.size()).starts_with('/') || !virtualPath.ends_with(kXmlExtension)) {
            return false;
        }
        return IsFileAt(files, Format("{}{}", virtualPath.substr(0, virtualPath.size() - kXmlExtension.size()), kBinaryExtension));
    }

    void FindBrokenReferences(FunctionRef<void(IPropertyVisitor&)> visit, const ContentReferenceSources& sources, BrokenReferenceFn report) {
        ReferenceVisitor visitor(sources, report);
        visit(visitor);
    }

    void FindMissingSpriteFiles(const TextureLibrary& library, const FileSystem& files, BrokenReferenceFn report) {
        const Vector<SpriteEntry>& sprites = library.GetAll();
        for (size_t i = 0; i < sprites.size(); ++i) {
            const SpriteEntry& sprite = sprites[i];
            const auto check = [&](StringView property, PoolString texturePath) {
                if (const StringView problem = TextureProblem(files, texturePath); !problem.empty()) {
                    const String field = Format("sprites[{}].{}", i, property);
                    const String message = Format("the texture file '{}' of the sprite '{}' {}", ShownClientText(texturePath.ToStringView()), ShownClientText(sprite.name.ToStringView()), problem);
                    report(StringView(field), StringView(message));
                }
            };
            check("texturePath", sprite.texturePath);
            if (sprite.atlas && sprite.atlas->source) {
                check("atlas.source.texturePath", sprite.atlas->source->texturePath);
            }
        }
    }

}  // namespace BECore
