#include "DocumentControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/FileSystem/ProjectNotes.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControlAnswers.h>
#include <BECore/Widgets/DocumentStartSettings.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        /// The word of `doc_list`'s `scope` that keeps every row
        constexpr StringView kAllScopes = "all";

        /// The bytes of the address a step keeps of a client's write
        constexpr size_t kMaxDescribedAddressBytes = 256;

        struct DocumentContext : RefCounted {
            DocumentContext(ControlService& control, ContentDocuments& sources, const EditorDocuments& editorPanels, EditorRunsProvider provider, const FileSystem* projectFiles)
                : service(control), documents(sources), panels(editorPanels), editorRuns(std::move(provider)), files(projectFiles) {}

            ControlService& service;
            ContentDocuments& documents;
            const EditorDocuments& panels;
            EditorRunsProvider editorRuns;
            const FileSystem* files = nullptr;
        };

        /// What the methods that take a `document` work on
        struct RequestedDocument {
            String id;
            ContentDocument* document = nullptr;
        };

        std::unexpected<ControlError> Refused(StringView code, String message) {
            return std::unexpected(MakeControlError(code, std::move(message)));
        }

        /// Why nothing reaches the document of which @p matches picks the editor row: its kind has no source, or it is unknown, as @p unknown says
        std::unexpected<ControlError> RefuseMissing(const ContentDocuments& documents, const EditorDocuments& panels, FunctionRef<bool(const EditorDocumentState&)> matches, String unknown) {
            const Vector<EditorDocumentState> rows = panels.Collect();
            const auto row = eastl::find_if(rows.begin(), rows.end(), [&matches](const EditorDocumentState& state) { return matches(state); });
            if (row != rows.end() && !documents.Supports(row->kind)) {
                return Refused(ContentDocumentErrors::kUnsupportedKind, Format("the '{}' documents are not edited through the doc methods", EditorDocumentKindName(row->kind).ToStringView()));
            }
            return Refused(ContentDocumentErrors::kUnknownDocument, std::move(unknown));
        }

        std::expected<RequestedDocument, ControlError> RequireDocument(const DocumentContext& context, JsonView params) {
            std::expected<String, ControlError> id = RequireParamString(params, "document");
            if (!id) {
                return std::unexpected(std::move(id.error()));
            }
            const std::expected<ContentDocument*, ControlError> document = RequireOpenDocument(context.documents, context.panels, *id);
            if (!document) {
                return std::unexpected(document.error());
            }
            return RequestedDocument{std::move(*id), *document};
        }

        /// RequireDocument for a read: a listed file that is not open is opened first, and one that does not open answers what `doc_open` would. Not a
        /// scene's, since every scene is listed with the one file that opens the active scene
        std::expected<RequestedDocument, ControlError> RequireReadableDocument(const DocumentContext& context, JsonView params) {
            const std::expected<String, ControlError> id = RequireParamString(params, "document");
            if (id && context.documents.Find(*id) == nullptr && !DocumentIdName(EditorDocumentKind::Scene, *id)) {
                Vector<EditorDocumentState> files;
                context.documents.AppendFiles(std::nullopt, files);
                const auto file = eastl::find_if(files.begin(), files.end(), [&id](const EditorDocumentState& row) { return row.id == *id; });
                if (file != files.end()) {
                    if (const auto opened = context.documents.Open(file->path); !opened) {
                        return std::unexpected(opened.error());
                    }
                }
            }
            return RequireDocument(context, params);
        }

        /// `path`, which may be left out unless @p needsPath, and `node`, `component` and `index`, which the document takes or refuses
        std::expected<ContentAddress, ControlError> ReadAddress(JsonView params, bool needsPath) {
            ContentAddress address;
            if (needsPath || FindGivenParam(params, "path")) {
                std::expected<String, ControlError> path = RequireParamString(params, "path");
                if (!path) {
                    return std::unexpected(std::move(path.error()));
                }
                address.path = std::move(*path);
            }
            if (FindGivenParam(params, "node")) {
                auto node = RequireParamNode(params);
                if (!node) {
                    return std::unexpected(std::move(node.error()));
                }
                address.node = std::move(*node);
            }
            if (FindGivenParam(params, "component")) {
                std::expected<String, ControlError> component = RequireParamString(params, "component");
                if (!component) {
                    return std::unexpected(std::move(component.error()));
                }
                address.component = std::move(*component);
            }
            if (FindGivenParam(params, "index")) {
                if (!address.component) {
                    return Refused(ControlErrors::kInvalidParams, "'index' picks among the components of one type: it takes 'component'");
                }
                const auto index = ReadParamCount(params, "index", 0, 0, Scene::kMaxComponentsPerNode - 1);
                if (!index) {
                    return std::unexpected(index.error());
                }
                address.index = *index;
            }
            return address;
        }

        /// The kind `doc_list` is asked for; nothing when the params name none
        std::expected<Optional<EditorDocumentKind>, ControlError> ReadKind(JsonView params) {
            if (!FindGivenParam(params, "kind")) {
                return std::nullopt;
            }
            const std::expected<String, ControlError> name = RequireParamString(params, "kind");
            if (!name) {
                return std::unexpected(name.error());
            }
            for (const EditorDocumentKind kind : EnumUtils<EditorDocumentKind>::Values()) {
                if (EditorDocumentKindName(kind).ToStringView() == StringView(*name)) {
                    return Optional<EditorDocumentKind>(kind);
                }
            }
            return Refused(ControlErrors::kInvalidParams, Format("'{}' is no document kind", ShownClientText(*name)));
        }

        /// The scope `doc_list` is asked for: `all`, the default, is nothing
        std::expected<Optional<EditorDocumentScope>, ControlError> ReadScope(JsonView params) {
            if (!FindGivenParam(params, "scope")) {
                return std::nullopt;
            }
            const std::expected<String, ControlError> name = RequireParamString(params, "scope");
            if (!name) {
                return std::unexpected(name.error());
            }
            if (StringView(*name) == kAllScopes) {
                return std::nullopt;
            }
            for (const EditorDocumentScope scope : EnumUtils<EditorDocumentScope>::Values()) {
                if (EditorDocumentScopeName(scope).ToStringView() == StringView(*name)) {
                    return Optional<EditorDocumentScope>(scope);
                }
            }
            return Refused(ControlErrors::kInvalidParams, Format("'{}' is no document scope: app, editor or {}", ShownClientText(*name), kAllScopes));
        }

        /// The answer's view of @p state, which outlives it
        DocumentRowAnswer MakeRow(const EditorDocumentState& state, bool open) {
            DocumentRowAnswer row;
            row.dirty = state.dirty;
            row.file = TextView(state.file);
            row.id = TextView(state.id);
            row.kind = EditorDocumentKindName(state.kind);
            row.name = TextView(state.name);
            row.open = open;
            row.path = TextView(state.path);
            row.scope = EditorDocumentScopeName(DocumentScopeOf(state));
            return row;
        }

        /// `doc_list {creatable: true}`
        void HandleNewKinds(ControlCall& call, DocumentContext& context) {
            Vector<NewContentKind> kinds;
            context.documents.AppendNewKinds(kinds);
            eastl::sort(kinds.begin(), kinds.end(), [](const NewContentKind& a, const NewContentKind& b) { return a.path != b.path ? a.path < b.path : a.create < b.create; });

            NewContentListAnswer answer;
            answer.kinds.reserve(kinds.size());
            for (const NewContentKind& kind : kinds) {
                NewContentKindAnswer& row = answer.kinds.emplace_back();
                row.path = TextView(kind.path);
                if (!kind.create.empty()) {
                    row.create = TextView(kind.create);
                }
                if (!kind.of.empty()) {
                    row.of.emplace(kind.of.begin(), kind.of.end());
                }
                if (!kind.reason.empty()) {
                    row.reason = TextView(kind.reason);
                }
            }
            call.ReplyObject(answer);
        }

        void HandleList(ControlCall& call, DocumentContext& context) {
            if (FindGivenParam(call.Params(), "creatable")) {
                const Optional<bool> creatable = GetParamBool(call.Params(), "creatable");
                if (!creatable) {
                    call.Fail(ControlErrors::kInvalidParams, "'creatable' is a boolean");
                    return;
                }
                if (*creatable) {
                    HandleNewKinds(call, context);
                    return;
                }
            }
            const auto kind = ReadKind(call.Params());
            if (!kind) {
                call.Fail(kind.error());
                return;
            }
            const auto scope = ReadScope(call.Params());
            if (!scope) {
                call.Fail(scope.error());
                return;
            }
            Vector<EditorDocumentState> states = context.panels.Collect();
            if (*kind) {
                states.erase(eastl::remove_if(states.begin(), states.end(), [wanted = **kind](const EditorDocumentState& state) { return state.kind != wanted; }), states.end());
            }
            Vector<EditorDocumentState> files;
            context.documents.AppendFiles(*kind, files);
            // Of one id the row of the panel stays, with the flags of the panel
            for (EditorDocumentState& file : files) {
                const bool listed = eastl::any_of(states.begin(), states.end(), [&file](const EditorDocumentState& state) { return state.id == file.id; });
                if (!listed) {
                    states.push_back(std::move(file));
                }
            }
            if (*scope) {
                states.erase(eastl::remove_if(states.begin(), states.end(), [wanted = **scope](const EditorDocumentState& state) { return DocumentScopeOf(state) != wanted; }), states.end());
            }
            eastl::sort(states.begin(), states.end(), [](const EditorDocumentState& a, const EditorDocumentState& b) { return a.id < b.id; });

            DocumentListAnswer answer;
            answer.documents.reserve(states.size());
            for (const EditorDocumentState& state : states) {
                answer.documents.push_back(MakeRow(state, context.documents.Find(state.id) != nullptr));
            }
            call.ReplyObject(answer);
        }

        /// The word of what @p row is about, which a client may name in `create` although none is made
        String KindWordOf(const NewContentKind& row) {
            if (row.document) {
                return String(EditorDocumentKindName(*row.document).ToStringView());
            }
            String word(EnumUtils<AssetKind>::ToString(row.asset));
            if (!word.empty()) {
                word[0] = static_cast<char>(word[0] - 'A' + 'a');
            }
            return word;
        }

        /// Why @p request names no file that is made, by the rows of every kind
        std::expected<void, ControlError> CheckCreateWord(const Vector<NewContentKind>& kinds, StringView word, bool namesOf) {
            const auto made = [word](const NewContentKind& row) { return row.create == word && !row.create.empty(); };
            if (eastl::none_of(kinds.begin(), kinds.end(), made)) {
                const auto unmade = eastl::find_if(kinds.begin(), kinds.end(), [word](const NewContentKind& row) { return !row.reason.empty() && StringView(KindWordOf(row)) == word; });
                if (unmade != kinds.end()) {
                    return Refused(ControlErrors::kInvalidParams, Format("'{}' is not made by 'create': {}", word, unmade->reason));
                }
                Vector<StringView> words;
                for (const NewContentKind& row : kinds) {
                    if (!row.create.empty() && eastl::find(words.begin(), words.end(), row.create) == words.end()) {
                        words.push_back(row.create);
                    }
                }
                eastl::sort(words.begin(), words.end());
                const String list = StringUtils::Join(words, ", ");
                return Refused(ControlErrors::kInvalidParams, Format("'{}' is nothing 'create' makes: {}", ShownClientText(word), list));
            }
            if (namesOf && eastl::none_of(kinds.begin(), kinds.end(), [&made](const NewContentKind& row) { return made(row) && !row.of.empty(); })) {
                return Refused(ControlErrors::kInvalidParams, Format("create '{}' takes no 'of'", word));
            }
            return {};
        }

        void HandleCreate(ControlCall& call, DocumentContext& context, StringView path) {
            const auto word = RequireParamString(call.Params(), "create");
            if (!word) {
                call.Fail(word.error());
                return;
            }
            const bool namesOf = FindGivenParam(call.Params(), "of").has_value();
            String of;
            if (namesOf) {
                std::expected<String, ControlError> named = RequireParamString(call.Params(), "of");
                if (!named) {
                    call.Fail(named.error());
                    return;
                }
                of = std::move(*named);
            }
            Vector<NewContentKind> kinds;
            context.documents.AppendNewKinds(kinds);
            if (const auto known = CheckCreateWord(kinds, *word, namesOf); !known) {
                call.Fail(known.error());
                return;
            }
            const std::expected<ContentDocument*, ControlError> made = context.documents.Create({.create = *word, .path = path, .of = of});
            if (!made) {
                call.Fail(made.error());
                return;
            }
            if (*made == nullptr) {
                call.Fail(ContentDocumentErrors::kUnsupportedKind, Format("this program makes no '{}' file at '{}'", *word, ShownClientText(path)));
                return;
            }
            const EditorDocumentState state = (*made)->GetInfo();
            context.service.ReportFileTouch(state.path, ControlFileChange::PastUndo);
            call.ReplyObject(MakeRow(state, /*open=*/true));
        }

        void HandleOpen(ControlCall& call, DocumentContext& context) {
            const auto path = RequireParamString(call.Params(), "path");
            if (!path) {
                call.Fail(path.error());
                return;
            }
            if (FindGivenParam(call.Params(), "create")) {
                HandleCreate(call, context, *path);
                return;
            }
            const std::expected<ContentDocument*, ControlError> opened = context.documents.Open(*path);
            if (!opened) {
                call.Fail(opened.error());
                return;
            }
            if (*opened == nullptr) {
                const StringView wanted(*path);
                call.Fail(RefuseMissing(
                              context.documents, context.panels, [wanted](const EditorDocumentState& row) { return StringView(row.path) == wanted; },
                              Format("no document has the file '{}': doc_list lists them", ShownClientText(wanted)))
                              .error());
                return;
            }
            const EditorDocumentState state = (*opened)->GetInfo();
            call.ReplyObject(MakeRow(state, /*open=*/true));
        }

        void HandleGet(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/true);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const auto target = RequireReadableDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            call.TryReply([&](JsonWriter& writer) -> std::expected<void, ControlError> {
                writer.BeginObject();
                writer.Member("document", StringView(target->id));
                writer.Member("path", StringView(address->path));
                writer.Key("value");
                if (auto written = target->document->WriteValue(*address, writer); !written) {
                    return written;
                }
                writer.EndObject();
                return {};
            });
        }

        /// The serial of the newest applied step of @p document, 0 with none applied: what tells the step a write makes. Nothing for a call with no
        /// client and for a document with no history or one that cannot say
        Optional<uint64_t> TopStep(const ControlCall& call, ContentDocument& document) {
            if (call.GetClient() == nullptr) {
                return std::nullopt;
            }
            const std::expected<CommandHistory*, ControlError> history = document.GetHistory();
            if (!history || *history == nullptr) {
                return std::nullopt;
            }
            const size_t applied = (*history)->GetPosition();
            return applied > 0 ? (*history)->GetStep(applied - 1).serial : uint64_t{0};
        }

        /// What @p address names, for a person: `<node> <Component>[1].<path>`, and `[2]` for the element @p element of a list
        String DescribeAddress(const ContentAddress& address, Optional<size_t> element = std::nullopt) {
            String text;
            if (address.node) {
                text = address.node->path;
                text.push_back(' ');
            }
            if (address.component) {
                text.append(*address.component);
                if (address.index > 0) {
                    text.append("[{}]"_format(address.index));
                }
                text.push_back('.');
            }
            text.append(address.path);
            if (element) {
                text.append("[{}]"_format(*element));
            }
            bool cut = false;
            text.resize(CutDescribedText(text, kMaxDescribedAddressBytes, cut).size());
            return text;
        }

        /// The write of one value, with what the address held @p before it and holds @p after it, where both can be read
        DocumentWrite DescribeValueWrite(const ContentAddress& address, const Optional<PropertyValue>& before, const std::expected<PropertyValue, ControlError>& after) {
            DocumentWrite write;
            write.address = DescribeAddress(address);
            if (before && after) {
                const auto textOf = [&write](const PropertyValue& value) {
                    const String text = std::visit([](const auto& held) { return Format("{}", held); }, value);
                    const StringView kept = CutDescribedText(text, kMaxDescribedValueBytes, write.cut);
                    return String(kept.data(), kept.size());
                };
                write.before = textOf(*before);
                write.after = textOf(*after);
                write.hasValues = true;
            }
            return write;
        }

        /// Names the client of @p call as the author of the step its write made on top of @p topBefore, unless the document named who (a step of the
        /// editor's own panel keeps none), keeps @p write with it and has the document listed among those a client wrote
        void NoteClientStep(const ControlCall& call, DocumentContext& context, const RequestedDocument& target, Optional<uint64_t> topBefore, DocumentWrite write) {
            const ControlClient* const client = call.GetClient();
            if (!topBefore || client == nullptr) {
                return;
            }
            const std::expected<CommandHistory*, ControlError> history = target.document->GetHistory();
            if (!history || *history == nullptr) {
                return;
            }
            const size_t applied = (*history)->GetPosition();
            if (applied == 0 || (*history)->GetStep(applied - 1).serial == *topBefore) {
                return;
            }
            if ((*history)->GetStep(applied - 1).author.empty()) {
                (*history)->SetStepAuthor(applied - 1, client->GetAuthorName());
            }
            (*history)->SetStepWrite(applied - 1, std::move(write));
            context.documents.NoteClientDocument(target.id);
        }

        void HandleSet(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/true);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const auto value = ReadPropertyValue(call.Params());
            if (!value) {
                call.Fail(value.error());
                return;
            }
            const auto target = RequireDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const Optional<uint64_t> topBefore = TopStep(call, *target->document);
            Optional<PropertyValue> before;
            if (topBefore) {
                if (std::expected<PropertyValue, ControlError> held = target->document->Get(*address)) {
                    before = std::move(*held);
                }
            }
            if (const auto written = target->document->Set(*address, *value); !written) {
                call.Fail(written.error());
                return;
            }
            // The answer is what the document holds now, which need not be the text of the request
            const std::expected<PropertyValue, ControlError> readBack = target->document->Get(*address);
            NoteClientStep(call, context, *target, topBefore, DescribeValueWrite(*address, before, readBack));
            if (!readBack) {
                call.Fail(ControlErrors::kInternalError, Format("the value was written but cannot be read back: {}", readBack.error().message));
                return;
            }
            const EditorDocumentState state = target->document->GetInfo();
            context.service.ReportFileTouch(state.path);
            const bool dirty = state.dirty;
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("dirty", dirty);
                writer.Member("document", StringView(target->id));
                writer.Member("path", StringView(address->path));
                writer.Key("value");
                WritePropertyValue(writer, *readBack);
                WriteStartSettingsWarning(writer, target->id);
                writer.EndObject();
            });
        }

        /// `at` of a list call; absent when the member is, which an insert takes as the end
        std::expected<Optional<size_t>, ControlError> ReadPosition(JsonView params) {
            if (!FindGivenParam(params, "at")) {
                return Optional<size_t>{};
            }
            const auto at = ReadParamCount(params, "at", 0, 0, PropertyPathLimits::kMaxIndex);
            if (!at) {
                return std::unexpected(at.error());
            }
            return Optional<size_t>{*at};
        }

        void HandlePut(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/true);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const Optional<JsonView> value = FindParam(call.Params(), "value");
            if (!value) {
                call.Fail(ControlErrors::kInvalidParams, "'value' is required: any JSON value");
                return;
            }
            const auto target = RequireDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const Optional<uint64_t> topBefore = TopStep(call, *target->document);
            const std::expected<bool, ControlError> changed = target->document->Put(*address, *value);
            if (!changed) {
                call.Fail(changed.error());
                return;
            }
            NoteClientStep(call, context, *target, topBefore, {.address = DescribeAddress(*address)});
            const EditorDocumentState state = target->document->GetInfo();
            if (*changed) {
                context.service.ReportFileTouch(state.path);
            }
            const bool dirty = state.dirty;
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("changed", *changed);
                writer.Member("dirty", dirty);
                writer.Member("document", StringView(target->id));
                writer.Member("path", StringView(address->path));
                writer.EndObject();
            });
        }

        /// The end of both list methods: the write is recorded and answered with where the element went in or came out and how many the list holds
        void ReplyListEdit(ControlCall& call, ControlService& service, const RequestedDocument& target, const ContentAddress& address, const ListEditResult& edit) {
            const EditorDocumentState state = target.document->GetInfo();
            service.ReportFileTouch(state.path);
            const bool dirty = state.dirty;
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("at", static_cast<uint64_t>(edit.at));
                writer.Member("dirty", dirty);
                writer.Member("document", StringView(target.id));
                writer.Member("path", StringView(address.path));
                writer.Member("size", static_cast<uint64_t>(edit.size));
                writer.EndObject();
            });
        }

        void HandleListInsert(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/true);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const auto at = ReadPosition(call.Params());
            if (!at) {
                call.Fail(at.error());
                return;
            }
            String type;
            if (FindGivenParam(call.Params(), "type")) {
                auto text = RequireParamString(call.Params(), "type");
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                type = std::move(*text);
            }
            const Optional<JsonView> element = FindGivenParam(call.Params(), "value");
            if (element && !element->IsObject()) {
                call.Fail(ControlErrors::kInvalidParams, "'value' has to be an object: the new element as a file holds it");
                return;
            }
            const auto target = RequireDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const Optional<uint64_t> topBefore = TopStep(call, *target->document);
            const std::expected<ListEditResult, ControlError> edit = target->document->ListInsert(*address, *at, StringView(type), element);
            if (!edit) {
                call.Fail(edit.error());
                return;
            }
            NoteClientStep(call, context, *target, topBefore, {.action = EditAction::Add, .address = DescribeAddress(*address, edit->at)});
            ReplyListEdit(call, context.service, *target, *address, *edit);
        }

        void HandleListRemove(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/true);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const auto at = ReadPosition(call.Params());
            if (!at) {
                call.Fail(at.error());
                return;
            }
            if (!*at) {
                call.Fail(ControlErrors::kInvalidParams, "'at' is required: the position of the element to remove");
                return;
            }
            const auto target = RequireDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const Optional<uint64_t> topBefore = TopStep(call, *target->document);
            const std::expected<ListEditResult, ControlError> edit = target->document->ListRemove(*address, **at);
            if (!edit) {
                call.Fail(edit.error());
                return;
            }
            NoteClientStep(call, context, *target, topBefore, {.action = EditAction::Remove, .address = DescribeAddress(*address, edit->at)});
            ReplyListEdit(call, context.service, *target, *address, *edit);
        }

        void HandleSnapshot(ControlCall& call, DocumentContext& context) {
            const auto address = ReadAddress(call.Params(), /*needsPath=*/false);
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const auto target = RequireReadableDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            call.TryReply([&](JsonWriter& writer) -> std::expected<void, ControlError> {
                writer.BeginObject();
                writer.Member("document", StringView(target->id));
                writer.Key("value");
                if (auto written = target->document->WriteSnapshot(*address, writer); !written) {
                    return written;
                }
                writer.EndObject();
                return {};
            });
        }

        void HandleSave(ControlCall& call, DocumentContext& context) {
            const auto target = RequireDocument(context, call.Params());
            if (!target) {
                call.Fail(target.error());
                return;
            }
            std::expected<Vector<String>, ControlError> saved = target->document->Save();
            if (!saved) {
                call.Fail(saved.error());
                return;
            }
            // Asked after the save: with a content overlay the file has moved to the copy
            const EditorDocumentState state = target->document->GetInfo();
            context.service.ReportFileTouch(state.path, ControlFileChange::Saved);
            DocumentSaveAnswer answer;
            answer.document = TextView(target->id);
            answer.file = TextView(state.file);
            answer.notes = std::move(*saved);
            answer.persistent = kSavedFilesPersist;
            answer.warning = StartSettingsWarning(target->id);
            if (context.files != nullptr && AreProjectNotesStale(*context.files)) {
                answer.notesStale = true;
            }
            call.ReplyObject(answer);
        }

        void Register(ControlService& service, StringView method, const IntrusivePtr<DocumentContext>& context, void (*handle)(ControlCall&, DocumentContext&)) {
            service.RegisterHandler(method, [context, handle](ControlCall& call) {
                if (const auto runs = RequireEditorRuns(context->editorRuns); !runs) {
                    call.Fail(runs.error());
                    return;
                }
                handle(call, *context);
            });
        }

        bool IsListedScene(ContentDocuments& documents, StringView id) {
            Vector<EditorDocumentState> rows;
            documents.AppendFiles(EditorDocumentKind::Scene, rows);
            return eastl::any_of(rows.begin(), rows.end(), [id](const EditorDocumentState& row) { return StringView(row.id) == id; });
        }

    }  // namespace

    std::expected<void, ControlError> RequireEditorRuns(EditorRunsProvider& editorRuns) {
        if (!editorRuns || !editorRuns()) {
            return Refused(EditorControlErrors::kNotEditor, "the documents are those of the editor: they exist only in the Editor run mode");
        }
        return {};
    }

    std::expected<ContentDocument*, ControlError> RequireOpenDocument(ContentDocuments& documents, const EditorDocuments& panels, StringView id) {
        if (ContentDocument* const document = documents.Find(id)) {
            return document;
        }
        // A scene that is listed and not active is no document: the editor's Open Scene row makes it the active one. An id no row has gets the general hint
        const bool isScene = DocumentIdName(EditorDocumentKind::Scene, id).has_value() && IsListedScene(documents, id);
        return RefuseMissing(
            documents, panels, [id](const EditorDocumentState& row) { return StringView(row.id) == id; },
            isScene ? Format("no document '{}' is open: only the active scene is, and editor_command scene.open makes another one active", ShownClientText(id))
                    : Format("no document '{}' is open: doc_open opens one, doc_list lists them", ShownClientText(id)));
    }

    void RegisterDocumentControl(ControlService& service, ContentDocuments& documents, const EditorDocuments& panels, EditorRunsProvider editorRuns, const FileSystem* files) {
        const IntrusivePtr<DocumentContext> context = New<DocumentContext>(service, documents, panels, std::move(editorRuns), files);
        Register(service, "doc_list", context, &HandleList);
        Register(service, "doc_open", context, &HandleOpen);
        Register(service, "doc_get", context, &HandleGet);
        Register(service, "doc_set", context, &HandleSet);
        Register(service, "doc_put", context, &HandlePut);
        Register(service, "doc_list_insert", context, &HandleListInsert);
        Register(service, "doc_list_remove", context, &HandleListRemove);
        Register(service, "doc_snapshot", context, &HandleSnapshot);
        Register(service, "doc_save", context, &HandleSave);

        const ControlParamInfo document{"document", "string", true, "The id of an open document, as doc_open answers it"};
        const ControlParamInfo listed{"document", "string", true, "The id of a document, as doc_list answers it; a listed file that is not open is opened"};
        const ControlParamInfo path{"path", "string", true, "The property path in the document, as in get_property"};
        const ControlParamInfo node{"node", "any", false, "Only for a document with nodes: the node the path is in, its path (a string) or its id (an integer)"};
        const ControlParamInfo component{"component", "string", false, "Only for a document with nodes: the type name of a component of the node"};
        const ControlParamInfo index{"index", "integer", false, "Which component of that type, from 0; only with 'component'"};
        service.DescribeMethod("doc_list", {"The documents of the editor and the content files that open as documents, with their unsaved and open flags",
                                            {{"kind", "string", false, "Only the documents of this kind: the 'kind' of a row, as editor_state names it"},
                                             {"scope", "string", false, "'app' for the content of the app, 'editor' for the editor's own files, 'all' (the default) for both"},
                                             {"creatable", "boolean", false, "The kinds of content file instead: 'kinds' rows of what 'create' makes and where, or why none is made"}},
                                            /*quiet=*/true});
        service.DescribeMethod("doc_open", {"Opens a content file for the other doc methods; opening an open one keeps its edits",
                                            {{"path", "string", true, "The virtual path of the file, as the 'path' of doc_list"},
                                             {"create", "string", false, "Makes the file, which must not exist, as an empty one and opens it: a word of doc_list {creatable: true}"},
                                             {"of", "string", false, "With 'create', for a kind with choices: one of the 'of' of its row"}}});
        service.DescribeMethod("doc_get", {"One value of a document", {listed, path, node, component, index}, /*quiet=*/true});
        const ControlParamInfo value{"value", "any", true, Format("A boolean, a number or a string; a name field takes a new text of at most {} bytes", ReaderLimits::kMaxPoolStringBytes)};
        service.DescribeMethod("doc_set", {"Writes one value of an open document as one undo step; the file changes with doc_save", {document, path, value, node, component, index}});
        const ControlParamInfo listPath{"path", "string", true, "The property path of the list: it ends at the list, as in scene_list_insert"};
        const ControlParamInfo position{"at", "integer", false, "A position in the list from 0; an insert takes one up to the size and the end without it"};
        service.DescribeMethod("doc_put", {"Replaces what a path names (a value, an object, a whole list, an element) by JSON as one undo step, all or nothing; the file changes with doc_save",
                                           {document, path, {"value", "any", true, "Any JSON value, in the shape doc_snapshot answers for that path"}, node, component, index}});
        service.DescribeMethod("doc_list_insert", {"Puts an element into a list of an open document as one undo step; the file changes with doc_save",
                                                   {document,
                                                    listPath,
                                                    position,
                                                    {"type", "string", false, "A class of the list's factory, for a list of several classes"},
                                                    {"value", "object", false, "The new element as a file holds it; a default element without it"},
                                                    node,
                                                    component,
                                                    index}});
        service.DescribeMethod("doc_list_remove", {"Takes an element out of a list of an open document as one undo step; the file changes with doc_save",
                                                   {document, listPath, {"at", "integer", true, "The position of the element, from 0"}, node, component, index}});
        service.DescribeMethod("doc_snapshot", {"A document, or what an address names in it, as JSON",
                                                {listed, {"path", "string", false, "The part to read; without an address the whole document"}, node, component, index},
                                                /*quiet=*/true});
        service.DescribeMethod("doc_save", {"Saves the unsaved edits of an open document into its file", {document}});
    }

}  // namespace BECore
