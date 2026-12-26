#include "MaterialDocument.h"

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/Material/MaterialEdits.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        // The names a material file spells itself with
        constexpr const char* kRootName = "Material";
        constexpr const char* kParametersName = "parameters";
        constexpr const char* kTexturesName = "textures";
        constexpr const char* kItemName = "item";
        constexpr const char* kNameName = "name";
        /// The fields of a texture item a save takes out of the file when a change brings them back to their default
        constexpr Array<const char*, 2> kOptionalTextureFields = {"wrapU", "wrapV"};
        constexpr StringView kNoListMessage =
            "a material has no list: parameters and textures are items by name; doc_put parameters.<name> or textures.<name> adds or replaces one, null takes one out";

        /// The normal form of @p asset: the element a writer of a material makes, its items by name
        String FormOf(MaterialAsset asset) {
            MaterialEdits::SortItems(asset);
            XmlSerializer serializer;
            asset.Serialize(serializer);
            pugi::xml_document document;
            pugi::xml_node root = document.append_copy(serializer.GetRootNode());
            root.set_name(kRootName);
            return XmlFieldDiff::CompactText(root);
        }

        /// The asset of a normal form, which always reads
        MaterialAsset AssetOf(StringView form) {
            std::expected<MaterialAsset, Vector<String>> asset = ReadMaterialAsset(form);
            ASSERT(asset.has_value());
            return asset ? std::move(*asset) : MaterialAsset{};
        }

        StringView NameOf(pugi::xml_node item) {
            const pugi::xml_attribute name = item.attribute(kNameName);
            return name ? name.value() : item.child_value(kNameName);
        }

        pugi::xml_node FindByName(pugi::xml_node list, StringView name) {
            return list.find_child([name](pugi::xml_node item) { return item.type() == pugi::node_element && NameOf(item) == name; });
        }

        /// The element a reader takes @p item for when nothing is written, but for @p kept, which a written item always carries
        template <typename TItem>
        void WriteDefaults(const char* kept, XmlSerializer& defaults) {
            TItem{}.Serialize(defaults);
            if (kept != nullptr) {
                pugi::xml_node node = defaults.GetRootNode();
                node.remove_attribute(kept);
            }
        }

        void LeaveOutDefaults(Span<const char* const> fields, pugi::xml_node now, pugi::xml_node was, pugi::xml_node defaults, pugi::xml_node item) {
            for (const char* field : fields) {
                const XmlFieldDiff::Field value = XmlFieldDiff::ReadField(now, field);
                if (value != XmlFieldDiff::ReadField(was, field) && value == XmlFieldDiff::ReadField(defaults, field)) {
                    item.remove_attribute(field);
                    item.remove_child(field);
                }
            }
        }

        /// Edits the list @p listName of @p root by the items that differ between the lists @p current and @p base of two forms
        void PatchItems(pugi::xml_node root, const char* listName, pugi::xml_node current, pugi::xml_node base, pugi::xml_node defaults, Span<const char* const> optional = {}) {
            pugi::xml_node list = root.child(listName);
            for (const pugi::xml_node was : base.children()) {
                if (!FindByName(current, NameOf(was))) {
                    list.remove_child(FindByName(list, NameOf(was)));
                }
            }
            for (const pugi::xml_node now : current.children()) {
                if (const pugi::xml_node was = FindByName(base, NameOf(now))) {
                    const pugi::xml_node item = FindByName(list, NameOf(now));
                    XmlFieldDiff::PatchChangedFields(now, was, item);
                    LeaveOutDefaults(optional, now, was, defaults, item);
                    continue;
                }
                if (!list) {
                    list = root.append_child(listName);
                }
                XmlFieldDiff::AppendChangedFields(now, defaults, list.append_child(kItemName));
            }
        }

    }  // namespace

    String MaterialDocument::LogName() const {
        return Format("Material file '{}'", _path.ToStringView());
    }

    String MaterialDocument::ClientName() const {
        return Format("the material file '{}'", _path.ToStringView());
    }

    std::expected<Path, String> MaterialDocument::FindFile() const {
        Path file = GetFileSystem().ResolvePath(_path.ToStringView());
        if (file.Empty()) {
            return std::unexpected(String("the file does not exist"));
        }
        return file;
    }

    String MaterialDocument::DescribeParseError(StringView text) const {
        pugi::xml_document document;
        const pugi::xml_parse_result parsed = document.load_buffer(text.data(), text.size(), pugi::parse_default, pugi::encoding_utf8);
        XmlLineIndex lines;
        lines.Assign(text);
        return Format("it does not parse: line {}: {}", lines.LineAt(parsed.offset), parsed.description());
    }

    std::expected<String, String> MaterialDocument::LoadForm(pugi::xml_node root, StringView text) const {
        std::expected<MaterialAsset, Vector<String>> asset = ReadMaterialAsset(XmlFieldDiff::CompactText(root));
        if (asset) {
            return FormOf(std::move(*asset));
        }
        // The text of the file, not that of its root, gives the finding its line
        const std::expected<MaterialAsset, Vector<String>> whole = ReadMaterialAsset(text);
        return std::unexpected(whole ? asset.error().front() : whole.error().front());
    }

    void MaterialDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        ParseForm(currentForm, current);
        ParseForm(baseForm, base);
        pugi::xml_node now = currentForm.document_element();
        pugi::xml_node was = baseForm.document_element();

        XmlSerializer parameterDefaults;
        WriteDefaults<MaterialParameter>("x", parameterDefaults);
        PatchItems(root, kParametersName, now.child(kParametersName), was.child(kParametersName), parameterDefaults.GetRootNode());
        XmlSerializer textureDefaults;
        WriteDefaults<MaterialTexture>(nullptr, textureDefaults);
        PatchItems(root, kTexturesName, now.child(kTexturesName), was.child(kTexturesName), textureDefaults.GetRootNode(), {kOptionalTextureFields.data(), kOptionalTextureFields.size()});

        // The root's own fields: the lists are patched above, by name
        for (const char* list : {kParametersName, kTexturesName}) {
            now.remove_child(list);
            was.remove_child(list);
        }
        XmlFieldDiff::PatchChangedFields(now, was, root);
    }

    Optional<String> MaterialDocument::RewriteRoot(pugi::xml_node /*root*/, StringView /*form*/) {
        // A whole write would drop the comments
        return std::nullopt;
    }

    String MaterialDocument::TakeInChange(pugi::xml_node /*root*/, StringView current, StringView base, const String& loaded) {
        return FormOf(MaterialEdits::Merge(AssetOf(loaded), AssetOf(current), AssetOf(base)));
    }

    void MaterialDocument::Follow(ResourceHandle<MaterialResource> resource) {
        _resource = std::move(resource);
        OnCurrentChanged();
    }

    void MaterialDocument::Preview(MaterialAsset asset) {
        if (_resource) {
            _resource->Reload(std::move(asset));
            // With frames on demand nothing else may ask for the frame that draws it
            CoreManager::GetFrameDemand().Request();
        }
    }

    void MaterialDocument::OnCurrentChanged() {
        if (_resource) {
            Preview(AssetOf(GetForm()));
        }
    }

    MaterialAsset MaterialDocument::GetAsset() const {
        return AssetOf(GetForm());
    }

    uint64_t MaterialDocument::GetShaderRevision() const {
        return _shaders.GetRevision();
    }

    Vector<ShaderId> MaterialDocument::GetShaderNames() const {
        return _shaders.GetNames();
    }

    MaterialDocument::Interface MaterialDocument::FindInterface(const MaterialAsset& asset) const {
        if (asset.shader.Empty()) {
            return {&LitSurfaceReflection(), {}};
        }
        if (const CompiledShader* const compiled = _shaders.Resolve(asset.shader)) {
            return {&compiled->reflection, {}};
        }
        const StringView name = asset.shader.ToStringView();
        return {nullptr, _shaders.Knows(asset.shader) ? Format("the shader '{}' does not build", name) : Format("no layer has the shader '{}'", name)};
    }

    std::expected<MaterialAsset, ControlError> MaterialDocument::Load(const ContentAddress& address) {
        if (auto pathOnly = RequirePathAddress(address); !pathOnly) {
            return std::unexpected(std::move(pathOnly.error()));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return AssetOf(GetForm());
    }

    EditorDocumentState MaterialDocument::GetInfo() const {
        return MakeMaterialDocument(GetFileSystem(), _path, HasUnsavedEdits());
    }

    std::expected<PropertyValue, ControlError> MaterialDocument::Get(const ContentAddress& address) {
        const std::expected<MaterialAsset, ControlError> asset = Load(address);
        if (!asset) {
            return std::unexpected(asset.error());
        }
        return MaterialEdits::Get(*asset, FindInterface(*asset).shader, address.path);
    }

    std::expected<void, ControlError> MaterialDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        std::expected<MaterialAsset, ControlError> asset = Load(address);
        if (!asset) {
            return std::unexpected(std::move(asset.error()));
        }
        const Interface shader = FindInterface(*asset);
        const Vector<ShaderId> names = GetShaderNames();
        if (auto written = MaterialEdits::Set(*asset, shader.shader, {names.data(), names.size()}, address.path, value); !written) {
            return written;
        }
        return Write(std::move(*asset), address.path);
    }

    std::expected<bool, ControlError> MaterialDocument::Put(const ContentAddress& address, JsonView value) {
        std::expected<MaterialAsset, ControlError> asset = Load(address);
        if (!asset) {
            return std::unexpected(std::move(asset.error()));
        }
        const Interface shader = FindInterface(*asset);
        const Vector<ShaderId> names = GetShaderNames();
        if (auto put = MaterialEdits::Put(*asset, shader.shader, {names.data(), names.size()}, address.path, value); !put) {
            return std::unexpected(std::move(put.error()));
        }
        const String held(GetForm());
        if (auto stored = Store(std::move(*asset), "Put", address.path); !stored) {
            return std::unexpected(std::move(stored.error()));
        }
        return GetForm() != held;
    }

    std::expected<ListEditResult, ControlError> MaterialDocument::ListInsert(const ContentAddress& /*address*/, Optional<size_t> /*at*/, StringView /*type*/, Optional<JsonView> /*element*/) {
        return std::unexpected(MakeControlError(ControlErrors::kNotEditable, String(kNoListMessage)));
    }

    std::expected<ListEditResult, ControlError> MaterialDocument::ListRemove(const ContentAddress& /*address*/, size_t /*at*/) {
        return std::unexpected(MakeControlError(ControlErrors::kNotEditable, String(kNoListMessage)));
    }

    std::expected<void, ControlError> MaterialDocument::Write(MaterialAsset asset, StringView path) {
        return Store(std::move(asset), "Set", path);
    }

    std::expected<void, ControlError> MaterialDocument::Store(MaterialAsset asset, StringView verb, StringView path) {
        // What is kept is what a load of it gives: a text XML cannot hold would leave a file that does not read
        const std::expected<MaterialAsset, Vector<String>> reloaded = ReadMaterialAsset(FormOf(std::move(asset)));
        if (!reloaded) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::out_of_range, Format("'{}': the material does not load with this value", path)}));
        }
        Commit(FormOf(*reloaded), Format("{} {}", verb, path));
        return {};
    }

    std::expected<void, ControlError> MaterialDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        const std::expected<MaterialAsset, ControlError> asset = Load(address);
        if (!asset) {
            return std::unexpected(asset.error());
        }
        const Interface shader = FindInterface(*asset);
        return MaterialEdits::WriteSnapshot(*asset, shader.shader, shader.error, address.path, writer);
    }

    std::expected<void, ControlError> MaterialDocument::Validate(const ContentCheckSources& sources, ContentFindings& findings) {
        const std::expected<String, ControlError> text = DryRunSave(findings);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto add = [&findings](ContentFindingKind kind, ContentSeverity severity, StringView field, StringView message) {
            ContentFinding finding;
            finding.field = String(field);
            finding.kind = kind;
            finding.message = String(message);
            finding.severity = severity;
            findings.Add(std::move(finding));
        };
        std::expected<MaterialAsset, Vector<String>> asset = ReadMaterialAsset(*text);
        if (!asset) {
            for (const String& error : asset.error()) {
                add(ContentFindingKind::Read, ContentSeverity::Error, {}, error);
            }
            return {};
        }
        const Interface shader = FindInterface(*asset);
        if (shader.shader == nullptr) {
            add(ContentFindingKind::Reference, ContentSeverity::Error, "shader", shader.error);
        } else {
            for (const String& finding : PackMaterial(*asset, *shader.shader).findings) {
                add(ContentFindingKind::Dropped, ContentSeverity::Warning, {}, finding);
            }
        }
        FindBrokenReferences([&asset](IPropertyVisitor& visitor) { asset->AcceptPropertyVisitor(visitor); }, sources.references,
                             [&add](StringView field, StringView message) { add(ContentFindingKind::Reference, ContentSeverity::Error, field, message); });
        return {};
    }

}  // namespace BECore
