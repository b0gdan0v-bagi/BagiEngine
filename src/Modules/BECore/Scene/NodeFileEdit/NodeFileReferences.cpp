#include "NodeFileReferences.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneReferences.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kComponentsField = "components";
        constexpr StringView kChildrenField = "children";
        constexpr size_t kPlaceCapacity = 128;  // a longer property path goes to the heap
        constexpr NodeWriteOptions kNodeFileChildren{.skipGenerated = true};

        /// Hands every node and component reference that names something to a callback, which answers whether it wrote the text
        class ReferenceVisitor final : public IPropertyVisitor {
        public:
            /// @p component is null for a field of the node itself; @p field is good during the call only
            using Callback = FunctionRef<bool(IComponent* component, StringView field, PoolString& text)>;

            explicit ReferenceVisitor(Callback callback) : _callback(callback) {}

            /// The own fields of a subclass of SceneNode, then the fields of each component
            void VisitNode(SceneNode& node) {
                if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                    _component = nullptr;
                    node.AcceptPropertyVisitor(*this);
                }
                for (const auto& component : node.GetComponents()) {
                    VisitComponent(*component);
                }
            }

            void VisitComponent(IComponent& component) {
                _component = &component;
                component.AcceptPropertyVisitor(*this);
            }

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
            bool Visit(StringView /*name*/, PoolString& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, String& /*value*/) override {
                return false;
            }

            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                if (text.Empty() || (info.target != ReferenceTarget::Node && info.target != ReferenceTarget::Component)) {
                    return false;
                }
                const size_t length = _place.size();
                Append(name);
                const bool isWritten = _callback(_component, StringView(_place.data(), _place.size()), text);
                _place.resize(length);
                return isWritten;
            }

            bool BeginCompound(StringView name) override {
                // The walk of a tree visits the components and the children of a node itself
                if (_component == nullptr && _places.empty() && (name == kComponentsField || name == kChildrenField)) {
                    return false;
                }
                _places.push_back(_place.size());
                Append(name);
                return true;
            }

            void EndCompound() override {
                _place.resize(_places.back());
                _places.pop_back();
            }

            // A hidden field is saved and read like any other
            bool ShowsHidden() const override {
                return true;
            }

        private:
            /// A list element is labelled `[i]` and takes no dot
            void Append(StringView name) {
                if (!_place.empty() && !name.starts_with('[')) {
                    _place.push_back('.');
                }
                _place.append(name.data(), name.size());
            }

            Callback _callback;
            IComponent* _component = nullptr;  // null while the fields of the node are visited
            SmallVector<size_t, 8> _places;    // the length of _place before each open compound
            FixedString<kPlaceCapacity> _place;
        };

        /// Appends the references held in @p at and below it, @p skipped with its subtree left out, that name a node @p keeps takes
        void CollectIn(SceneNode& at, const SceneNode* skipped, FunctionRef<bool(const SceneNode&)> keeps, Vector<FollowedReference>& found) {
            if (&at == skipped) {
                return;
            }
            const auto note = [&](IComponent* component, StringView field, PoolString& text) {
                SceneNode* const target = FindReferencedNode(at, text.ToStringView());
                if (target != nullptr && keeps(*target)) {
                    found.push_back({&at, IntrusivePtr<IComponent>(component), String(field.data(), field.size()), text, target});
                }
                return false;
            };
            ReferenceVisitor(note).VisitNode(at);
            for (const auto& child : at.GetChildren()) {
                CollectIn(*child, skipped, keeps, found);
            }
        }

        /// The outermost instance at or above @p node, looking no higher than @p top
        SceneNode* OutermostInstance(SceneNode& node, const SceneNode* top) {
            SceneNode* instance = nullptr;
            for (SceneNode* at = &node; at != nullptr; at = at == top ? nullptr : at->GetParent()) {
                if (!at->GetSourceRef().Empty()) {
                    instance = at;
                }
            }
            return instance;
        }

        /// The way from @p base down to @p node by names, among the children a file holds
        String WayBelow(const SceneNode& base, const SceneNode& node) {
            if (&node == &base) {
                return {};
            }
            const SceneNode& parent = *node.GetParent();
            size_t namesakes = 0;
            for (const auto& child : parent.GetChildren()) {
                if (child.Get() == &node) {
                    break;
                }
                if (!IsLeftOut(*child, kNodeFileChildren) && child->GetName() == node.GetName()) {
                    ++namesakes;
                }
            }
            return Format("{}/{}#{}", WayBelow(base, parent), node.GetName().ToStringView(), namesakes);
        }

        /// A reference as a node file has it
        struct FileText {
            String way;  // of the holder below the node of the file
            StringView component;
            String field;
            PoolString text;
        };

        struct FileTexts {
            const SceneNode* instance = nullptr;
            Vector<FileText> texts;
        };

        void CollectTexts(const SceneNode& base, SceneNode& at, Vector<FileText>& texts) {
            const String way = WayBelow(base, at);
            const auto note = [&](IComponent* component, StringView field, PoolString& text) {
                if (component != nullptr) {
                    texts.push_back({way, component->GetTypeMeta().typeName, String(field.data(), field.size()), text});
                }
                return false;
            };
            ReferenceVisitor(note).VisitNode(at);
            for (const auto& child : at.GetChildren()) {
                CollectTexts(base, *child, texts);
            }
        }

        /// The references the node file of @p instance holds, read without the overrides of the instance
        std::expected<Vector<FileText>, String> ReadFileTexts(const SceneNode& instance, NodeFileLoaderRef loader) {
            pugi::xml_document bare;
            bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(instance.GetSourceRef().CStr());
            const IntrusivePtr<SceneNode> root = LoadFileNode(bare.document_element(), loader, {}, instance.GetSourceRef().ToStringView());
            if (!root) {
                return std::unexpected(Format("the node file '{}' around its holder cannot be read", instance.GetSourceRef().ToStringView()));
            }
            root->LinkParents();
            Vector<FileText> texts;
            CollectTexts(*root, *root, texts);
            return texts;
        }

        /**
         * @brief Why @p reference cannot be written anew, if it cannot; @p files keeps what was read
         *
         * @param top The highest node whose node file may hold the text, null for any: what a moved node takes along is a file's only by the files within it
         */
        std::expected<void, String> CheckWritable(const FollowedReference& reference, NodeFileLoaderRef loader, Vector<FileTexts>& files, const SceneNode* top) {
            SceneNode& holder = *reference.holder;
            if (holder.IsGeneratedInTree()) {
                return std::unexpected(String("its holder is generated at run time"));
            }
            for (const SceneNode* at = &holder; at != nullptr; at = at->GetParent()) {
                if (at->HasEditorFlag(EditorFlags::Locked)) {
                    return std::unexpected(at == &holder ? String("its holder is locked") : Format("its holder is below the locked node '{}'", at->GetName().ToStringView()));
                }
            }
            if (!reference.component) {
                return std::unexpected(String("it is a field of the node itself, which no step of the history writes"));
            }
            if (reference.target->IsGeneratedInTree()) {
                return std::unexpected(Format("it names a node of '{}', generated at run time, which no file holds", reference.target->GetName().ToStringView()));
            }

            const SceneNode* const instance = OutermostInstance(holder, top);
            if (instance == nullptr) {
                return {};
            }
            auto read = eastl::find_if(files.begin(), files.end(), [instance](const FileTexts& file) { return file.instance == instance; });
            if (read == files.end()) {
                auto texts = ReadFileTexts(*instance, loader);
                if (!texts) {
                    return std::unexpected(eastl::move(texts.error()));
                }
                files.push_back({instance, eastl::move(*texts)});
                read = files.end() - 1;
            }
            const String way = WayBelow(*instance, holder);
            const StringView component = reference.component->GetTypeMeta().typeName;
            const bool isFromFile = eastl::any_of(read->texts.begin(), read->texts.end(),
                                                  [&](const FileText& text) { return text.text == reference.text && text.component == component && text.field == reference.field && text.way == way; });
            if (isFromFile) {
                return std::unexpected(Format("it is written in the node file '{}', not in the scene: edit that file", instance->GetSourceRef().ToStringView()));
            }
            return {};
        }

        String DescribeStuckReference(const FollowedReference& reference, StringView why) {
            String holder;
            AppendSceneNodePath(holder, *reference.holder);
            if (holder.empty()) {
                holder = reference.holder->GetName().CStr();
            }
            const StringView component = reference.component ? reference.component->GetTypeMeta().typeName : StringView("the node");
            return Format("the reference '{}' of the node '{}' ({}, field {}) cannot follow it: {}", reference.text.ToStringView(), holder, component, reference.field, why);
        }

        /// The first of @p references that no text would name its target from where the two stand now, or that names a locked node, and why. Changes nothing
        std::expected<void, String> CheckNameable(const Vector<FollowedReference>& references) {
            Vector<GivenNodeId> given;  // kept to the end, so that a later text is made with the ids of the earlier ones
            std::expected<void, String> result;
            for (const FollowedReference& reference : references) {
                const SceneNode& target = *reference.target;
                const size_t before = given.size();
                StringView why;
                if (target.HasEditorFlag(EditorFlags::Locked)) {
                    why = "it names a locked node";
                } else if (target.IsGeneratedInTree()) {
                    why = "it names a node generated at run time";
                } else if (!MakeReferenceText(*reference.holder, *reference.target, &given)) {
                    why = "no text names its node from there";
                } else if (eastl::any_of(given.begin() + before, given.end(), [](const GivenNodeId& id) { return id.node->HasEditorFlag(EditorFlags::Locked); })) {
                    why = "a locked node would have to be given an id";
                }
                if (!why.empty()) {
                    result = std::unexpected(DescribeStuckReference(reference, why));
                    break;
                }
            }
            for (const GivenNodeId& id : given) {
                if (id.isInstanceId) {
                    id.node->SetInstanceId({});
                } else {
                    id.node->SetRefId({});
                }
            }
            return result;
        }

        /// The node of @p instance at the place @p target has below @p replaced
        SceneNode* Counterpart(const SceneNode& replaced, SceneNode& instance, const SceneNode& target) {
            if (&target == &replaced) {
                return &instance;
            }
            SceneNode* const above = Counterpart(replaced, instance, *target.GetParent());
            if (above == nullptr) {
                return nullptr;
            }
            size_t place = 0;
            for (const auto& child : target.GetParent()->GetChildren()) {
                if (child.Get() == &target) {
                    break;
                }
                if (!IsLeftOut(*child, kNodeFileChildren)) {
                    ++place;
                }
            }
            for (const auto& child : above->GetChildren()) {
                if (IsLeftOut(*child, kNodeFileChildren)) {
                    continue;
                }
                if (place == 0) {
                    return child.Get();
                }
                --place;
            }
            return nullptr;
        }

    }  // namespace

    std::expected<Vector<FollowedReference>, String> CollectFollowedReferences(Scene& scene, const SceneNode& node, NodeFileLoaderRef loader) {
        Vector<FollowedReference> references;
        // What is inside stays as written: the instance holds the same ids in a scope of its own
        const auto isReplaced = [&node](const SceneNode& target) { return &target == &node || target.IsDescendantOf(node); };
        CollectIn(scene.GetRootNode(), &node, isReplaced, references);
        Vector<FileTexts> files;
        for (const FollowedReference& reference : references) {
            if (const auto writable = CheckWritable(reference, loader, files, nullptr); !writable) {
                return std::unexpected(Format("'{}' cannot become a node file: {}", node.GetName().ToStringView(), DescribeStuckReference(reference, writable.error())));
            }
        }
        return references;
    }

    std::expected<Vector<FollowedReference>, String> CollectReferencesBrokenByMoves(Scene& scene, Span<const PlannedMove> moves, NodeFileLoaderRef loader,
                                                                                    FunctionRef<bool(const FollowedReference&)> isDropped) {
        Vector<FollowedReference> references;
        CollectIn(scene.GetRootNode(), nullptr, [](const SceneNode&) { return true; }, references);
        references.erase(eastl::remove_if(references.begin(), references.end(), isDropped), references.end());

        // Only the moved tree says what a text names there: the nodes are moved to be asked, and put back before anything is recorded
        SmallVector<PlannedMove, 4> back;
        for (const PlannedMove& move : moves) {
            const PlannedMove from{move.node, move.node->GetParent(), PlaceOf(*move.node).index};
            if (scene.MoveNode(*move.node, move.newParent, move.index)) {
                back.push_back(from);
            }
        }
        references.erase(eastl::remove_if(references.begin(), references.end(),
                                          [](const FollowedReference& reference) { return FindReferencedNode(*reference.holder, reference.text.ToStringView()) == reference.target; }),
                         references.end());
        const std::expected<void, String> nameable = CheckNameable(references);
        for (auto move = back.rbegin(); move != back.rend(); ++move) {
            scene.MoveNode(*move->node, move->newParent, move->index);
        }

        Vector<FileTexts> files;
        for (const FollowedReference& reference : references) {
            // The nearest node at or above the holder that moves, and so takes the holder along
            const SceneNode* top = reference.holder;
            while (top != nullptr && eastl::none_of(moves.begin(), moves.end(), [top](const PlannedMove& move) { return move.node == top; })) {
                top = top->GetParent();
            }
            if (const auto writable = CheckWritable(reference, loader, files, top); !writable) {
                return std::unexpected(DescribeStuckReference(reference, writable.error()));
            }
        }
        if (!nameable) {
            return std::unexpected(nameable.error());
        }
        return references;
    }

    bool HoldsReference(IComponent& component, const FollowedReference& reference) {
        bool holds = false;
        const auto look = [&](IComponent* /*component*/, StringView field, PoolString& text) {
            holds = holds || (text == reference.text && FollowedReference::ReflectedFieldOf(field) == reference.GetReflectedField());
            return false;
        };
        ReferenceVisitor(look).VisitComponent(component);
        return holds;
    }

    std::expected<bool, String> MoveNodeKeepingReferences(SceneEditHistory& history, Scene& scene, SceneNode& node, SceneNode* newParent, size_t index, NodeFileLoaderRef loader) {
        const PlannedMove moves[] = {{&node, newParent, index}};
        const auto references = CollectReferencesBrokenByMoves(scene, {moves, 1}, loader, [](const FollowedReference&) { return false; });
        if (!references) {
            return std::unexpected(Format("'{}' cannot move: {}", node.GetName().ToStringView(), references.error()));
        }

        if (references->empty()) {
            return history.MoveNode(scene, node, newParent, index);
        }
        history.BeginGroup(scene, Format("Move {}", node.GetName().ToStringView()));
        const bool isMoved = history.MoveNode(scene, node, newParent, index);
        [[maybe_unused]] const bool isRewritten = isMoved && RewriteReferences(history, scene, *references);
        history.EndGroup();
        EXPECT(isRewritten, "CheckNameable() answered for every reference");
        return isMoved;
    }

    bool MapToInstance(Vector<FollowedReference>& references, const SceneNode& node, SceneNode& instance) {
        for (FollowedReference& reference : references) {
            reference.target = Counterpart(node, instance, *reference.target);
            if (reference.target == nullptr) {
                return false;
            }
        }
        return true;
    }

    bool RewriteReferences(SceneEditHistory& history, Scene& scene, const Vector<FollowedReference>& references) {
        if (references.empty()) {
            return true;
        }
        Vector<IComponent*> holders;
        for (const FollowedReference& reference : references) {
            if (eastl::find(holders.begin(), holders.end(), reference.component.Get()) == holders.end()) {
                holders.push_back(reference.component.Get());
            }
        }
        SceneEditCapture capture;
        history.BeginEdit(scene, capture, Span<IComponent* const>(holders.data(), holders.size()));

        // Every text first: a refusal then leaves no field written
        Vector<PoolString> texts;
        texts.reserve(references.size());
        for (const FollowedReference& reference : references) {
            const Optional<PoolString> text = history.MakeReference(scene, capture, *reference.holder, *reference.target);
            if (!text) {
                return false;
            }
            texts.push_back(*text);
        }

        Vector<String> written;  // the fields of the component that took a new text
        for (IComponent* const holder : holders) {
            written.clear();
            const auto write = [&](IComponent* /*component*/, StringView field, PoolString& text) {
                for (size_t i = 0; i < references.size(); ++i) {
                    const FollowedReference& reference = references[i];
                    const StringView name = FollowedReference::ReflectedFieldOf(field);
                    if (reference.component.Get() == holder && reference.GetReflectedField() == name && reference.text == text) {
                        text = texts[i];
                        written.push_back(String(name.data(), name.size()));
                        return true;
                    }
                }
                return false;
            };
            ReferenceVisitor(write).VisitComponent(*holder);
            written.erase(eastl::unique(written.begin(), written.end()), written.end());
            for (const String& field : written) {
                holder->OnPropertyWritten(StringView(field.data(), field.size()));
            }
        }
        history.CommitEdit(scene, capture, "Rewrite references");
        return true;
    }

}  // namespace BECore
