#include "SceneDump.h"

#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr const char* kSceneName = "scene";
        constexpr const char* kNameAttribute = "name";
        constexpr const char* kActiveAttribute = "active";
        /// "x,y,z" of a `<scene>`; absent is zero
        constexpr const char* kOriginAttribute = "origin";
        /// The list of a `<node>` that holds what its components write outside their fields, apart from `<components>`, which stays the content form
        constexpr const char* kRunStateElementName = "runState";
        /// Which of the components of its class on the node a run state is of, from 0; absent is 0
        constexpr const char* kRunStateIndexAttribute = "index";

        constexpr StringView kScenesAttributes[] = {kActiveAttribute};
        constexpr StringView kSceneAttributes[] = {kNameAttribute};
        constexpr StringView kShiftedSceneAttributes[] = {kNameAttribute, kOriginAttribute};

        // What a node holds and no element of a content file says. A reflected field has no '-' in its name, so none of these is taken for one
        constexpr const char* kGeneratedAttribute = "run-generated";
        constexpr const char* kVisibleAttribute = "run-visible";
        constexpr const char* kDrawKeyAttribute = "run-drawKey";
        constexpr const char* kEditorFlagsAttribute = "run-editorFlags";
        constexpr const char* kSpawnedAttribute = "run-spawned";
        constexpr const char* kRunAttributes[] = {kGeneratedAttribute, kVisibleAttribute, kDrawKeyAttribute, kEditorFlagsAttribute, kSpawnedAttribute};

        constexpr StringView kContext = "state dump";

        /// Everything a live node would be made of again
        constexpr NodeWriteOptions kDumpOptions{.keepUnsavedFields = true, .skipPendingRemoval = true, .keepSourceRefs = true};

        /// A component of a written node: the reference keeps it whatever the code a later one runs takes out
        struct WrittenComponent {
            IntrusivePtr<IComponent> component;
            pugi::xml_node node;   ///< its `<node>`
            uint32_t ordinal = 0;  ///< among those of its class as written: the `save` of one may take another out
        };

        /// Adds the run values of @p node and of those below it to @p element, the `<node>` written of it with kDumpOptions, and collects their components
        void AppendRunValues(pugi::xml_node element, const SceneNode& node, Vector<WrittenComponent>& written) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                written.push_back({component, element, ComponentOrdinalOf(node, *component)});
            }
            if (node.IsGenerated()) {
                element.append_attribute(kGeneratedAttribute).set_value(true);
            }
            if (node.IsSpawned()) {
                element.append_attribute(kSpawnedAttribute).set_value(true);
            }
            if (!node.IsVisible()) {
                element.append_attribute(kVisibleAttribute).set_value(false);
            }
            if (node.GetDrawKey() != 0) {
                element.append_attribute(kDrawKeyAttribute).set_value(node.GetDrawKey());
            }
            if (node.GetEditorFlags() != EditorFlags::None) {
                element.append_attribute(kEditorFlagsAttribute).set_value(static_cast<uint32_t>(node.GetEditorFlags()));
            }
            pugi::xml_node childEl = element.child(kChildrenElementName.data()).first_child();
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                if (!IsLeftOut(*child, kDumpOptions)) {
                    AppendRunValues(childEl, *child, written);
                    childEl = childEl.next_sibling();
                }
            }
        }

        /// The component of the class @p type on @p node that has @p ordinal of that class ahead of it, or null
        IntrusivePtr<IComponent> ComponentOfType(const SceneNode& node, StringView type, size_t ordinal) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type && ordinal-- == 0) {
                    return component;
                }
            }
            return {};
        }

        void AddRunStateElement(pugi::xml_node node, StringView type, uint32_t ordinal, pugi::xml_node state) {
            pugi::xml_node list = node.child(kRunStateElementName);
            if (!list) {
                const pugi::xml_node children = node.child(kChildrenElementName.data());
                list = children ? node.insert_child_before(kRunStateElementName, children) : node.append_child(kRunStateElementName);
            }
            pugi::xml_node componentEl = list.append_child(kComponentElementName.data());
            componentEl.append_attribute(kComponentTypeAttribute.data()).set_value(type.data());
            if (ordinal != 0) {
                componentEl.append_attribute(kRunStateIndexAttribute).set_value(ordinal);
            }
            for (const pugi::xml_attribute attribute : state.attributes()) {
                componentEl.append_copy(attribute);
            }
            for (const pugi::xml_node child : state.children()) {
                componentEl.append_copy(child);
            }
        }

        /// Returns how many tweens the run state starts again
        size_t AppendRunState(const WrittenComponent& written, Vector<StateDumpUnsaved>& unsaved) {
            IComponent& component = *written.component;
            if (component.TryGetNode() == nullptr) {
                return 0;
            }
            const StringView type = component.GetTypeMeta().typeName;
            XmlSerializer serializer;
            RunStateNotes notes;
            component.SaveRunState(serializer, notes);
            const pugi::xml_node state = serializer.GetRootNode();
            if (state.first_attribute() || state.first_child()) {
                AddRunStateElement(written.node, type, written.ordinal, state);
            }

            const SceneNode* const node = component.TryGetNode();
            const Scene* const scene = component.TryGetScene();
            if (notes.GetRows().empty() || node == nullptr || scene == nullptr) {
                return notes.GetRestartedTweens();
            }
            String path;
            AppendSceneNodePath(path, *node);
            for (const RunStateNotes::Row& row : notes.GetRows()) {
                unsaved.push_back({Format("{} ({} on '{}/{}')", row.what, type, scene->GetName().CStr(), path), row.why});
            }
            return notes.GetRestartedTweens();
        }

        /// False for a value that is there and does not read
        template <typename T>
        bool ReadRunValue(pugi::xml_node element, const char* name, T& value) {
            const pugi::xml_attribute attribute = element.attribute(name);
            return !attribute || StrictText::Parse(StringView{attribute.value()}, value) == StrictText::Status::Ok;
        }

        bool GiveRunValues(pugi::xml_node element, SceneNode& node) {
            bool generated = false;
            bool visible = true;
            int32_t drawKey = 0;
            uint8_t flags = 0;
            bool spawned = false;
            if (!ReadRunValue(element, kSpawnedAttribute, spawned) || !ReadRunValue(element, kGeneratedAttribute, generated) || !ReadRunValue(element, kVisibleAttribute, visible) ||
                !ReadRunValue(element, kDrawKeyAttribute, drawKey) || !ReadRunValue(element, kEditorFlagsAttribute, flags) || flags > static_cast<uint8_t>(EditorFlags::Hidden | EditorFlags::Locked)) {
                return false;
            }
            node.SetGenerated(generated);
            node.SetSpawned(spawned);
            node.SetVisible(visible);
            node.SetDrawKey(drawKey);
            node.SetEditorFlags(static_cast<EditorFlags>(flags));
            return true;
        }

        /// The list @p list of a `<node>` is there once at most and holds @p entry elements alone: the reader of a node passes over the rest
        std::expected<void, StateDumpError> CheckList(pugi::xml_node node, StringView list, StringView entry) {
            const pugi::xml_node first = node.child(list.data());
            if (first.next_sibling(list.data())) {
                return RefuseStateDump(Format("a <node> of the dump has more than one <{}>", list));
            }
            if (first.first_attribute()) {
                return RefuseStateDump(Format("<{}> of the dump has an attribute", list));
            }
            for (const pugi::xml_node child : first.children()) {
                if (child.type() != pugi::node_element || child.name() != entry) {
                    return RefuseStateDump(Format("<{}> of the dump holds something but <{}> elements", list, entry));
                }
            }
            return {};
        }

        /// Each component of a known type, and a second of one only where its class allows several
        std::expected<void, StateDumpError> CheckComponentTypes(pugi::xml_node components) {
            AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
            Vector<StringView> types;
            for (const pugi::xml_node component : components.children()) {
                const StringView type = component.attribute(kComponentTypeAttribute.data()).value();
                // A list load makes a bare IComponent of a type this build does not have and records no error. A live node may hold several, which hold nothing
                if (type == IComponent::GetStaticTypeName()) {
                    continue;
                }
                if (factory.FindMeta(type) == nullptr) {
                    return RefuseStateDump(Format("a node of the dump has a component of the unknown type '{}'", QuoteStateDumpText(type)));
                }
                if (eastl::find(types.begin(), types.end(), type) != types.end()) {
                    // The answer is the class's, so a new object of it is asked
                    const IntrusivePtr<IComponent> asked = factory.Create(type);
                    if (!asked || !asked->AllowsSeveral()) {
                        return RefuseStateDump(Format("a node of the dump has two components of the type '{}'", QuoteStateDumpText(type)));
                    }
                }
                types.push_back(type);
            }
            return {};
        }

        /// Gives each component of @p node, detached, what the dump says of its run state: one that does not take it whole is a fault of the dump
        std::expected<void, StateDumpError> ReadRunStates(pugi::xml_node runState, const SceneNode& node, StringView name) {
            Vector<Pair<StringView, uint32_t>> read;
            for (const pugi::xml_node element : runState.children()) {
                const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
                uint32_t ordinal = 0;
                if (!ReadRunValue(element, kRunStateIndexAttribute, ordinal)) {
                    return RefuseStateDump(Format("the node '{}' of the dump has a run state of '{}' whose index does not read", name, QuoteStateDumpText(type)));
                }
                const Pair<StringView, uint32_t> which{type, ordinal};
                if (eastl::find(read.begin(), read.end(), which) != read.end()) {
                    return RefuseStateDump(Format("the node '{}' of the dump has two run states of one component of the type '{}'", name, QuoteStateDumpText(type)));
                }
                read.push_back(which);
                const IntrusivePtr<IComponent> component = ComponentOfType(node, type, ordinal);
                if (!component) {
                    return RefuseStateDump(Format("the node '{}' of the dump has a run state of the component '{}', which it does not have", name, QuoteStateDumpText(type)));
                }

                pugi::xml_document alone;
                XmlDeserializer reader;
                reader.SetStrictValues(true);
                reader.SetStrictLayout(true);
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.SetAttributeChecks(false);
                StringView asked;
                // The attributes of the envelope are read here: the strict reader refuses one that nothing reads
                const bool taken = reader.LoadFromXmlNode(XmlNode{alone.append_copy(element)}) && reader.ReadAttributeView(kComponentTypeAttribute, asked) &&
                                   (!element.attribute(kRunStateIndexAttribute) || reader.ReadAttributeView(kRunStateIndexAttribute, asked)) && component->ReadRunState(reader);
                reader.FinishLoad();
                if (reader.HasErrors()) {
                    const DeserializeError& error = reader.GetErrors().front();
                    return RefuseStateDump(Format("the run state of '{}' on the node '{}' of the dump cannot be read at '{}': {}", type, name, error.path, error.errorMessage));
                }
                if (!taken) {
                    return RefuseStateDump(Format("the run state of '{}' on the node '{}' of the dump is not one the component takes", type, name));
                }
            }
            return {};
        }

        /// Appends to @p parent a `<node>` with what @p element says of the node itself: neither its child nodes nor the run states
        pugi::xml_node AppendWithoutChildren(pugi::xml_node parent, pugi::xml_node element) {
            pugi::xml_node copy = parent.append_child(kNodeElementName.data());
            for (const pugi::xml_attribute attribute : element.attributes()) {
                copy.append_copy(attribute);
            }
            for (const pugi::xml_node child : element.children()) {
                if (child.name() != kChildrenElementName && StringView{child.name()} != kRunStateElementName) {
                    copy.append_copy(child);
                }
            }
            return copy;
        }

        /// The fields that are not taken by value: those of SceneNode have setters, and `enabled` has SetEnabled()
        bool HasSetter(const FieldRef& field) {
            const uint64_t owner = field.owner->Hash();
            return owner == SceneNode::GetStaticTypeMeta().typeHash || (owner == IComponent::GetStaticTypeMeta().typeHash && field.field->name == IComponent::kEnabledFieldName);
        }

        /// Loads into @p live each field that @p dumped, an object of the same type, saves otherwise, and answers their names
        Vector<StringView> LoadDifferingFields(const TypedRef& live, const TypedRef& dumped) {
            Vector<StringView> written;
            if (!live || !dumped || live.type != dumped.type) {
                return written;
            }
            ReflectedFieldLayouts layouts{&HasSetter};
            for (const FieldRef& field : layouts.Of(*live.type)) {
                const String text = SaveReflectedField(dumped, field);
                if (SaveReflectedField(live, field) != text && LoadReflectedField(live, *field.field, text)) {
                    written.push_back(field.field->name);
                }
            }
            return written;
        }

        void MatchNodeValues(SceneNode& live, SceneNode& dumped) {
            live.SetName(dumped.GetName());
            live.SetLayer(dumped.GetLayer());
            live.SetRefId(dumped.GetRefId());
            live.SetInstanceId(dumped.GetInstanceId());
            live.SetSourceRef(dumped.GetSourceRef());
            live.SetGenerated(dumped.IsGenerated());
            live.SetSpawned(dumped.IsSpawned());
            live.SetVisible(dumped.IsVisible());
            live.SetDrawKey(dumped.GetDrawKey());
            live.SetEditorFlags(dumped.GetEditorFlags());
            // What a subclass of SceneNode adds
            (void)LoadDifferingFields(TypedRef::Of(live), TypedRef::Of(dumped));
        }

        String ComponentText(const IComponent& component) {
            pugi::xml_document document;
            AppendComponentElement(document, component, NodeWriteOptions{.keepUnsavedFields = true});
            return XmlFieldDiff::CompactText(document.document_element());
        }

        void MatchComponent(IComponent& live, IComponent& dumped) {
            for (const StringView field : LoadDifferingFields(TypedRef::Of(live), TypedRef::Of(dumped))) {
                live.OnPropertyWritten(field);
            }
            if (live.IsEnabled() != dumped.IsEnabled()) {
                live.SetEnabled(dumped.IsEnabled());
                live.OnPropertyWritten(IComponent::kEnabledFieldName);
            }
        }

        /// The first child of @p live that can stand for @p dumped and stands for no other yet: called so, of its class, and generated or authored as it is
        IntrusivePtr<SceneNode> FindPartner(const SceneNode& live, const SceneNode& dumped, const HashSet<const SceneNode*>& taken) {
            const auto& children = live.GetChildren();
            const auto found = eastl::find_if(children.begin(), children.end(), [&](const IntrusivePtr<SceneNode>& child) {
                return child->GetName() == dumped.GetName() && child->IsGenerated() == dumped.IsGenerated() && child->GetTypeMeta() == dumped.GetTypeMeta() && !child->IsPendingRemoval() &&
                       taken.find(child.Get()) == taken.end();
            });
            return found == children.end() ? IntrusivePtr<SceneNode>{} : *found;
        }

    }  // namespace

    size_t AppendSceneDump(pugi::xml_node body, const SceneManager& scenes, Vector<StateDumpUnsaved>& unsaved) {
        pugi::xml_node scenesEl = body.append_child(kStateDumpScenesPart);
        const Scene* const active = scenes.GetActiveScene();
        scenesEl.append_attribute(kActiveAttribute).set_value(active != nullptr ? active->GetName().CStr() : "");
        Vector<WrittenComponent> written;
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            if (scene) {
                pugi::xml_node sceneEl = scenesEl.append_child(kSceneName);
                sceneEl.append_attribute(kNameAttribute).set_value(scene->GetName().CStr());
                if (const Vec3d& origin = scene->GetOrigin(); origin != Vec3d{}) {
                    sceneEl.append_attribute(kOriginAttribute).set_value(Format("{},{},{}", origin.x, origin.y, origin.z).c_str());
                }
                AppendNodeElement(sceneEl, scene->GetRootNode(), kDumpOptions);
                AppendRunValues(sceneEl.first_child(), scene->GetRootNode(), written);
            }
        }
        // Once every node is written: what a component does here shows in no element of another
        size_t restartedTweens = 0;
        for (const WrittenComponent& component : written) {
            restartedTweens += AppendRunState(component, unsaved);
        }
        return restartedTweens;
    }

    std::expected<SceneDump::Node, StateDumpError> SceneDump::ReadNode(pugi::xml_node element) {
        if (element.type() != pugi::node_element || element.name() != kNodeElementName) {
            return RefuseStateDump(Format("the dump has <{}> where a <node> has to be", QuoteStateDumpText(element.name())));
        }
        for (const auto& [list, entry] :
             {Pair{kComponentsElementName, kComponentElementName}, Pair{kChildrenElementName, kNodeElementName}, Pair{StringView{kRunStateElementName}, kComponentElementName}}) {
            if (const auto checked = CheckList(element, list, entry); !checked) {
                return std::unexpected(checked.error());
            }
        }
        const pugi::xml_node components = element.child(kComponentsElementName.data());
        if (const auto checked = CheckComponentTypes(components); !checked) {
            return std::unexpected(checked.error());
        }

        const String name = QuoteStateDumpText(element.attribute(kNameAttribute).value());
        pugi::xml_document alone;
        XmlDeserializer reader;
        reader.SetStrictValues(true);
        reader.SetStrictLayout(true);
        // What no field of the node or of a component takes is a fault; a value outside `range` is one the live app held, and comes back
        reader.SetDiagnostics(DiagnosticsMode::Error);
        reader.SetAttributeChecks(false);
        pugi::xml_node copy = AppendWithoutChildren(alone, element);
        for (const char* const attribute : kRunAttributes) {
            copy.remove_attribute(attribute);
        }
        if (!reader.LoadFromXmlNode(XmlNode{copy})) {
            return RefuseStateDump(Format("the node '{}' of the dump cannot be read", name));
        }
        Node node{element, DeserializeNode(reader, kContext), {}};
        reader.FinishLoad();
        if (reader.HasErrors()) {
            const DeserializeError& error = reader.GetErrors().front();
            return RefuseStateDump(Format("the node '{}' of the dump cannot be read at '{}': {}", name, error.path, error.errorMessage));
        }
        if (!GiveRunValues(element, *node.fields)) {
            return RefuseStateDump(Format("the node '{}' of the dump has a run value that does not read", name));
        }
        if (const auto checked = ReadRunStates(element.child(kRunStateElementName), *node.fields, name); !checked) {
            return std::unexpected(checked.error());
        }

        for (const pugi::xml_node childEl : element.child(kChildrenElementName.data()).children()) {
            auto child = ReadNode(childEl);
            if (!child) {
                return child;
            }
            node.children.push_back(eastl::move(*child));
        }
        return node;
    }

    std::expected<SceneDump, StateDumpError> SceneDump::Read(pugi::xml_node body) {
        const pugi::xml_node scenesEl = body.child(kStateDumpScenesPart);
        if (!scenesEl) {
            return RefuseStateDump(Format("the dump has no <{}>", kStateDumpScenesPart));
        }
        if (const auto checked = CheckStateDumpAttributes(scenesEl, kScenesAttributes); !checked) {
            return std::unexpected(checked.error());
        }

        SceneDump dump;
        HashSet<PoolString> names;
        const StringView active = scenesEl.attribute(kActiveAttribute).value();
        for (const pugi::xml_node sceneEl : scenesEl.children()) {
            if (sceneEl.type() != pugi::node_element || StringView{sceneEl.name()} != kSceneName) {
                return RefuseStateDump(Format("<{}> of the dump holds something but <{}> elements", kStateDumpScenesPart, kSceneName));
            }
            const bool shifted = !sceneEl.attribute(kOriginAttribute).empty();
            if (const auto checked = CheckStateDumpAttributes(sceneEl, shifted ? Span<const StringView>(kShiftedSceneAttributes) : Span<const StringView>(kSceneAttributes)); !checked) {
                return std::unexpected(checked.error());
            }
            const StringView name = sceneEl.attribute(kNameAttribute).value();
            const pugi::xml_node root = sceneEl.first_child();
            if (name.size() > ReaderLimits::kMaxPoolStringBytes || !root || root.next_sibling()) {
                return RefuseStateDump(Format("the scene '{}' of the dump is not a name and one <node>", QuoteStateDumpText(name)));
            }
            const PoolString sceneName = PoolString::Intern(name);
            if (!names.insert(sceneName).second) {
                return RefuseStateDump(Format("the dump has the scene '{}' twice", QuoteStateDumpText(name)));
            }
            Vec3d origin;
            if (shifted && !StrictText::ParseTriple(StringView{sceneEl.attribute(kOriginAttribute).value()}, origin.x, origin.y, origin.z)) {
                return RefuseStateDump(Format("the origin of the scene '{}' of the dump is not three numbers", QuoteStateDumpText(name)));
            }
            auto node = ReadNode(root);
            if (!node) {
                return std::unexpected(node.error());
            }
            dump._scenes.push_back({sceneName, origin, eastl::move(*node)});
            if (name == active) {
                dump._activeScene = sceneName;
            }
        }
        if (!active.empty() && dump._activeScene.Empty()) {
            return RefuseStateDump(Format("the active scene '{}' of the dump is not one of its scenes", QuoteStateDumpText(active)));
        }
        return dump;
    }

    std::expected<void, StateDumpError> SceneDump::CheckLoaded(const SceneManager& scenes) const {
        for (const KeptScene& kept : _scenes) {
            if (scenes.GetSceneByName(kept.name) == nullptr) {
                return RefuseStateDump(Format("the scene '{}' of the dump is not loaded", kept.name.CStr()));
            }
        }
        return {};
    }

    void SceneDump::AppendAuthored(pugi::xml_node parent, const Node& node) {
        pugi::xml_node copy = AppendWithoutChildren(parent, node.element);
        pugi::xml_node childrenEl;
        for (const Node& child : node.children) {
            if (!child.fields->IsGenerated()) {
                if (!childrenEl) {
                    childrenEl = copy.append_child(kChildrenElementName.data());
                }
                AppendAuthored(childrenEl, child);
            }
        }
    }

    void SceneDump::CopyRunValues(SceneNode& fresh, const Node& node) {
        fresh.SetGenerated(node.fields->IsGenerated());
        fresh.SetSpawned(node.fields->IsSpawned());
        fresh.SetVisible(node.fields->IsVisible());
        fresh.SetDrawKey(node.fields->GetDrawKey());
        fresh.SetEditorFlags(node.fields->GetEditorFlags());
        size_t next = 0;
        for (const Node& child : node.children) {
            if (!child.fields->IsGenerated() && next < fresh.GetChildren().size()) {
                CopyRunValues(*fresh.GetChildren()[next++], child);
            }
        }
    }

    SceneNode* SceneDump::Insert(Scene& scene, SceneNode& parent, const Node& node) {
        pugi::xml_document document;
        AppendAuthored(document, node);
        IntrusivePtr<SceneNode> fresh = DeserializeNode(document.document_element(), kContext);
        CopyRunValues(*fresh, node);
        SceneNode* const inserted = fresh.Get();
        return scene.InsertNode(eastl::move(fresh), &parent) ? inserted : nullptr;
    }

    /**
     * @brief Gives the nodes of the dumped scenes their live ones, as a work list: what a component makes when it starts has to be there before
     * the nodes that are still missing are inserted
     */
    class SceneDump::Matching {
    public:
        /// The root of @p scene stands for @p root
        void AddScene(Scene& scene, const Node& root) {
            _roots.push_back(Add(scene, scene.GetRootNode(), root));
        }

        /// Matches, starts and inserts until each dumped node has a live one; false when one is not there
        bool Run();

        /// After Run(): the dumped values again where a start changed them, the nodes the dump does not hold gone, the siblings in its order
        void Settle();

        /// After Settle(): the run states, then the dumped values once more and without what they spawned
        void ApplyRunStates();

    private:
        static constexpr size_t kUnmatched = std::numeric_limits<size_t>::max();
        /// A dumped node the scene refused
        static constexpr size_t kRefused = kUnmatched - 1;

        /// A live node that stands for @c node
        struct Matched {
            Scene* scene = nullptr;
            IntrusivePtr<SceneNode> live;
            const Node* node = nullptr;
            /// Per child of @c node, the place in `_matched` of the one that stands for it, else kUnmatched or kRefused
            Vector<size_t> children;
        };

        /// False once a component took the node out, or asked for that
        static bool IsThere(const SceneNode& node) {
            return node.TryGetScene() != nullptr && !node.IsPendingRemoval();
        }

        static void MatchComponents(SceneNode& live, const Node& node);
        /// Calls @p call for each component of @p live that has a run state in @p node; true when there was one
        static bool ForEachRunState(SceneNode& live, const Node& node, FunctionRef<void(IComponent& live, const IComponent& dumped)> call);

        size_t Add(Scene& scene, SceneNode& live, const Node& node);
        /// Gives the live node of @p at its dumped values and components, and starts them
        void Take(size_t at);
        /// A live child for each dumped one that has none and finds one; true when one did
        bool Partner(size_t at);
        /// Makes each dumped node that still has no live one under a node that stands; true when one was made
        bool InsertMissing();
        /// Takes out the children of @p live that a script spawned and the dump does not hold
        void RemoveSpawnedExtras(SceneNode& live);
        /// The places in `_matched`, each before those below it, the siblings as the dump has them
        [[nodiscard]] Vector<size_t> TreeOrder() const;

        Vector<Matched> _matched;
        Vector<size_t> _roots;
        /// The live nodes that stand for one
        HashSet<const SceneNode*> _taken;
        /// A component has started something, which may have written over dumped values
        bool _started = false;
        bool _complete = true;
    };

    size_t SceneDump::Matching::Add(Scene& scene, SceneNode& live, const Node& node) {
        _taken.insert(&live);
        _matched.push_back({&scene, IntrusivePtr<SceneNode>(&live), &node, Vector<size_t>(node.children.size(), kUnmatched)});
        return _matched.size() - 1;
    }

    void SceneDump::Matching::MatchComponents(SceneNode& live, const Node& node) {
        // The n-th live component of a class stands for the n-th dumped one
        Vector<IntrusivePtr<IComponent>> extra;
        for (const IntrusivePtr<IComponent>& component : live.GetComponents()) {
            if (!ComponentOfType(*node.fields, component->GetTypeMeta().typeName, ComponentOrdinalOf(live, *component))) {
                extra.push_back(component);
            }
        }
        for (const IntrusivePtr<IComponent>& component : extra) {
            live.RemoveComponent(*component);
        }

        // Each in its dumped place, so those of one class update in the dumped order; the first `index` of the node are done
        size_t index = 0;
        Vector<StringView> before;
        for (const pugi::xml_node element : node.element.child(kComponentsElementName.data()).children()) {
            const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
            const auto ordinal = static_cast<size_t>(eastl::count(before.begin(), before.end(), type));
            before.push_back(type);
            const IntrusivePtr<IComponent> component = ComponentOfType(live, type, ordinal);
            if (!component) {
                (void)live.InsertComponent(DeserializeComponent(element, kContext), index);
            } else {
                (void)live.MoveComponent(*component, index);
                if (ComponentText(*component) != XmlFieldDiff::CompactText(element)) {
                    if (const IntrusivePtr<IComponent> dumped = ComponentOfType(*node.fields, type, ordinal)) {
                        MatchComponent(*component, *dumped);
                    }
                }
            }
            ++index;
        }
    }

    bool SceneDump::Matching::ForEachRunState(SceneNode& live, const Node& node, FunctionRef<void(IComponent& live, const IComponent& dumped)> call) {
        // Paired ahead of the first call, which may take a component out and so shift the places of those of its class
        Vector<Pair<IntrusivePtr<IComponent>, IntrusivePtr<IComponent>>> paired;
        for (const pugi::xml_node element : node.element.child(kRunStateElementName).children()) {
            const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
            uint32_t ordinal = 0;
            // Read() refused one that does not read
            (void)ReadRunValue(element, kRunStateIndexAttribute, ordinal);
            IntrusivePtr<IComponent> component = ComponentOfType(live, type, ordinal);
            IntrusivePtr<IComponent> dumped = ComponentOfType(*node.fields, type, ordinal);
            if (component && dumped) {
                paired.push_back({eastl::move(component), eastl::move(dumped)});
            }
        }

        bool called = false;
        for (const auto& [component, dumped] : paired) {
            // An earlier one may have taken the node out, or this component
            if (!IsThere(live)) {
                break;
            }
            if (component->TryGetNode() == &live) {
                call(*component, *dumped);
                called = true;
            }
        }
        return called;
    }

    void SceneDump::Matching::Take(size_t at) {
        // Held apart: what starts here may grow the list
        const IntrusivePtr<SceneNode> live = _matched[at].live;
        const Node& node = *_matched[at].node;
        if (!IsThere(*live)) {
            return;
        }
        MatchNodeValues(*live, *node.fields);
        MatchComponents(*live, node);
        _started = ForEachRunState(*live, node, [](IComponent& component, const IComponent& dumped) { component.StartRunState(dumped); }) || _started;
    }

    bool SceneDump::Matching::Partner(size_t at) {
        const IntrusivePtr<SceneNode> live = _matched[at].live;
        Scene& scene = *_matched[at].scene;
        const Node& node = *_matched[at].node;
        bool found = false;
        // The n-th dumped child of a name and kind takes the n-th live one
        for (size_t i = 0; i < node.children.size() && IsThere(*live); ++i) {
            if (_matched[at].children[i] != kUnmatched) {
                continue;
            }
            if (const IntrusivePtr<SceneNode> partner = FindPartner(*live, *node.children[i].fields, _taken)) {
                const size_t added = Add(scene, *partner, node.children[i]);
                _matched[at].children[i] = added;
                found = true;
            }
        }
        return found;
    }

    bool SceneDump::Matching::InsertMissing() {
        bool inserted = false;
        // Those made here are looked at in a later round, once their components have started
        const size_t count = _matched.size();
        for (size_t at = 0; at < count; ++at) {
            const IntrusivePtr<SceneNode> live = _matched[at].live;
            Scene& scene = *_matched[at].scene;
            const Node& node = *_matched[at].node;
            for (size_t i = 0; i < node.children.size() && IsThere(*live); ++i) {
                if (_matched[at].children[i] != kUnmatched) {
                    continue;
                }
                SceneNode* const made = Insert(scene, *live, node.children[i]);
                if (made == nullptr) {
                    LOG_ERROR("SceneDump: scene '{}': node '{}' cannot be made under '{}'", scene.GetName().CStr(), node.children[i].fields->GetName().CStr(), live->GetName().CStr());
                    _matched[at].children[i] = kRefused;
                    _complete = false;
                    continue;
                }
                const size_t added = Add(scene, *made, node.children[i]);
                _matched[at].children[i] = added;
                inserted = true;
            }
        }
        return inserted;
    }

    bool SceneDump::Matching::Run() {
        size_t next = 0;
        do {
            bool found = true;
            while (found) {
                for (; next < _matched.size(); ++next) {
                    Take(next);
                    (void)Partner(next);
                }
                // What a start made under a node that was looked at before it
                found = false;
                for (size_t at = 0; at < _matched.size(); ++at) {
                    found = Partner(at) || found;
                }
            }
        } while (InsertMissing());

        for (const Matched& matched : _matched) {
            if (!IsThere(*matched.live)) {
                LOG_ERROR("SceneDump: scene '{}': node '{}' was removed by what started on it or near it", matched.scene->GetName().CStr(), matched.live->GetName().CStr());
                _complete = false;
            }
        }
        return _complete;
    }

    Vector<size_t> SceneDump::Matching::TreeOrder() const {
        Vector<size_t> order;
        order.reserve(_matched.size());
        Vector<size_t> open(_roots.rbegin(), _roots.rend());
        while (!open.empty()) {
            const size_t at = open.back();
            open.pop_back();
            order.push_back(at);
            const Vector<size_t>& children = _matched[at].children;
            for (size_t i = children.size(); i-- > 0;) {
                if (children[i] < kRefused) {
                    open.push_back(children[i]);
                }
            }
        }
        return order;
    }

    void SceneDump::Matching::Settle() {
        const Vector<size_t> order = TreeOrder();
        if (_started) {
            for (const size_t at : order) {
                const Matched& matched = _matched[at];
                if (IsThere(*matched.live)) {
                    MatchNodeValues(*matched.live, *matched.node->fields);
                    MatchComponents(*matched.live, *matched.node);
                }
            }
        }

        // What the dump does not hold goes, after the subtrees: their components may have made some of it
        for (size_t place = order.size(); place-- > 0;) {
            const Matched& matched = _matched[order[place]];
            SceneNode& live = *matched.live;
            if (!IsThere(live)) {
                continue;
            }
            for (size_t i = live.GetChildren().size(); i-- > 0;) {
                if (i < live.GetChildren().size() && _taken.find(live.GetChildren()[i].Get()) == _taken.end()) {
                    const IntrusivePtr<SceneNode> extra = live.GetChildren()[i];
                    live.RemoveChild(extra.Get());
                }
            }
            size_t next = 0;
            for (const size_t child : matched.children) {
                if (child >= kRefused || !IsThere(*_matched[child].live)) {
                    continue;
                }
                SceneNode& partner = *_matched[child].live;
                if (next >= live.GetChildren().size() || live.GetChildren()[next].Get() != &partner) {
                    (void)matched.scene->MoveNode(partner, &live, next);
                }
                ++next;
            }
        }
    }

    void SceneDump::Matching::RemoveSpawnedExtras(SceneNode& live) {
        for (size_t i = live.GetChildren().size(); i-- > 0;) {
            if (i < live.GetChildren().size() && live.GetChildren()[i]->IsSpawned() && _taken.find(live.GetChildren()[i].Get()) == _taken.end()) {
                const IntrusivePtr<SceneNode> extra = live.GetChildren()[i];
                LOG_WARNING("SceneDump: node '{}', spawned while the run states were applied, is removed: the nodes of the dump stand already", extra->GetName().CStr());
                live.RemoveChild(extra.Get());
            }
        }
    }

    void SceneDump::Matching::ApplyRunStates() {
        const Vector<size_t> order = TreeOrder();
        bool applied = false;
        for (const size_t at : order) {
            const Matched& matched = _matched[at];
            applied = ForEachRunState(*matched.live, *matched.node, [](IComponent& component, const IComponent& dumped) { component.ApplyRunState(dumped); }) || applied;
        }
        // A component may write fields as it takes over its run state (the seek of a clip does), of any node: the dumped values are those of the moment
        if (applied) {
            for (const size_t at : order) {
                SceneNode& live = *_matched[at].live;
                if (live.TryGetScene() == nullptr) {
                    continue;
                }
                RemoveSpawnedExtras(live);
                MatchNodeValues(live, *_matched[at].node->fields);
                MatchComponents(live, *_matched[at].node);
            }
        }
    }

    bool SceneDump::Apply(SceneManager& scenes) const {
        bool complete = true;
        Vector<Scene*> targets;
        for (const KeptScene& kept : _scenes) {
            Scene* const scene = scenes.GetSceneByName(kept.name);
            if (scene == nullptr) {
                LOG_ERROR("SceneDump: scene '{}' is not loaded, so it is not loaded from the dump", kept.name.CStr());
                complete = false;
            }
            targets.push_back(scene);
        }
        // Every old node goes before the first new one comes, so a component that is attached meets nothing of the state being left
        for (size_t i = 0; i < _scenes.size(); ++i) {
            if (targets[i] != nullptr) {
                RemoveTopLevelNodes(*targets[i]);
                targets[i]->RestoreOrigin(_scenes[i].origin);
            }
        }

        Matching matching;
        {
            // Checked when every node stands, so a reference reaches one that is made after its owner
            Vector<Scene::ReferenceCheckHold> holds;
            holds.reserve(targets.size());
            for (Scene* const scene : targets) {
                if (scene != nullptr) {
                    holds.emplace_back(*scene);
                }
            }
            // The authored nodes of every scene first, as a load has them: what a component then makes is matched below
            for (size_t i = 0; i < _scenes.size(); ++i) {
                for (const Node& child : _scenes[i].root.children) {
                    if (targets[i] != nullptr && !child.fields->IsGenerated() && Insert(*targets[i], targets[i]->GetRootNode(), child) == nullptr) {
                        complete = false;
                    }
                }
            }
            for (size_t i = 0; i < _scenes.size(); ++i) {
                if (targets[i] != nullptr) {
                    matching.AddScene(*targets[i], _scenes[i].root);
                }
            }
            complete = matching.Run() && complete;
            matching.Settle();
        }
        matching.ApplyRunStates();

        for (Scene* const scene : targets) {
            if (scene != nullptr) {
                scene->PrepareForSave();
            }
        }
        if (!_activeScene.Empty()) {
            scenes.SetActiveScene(_activeScene);
        }
        return complete;
    }

}  // namespace BECore
