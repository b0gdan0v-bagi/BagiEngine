// Seeded sequences of a person's steps over a small project, applies to prefabs and outside changes of node files among them: a scene that counts as saved is
// what its files load as, an undo and a redo give the state back, a step changes only what it names and no value a draw wrote gets into the authored data.
// The single cases are in SceneEditHistoryTest.cpp, DrawWriteLedgerTest.cpp and PrefabUndoLossTest.cpp. The ctest entry BagiEditSequences runs many more sequences (BAGI_EDIT_SEQUENCES).

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Utils/Environment.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/SeededSequence.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <charconv>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(SceneOp, uint8_t, EditTransform, SetLayer, Rename, EditElement, AddNode, RemoveNode, AddComponent, RemoveComponent, InsertElement, RemoveElement, MoveNode, Undo, Redo, Save, Draw,
                  Drag, PlayStop, SwitchScene, ApplyToPrefab, UndoApply, OutsideChange)

        /// What a sequence draws from, an operation as often as it stands here
        constexpr SceneOp kDrawnOps[] = {SceneOp::EditTransform, SceneOp::EditTransform, SceneOp::SetLayer,      SceneOp::Rename,        SceneOp::EditElement,
                                         SceneOp::EditElement,   SceneOp::AddNode,       SceneOp::RemoveNode,    SceneOp::AddComponent,  SceneOp::RemoveComponent,
                                         SceneOp::InsertElement, SceneOp::RemoveElement, SceneOp::MoveNode,      SceneOp::Undo,          SceneOp::Undo,
                                         SceneOp::Undo,          SceneOp::Redo,          SceneOp::Redo,          SceneOp::Save,          SceneOp::Save,
                                         SceneOp::Save,          SceneOp::Draw,          SceneOp::Drag,          SceneOp::Drag,          SceneOp::PlayStop,
                                         SceneOp::SwitchScene,   SceneOp::ApplyToPrefab, SceneOp::ApplyToPrefab, SceneOp::ApplyToPrefab, SceneOp::UndoApply,
                                         SceneOp::UndoApply,     SceneOp::OutsideChange, SceneOp::OutsideChange};

        /// One operation and the two numbers it picks its target and its value by, from the candidates of the moment: any subsequence still runs
        struct SequenceStep {
            SceneOp op = SceneOp::Undo;
            uint32_t first = 0;
            uint32_t second = 0;
        };

        constexpr uint64_t kSeeds[] = {1, 2, 3, 4, 5, 6, 7, 8};
        constexpr size_t kStepsPerSequence = 60;
        constexpr size_t kMaxShrinkRuns = 400;
        constexpr size_t kSceneCount = 2;
        /// The seeds of the long run past the written ones start here
        constexpr uint64_t kFurtherSeeds = 1000;
        constexpr StringView kNodeFiles[] = {"Leaf", "Panel", "Badge", "Screen"};

        constexpr const char* kSceneConfig = R"(<SceneManager contentVersion="{}"><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node ref="nodes/Badge" name="One"/>
    <node name="Holder"><components><component type="TransformComponent"/></components><children><node ref="nodes/Badge" name="Two"/></children></node>
    <node ref="nodes/Panel" name="Panel"/>
    <node ref="nodes/Screen" name="Hud"/>
    <node name="Board"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Card" width="20" height="20"/></elements></component></components></node>
  </nodes></scene>
  <scene type="Scene" name="Second"><nodes>
    <node ref="nodes/Panel" name="Other"/>
    <node ref="nodes/Badge" name="Three"/>
    <node name="Loose"><components><component type="TransformComponent" x="4"/><component type="QuadRendererComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kLeafBody = R"(<components>
  <component type="TransformComponent" x="3"/>
  <component type="QuadRendererComponent"><color r="9" g="9" b="9" a="255"/></component>
</components>)";

        constexpr const char* kPanelBody = R"(<components><component type="TransformComponent"/></components>
<children>
  <node name="Inner"><components><component type="TransformComponent" x="1"/></components></node>
  <node ref="nodes/Leaf" name="Nest"/>
</children>)";

        constexpr const char* kBadgeBody = R"(<components>
  <component type="TransformComponent" x="10"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
</components>
<children><node name="Dot"><components><component type="TransformComponent" y="2"/></components></node></children>)";

        constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children><element type="UIElement" name="Seat" width="10" height="10"/></children></element>
  <element type="UIElement" name="Label" width="30" height="10"/>
</elements></component></components>)";

        /// The names a step gives: some of them are those of siblings, which pair by name with the node file
        PoolString NameOf(uint32_t number) {
            static const PoolString kNames[] = {"Alpha"_intern, "Beta"_intern, "Dot"_intern, "Inner"_intern};
            return kNames[number % eastl::size(kNames)];
        }

        /// The authored nodes below @p parent, depth first
        void CollectAuthored(SceneNode& parent, Vector<SceneNode*>& out) {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                if (!child->IsGenerated()) {
                    out.push_back(child.Get());
                    CollectAuthored(*child, out);
                }
            }
        }

        template <typename T>
        const T* PickOf(const Vector<T>& candidates, uint32_t number) {
            return candidates.empty() ? nullptr : &candidates[number % candidates.size()];
        }

        /// A list of a canvas's element tree
        struct ElementList {
            SceneNode* node = nullptr;
            UICanvasComponent* canvas = nullptr;
            String path;
            size_t size = 0;
        };

        /// An element of a canvas and its place in that tree
        struct ElementPlace {
            SceneNode* node = nullptr;
            UICanvasComponent* canvas = nullptr;
            UIElement* element = nullptr;
            String list;  ///< the path of the list that holds it
            size_t at = 0;
        };

        void CollectElements(SceneNode& node, UICanvasComponent& canvas, UIElement& owner, const String& list, Vector<ElementList>& lists, Vector<ElementPlace>& elements) {
            lists.push_back({&node, &canvas, list, owner.children.size()});
            for (size_t i = 0; i < owner.children.size(); ++i) {
                UIElement& child = Require(owner.children[i]);
                elements.push_back({&node, &canvas, &child, list, i});
                CollectElements(node, canvas, child, Format("{}[{}].children", list, i), lists, elements);
            }
        }

        /// What one node holds, as authored: what a step may or may not have changed
        struct NodeState {
            uint64_t id = 0;
            uint64_t parent = 0;
            PoolString source;  ///< the node file of an instance
            String text;
        };

        NodeState StateOf(const SceneNode& node) {
            String text = Format("'{}' under {} layer {} of '{}', children", node.GetName().CStr(), node.GetParent() != nullptr ? node.GetParent()->GetRuntimeId() : 0, node.GetLayer(),
                                 node.GetSourceRef().CStr());
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    text += Format(" {}", child->GetRuntimeId());
                }
            }
            for (const String& component : ComponentTexts(node)) {
                text += " ";
                text += component;
            }
            return {node.GetRuntimeId(), node.GetParent() != nullptr ? node.GetParent()->GetRuntimeId() : 0, node.GetSourceRef(), eastl::move(text)};
        }

        Vector<NodeState> StatesOf(Scene& scene) {
            const AuthoredView authored(scene);
            Vector<SceneNode*> nodes{&scene.GetRootNode()};
            CollectAuthored(scene.GetRootNode(), nodes);
            Vector<NodeState> states;
            states.reserve(nodes.size());
            for (const SceneNode* node : nodes) {
                states.push_back(StateOf(*node));
            }
            return states;
        }

        const NodeState* FindState(const Vector<NodeState>& states, uint64_t id) {
            const auto found = eastl::find_if(states.begin(), states.end(), [id](const NodeState& state) { return state.id == id; });
            return found != states.end() ? &*found : nullptr;
        }

        /// Whether a change of one of the node files @p refs may reach the node file @p source: it is one of them, or nests one
        bool IsOfFiles(PoolString source, const Vector<String>& refs) {
            const auto is = [&refs](StringView ref) { return eastl::any_of(refs.begin(), refs.end(), [ref](const String& written) { return StringView(written.data(), written.size()) == ref; }); };
            // The Panel file nests the Leaf file
            return is(source.ToStringView()) || (source.ToStringView() == "nodes/Panel" && is("nodes/Leaf"));
        }

        /// Adds to @p named the nodes of @p states at or below an instance that a change of the node files @p refs may reach
        void NameInstances(const Vector<NodeState>& states, const Vector<String>& refs, Vector<uint64_t>& named) {
            for (const NodeState& state : states) {
                for (const NodeState* at = &state; at != nullptr; at = FindState(states, at->parent)) {
                    if (!at->source.Empty() && IsOfFiles(at->source, refs)) {
                        named.push_back(state.id);
                        break;
                    }
                }
            }
        }

        String AuthoredText(Scene& scene) {
            const AuthoredView authored(scene);
            return AuthoredNodesText(scene.GetRootNode());
        }

        /// How many values in @p text are those the draws of a sequence give, none of which an edit gives
        size_t CountDrawn(const String& text) {
            size_t count = 0;
            for (const StringView value : {R"("900")", R"("901")", R"("902")", R"("Drawn")", R"("Painted")"}) {
                for (size_t at = text.find(value.data(), 0, value.size()); at != String::npos; at = text.find(value.data(), at + value.size(), value.size())) {
                    ++count;
                }
            }
            return count;
        }

        /// How often the runs reached what they are there to reach
        struct Tally {
            Array<size_t, EnumUtils<SceneOp>::Count()> changed{};
            size_t savedScenesChecked = 0;  ///< the load of a scene that had been edited and counts as saved
            size_t takenBackAtOnce = 0;     ///< applies undone with nothing in between
            size_t outsideReplaced = 0;     ///< outside changes that made instances anew
            size_t outsideKeptSteps = 0;    ///< outside changes that made none, with steps of the history kept
            size_t draggedUnderUndo = 0;    ///< drags with an undo under them
            size_t dragsAborted = 0;        ///< drags ended by an abort
            size_t dragsKept = 0;           ///< released drags whose value was looked for in the scene
        };

        /**
         * @brief The project on disk, its scenes loaded as the editor loads them, and one run of a sequence over them
         *
         * It uses the history, the play session and the draw ledger of CoreManager, so one lives at a time.
         */
        class SequenceProject {
        public:
            explicit SequenceProject(Path folder) : _folder(eastl::move(folder)) {
                RemoveDirectory(_folder);
                WriteNodeFile("Leaf", kLeafBody);
                WriteNodeFile("Panel", kPanelBody);
                WriteNodeFile("Badge", kBadgeBody);
                WriteNodeFile("Screen", kScreenBody);
                WriteFile(ConfigFile(), Format(kSceneConfig, kContentVersion));
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                // As the app loads them: each scene keeps the `<scene>` it came from
                _manager = LoadSceneManagerFromConfig(_configs, _images);
                _manager->Initialize();
                _scenes[0] = _manager->GetSceneByName("Main"_intern);
                _scenes[1] = _manager->GetSceneByName("Second"_intern);
                EngineEnvironment::UseSceneManager(_manager);
                History().Clear();
                CoreManager::GetDrawWriteLedger().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
                _handle = _documents.Add(_nodes);
            }

            ~SequenceProject() {
                CoreManager::GetPlaySession().Reset();
                History().Clear();
                CoreManager::GetDrawWriteLedger().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            SequenceProject(const SequenceProject&) = delete;
            SequenceProject& operator=(const SequenceProject&) = delete;

            /// Runs @p steps and answers the first broken invariant; no gtest assertion, so that it can be run again to shrink a failure
            Optional<String> Run(Span<const SequenceStep> steps, Tally& tally) {
                if (_scenes[0] == nullptr || _scenes[1] == nullptr) {
                    return String("the project does not load");
                }
                CheckSavedScenes(tally);
                for (size_t index = 0; index < steps.size() && _failure.empty(); ++index) {
                    RunStep(steps[index], tally);
                    if (!_failure.empty()) {
                        return String(Format("after step {} ({}): {}", index + 1, steps[index].op, _failure));
                    }
                }
                return _failure.empty() ? Optional<String>() : Optional<String>(_failure);
            }

        private:
            /// The text a scene had at a position of the history, told apart from what another step put there by the serial of the step ahead of it
            struct Held {
                uint64_t serial = 0;
                Optional<String> text;
            };

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            Path ConfigFile() const {
                return _folder / "root" / "config" / "SceneConfig.xml";
            }

            Path NodeFile(StringView name) const {
                return _folder / "root" / "config" / "nodes" / Format("{}.xml", name);
            }

            void WriteNodeFile(StringView name, StringView body) const {
                WriteFile(NodeFile(name), Format(R"(<node name="{}" contentVersion="{}">{}</node>)", name, kContentVersion, body));
            }

            void Fail(String message) {
                if (_failure.empty()) {
                    _failure = eastl::move(message);
                }
            }

            void RunStep(const SequenceStep& step, Tally& tally) {
                const size_t current = _current;
                _written.clear();
                const Array<Vector<NodeState>, kSceneCount> before{StatesOf(*_scenes[0]), StatesOf(*_scenes[1])};
                Vector<uint64_t> named;
                const bool changed = Do(step, *_scenes[current], named, tally);
                const Array<Vector<NodeState>, kSceneCount> after{StatesOf(*_scenes[0]), StatesOf(*_scenes[1])};
                // A step of the history taken back or made again names whatever of its scene it brings
                if (changed && (step.op == SceneOp::Undo || step.op == SceneOp::Redo)) {
                    for (const Vector<NodeState>* states : {&before[current], &after[current]}) {
                        for (const NodeState& state : *states) {
                            named.push_back(state.id);
                        }
                    }
                }
                for (size_t i = 0; i < kSceneCount; ++i) {
                    Vector<uint64_t> allowed = i == current ? named : Vector<uint64_t>();
                    NameInstances(before[i], _written, allowed);
                    NameInstances(after[i], _written, allowed);
                    CheckNamed(before[i], after[i], allowed);
                }
                if (changed) {
                    ++tally.changed[+step.op];
                    if (step.op != SceneOp::ApplyToPrefab) {
                        _beforeApply.reset();
                    }
                }
                // What was remembered by the position of the history is of other files
                if (!_written.empty()) {
                    _held.clear();
                    _heldScene = 0;
                }
                for (Scene* scene : _scenes) {
                    if (History().IsBoundTo(*scene)) {
                        Remember(*scene);
                    }
                }
                CheckSavedScenes(tally);
                CheckUndoRedo();
            }

            /// Binds the history to @p scene ahead of an edit, as the edit would, and remembers what the scene holds then
            void BindAhead(Scene& scene) {
                History().Bind(scene);
                Remember(scene);
            }

            /// Holds what @p scene, which the history is bound to, has now against what it had at this position before
            void Remember(Scene& scene) {
                if (const uint64_t root = scene.GetRootNode().GetRuntimeId(); root != _heldScene) {
                    _heldScene = root;
                    _held.clear();
                }
                const CommandHistory& steps = History().GetSteps();
                const size_t position = steps.GetPosition();
                const uint64_t serial = position == 0 ? 0 : steps.GetStep(position - 1).serial;
                String text = AuthoredText(scene);
                if (position < _held.size() && _held[position].text && _held[position].serial == serial) {
                    if (*_held[position].text != text) {
                        Fail(Format("position {} of the history held\n{}\nand holds now\n{}", position, *_held[position].text, text));
                    }
                    return;
                }
                _held.resize(position);
                _held.push_back({serial, eastl::move(text)});
            }

            /// Invariant: a scene that counts as saved is what its files load as
            void CheckSavedScenes(Tally& tally) {
                for (size_t i = 0; i < kSceneCount; ++i) {
                    Scene& scene = *_scenes[i];
                    if (History().IsDirty(scene) && History().IsDirty()) {
                        continue;
                    }
                    ConfigManager configs{_fileSystem};
                    configs.Initialize();
                    NodeFileImages images{_fileSystem};
                    const NodeFileLoader loader = images.MakeLoader();
                    const IntrusivePtr<SceneManager> manager = LoadSceneManager(configs.GetConfig(ConfigNames::scene), loader);
                    manager->Initialize();
                    Scene* const loaded = manager->GetSceneByName(scene.GetName());
                    if (loaded == nullptr) {
                        Fail(Format("scene '{}' is not in the file", scene.GetName().CStr()));
                        return;
                    }
                    const String live = AuthoredText(scene);
                    const String saved = AuthoredNodesText(loaded->GetRootNode());
                    if (live != saved) {
                        Fail(Format("scene '{}' counts as saved and holds\n{}\nwhile its files load as\n{}", scene.GetName().CStr(), live, saved));
                    }
                    tally.savedScenesChecked += _edited[i] ? 1 : 0;
                }
            }

            /// Invariant: an undo and a redo of the newest applied step give the scene and its unsaved mark back
            void CheckUndoRedo() {
                for (Scene* scene : _scenes) {
                    if (!History().IsBoundTo(*scene) || !History().GetSteps().CanUndo()) {
                        continue;
                    }
                    const String text = AuthoredText(*scene);
                    const bool dirty = History().IsDirty(*scene);
                    if (History().Undo(*scene) != EditResult::Applied || History().Redo(*scene) != EditResult::Applied) {
                        Fail("an undo and a redo of the newest step are not both applied");
                    } else if (const String again = AuthoredText(*scene); again != text) {
                        Fail(Format("an undo and a redo turn\n{}\ninto\n{}", text, again));
                    } else if (History().IsDirty(*scene) != dirty) {
                        Fail(Format("an undo and a redo turn the unsaved mark from {} to {}", dirty, !dirty));
                    }
                }
            }

            /// Invariant: nothing but the named nodes differs
            void CheckNamed(const Vector<NodeState>& before, const Vector<NodeState>& after, Span<const uint64_t> named) {
                const auto isNamed = [named](uint64_t id) { return eastl::find(named.begin(), named.end(), id) != named.end(); };
                for (const NodeState& was : before) {
                    const NodeState* const now = FindState(after, was.id);
                    if (!isNamed(was.id) && (now == nullptr || now->text != was.text)) {
                        Fail(Format("a node the step does not name changed from\n{}\nto\n{}", was.text, now != nullptr ? StringView(now->text) : StringView("nothing")));
                    }
                }
                for (const NodeState& now : after) {
                    if (!isNamed(now.id) && FindState(before, now.id) == nullptr) {
                        Fail(Format("a node the step does not name appeared:\n{}", now.text));
                    }
                }
            }

            /// Does @p step on @p scene, the current one; whether it changed something. @p named gets the nodes it may have changed
            bool Do(const SequenceStep& step, Scene& scene, Vector<uint64_t>& named, Tally& tally) {
                Vector<SceneNode*> nodes;
                CollectAuthored(scene.GetRootNode(), nodes);
                Vector<ElementList> lists;
                Vector<ElementPlace> elements;
                for (SceneNode* node : nodes) {
                    if (const IntrusivePtr<UICanvasComponent> canvas = node->GetComponent<UICanvasComponent>()) {
                        CollectElements(*node, *canvas, canvas->GetRoot(), "elements", lists, elements);
                    }
                }
                switch (step.op) {
                    case SceneOp::Undo:
                    case SceneOp::Redo:
                        return DoUndoRedo(step, scene);
                    case SceneOp::Save:
                        return DoSave(scene);
                    case SceneOp::Draw:
                        return DoDraw(step, scene, nodes, elements);
                    case SceneOp::Drag: {
                        const bool changed = DoDrag(step, scene, nodes, elements, named, tally);
                        _edited[_current] = _edited[_current] || changed;
                        return changed;
                    }
                    case SceneOp::PlayStop:
                        return DoPlayStop(step, scene);
                    case SceneOp::SwitchScene:
                        _current = (_current + 1) % kSceneCount;
                        return true;
                    case SceneOp::ApplyToPrefab:
                        return DoApply(step, scene, nodes);
                    case SceneOp::UndoApply:
                        return DoUndoApply(scene, tally);
                    case SceneOp::OutsideChange:
                        return DoOutsideChange(step, tally);
                    default:
                        break;
                }
                const bool changed = DoEdit(step, scene, nodes, lists, elements, named);
                _edited[_current] = _edited[_current] || changed;
                return changed;
            }

            bool DoEdit(const SequenceStep& step, Scene& scene, const Vector<SceneNode*>& nodes, const Vector<ElementList>& lists, const Vector<ElementPlace>& elements, Vector<uint64_t>& named) {
                SceneNode* const* const picked = PickOf(nodes, step.first);
                SceneNode* const node = picked != nullptr ? *picked : nullptr;
                switch (step.op) {
                    case SceneOp::EditTransform: {
                        Vector<SceneNode*> moved = nodes;
                        eastl::erase_if(moved, [](const SceneNode* one) { return one->GetComponent<TransformComponent>() == nullptr; });
                        SceneNode* const* const target = PickOf(moved, step.first);
                        if (target == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back((*target)->GetRuntimeId());
                        TransformComponent& transform = Require((*target)->GetComponent<TransformComponent>());
                        SceneEditCapture capture;
                        IComponent* const edited[] = {&transform};
                        History().BeginEdit(scene, capture, edited);
                        const float value = static_cast<float>(step.second % 40);
                        step.second % 80 < 40 ? MoveToX(transform, value) : MoveToY(transform, value);
                        return History().CommitEdit(scene, capture, "Move");
                    }
                    case SceneOp::SetLayer:
                        if (node == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(node->GetRuntimeId());
                        return History().SetNodeLayer(scene, *node, static_cast<int32_t>(step.second % 4) - 1);
                    case SceneOp::Rename:
                        if (node == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(node->GetRuntimeId());
                        return History().RenameNode(scene, *node, NameOf(step.second));
                    case SceneOp::EditElement: {
                        const ElementPlace* const place = PickOf(elements, step.first);
                        if (place == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(place->node->GetRuntimeId());
                        SceneEditCapture capture;
                        IComponent* const edited[] = {place->canvas};
                        History().BeginEdit(scene, capture, edited);
                        const float value = static_cast<float>(10 + step.second % 40);
                        switch (step.second % 3) {
                            case 0:
                                place->element->style.rect.width = UILength::Px(value);
                                break;
                            case 1:
                                place->element->style.rect.x = UILength::Px(value);
                                break;
                            default:
                                place->element->name = NameOf(step.second / 3);
                                break;
                        }
                        place->canvas->Invalidate();
                        return History().CommitEdit(scene, capture, "Element");
                    }
                    case SceneOp::AddNode: {
                        // One past the last stands for the root
                        const size_t at = step.first % (nodes.size() + 1);
                        SceneNode& parent = at < nodes.size() ? *nodes[at] : scene.GetRootNode();
                        BindAhead(scene);
                        const IntrusivePtr<SceneNode> added =
                            History().AddNode(scene, NameOf(step.second), at < nodes.size() ? &parent : nullptr, (step.second / 8) % (parent.GetChildren().size() + 1));
                        if (!added) {
                            return false;
                        }
                        named.push_back(parent.GetRuntimeId());
                        named.push_back(added->GetRuntimeId());
                        return true;
                    }
                    case SceneOp::RemoveNode: {
                        if (node == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        Vector<SceneNode*> removed{node};
                        CollectAuthored(*node, removed);
                        for (const SceneNode* one : removed) {
                            named.push_back(one->GetRuntimeId());
                        }
                        named.push_back(Require(node->GetParent()).GetRuntimeId());
                        return History().RemoveNode(scene, *node);
                    }
                    case SceneOp::AddComponent: {
                        if (node == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(node->GetRuntimeId());
                        switch (step.second % 3) {
                            case 0:
                                return node->GetComponent<TransformComponent>() == nullptr && History().AddComponent(scene, *node, New<TransformComponent>());
                            case 1:
                                return node->GetComponent<QuadRendererComponent>() == nullptr && History().AddComponent(scene, *node, New<QuadRendererComponent>());
                            default:
                                return node->GetComponent<RectComponent>() == nullptr && History().AddComponent(scene, *node, New<RectComponent>());
                        }
                    }
                    case SceneOp::RemoveComponent: {
                        if (node == nullptr || node->GetComponents().empty()) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(node->GetRuntimeId());
                        return History().RemoveComponent(scene, *node, Require(node->GetComponents()[step.second % node->GetComponents().size()]));
                    }
                    case SceneOp::InsertElement: {
                        const ElementList* const list = PickOf(lists, step.first);
                        if (list == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(list->node->GetRuntimeId());
                        XmlDeserializer reader;
                        if (!reader.LoadFromString(Format(R"(<element type="UIElement" name="E{}" width="5" height="5"/>)", step.second % 5))) {
                            return false;
                        }
                        return History().InsertLoadedListElement(scene, *list->canvas, list->path, (step.second / 5) % (list->size + 1), reader).has_value();
                    }
                    case SceneOp::RemoveElement: {
                        const ElementPlace* const place = PickOf(elements, step.first);
                        if (place == nullptr) {
                            return false;
                        }
                        BindAhead(scene);
                        named.push_back(place->node->GetRuntimeId());
                        return History().RemoveListElement(scene, *place->canvas, place->list, place->at).has_value();
                    }
                    case SceneOp::MoveNode: {
                        if (node == nullptr) {
                            return false;
                        }
                        // A null parent stands for the root
                        Vector<SceneNode*> parents = nodes;
                        eastl::erase_if(parents, [node](const SceneNode* one) { return one == node || one->IsDescendantOf(*node); });
                        const size_t at = step.second % (parents.size() + 1);
                        SceneNode* const parent = at < parents.size() ? parents[at] : nullptr;
                        SceneNode& into = parent != nullptr ? *parent : scene.GetRootNode();
                        BindAhead(scene);
                        named.push_back(node->GetRuntimeId());
                        named.push_back(into.GetRuntimeId());
                        named.push_back(Require(node->GetParent()).GetRuntimeId());
                        return History().MoveNode(scene, *node, parent, (step.second / 64) % (into.GetChildren().size() + 1));
                    }
                    default:
                        return false;
                }
            }

            bool DoUndoRedo(const SequenceStep& step, Scene& scene) {
                BindAhead(scene);
                const bool undo = step.op == SceneOp::Undo;
                const bool can = undo ? History().GetSteps().CanUndo() : History().GetSteps().CanRedo();
                const EditResult result = undo ? History().Undo(scene) : History().Redo(scene);
                if (result != (can ? EditResult::Applied : EditResult::NothingToDo)) {
                    Fail(Format("answered {} with {} step to apply", result, can ? "a" : "no"));
                }
                return result == EditResult::Applied;
            }

            bool DoSave(Scene& scene) {
                const String before = ReadFile(ConfigFile());
                const auto saved = SaveSceneToConfig(_configs, scene, _images.MakeLoader());
                if (!saved) {
                    Fail(Format("the save is refused: {}", saved.error()));
                    return false;
                }
                History().MarkSaved(scene);
                return ReadFile(ConfigFile()) != before;
            }

            /// Writes what the edits of a sequence write too, with values none of them gives, so that a drawn value left in a file shows. All positions and rects at
            /// once, so that edits land on drawn ones between two draws; a scale, or an opacity and a name, of one object
            bool DoDraw(const SequenceStep& step, Scene& scene, const Vector<SceneNode*>& nodes, const Vector<ElementPlace>& elements) {
                Vector<SceneNode*> drawn = nodes;
                eastl::erase_if(drawn, [](const SceneNode* one) { return one->GetComponent<TransformComponent>() == nullptr; });
                const size_t count = drawn.size() + elements.size();
                if (count == 0) {
                    return false;
                }
                const size_t at = step.first % count;
                const float value = static_cast<float>(900 + step.second % 3);
                DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
                bool changed = false;
                ledger.BeginDraw(scene);
                for (SceneNode* node : drawn) {
                    TransformComponent& transform = Require(node->GetComponent<TransformComponent>());
                    changed = changed || transform.GetPosition2D().x != value || transform.GetPosition2D().y != value;
                    MoveToX(transform, value);
                    MoveToY(transform, value);
                }
                for (const ElementPlace& place : elements) {
                    const UILength length = UILength::Px(value);
                    changed = changed || !(place.element->style.rect.width == length && place.element->style.rect.x == length);
                    place.element->style.rect.width = length;
                    place.element->style.rect.x = length;
                    place.canvas->Invalidate();
                }
                // Never a default, so that a drawn value left in a file would show
                if (at < drawn.size()) {
                    TransformComponent& transform = Require(drawn[at]->GetComponent<TransformComponent>());
                    changed = changed || transform.GetScale2D().x != value;
                    transform.SetScale2D({value, value});
                } else {
                    UIElement& element = Require(elements[at - drawn.size()].element);
                    const float opacity = static_cast<float>(1 + step.second % 3) / 4.0f;
                    const PoolString name = step.second % 2 == 0 ? PoolString("Drawn"_intern) : PoolString("Painted"_intern);
                    changed = changed || element.opacity != opacity || element.name != name;
                    element.opacity = opacity;
                    element.name = name;
                }
                ledger.EndDraw(scene);
                return changed;
            }

            /// The draw of one frame of a drag that writes only the object dragged: the part the drag does not write, and with @p dragged the one it does
            void DrawOverDragged(Scene& scene, UIElement* element, IComponent& component, float value, bool dragged) {
                DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
                ledger.BeginDraw(scene);
                if (element != nullptr) {
                    element->style.rect.x = UILength::Px(value);
                    if (dragged) {
                        element->style.rect.width = UILength::Px(value);
                    }
                    Require(component.Cast<UICanvasComponent>()).Invalidate();
                } else {
                    TransformComponent& transform = Require(component.Cast<TransformComponent>());
                    MoveToY(transform, value);
                    if (dragged) {
                        MoveToX(transform, value);
                    }
                }
                ledger.EndDraw(scene);
            }

            /// A drag of the viewport, open across draws: some moves, each with a draw after it, maybe an undo under it, then a release or an abort. The step and
            /// the files get no value of a draw, an abort leaves what was authored, and a release keeps what the drag wrote
            bool DoDrag(const SequenceStep& step, Scene& scene, const Vector<SceneNode*>& nodes, const Vector<ElementPlace>& elements, Vector<uint64_t>& named, Tally& tally) {
                Vector<SceneNode*> movable = nodes;
                eastl::erase_if(movable, [](const SceneNode* one) { return one->GetComponent<TransformComponent>() == nullptr; });
                const size_t count = movable.size() + elements.size();
                if (count == 0) {
                    return false;
                }
                const size_t at = step.first % count;
                const ElementPlace* const place = at < movable.size() ? nullptr : &elements[at - movable.size()];
                SceneNode& node = place != nullptr ? *place->node : *movable[at];
                const IntrusivePtr<UIElement> element(place != nullptr ? place->element : nullptr);
                const IntrusivePtr<IComponent> component =
                    place != nullptr ? IntrusivePtr<IComponent>(node.GetComponent<UICanvasComponent>()) : IntrusivePtr<IComponent>(node.GetComponent<TransformComponent>());
                TransformComponent* const transform = component->Cast<TransformComponent>();
                named.push_back(node.GetRuntimeId());

                const uint32_t frames = 1 + step.second % 4;
                const bool drawsDragged = (step.second & 4) != 0;
                const bool animates = (step.second & 8) != 0;
                const bool drawsAll = (step.second & 16) != 0;
                const bool undoes = (step.second & 32) != 0;
                const bool aborts = (step.second & 64) != 0;
                const auto draw = [&](uint32_t frame) {
                    if (drawsAll) {
                        Vector<SceneNode*> now;
                        CollectAuthored(scene.GetRootNode(), now);
                        Vector<ElementList> lists;
                        Vector<ElementPlace> places;
                        for (SceneNode* one : now) {
                            if (const IntrusivePtr<UICanvasComponent> canvas = one->GetComponent<UICanvasComponent>()) {
                                CollectElements(*one, *canvas, canvas->GetRoot(), "elements", lists, places);
                            }
                        }
                        DoDraw({SceneOp::Draw, step.first + frame, step.second / 128 + (animates ? frame : 0)}, scene, now, places);
                    } else {
                        DrawOverDragged(scene, element.Get(), *component, static_cast<float>(900 + (animates ? frame % 3 : 0)), drawsDragged);
                    }
                };
                const auto read = [&] { return element ? element->style.rect.width : UILength::Px(transform->GetPosition2D().x); };
                BindAhead(scene);
                if ((step.second & 128) != 0) {
                    draw(0);
                }
                const UILength start = read();
                const UIRectSpec startRect = element ? element->style.rect : UIRectSpec{};
                const Vec2 startPosition = transform != nullptr ? transform->GetPosition2D() : Vec2{};
                // As the sessions of the viewport: the whole rect or position read at the press, with only the dragged member changed
                const auto write = [&](const UILength& value) {
                    if (element) {
                        UIRectSpec rect = startRect;
                        rect.width = value;
                        element->style.rect = rect;
                        Require(component->Cast<UICanvasComponent>()).Invalidate();
                    } else {
                        transform->SetPosition2D({value.value, startPosition.y});
                    }
                };
                String reference = AuthoredText(scene);
                SceneEditCapture capture;
                IComponent* const dragged[] = {component.Get()};
                History().BeginEdit(scene, capture, dragged);
                UILength last = start;
                const auto move = [&](uint32_t frame) {
                    const UILength value = UILength::Px(static_cast<float>(10 + (step.second / 256 + frame) % 40));
                    // As a drag, which writes only where the pointer moved on: a draw may have written over its value since
                    if (value != last) {
                        write(value);
                        last = value;
                    }
                };
                for (uint32_t frame = 1; frame <= frames; ++frame) {
                    move(frame);
                    draw(frame);
                }

                bool undone = false;
                if (undoes && History().GetSteps().CanUndo()) {
                    const auto nameAll = [&] {
                        for (const NodeState& state : StatesOf(scene)) {
                            named.push_back(state.id);
                        }
                    };
                    nameAll();
                    History().SuspendEdit(scene, capture);
                    if (History().Undo(scene) != EditResult::Applied) {
                        Fail("an undo under a drag is not applied");
                    }
                    nameAll();
                    reference = AuthoredText(scene);
                    History().RebaseEdit(scene, capture);
                    draw(frames + 1);
                    // A move on writes over what the undo left, from the values of the press
                    move(frames + 1);
                    draw(frames + 2);
                    undone = true;
                    ++tally.draggedUnderUndo;
                }

                if (aborts) {
                    write(start);
                    History().CancelEdit(scene, capture);
                    if (const String text = AuthoredText(scene); text != reference) {
                        Fail(Format("an aborted drag turns\n{}\ninto\n{}", reference, text));
                    }
                    ++tally.dragsAborted;
                    return undone;
                }
                const bool committed = History().CommitEdit(scene, capture, "Drag");
                const String after = AuthoredText(scene);
                if (CountDrawn(after) > CountDrawn(reference)) {
                    Fail(Format("a released drag holds a value of a draw:\n{}", after));
                }
                Vector<SceneNode*> left;
                CollectAuthored(scene.GetRootNode(), left);
                UIElementPath path;
                const bool there = eastl::find(left.begin(), left.end(), component->TryGetNode()) != left.end() &&
                                   (!element || FindPathOfElement(Require(component->Cast<UICanvasComponent>()).GetRoot(), *element, path));
                // An undo may take what was dragged away, or move it from where the drag names it
                if (there && !undone && last != start) {
                    const AuthoredView authored(scene);
                    if (read() != last) {
                        Fail(Format("a released drag to {} holds {}", last.value, read().value));
                    }
                    ++tally.dragsKept;
                }
                if (!committed) {
                    if (after != reference) {
                        Fail(Format("a drag that records no step turns\n{}\ninto\n{}", reference, after));
                    }
                } else if (History().Undo(scene) != EditResult::Applied) {
                    Fail("the step of a drag is not undone");
                } else {
                    if (const String text = AuthoredText(scene); text != reference) {
                        Fail(Format("the undo of a drag gives\n{}\ninstead of\n{}", text, reference));
                    }
                    if (History().Redo(scene) != EditResult::Applied) {
                        Fail("the step of a drag is not redone");
                    }
                }
                return committed || undone;
            }

            /// Of an instance that holds something a person edited: the node with what is below it, or one item of it
            bool DoApply(const SequenceStep& step, Scene& scene, const Vector<SceneNode*>& nodes) {
                const EditJournal& journal = History().GetJournal();
                Vector<SceneNode*> edited = nodes;
                eastl::erase_if(edited, [this, &journal](SceneNode* one) {
                    const Span<const InstanceOverride> items = _overrides.Of(*one);
                    return _overrides.FindBase(*one) == nullptr ||
                           eastl::none_of(items.begin(), items.end(), [&journal](const InstanceOverride& item) { return InstanceOverrides::IsEdited(item, journal); });
                });
                SceneNode* const* const target = PickOf(edited, step.first);
                if (target == nullptr) {
                    return false;
                }
                const Span<const InstanceOverride> items = _overrides.Of(**target);
                const PrefabApplyRequest request = step.second % 2 == 0 ? PrefabApplyRequest::OfNode(**target) : PrefabApplyRequest::OfItem(items[(step.second / 2) % items.size()]);
                const Array<String, kSceneCount> before{AuthoredText(*_scenes[0]), AuthoredText(*_scenes[1])};
                PrefabApplyResult result = _overrides.ApplyToPrefab(scene, request, History().GetJournal(), _documents, _sync);
                if (!result.error.empty()) {
                    Fail(Format("the apply failed: {}", result.error));
                }
                if (result.applied == 0) {
                    return false;
                }
                _written = eastl::move(result.files);
                _applied = eastl::move(result.undo);
                _beforeApply = before;
                return true;
            }

            /// Of the last apply that wrote, in whatever scene is current by now: refused is fine, with nothing changed
            bool DoUndoApply(Scene& scene, Tally& tally) {
                if (!_applied || _applied->Empty()) {
                    return false;
                }
                const Vector<String> files = _applied->GetFiles();
                const Array<String, eastl::size(kNodeFiles)> texts = NodeFileTexts();
                const PrefabUndoResult result = InstanceOverrides::UndoApplyToPrefab(scene, *_applied, History().GetJournal(), _documents, _sync);
                if (!result.error.empty()) {
                    if (_beforeApply) {
                        Fail(Format("the apply cannot be taken back at once: {}", result.error));
                    } else if (NodeFileTexts() != texts) {
                        Fail(Format("a refused undo of an apply wrote a node file: {}", result.error));
                    }
                    return false;
                }
                _written = files;
                if (_beforeApply) {
                    ++tally.takenBackAtOnce;
                    for (size_t i = 0; i < kSceneCount; ++i) {
                        if (const String text = AuthoredText(*_scenes[i]); text != (*_beforeApply)[i]) {
                            Fail(Format("an apply taken back at once turns\n{}\ninto\n{}", (*_beforeApply)[i], text));
                        }
                    }
                    _beforeApply.reset();
                }
                return true;
            }

            Array<String, eastl::size(kNodeFiles)> NodeFileTexts() const {
                Array<String, eastl::size(kNodeFiles)> texts;
                for (size_t i = 0; i < texts.size(); ++i) {
                    texts[i] = ReadFile(NodeFile(kNodeFiles[i]));
                }
                return texts;
            }

            /// Somebody else writes a node file: a value of it changes, or it gets one more child
            bool WriteOutside(const SequenceStep& step) {
                const StringView name = kNodeFiles[step.first % eastl::size(kNodeFiles)];
                const String before = ReadFile(NodeFile(name));
                pugi::xml_document document;
                if (!document.load_buffer(before.data(), before.size())) {
                    Fail(Format("the node file {} does not parse", name));
                    return false;
                }
                pugi::xml_node root = document.document_element();
                const uint32_t value = step.second / 4 % 40;
                if (step.second % 4 == 0) {
                    pugi::xml_node children = root.child("children");
                    if (!children) {
                        children = root.append_child("children");
                    }
                    children.append_child("node").append_attribute("name").set_value(Format("Extra{}", value % 3).c_str());
                } else if (const pugi::xml_node element = root.select_node(".//element").node()) {
                    pugi::xml_attribute width = element.attribute("width");
                    width.set_value(10 + value);
                } else {
                    // The component of the node of the file, else that of its first child
                    pugi::xml_node transform = root.select_node(step.second % 4 == 1 ? ".//component[@type='TransformComponent']" : "children//component[@type='TransformComponent']").node();
                    if (!transform) {
                        transform = root.select_node(".//component[@type='TransformComponent']").node();
                    }
                    if (!transform) {
                        return false;
                    }
                    pugi::xml_attribute x = transform.attribute("x");
                    (x ? x : transform.append_attribute("x")).set_value(value);
                }
                const String after = XmlText(root);
                WriteFile(NodeFile(name), after);
                _written.push_back(String(Format("nodes/{}", name)));
                return true;
            }

            bool DoOutsideChange(const SequenceStep& step, Tally& tally) {
                if (!WriteOutside(step)) {
                    return false;
                }
                Vector<String> kept;
                const size_t replaced = _sync.Apply(&kept);
                tally.outsideReplaced += replaced > 0 ? 1 : 0;
                tally.outsideKeptSteps += replaced == 0 && History().GetSteps().GetStepCount() > 0 ? 1 : 0;
                return true;
            }

            /// A Play, a write of the game, a step of its trial or an outside change, and the Stop that takes back what was the Play's
            bool DoPlayStop(const SequenceStep& step, Scene& scene) {
                PlaySession& session = CoreManager::GetPlaySession();
                const String before = AuthoredText(scene);
                session.Play(false);
                Vector<SceneNode*> played;
                CollectAuthored(scene.GetRootNode(), played);
                SceneNode* const* const picked = PickOf(played, step.first);
                bool outside = false;
                if (step.second % 4 == 3) {
                    outside = WriteOutside({step.op, step.first, step.second / 4});
                    _sync.Apply();
                } else if (step.second % 4 == 0 || picked == nullptr) {
                    History().AddNode(scene, NameOf(step.second));
                } else if (step.second % 4 == 1) {
                    History().RemoveNode(scene, **picked);
                } else {
                    (*picked)->SetName(NameOf(step.second / 4));
                }
                const bool changed = outside || AuthoredText(scene) != before;
                session.Stop();
                _sync.Update();
                return changed;
            }

            Path _folder;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            NodeFileImages _images{_fileSystem};
            NodeFileSync _sync{_images};
            InstanceOverrides _overrides{_images};
            NodeFileDocumentSource _nodes{_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scenes[_current]; }};
            ContentDocuments _documents;
            ContentDocumentsHandle _handle;
            IntrusivePtr<SceneManager> _manager;
            Array<Scene*, kSceneCount> _scenes{};
            size_t _current = 0;
            Array<bool, kSceneCount> _edited{};
            Vector<Held> _held;  // by position of the history, of the scene below
            uint64_t _heldScene = 0;
            Vector<String> _written;  // the node files the running step wrote
            Optional<PrefabApplyUndo> _applied;
            Optional<Array<String, kSceneCount>> _beforeApply;  // the scenes ahead of the last apply, while no later step changed anything
            String _failure;
        };

        Vector<SequenceStep> MakeSequence(uint64_t seed) {
            SeededSequence numbers(seed);
            Vector<SequenceStep> steps(kStepsPerSequence);
            for (SequenceStep& step : steps) {
                step.op = numbers.Pick(kDrawnOps);
                step.first = static_cast<uint32_t>(numbers.Next());
                step.second = static_cast<uint32_t>(numbers.Next());
            }
            return steps;
        }

        /// The written seeds, and as many more as BAGI_EDIT_SEQUENCES asks past them
        Vector<uint64_t> Seeds() {
            Vector<uint64_t> seeds(eastl::begin(kSeeds), eastl::end(kSeeds));
            if (const Optional<String> text = ReadEnvironmentVariable("BAGI_EDIT_SEQUENCES")) {
                size_t wanted = 0;
                std::from_chars(text->data(), text->data() + text->size(), wanted);
                while (seeds.size() < wanted) {
                    seeds.push_back(kFurtherSeeds + seeds.size());
                }
            }
            return seeds;
        }

        class SceneEditSequenceTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            static Optional<String> Run(const Vector<SequenceStep>& steps, Tally& tally) {
                SequenceProject project(TestTempDirectory("BagiEngineSceneEditSequenceTest"));
                return project.Run(steps, tally);
            }

            /// Takes out of @p steps, which fail, whatever they fail without: chunks first, then single steps
            static Vector<SequenceStep> Shrink(Vector<SequenceStep> steps) {
                size_t runs = 0;
                for (size_t chunk = steps.size() / 2; chunk > 0; chunk /= 2) {
                    for (size_t from = 0; from < steps.size() && runs < kMaxShrinkRuns;) {
                        Vector<SequenceStep> fewer = steps;
                        fewer.erase(fewer.begin() + static_cast<ptrdiff_t>(from), fewer.begin() + static_cast<ptrdiff_t>(eastl::min(from + chunk, fewer.size())));
                        Tally unused;
                        ++runs;
                        if (Run(fewer, unused)) {
                            steps = eastl::move(fewer);
                        } else {
                            from += chunk;
                        }
                    }
                }
                return steps;
            }

            static String Describe(uint64_t seed, const Vector<SequenceStep>& steps) {
                String text = Format("seed {}, shrunk to {} steps:\n", seed, steps.size());
                for (const SequenceStep& step : steps) {
                    text += Format("  {{SceneOp::{}, {}u, {}u}},\n", step.op, step.first, step.second);
                }
                Tally unused;
                if (const Optional<String> failure = Run(steps, unused)) {
                    text += *failure;
                }
                return text;
            }
        };

        TEST_F(SceneEditSequenceTest, NoSequenceOfStepsLosesWork) {
            Tally tally;
            for (const uint64_t seed : Seeds()) {
                const Vector<SequenceStep> steps = MakeSequence(seed);
                if (Run(steps, tally)) {
                    FAIL() << Describe(seed, Shrink(steps)).c_str();
                }
            }
            for (const SceneOp op : EnumUtils<SceneOp>::Values()) {
                EXPECT_GT(tally.changed[+op], 0u) << String(EnumUtils<SceneOp>::ToString(op)).c_str() << " never changed anything";
            }
            EXPECT_GT(tally.savedScenesChecked, 0u) << "no edited scene was ever checked against its files";
            EXPECT_GT(tally.takenBackAtOnce, 0u) << "no apply was taken back at once";
            EXPECT_GT(tally.outsideReplaced, 0u) << "no outside change made an instance anew";
            EXPECT_GT(tally.outsideKeptSteps, 0u) << "no outside change kept steps";
            EXPECT_GT(tally.draggedUnderUndo, 0u) << "no drag had an undo under it";
            EXPECT_GT(tally.dragsAborted, 0u) << "no drag was aborted";
            EXPECT_GT(tally.dragsKept, 0u) << "no released drag was looked at";
        }

    }  // namespace

}  // namespace BECore::Tests
