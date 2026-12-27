#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <BECore/Widgets/XmlShape.h>
#include <BECore/Widgets/XmlShapeTree.h>
#include <expected>

namespace BECore {

    /// The `doc_list` row of a shaped file: the id `config:<name>`, @p path as given, and the file a save of @p file writes (none for an empty @p file)
    [[nodiscard]] EditorDocumentState MakeXmlShapeRow(const FileSystem& fileSystem, StringView name, StringView path, bool dirty, const Path& file);

    /**
     * @brief A hand-read XML file edited as data by the shape it is registered with (`Widgets/XmlShape.h`), as a document of the `doc_*` methods
     *
     * The normal form is the file's own structure (`WriteShapeForm`), so the flat lists of `TextConfig.xml` and `UIStrings.xml` need no wrapper. An
     * address is a property path of names and `[i]` (`families[1].faces[0].weight`): an attribute is a leaf, a list and an element are the targets
     * of `Put`, `ListInsert` and `ListRemove`. A save patches the file by the difference of the two forms and never rewrites it whole, so comments,
     * the spelling of what did not change and the attributes and elements the shape does not name stay (`PatchRoot`); the check of the entry runs
     * before it (`FindSaveProblems`). A change of the file on disk drops the unsaved edits and the next save notes it, unless it moved nothing the
     * person can edit (at most the layout and the root's read only attributes, such as a version stamp): the edits then stay. Main thread only.
     */
    class XmlShapeDocument final : public XmlFileDocument {
    public:
        /// The file to edit, or the reason there is none; asked by every operation, so a file that appears or goes is seen
        using FindFileFn = MoveOnlyFunction<std::expected<Path, String>()>;

        /**
         * @param fileSystem Outlives the document
         * @param entry The shape, the root element and the check; outlives the document (a registry never moves its entries)
         * @param name The document in its id (`config:<name>`)
         * @param path What the row calls its `path`: a virtual path, or the name of a file of the project folder
         */
        XmlShapeDocument(const FileSystem& fileSystem, const XmlShapedConfigEntry& entry, String name, String path, FindFileFn findFile);

        [[nodiscard]] const String& GetName() const {
            return _name;
        }

        [[nodiscard]] const String& GetPath() const {
            return _path;
        }

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value) override;
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) override;
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings) override;

    private:
        [[nodiscard]] String LogName() const override;
        [[nodiscard]] String ClientName() const override;
        [[nodiscard]] std::expected<Path, String> FindFile() const override;
        [[nodiscard]] std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const override;
        void PatchRoot(pugi::xml_node root, StringView current, StringView base) override;
        [[nodiscard]] Optional<String> RewriteRoot(pugi::xml_node root, StringView form) override;
        [[nodiscard]] String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) override;
        [[nodiscard]] Vector<String> FindSaveProblems() const override;
        void AppendSaveNotes(Vector<String>& notes) override;

        /// The tree of the current form, after Refresh() and for an @p address of a path alone
        [[nodiscard]] std::expected<XmlShapeTree, ControlError> Load(const ContentAddress& address);

        /// The tree of the current form; the form is one this document wrote
        [[nodiscard]] XmlShapeTree CurrentTree() const;

        /// Makes @p tree the current form as one step called @p label, unless it writes a read only attribute otherwise than the file holds it
        [[nodiscard]] std::expected<void, ControlError> CommitTree(const XmlShapeTree& before, const XmlShapeTree& tree, StringView label);

        const XmlShapedConfigEntry& _entry;
        String _name;
        String _path;
        FindFileFn _findFile;
    };

}  // namespace BECore
