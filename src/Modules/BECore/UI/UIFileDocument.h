#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <expected>

namespace BECore {

    class UIScreenContent;

    /**
     * @brief A `.ui.xml` screen edited as data, as a document of the `doc_*` methods: no canvas holds it and none follows its edits
     *
     * An address is a property path alone, into the screen (`elements[0].children[1].style.x.value`). What a save keeps and what a change of the file
     * does: `CLAUDE.md` of this folder, "Screen documents". Main thread only.
     */
    class UIFileDocument final : public XmlFileDocument {
    public:
        /// The document of the screen at the virtual path @p path in @p fileSystem, which outlives it. Nothing is read before the first Refresh() or
        /// operation
        UIFileDocument(const FileSystem& fileSystem, PoolString path) : XmlFileDocument(fileSystem), _path(path) {}

        [[nodiscard]] PoolString GetPath() const {
            return _path;
        }

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;

    private:
        [[nodiscard]] String LogName() const override;
        [[nodiscard]] String ClientName() const override;
        [[nodiscard]] std::expected<Path, String> FindFile() const override;
        [[nodiscard]] String DescribeParseError(StringView text) const override;
        [[nodiscard]] std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const override;
        void PatchRoot(pugi::xml_node root, StringView current, StringView base) override;
        [[nodiscard]] Optional<String> RewriteRoot(pugi::xml_node root, StringView form) override;
        [[nodiscard]] String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) override;

        /// Puts into @p out, a new one, what the current form loads as, after Refresh() and for an @p address of a path alone
        [[nodiscard]] std::expected<void, ControlError> Load(const ContentAddress& address, UIScreenContent& out);

        PoolString _path;
    };

}  // namespace BECore
