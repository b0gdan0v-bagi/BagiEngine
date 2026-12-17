#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <expected>

namespace BECore {

    class UIScreenContent;
    struct ContentReferenceSources;

    /**
     * @brief Reads the text of a `.ui.xml` file into @p out, a new one, as a canvas reads its `source`
     *
     * @return A line for every part that did not load, `line N: ...`; what could be read is in @p out
     */
    [[nodiscard]] Vector<String> ReadScreenText(StringView text, UIScreenContent& out);

    /// A part of a screen that does not load (`Read`, with no field) or a broken reference (`Reference`, @p field its property path in the screen)
    using ScreenFaultFn = FunctionRef<void(ContentFindingKind kind, StringView field, StringView message)>;

    /// Calls @p report for what is wrong with @p text, the text of a `.ui.xml` file
    void FindScreenFaults(StringView text, const ContentReferenceSources& references, ScreenFaultFn report);

    /**
     * @brief Edits @p root, the root element of a `.ui.xml` file that loads as the form @p base, so that it loads as the form @p current
     *
     * Both are the normal forms of `UIScreenContent`. An element or a component added to or taken out of a list is added to or taken out of the file
     * at its place (`PatchListRuns`, which says what is kept), a field that differs is patched in its element, and everything the forms do not say
     * (comments, the order of attributes, an element switched off, a second component of a class, the variants) stays. A list or an element of the
     * file that is not the one @p base was read from changes nothing: the check of a save finds that the file does not load as the document.
     */
    void PatchScreenForms(pugi::xml_node root, StringView current, StringView base);

    /**
     * @brief A `.ui.xml` screen edited as data, as a document of the `doc_*` methods: no canvas holds it and none follows its edits
     *
     * An address is a property path alone, into the screen (`elements[0].children[1].style.x.value`). What a save keeps and what a change of the file
     * does: `CLAUDE.md` of this folder, "Screen documents". Main thread only.
     */
    class UIFileDocument final : public XmlFileDocument {
    public:
        /// What follows a save that wrote the file @p path; it may add notes to that save's
        using AfterSave = MoveOnlyFunction<void(PoolString path, Vector<String>& notes)>;

        /// The document of the screen at the virtual path @p path in @p fileSystem, which outlives it. Nothing is read before the first Refresh() or
        /// operation
        UIFileDocument(const FileSystem& fileSystem, PoolString path, AfterSave afterSave = {}) : XmlFileDocument(fileSystem), _path(path), _afterSave(std::move(afterSave)) {}

        [[nodiscard]] PoolString GetPath() const {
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
        [[nodiscard]] String DescribeParseError(StringView text) const override;
        [[nodiscard]] std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const override;
        void PatchRoot(pugi::xml_node root, StringView current, StringView base) override;
        [[nodiscard]] Optional<String> RewriteRoot(pugi::xml_node root, StringView form) override;
        [[nodiscard]] String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) override;
        void AppendSaveNotes(Vector<String>& notes) override;

        /// Puts into @p out, a new one, what the current form loads as, after Refresh() and for an @p address of a path alone
        [[nodiscard]] std::expected<void, ControlError> Load(const ContentAddress& address, UIScreenContent& out);

        /**
         * @brief Makes the form of @p content, which a list edit changed, the current one as one step @p label; @p path names the list in a refusal
         *
         * A load that drops part of the elements (a second component of a class) refuses: `component_exists` when @p intoComponents, else `invalid_params`.
         */
        [[nodiscard]] std::expected<void, ControlError> Keep(const UIScreenContent& content, StringView path, StringView label, bool intoComponents);

        PoolString _path;
        AfterSave _afterSave;
    };

}  // namespace BECore
