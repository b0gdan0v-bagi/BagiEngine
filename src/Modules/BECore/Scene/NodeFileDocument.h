#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/NodeFileStructure.h>
#include <BECore/Scene/SceneDocumentAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class SceneNode;

    /// One leaf of SetMany(): @p path is a property path of the node or component the address names
    struct ContentWrite {
        String path;
        PropertyValue value;
    };

    /**
     * @brief A node file edited as data, as a document of the `doc_*` methods: no scene and no live node holds it
     *
     * An address names a node by its path below the file's node (without `node`, that node itself); an id is `invalid_params`. The instances the file nests
     * are read expanded and kept as `<node ref>`: a write below one is an override of it, and one that no override can say is refused. A write takes a new
     * name too. What the document keeps, writes and does when the file changes: `CLAUDE.md` of this folder, "Node file documents". Main thread only.
     */
    class NodeFileDocument : public XmlFileDocument {
    public:
        /// How many instances of a node file the active scene holds
        using CountInstances = MoveOnlyFunction<size_t(PoolString ref)>;

        /// The document of the node file @p ref in @p fileSystem, which outlives it. Nothing is read before the first Refresh() or operation. A save that
        /// writes the file asks CoreManager's NodeFileSync to take it in; where the instances that @p countInstances finds cannot take it, it notes that
        NodeFileDocument(const FileSystem& fileSystem, PoolString ref, CountInstances countInstances = {})
            : XmlFileDocument(fileSystem), _ref(ref), _chain{ref.ToStringView()}, _countInstances(std::move(countInstances)) {}

        [[nodiscard]] PoolString GetRef() const {
            return _ref;
        }

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        /// With a `component`: a leaf is Set(), else one whole top-level field of the component is replaced (strict, all or nothing). Without one only `layer`
        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value) override;
        /// With a `component`: a list field of it, as `scene_list_insert` edits one; `value` is the element as a file holds it. Without one the path is the
        /// node's `components` (`type` or `value.type` names the class) or `children` (`value` is `{name, layer?, type?, components?}`, no `children`); `at`
        /// counts the entries of the file's list
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) override;
        /// As ListInsert() names the lists; a `<node ref>` entry of `children` goes by its `name`
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at) override;

        /**
         * @brief Writes every leaf of @p writes of the node or component @p where names (its `path` is not used) as one step of the history, without merging
         *
         * A refused write, with the error of the first one, changes nothing and records no step. Set() is the case of one.
         */
        [[nodiscard]] std::expected<void, ControlError> SetMany(const ContentAddress& where, Span<const ContentWrite> writes);

        /**
         * @brief Changes the shape of the node @p where.node names (its path below the file's node, left out: that node), one step of the history, in
         * process only as SetMany() is
         *
         * @p change splices into a copy of the form (NodeFileStructure); what it made is loaded again and must come out as it is, or nothing is
         * recorded. A path that goes through a `<node ref>`, or ends at one, is refused: an instance below the node is changed by an override of its
         * reference, which a splice cannot say. A form equal to the current one is no step. Only `where.node` is read.
         */
        [[nodiscard]] std::expected<void, ControlError> ChangeForm(const ContentAddress& where, FunctionRef<StructureEdit(NodeFormEdit&)> change, StringView label);

        /// A node made from the current form as a request makes one, the nested instances expanded; null before the first read. Changing it changes no document
        [[nodiscard]] IntrusivePtr<SceneNode> MakeView() const;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings) override;

    protected:
        /// The three-way patch of PatchNodeElement; a test overrides it with one that falls short
        void PatchRoot(pugi::xml_node root, StringView current, StringView base) override;

    private:
        /// What an address names in a node made from the current form for one request
        struct Loaded {
            IntrusivePtr<SceneNode> root;
            SceneDocumentTarget at;
        };

        [[nodiscard]] String LogName() const override;
        [[nodiscard]] String ClientName() const override;
        [[nodiscard]] std::expected<Path, String> FindFile() const override;
        [[nodiscard]] std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const override;
        /// The node files the file nests. Refused while edits wait and a reference below it is dropped that the last read did not drop
        [[nodiscard]] std::expected<String, String> ReadDependencies(StringView text) override;
        [[nodiscard]] Optional<String> RewriteRoot(pugi::xml_node root, StringView form) override;
        [[nodiscard]] String DescribeRewriteRefusal() const override;
        [[nodiscard]] String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) override;
        void AppendSaveNotes(Vector<String>& notes) override;
        [[nodiscard]] Vector<String> FindSaveProblems() const override;

        [[nodiscard]] std::expected<Loaded, ControlError> Load(const ContentAddress& address);
        /// Writes @p writes into one loaded tree and commits it once under @p label
        [[nodiscard]] std::expected<void, ControlError> WriteLeaves(const ContentAddress& where, Span<const ContentWrite> writes, StringView label);
        /**
         * @brief Keeps the tree of @p loaded, which an edit changed, as the current form under @p label
         *
         * Refused when a nested instance cannot hold the change as an override. The form is loaded once more, so that what is kept is what a load of it
         * gives; with @p mustLoadAsWritten a load that gives another form than the one written is `invalid_params` (an element the load drops).
         */
        [[nodiscard]] std::expected<void, ControlError> CommitLoaded(const Loaded& loaded, StringView label, bool mustLoadAsWritten);
        /// The `<node>` element of @p form that @p path names, or why it is none or cannot be spliced
        [[nodiscard]] std::expected<pugi::xml_node, ControlError> FindFormNode(pugi::xml_node form, StringView path) const;
        /// The normal form of what @p element, the `<node>` of the file or of a form, loads as
        [[nodiscard]] String FormOfElement(pugi::xml_node element) const;

        PoolString _ref;
        Array<StringView, 1> _chain;  // the file itself, which no reference written in it may name
        bool _cutByLimit = false;     // a load of the file dropped something for a size or nesting limit at the last read
        Vector<String> _dropped;      // the messages of the nested references that did not load at the last read
        String _lostByRewrite;        // one of those the file itself writes: the form has no element for it; empty when there is none
        CountInstances _countInstances;
    };

}  // namespace BECore
