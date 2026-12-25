#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class ConfigDocumentStore;
    class ConfigContentDocument;
    struct ContentRoot;
    struct EditableConfigEntry;

    /**
     * @brief The configs as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`), over the sessions of a store
     *
     * Lists every loaded XML config that is no content file (`IsContentRoot`) and not the sprite library, a document of its own. `Open` holds the session of a config that opens as objects, so its
     * edits and steps are those of every editor of the store and stay while the panel shows another config; a config edited as text is `not_editable`; a content file and the sprite library are none
     * of its files. An open document is a held session. What `create` makes comes from the store's registries (`ConfigDocumentStore::GetTypes`): a row and
     * a new file per cooker, editable config and type folder of a content root.
     */
    class ConfigDocumentSource final : public ContentDocumentSource {
    public:
        /// Over @p store, which outlives the source; @p written is called after each write and each save of a client
        ConfigDocumentSource(ConfigDocumentStore& store, MoveOnlyFunction<void()> written);
        ~ConfigDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Config;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;
        void AppendNewKinds(Vector<NewContentKind>& out) override;
        /// A config whose stem a type of the program claims, a document of a content root, and a document found by its root element
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override;

    private:
        /// Create() of `config/<stem>.xml`; @p byRoot is the registration whose word the request names, null for `config`
        [[nodiscard]] std::expected<ContentDocument*, ControlError> CreateConfigFile(const NewContentRequest& request, const EditableConfigEntry* byRoot);
        /// Create() of a document of the type folder @p typeIndex of @p root
        [[nodiscard]] std::expected<ContentDocument*, ControlError> CreateContentFile(const ContentRoot& root, size_t typeIndex, StringView path);
        /// The row of `config/<stem>.xml`, which @p stem claims as a new file of @p text
        void AppendStemKind(StringView stem, StringView text, Vector<NewContentKind>& out) const;
        /// The document of the held config @p name
        ContentDocument& DocumentOf(PoolString name);

        ConfigDocumentStore& _store;
        MoveOnlyFunction<void()> _written;
        UnorderedPoolMap<UniquePtr<ConfigContentDocument>> _documents;  // by config name; each finds its session in the store when asked
    };

}  // namespace BECore
