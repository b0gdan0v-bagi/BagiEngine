#include "SceneDump.h"

#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/ReflectedEditState.h>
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
        /// The list of a `<node>` that holds what its components write outside their fields, apart from `<components>`, which stays the content form
        constexpr const char* kRunStateElementName = "runState";

        constexpr StringView kScenesAttributes[] = {kActiveAttribute};
        constexpr StringView kSceneAttributes[] = {kNameAttribute};

        // What a node holds and no element of a content file says. A reflected field has no '-' in its name, so none of these is taken for one
        constexpr const char* kGeneratedAttribute = "run-generated";
        constexpr const char* kVisibleAttribute = "run-visible";
        constexpr const char* kDrawKeyAttribute = "run-drawKey";
        constexpr const char* kEditorFlagsAttribute = "run-editorFlags";
        constexpr const char* kRunAttributes[] = {kGeneratedAttribute, kVisibleAttribute, kDrawKeyAttribute, kEditorFlagsAttribute};

        constexpr StringView kEnabledField = "enabled";
        constexpr StringView kContext = "state dump";

        /// Everything a live node would be made of again
        constexpr NodeWriteOptions kDumpOptions{.keepUnsavedFields = true, .skipPendingRemoval = true, .keepSourceRefs = true};

        /// A component of a written node: the reference keeps it whatever the code a later one runs takes out
        struct WrittenComponent {
            IntrusivePtr<IComponent> component;
            pugi::xml_node node;  ///< its `<node>`
        };

        /// Adds the run values of @p node and of those below it to @p element, the `<node>` written of it with kDumpOptions, and collects their components
        void AppendRunValues(pugi::xml_node element, const SceneNode& node, Vector<WrittenComponent>& written) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                written.push_back({component, element});
            }
            if (node.IsGenerated()) {
                element.append_attribute(kGeneratedAttribute).set_value(true);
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

        void AddRunStateElement(pugi::xml_node node, StringView type, pugi::xml_node state) {
            pugi::xml_node list = node.child(kRunStateElementName);
            if (!list) {
                const pugi::xml_node children = node.child(kChildrenElementName.data());
                list = children ? node.insert_child_before(kRunStateElementName, children) : node.append_child(kRunStateElementName);
            }
            pugi::xml_node componentEl = list.append_child(kComponentElementName.data());
            componentEl.append_attribute(kComponentTypeAttribute.data()).set_value(type.data());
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
                AddRunStateElement(written.node, type, state);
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
            if (!ReadRunValue(element, kGeneratedAttribute, generated) || !ReadRunValue(element, kVisibleAttribute, visible) || !ReadRunValue(element, kDrawKeyAttribute, drawKey) ||
                !ReadRunValue(element, kEditorFlagsAttribute, flags) || flags > static_cast<uint8_t>(EditorFlags::Hidden | EditorFlags::Locked)) {
                return false;
            }
            node.SetGenerated(generated);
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

        /// Each component of a known type and no type twice, so that a component of the dump and one of a live node are paired by type
        std::expected<void, StateDumpError> CheckComponentTypes(pugi::xml_node components) {
            Vector<StringView> types;
            for (const pugi::xml_node component : components.children()) {
                const StringView type = component.attribute(kComponentTypeAttribute.data()).value();
                // A list load makes a bare IComponent of a type this build does not have and records no error. A live node may hold several, which hold nothing
                if (type == IComponent::GetStaticTypeName()) {
                    continue;
                }
                if (AbstractFactory<IComponent>::GetInstance().FindMeta(type) == nullptr) {
                    return RefuseStateDump(Format("a node of the dump has a component of the unknown type '{}'", QuoteStateDumpText(type)));
                }
                if (eastl::find(types.begin(), types.end(), type) != types.end()) {
                    return RefuseStateDump(Format("a node of the dump has two components of the type '{}'", QuoteStateDumpText(type)));
                }
                types.push_back(type);
            }
            return {};
        }

        /// Gives each component of @p node, detached, what the dump says of its run state: one that does not take it whole is a fault of the dump
        std::expected<void, StateDumpError> ReadRunStates(pugi::xml_node runState, const SceneNode& node, StringView name) {
            Vector<StringView> types;
            for (const pugi::xml_node element : runState.children()) {
                const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
                if (eastl::find(types.begin(), types.end(), type) != types.end()) {
                    return RefuseStateDump(Format("the node '{}' of the dump has two run states of the type '{}'", name, QuoteStateDumpText(type)));
                }
                types.push_back(type);
                const IntrusivePtr<IComponent> component = node.GetComponent(type);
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
                const bool taken = reader.LoadFromXmlNode(XmlNode{alone.append_copy(element)}) && reader.ReadAttributeView(kComponentTypeAttribute, asked) && component->ReadRunState(reader);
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
            return owner == SceneNode::GetStaticTypeMeta().typeHash || (owner == IComponent::GetStaticTypeMeta().typeHash && field.field->name == kEnabledField);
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
                live.OnPropertyWritten(kEnabledField);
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
            if (const auto checked = CheckStateDumpAttributes(sceneEl, kSceneAttributes); !checked) {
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
            auto node = ReadNode(root);
            if (!node) {
                return std::unexpected(node.error());
            }
            dump._scenes.push_back({sceneName, eastl::move(*node)});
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

    void SceneDump::MatchComponents(SceneNode& live, const Node& node) {
        Vector<PoolString> extra;
        for (const IntrusivePtr<IComponent>& component : live.GetComponents()) {
            if (!node.fields->GetComponent(component->GetTypeMeta().typeName)) {
                extra.push_back(PoolString::Intern(component->GetTypeMeta().typeName));
            }
        }
        for (const PoolString type : extra) {
            live.RemoveComponent(type);
        }

        size_t index = 0;
        for (const pugi::xml_node element : node.element.child(kComponentsElementName.data()).children()) {
            const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
            const IntrusivePtr<IComponent> component = live.GetComponent(type);
            if (!component) {
                (void)live.InsertComponent(DeserializeComponent(element, kContext), index);
            } else if (ComponentText(*component) != XmlFieldDiff::CompactText(element)) {
                if (const IntrusivePtr<IComponent> dumped = node.fields->GetComponent(type)) {
                    MatchComponent(*component, *dumped);
                }
            }
            ++index;
        }
    }

    bool SceneDump::ApplyRunStates(SceneNode& live, const Node& node) {
        bool applied = false;
        for (const pugi::xml_node element : node.element.child(kRunStateElementName).children()) {
            // An earlier one may have taken the node out
            if (live.TryGetScene() == nullptr || live.IsPendingRemoval()) {
                break;
            }
            const StringView type = element.attribute(kComponentTypeAttribute.data()).value();
            const IntrusivePtr<IComponent> component = live.GetComponent(type);
            const IntrusivePtr<IComponent> dumped = node.fields->GetComponent(type);
            if (component && dumped) {
                component->ApplyRunState(*dumped);
                applied = true;
            }
        }
        return applied;
    }

    bool SceneDump::Match(Scene& scene, SceneNode& live, const Node& node, Vector<Matched>& matched) {
        MatchNodeValues(live, *node.fields);
        MatchComponents(live, node);
        matched.push_back({IntrusivePtr<SceneNode>(&live), &node});

        // The n-th dumped child of a name and kind takes the n-th live one; one without a partner is made
        Vector<Pair<IntrusivePtr<SceneNode>, const Node*>> partners;
        HashSet<const SceneNode*> taken;
        bool complete = true;
        for (const Node& child : node.children) {
            IntrusivePtr<SceneNode> partner = FindPartner(live, *child.fields, taken);
            if (!partner) {
                partner = IntrusivePtr<SceneNode>(Insert(scene, live, child));
            }
            if (!partner) {
                LOG_ERROR("SceneDump: scene '{}': node '{}' cannot be made under '{}'", scene.GetName().CStr(), child.fields->GetName().CStr(), live.GetName().CStr());
                complete = false;
                continue;
            }
            taken.insert(partner.Get());
            partners.push_back({eastl::move(partner), &child});
        }
        for (const auto& [partner, child] : partners) {
            complete = Match(scene, *partner, *child, matched) && complete;
        }

        // What the dump does not hold goes, after the subtrees: their components may have made some of it
        for (size_t i = live.GetChildren().size(); i-- > 0;) {
            if (i < live.GetChildren().size() && taken.find(live.GetChildren()[i].Get()) == taken.end()) {
                const IntrusivePtr<SceneNode> extra = live.GetChildren()[i];
                live.RemoveChild(extra.Get());
            }
        }
        for (size_t i = 0; i < partners.size(); ++i) {
            if (i >= live.GetChildren().size() || live.GetChildren()[i] != partners[i].first) {
                (void)scene.MoveNode(*partners[i].first, &live, i);
            }
        }
        return complete;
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
        for (Scene* const scene : targets) {
            if (scene != nullptr) {
                RemoveTopLevelNodes(*scene);
            }
        }

        Vector<Matched> matched;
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
                    complete = Match(*targets[i], targets[i]->GetRootNode(), _scenes[i].root, matched) && complete;
                }
            }
        }
        bool applied = false;
        for (const Matched& taken : matched) {
            applied = ApplyRunStates(*taken.live, *taken.node) || applied;
        }
        // A component may write fields as it takes over its run state (the seek of a clip does), of any node: the dumped values are those of the moment
        if (applied) {
            for (const Matched& taken : matched) {
                if (taken.live->TryGetScene() != nullptr) {
                    MatchComponents(*taken.live, *taken.node);
                }
            }
        }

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
