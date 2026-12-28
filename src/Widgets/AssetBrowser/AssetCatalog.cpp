#include "AssetCatalog.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>

namespace BECore {

    namespace {

        constexpr bool IsSameValue(AssetTypeFilter filter, AssetKind kind) {
            return static_cast<uint8_t>(filter) == static_cast<uint8_t>(kind);
        }

        static_assert(IsSameValue(AssetTypeFilter::Texture, AssetKind::Texture) && IsSameValue(AssetTypeFilter::HeightMap, AssetKind::HeightMap), "a filter value names the kind it lets through");

        struct AssetExtension {
            StringView extension;
            AssetKind kind = AssetKind::None;
        };

        /// Every extension the browser lists, with the kind a file of it has unless a rule of `AssetKindOfName` says otherwise
        constexpr AssetExtension kAssetExtensions[] = {
            {".png", AssetKind::Texture}, {".jpg", AssetKind::Texture}, {".jpeg", AssetKind::Texture}, {".bmp", AssetKind::Texture},     {".ttf", AssetKind::Font},      {".otf", AssetKind::Font},
            {".wav", AssetKind::Sound},   {".ogg", AssetKind::Sound},   {".flac", AssetKind::Sound},   {".html", AssetKind::UiDocument}, {".glb", AssetKind::Model},     {".css", AssetKind::Other},
            {".rcss", AssetKind::Other},  {".rml", AssetKind::Other},   {".json", AssetKind::Other},   {".xml", AssetKind::Other},       {".r16", AssetKind::HeightMap},
        };

        constexpr size_t CountTextureExtensions() {
            size_t count = 0;
            for (const AssetExtension& listed : kAssetExtensions) {
                count += listed.kind == AssetKind::Texture ? 1 : 0;
            }
            return count;
        }

        constexpr Array<StringView, CountTextureExtensions()> MakeTextureExtensions() {
            Array<StringView, CountTextureExtensions()> extensions{};
            size_t at = 0;
            for (const AssetExtension& listed : kAssetExtensions) {
                if (listed.kind == AssetKind::Texture) {
                    extensions[at++] = listed.extension;
                }
            }
            return extensions;
        }

        constexpr auto kTextureExtensions = MakeTextureExtensions();

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kUiXmlSuffix = ".ui.xml";
        constexpr Array<StringView, 2> kSidecarSuffixes = {".artgen.json", ".blendsource.json"};
        /// The engine reads the scenes from the file of this name
        constexpr StringView kSceneFileName = "SceneConfig.xml";

        /// The extensions of `AddAssetExtension`. A function-local static: additions come from static initializers of other files
        Vector<String>& AddedExtensions() {
            static Vector<String> extensions;
            return extensions;
        }

        bool IsAddedExtension(StringView extension) {
            return eastl::any_of(AddedExtensions().begin(), AddedExtensions().end(), [extension](const String& added) { return AsciiText::EqualsIgnoreCase(extension, added); });
        }

        /// Whether @p virtualPath is a source document of one of @p roots: told from the text alone, so a broken one counts too
        bool IsContentDocument(StringView virtualPath, const ContentRootRegistry& roots) {
            for (const ContentRoot& root : roots.All()) {
                const String folder = Format("{}/{}/", root.mount, root.folder);
                if (virtualPath.starts_with(folder) && ClassifyContentPath(root, virtualPath.substr(folder.size())).kind == ContentPathKind::Xml) {
                    return true;
                }
            }
            return false;
        }

        /// What the file of the top layer says a `.xml` under `config` is
        AssetKind KindOfConfigFile(const FileSystem& fileSystem, StringView path) {
            // The name alone tells a scene file, so it is not read
            XmlDocument document;
            const bool loaded = PathFilename(path) != kSceneFileName && document.LoadFromFile(fileSystem.ResolvePath(path));
            return AssetKindOfConfigXml(path, loaded ? document.GetRoot().Name() : StringView());
        }

    }  // namespace

    Span<const PoolString> GetAssetMounts() {
        static const Array<PoolString, 2> mounts = {MountPoints::assets, MountPoints::config};
        return {mounts.data(), mounts.size()};
    }

    bool IsAssetSidecar(StringView virtualPath) {
        const StringView name = PathFilename(virtualPath);
        return eastl::any_of(kSidecarSuffixes.begin(), kSidecarSuffixes.end(), [name](StringView suffix) { return AsciiText::EndsWithIgnoreCase(name, suffix); });
    }

    Span<const StringView> GetTextureExtensions() {
        return {kTextureExtensions.data(), kTextureExtensions.size()};
    }

    AssetKind AssetKindOfName(StringView virtualPath) {
        return AssetKindOfName(virtualPath, ContentRootRegistry::GetInstance());
    }

    AssetKind AssetKindOfName(StringView virtualPath, const ContentRootRegistry& roots) {
        const StringView name = PathFilename(virtualPath);
        if (IsAssetSidecar(name)) {
            return AssetKind::None;
        }
        if (IsContentDocument(virtualPath, roots)) {
            return AssetKind::Config;
        }
        if (AsciiText::EndsWithIgnoreCase(name, kUiXmlSuffix)) {
            return AssetKind::UiDocument;
        }
        if (AsciiText::EndsWithIgnoreCase(name, kMaterialFileSuffix)) {
            return AssetKind::Material;
        }
        const StringView extension = PathExtension(name);
        for (const AssetExtension& listed : kAssetExtensions) {
            if (!AsciiText::EqualsIgnoreCase(extension, listed.extension)) {
                continue;
            }
            if (listed.extension == kXmlExtension && PathIsUnder(virtualPath, MountPoints::config.ToPoolString().ToStringView())) {
                return AssetKind::Config;
            }
            return listed.kind;
        }
        return IsAddedExtension(extension) ? AssetKind::Other : AssetKind::None;
    }

    void AddAssetExtension(StringView extension) {
        const bool listed =
            eastl::any_of(eastl::begin(kAssetExtensions), eastl::end(kAssetExtensions), [extension](const AssetExtension& row) { return AsciiText::EqualsIgnoreCase(extension, row.extension); });
        if (!listed && !IsAddedExtension(extension)) {
            AddedExtensions().push_back(String(extension));
        }
    }

    AssetKind AssetKindOfConfigXml(StringView virtualPath, StringView rootElementName) {
        if (PathFilename(virtualPath) == kSceneFileName) {
            return AssetKind::Scene;
        }
        return rootElementName == kNodeElementName ? AssetKind::Node : AssetKind::Config;
    }

    AssetKind AssetKindOfFile(const FileSystem& fileSystem, StringView virtualPath) {
        const AssetKind kind = AssetKindOfName(virtualPath);
        const bool inConfig = PathIsUnder(virtualPath, MountPoints::config.ToPoolString().ToStringView());
        return kind == AssetKind::Config && inConfig ? KindOfConfigFile(fileSystem, virtualPath) : kind;
    }

    void AssetCatalog::Rebuild(const FileSystem& fileSystem) {
        Vector<StringView> extensions;
        extensions.reserve(eastl::size(kAssetExtensions) + AddedExtensions().size());
        for (const AssetExtension& listed : kAssetExtensions) {
            extensions.push_back(listed.extension);
        }
        for (const String& added : AddedExtensions()) {
            extensions.push_back(added);
        }

        _files.clear();
        _folders.clear();
        StringView lastParent;
        for (const PoolString mount : GetAssetMounts()) {
            for (const PoolString path : fileSystem.EnumerateFiles(mount, Span<const StringView>(extensions.data(), extensions.size()))) {
                const StringView text = path.ToStringView();
                const AssetKind kind = AssetKindOfFile(fileSystem, text);
                if (kind == AssetKind::None) {
                    continue;
                }
                _files.push_back({path, kind});

                // Files of one folder mostly follow each other; the repeats that are left go with the sort below
                const StringView parent = PathParent(text);
                if (parent != lastParent) {
                    lastParent = parent;
                    AppendFoldersOf(text);
                }
            }
        }
        AppendConfigFiles(fileSystem);

        // PathCompare goes name by name, so a folder sorts right before what is inside it
        eastl::sort(_folders.begin(), _folders.end(), [](const AssetFolder& left, const AssetFolder& right) { return PathCompare(left.path.ToStringView(), right.path.ToStringView()) < 0; });
        _folders.erase(eastl::unique(_folders.begin(), _folders.end(), [](const AssetFolder& left, const AssetFolder& right) { return left.path == right.path; }), _folders.end());
    }

    void AssetCatalog::AppendFoldersOf(StringView path) {
        for (StringView folder = PathParent(path); !folder.empty(); folder = PathParent(folder)) {
            const auto depth = static_cast<uint32_t>(eastl::count(folder.begin(), folder.end(), '/'));
            _folders.push_back({PoolString::Intern(folder), depth});
        }
    }

    void AssetCatalog::AppendConfigFiles(const FileSystem& fileSystem) {
        const ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get();
        if (store == nullptr) {
            return;
        }
        Vector<PoolString> configs;
        AppendConfigFilePaths(store->GetConfigManager(), configs);
        HashMap<PoolString, size_t> listed;
        listed.reserve(_files.size());
        for (size_t i = 0; i < _files.size(); ++i) {
            listed[_files[i].path] = i;
        }
        for (const PoolString path : configs) {
            if (const auto found = listed.find(path); found != listed.end()) {
                AssetFile& file = _files[found->second];
                file.kind = file.kind == AssetKind::Other ? AssetKind::Config : file.kind;
            } else if (fileSystem.Exists(path.ToStringView())) {
                listed[path] = _files.size();
                _files.push_back({path, AssetKind::Config});
                AppendFoldersOf(path.ToStringView());
            }
        }
    }

    const AssetFile* AssetCatalog::Find(StringView path) const {
        for (const AssetFile& file : _files) {
            if (file.path.ToStringView() == path) {
                return &file;
            }
        }
        return nullptr;
    }

    bool AssetCatalog::HasFolder(StringView path) const {
        return eastl::any_of(_folders.begin(), _folders.end(), [path](const AssetFolder& folder) { return folder.path.ToStringView() == path; });
    }

    void AssetCatalog::CollectShown(StringView folder, StringView search, AssetTypeFilter filter, Vector<uint32_t>& out) const {
        out.clear();
        const bool directOnly = search.empty() && filter == AssetTypeFilter::All;
        for (size_t i = 0; i < _files.size(); ++i) {
            const StringView path = _files[i].path.ToStringView();
            if (directOnly) {
                if (PathParent(path) != folder) {
                    continue;
                }
            } else {
                if (!folder.empty() && !PathIsUnder(path, folder)) {
                    continue;
                }
                if (filter != AssetTypeFilter::All && !IsSameValue(filter, _files[i].kind)) {
                    continue;
                }
                if (!AsciiText::ContainsIgnoreCase(PathFilename(path), search)) {
                    continue;
                }
            }
            out.push_back(static_cast<uint32_t>(i));
        }
    }

}  // namespace BECore
