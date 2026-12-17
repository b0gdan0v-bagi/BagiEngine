#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <expected>

namespace BECore {

    class ShaderLibrary;

    /**
     * @brief A `.material.xml` file edited as data, as a document of the `doc_*` methods (`MaterialEdits.h` has the addresses)
     *
     * The normal forms hold the items by name, so the order of a file is no part of what it loads as. A save patches the file by name and keeps its
     * comments; a change of the file under unsaved edits merges them by name. Main thread only: the shader of the material is compiled when it has to be.
     */
    class MaterialDocument final : public XmlFileDocument {
    public:
        /// The document of the material at the virtual path @p path in @p fileSystem; it and @p shaders outlive the document. Nothing is read before
        /// the first Refresh() or operation
        MaterialDocument(const FileSystem& fileSystem, ShaderLibrary& shaders, PoolString path) : XmlFileDocument(fileSystem), _shaders(shaders), _path(path) {}

        /// The interface of a material's shader: null with the reason when it has none
        struct Interface {
            const ShaderReflection* shader = nullptr;  ///< the library's or the lit surface's: good until the library changes
            String error;
        };

        [[nodiscard]] PoolString GetPath() const {
            return _path;
        }

        /// The material as it is, unsaved edits included; after a Refresh() that succeeded. Reads no file
        [[nodiscard]] MaterialAsset GetAsset() const;

        /// The interface of the shader of @p asset, compiling it when it has to be
        [[nodiscard]] Interface FindInterface(const MaterialAsset& asset) const;

        /// Moves when a shader is replaced, which may change what FindInterface() and GetShaderNames() answer
        [[nodiscard]] uint64_t GetShaderRevision() const;

        /// The values `shader` takes besides `""`
        [[nodiscard]] Vector<ShaderId> GetShaderNames() const;

        /// Gives @p resource, the one of the file, the current form now and at every change of it, so what draws with the file shows the unsaved
        /// edits. After a Refresh() that succeeded
        void Follow(ResourceHandle<MaterialResource> resource);

        /// Makes @p asset the material by one step, for a window's change of several values at once; @p path names what changed in the step's label.
        /// Refused, with nothing changed, when the material would not load. After a Refresh() that succeeded
        [[nodiscard]] std::expected<void, ControlError> Write(MaterialAsset asset, StringView path);

        /// Shows @p asset in the followed resource with no step of the history, as a drag of a value does; a preview of the current form takes it back
        void Preview(MaterialAsset asset);

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        /// A parameter or a texture by name, or the whole `parameters` / `textures` (`MaterialEdits::Put`); a leaf takes a scalar
        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value) override;
        /// A material has no list: its items are named, so these two say what to use
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) override;
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings) override;

    private:
        [[nodiscard]] String LogName() const override;
        [[nodiscard]] String ClientName() const override;
        [[nodiscard]] std::expected<Path, String> FindFile() const override;
        [[nodiscard]] String DescribeParseError(StringView text) const override;
        [[nodiscard]] std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const override;
        void PatchRoot(pugi::xml_node root, StringView current, StringView base) override;
        [[nodiscard]] Optional<String> RewriteRoot(pugi::xml_node root, StringView form) override;
        [[nodiscard]] String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) override;
        void OnCurrentChanged() override;

        /// The asset of the current form, after Refresh() and for an @p address of a path alone
        [[nodiscard]] std::expected<MaterialAsset, ControlError> Load(const ContentAddress& address);

        /// Write() with the step labelled `<verb> <path>`
        [[nodiscard]] std::expected<void, ControlError> Store(MaterialAsset asset, StringView verb, StringView path);

        ShaderLibrary& _shaders;
        PoolString _path;
        ResourceHandle<MaterialResource> _resource;  ///< empty until Follow()
    };

}  // namespace BECore
