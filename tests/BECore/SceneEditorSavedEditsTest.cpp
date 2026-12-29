// What the editor lets a person do to a node survives a Save and a fresh load: the operations of the hierarchy and of the inspector crossed with the kinds
// of node, each through the door the person uses, and again through the `scene_*` method of a control client. A refused operation changes nothing.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/SceneEditorFileHarness.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/SceneEditor/SceneDialogsModel.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(SavedOperation, uint8_t, AddChild, Delete, Duplicate, MoveInto, Rename, Layer, AddComponent, RemoveComponent, EditField, ToggleEnabled)
        CORE_ENUM(SavedTarget, uint8_t, Root, Authored, Locked, Generated, BelowGenerated, Instance, InstanceChild)
        CORE_ENUM(SavedOutcome, uint8_t, Saved, Refused, HeldElsewhere)

        struct SavedRow {
            SavedOperation operation;
            SavedOutcome outcomes[7];  ///< in the order of SavedTarget
        };

        constexpr SavedOutcome kSaved = SavedOutcome::Saved;
        constexpr SavedOutcome kRefused = SavedOutcome::Refused;
        /// A refusal a named case holds: of the root `SceneEditorHierarchyTest.TheSceneRootIsOfferedNoComponent` and `.ACardOfAComponentCodeAddedToTheRootTakesNoEdit`,
        /// of a generated node `.TheInspectorTakesNoEditOfANodeMadeAtRunTime` and `.TheMenuTheKeysAndTheButtonOfTheHierarchyLeaveANodeMadeAtRunTime`
        constexpr SavedOutcome kHeld = SavedOutcome::HeldElsewhere;

        // MoveInto drags another authored node onto the target. The lock is no refusal of Duplicate: the copy is unlocked
        constexpr SavedRow kSavedTable[] = {
            //                                 root      authored  locked    generated below     instance  its child
            {SavedOperation::AddChild, {kSaved, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::Delete, {kRefused, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::Duplicate, {kRefused, kSaved, kSaved, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::MoveInto, {kSaved, kSaved, kRefused, kRefused, kRefused, kSaved, kSaved}},
            {SavedOperation::Rename, {kRefused, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::Layer, {kRefused, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::AddComponent, {kHeld, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
            {SavedOperation::RemoveComponent, {kRefused, kSaved, kRefused, kRefused, kRefused, kSaved, kSaved}},
            {SavedOperation::EditField, {kRefused, kSaved, kRefused, kRefused, kRefused, kSaved, kSaved}},
            {SavedOperation::ToggleEnabled, {kHeld, kSaved, kRefused, kHeld, kRefused, kSaved, kSaved}},
        };

        struct SavedCell {
            SavedOperation operation;
            SavedTarget target;
            SavedOutcome outcome;
        };

        /// What a control client gets. `PastTheLock` and `Unsaved` are the documented differences from the editor's doors (`control-scene-api.md`): the lock is
        /// the person's guard alone, and a node made at run time is written with no step, which a save leaves out
        CORE_ENUM(ClientOutcome, uint8_t, Saved, PastTheLock, Unsaved, NodeNotFound, GeneratedNode, HeldElsewhere)

        struct ClientRow {
            SavedOperation operation;
            ClientOutcome outcomes[7];  ///< in the order of SavedTarget
        };

        constexpr ClientOutcome kDone = ClientOutcome::Saved;
        constexpr ClientOutcome kPastLock = ClientOutcome::PastTheLock;
        constexpr ClientOutcome kUnsaved = ClientOutcome::Unsaved;
        constexpr ClientOutcome kNoNode = ClientOutcome::NodeNotFound;
        constexpr ClientOutcome kGenerated = ClientOutcome::GeneratedNode;
        /// Held by a named case: of the root and of a generated node `SceneControlStructureTest.ARefusedCallChangesNothingAndInternsNothing`,
        /// `.ANodeMadeAtRunTimeAndWhatIsBelowItAreNotEdited` and `.ADuplicateThatIsRefusedChangesNothingAndLeavesNoStepTouchOrEvent`,
        /// `SceneNodeControlTest.AGeneratedNodeIsWrittenWithNoStepAndNoMark` and `.ARefusedRequestChangesNothing`,
        /// `SceneControlSetTest.ANodeThatIsGeneratedOrBelowOneIsWrittenWithNoStepAndNoMark` and `SceneControlComponentsTest.ARefusedCallChangesNothingAndInternsNothing`
        constexpr ClientOutcome kElsewhere = ClientOutcome::HeldElsewhere;

        // AddChild names the target as the parent, MoveInto moves another authored node to it; the scene root is the parent `null`, and no node otherwise
        constexpr ClientRow kClientTable[] = {
            //                                 root        authored  locked     generated   below       instance  its child
            {SavedOperation::AddChild, {kDone, kDone, kPastLock, kElsewhere, kElsewhere, kDone, kDone}},
            {SavedOperation::Delete, {kElsewhere, kDone, kPastLock, kElsewhere, kElsewhere, kDone, kDone}},
            {SavedOperation::Duplicate, {kElsewhere, kDone, kDone, kElsewhere, kElsewhere, kDone, kDone}},
            {SavedOperation::MoveInto, {kDone, kDone, kPastLock, kElsewhere, kElsewhere, kDone, kDone}},
            {SavedOperation::Rename, {kNoNode, kDone, kPastLock, kElsewhere, kElsewhere, kDone, kDone}},
            {SavedOperation::Layer, {kElsewhere, kDone, kPastLock, kElsewhere, kUnsaved, kDone, kDone}},
            {SavedOperation::AddComponent, {kElsewhere, kDone, kPastLock, kElsewhere, kGenerated, kDone, kDone}},
            {SavedOperation::RemoveComponent, {kNoNode, kDone, kPastLock, kElsewhere, kGenerated, kDone, kDone}},
            {SavedOperation::EditField, {kNoNode, kDone, kPastLock, kUnsaved, kUnsaved, kDone, kDone}},
            {SavedOperation::ToggleEnabled, {kNoNode, kDone, kPastLock, kElsewhere, kUnsaved, kDone, kDone}},
        };

        struct ClientCell {
            SavedOperation operation;
            SavedTarget target;
            ClientOutcome outcome;
        };

        /// The cells of @p table that no other case holds
        template <typename TCell, typename TRow, size_t Count, typename TOutcome>
        Vector<TCell> CellsOf(const TRow (&table)[Count], TOutcome held) {
            Vector<TCell> cells;
            for (const TRow& row : table) {
                for (size_t i = 0; i < eastl::size(row.outcomes); ++i) {
                    if (row.outcomes[i] != held) {
                        cells.push_back({row.operation, static_cast<SavedTarget>(i), row.outcomes[i]});
                    }
                }
            }
            return cells;
        }

        template <typename TCell>
        std::string CellName(const ::testing::TestParamInfo<TCell>& info) {  //-NoStd: the name generator of gtest
            const String name = "{}Of{}"_format(EnumUtils<SavedOperation>::ToString(info.param.operation), EnumUtils<SavedTarget>::ToString(info.param.target));
            return std::string(name.c_str(), name.size());  //-NoStd: the name generator of gtest
        }

        constexpr StringView kNodes = R"(
<node name="Authored"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"/></components></node>
<node name="Locked"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"/></components></node>
<node name="Host"/>
<node name="Shelf"><children><node name="Mover"><components><component type="TransformComponent"/></components></node></children></node>
<node ref="nodes/Unit"/>)";

        constexpr StringView kUnitBody = R"(<components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"/></components>
<children><node name="Part"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"/></components></node></children>)";

        constexpr int32_t kNewLayer = 7;
        constexpr int kDragSteps = 4;

        void AddBodyComponents(SceneNode& node) {
            node.AddComponent(New<TransformComponent>());
            node.AddComponent(New<QuadRendererComponent>());
        }

        /// Every node of the tree, generated ones too, with all that an operation of the editor can change
        String EveryNodeText(const SceneNode& node) {
            String text = Format("({} layer {} generated {} ref {}", node.GetName().ToStringView(), node.GetLayer(), node.IsGenerated(), node.GetSourceRef().ToStringView());
            for (const String& component : ComponentTexts(node)) {
                text.append(" ").append(component.c_str());
            }
            for (const auto& component : node.GetComponents()) {
                text.append(component->IsEnabled() ? " on" : " off");
            }
            for (const auto& child : node.GetChildren()) {
                text.append(EveryNodeText(*child).c_str());
            }
            text.append(")");
            return text;
        }

        /// The node file each authored node is an instance of, which AuthoredNodesText writes out
        String LinksText(const SceneNode& node) {
            String text;
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    text.append(Format("({} {}{})", child->GetName().ToStringView(), child->GetSourceRef().ToStringView(), LinksText(*child)).c_str());
                }
            }
            return text;
        }

        /// The scene of the table in a folder of the case's own, under the open Scene Editor
        class SavedEditsFixture : public ::testing::Test, protected SceneEditorFileHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            /// The files, the editor over them and the nodes a file cannot say: run-time ones, the lock and, for the root as a target, its components
            void SetUpScene(SavedTarget target) {
                _target = target;
                _folder = MakeUnique<TestTempFolder>("saved_edits");
                _folder->Write("SceneConfig.xml",
                               Format(R"(<SceneManager contentVersion="{}"><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", kContentVersion, kNodes));
                _folder->Write("nodes/Unit.xml", Format(R"(<node name="Unit" contentVersion="{}">{}</node>)", kContentVersion, kUnitBody));
                ASSERT_NO_FATAL_FAILURE(Start(_folder->Root(), {.open = true, .nodeFiles = true}));
                SceneNode& made = Require(Node("Host").AddChild("Made"_intern).Get());
                AddBodyComponents(made);
                SceneNode& below = Require(made.AddChild("Below"_intern).Get());
                below.SetGenerated(false);
                AddBodyComponents(below);
                Node("Locked").SetEditorFlags(EditorFlags::Locked);
                if (target == SavedTarget::Root) {
                    AddBodyComponents(Root());
                }
            }

            void TearDown() override {
                TouchHighlights::GetInstance().Reset();
                Stop();
                _folder.reset();
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            [[nodiscard]] Scene& Main() const {
                return GetScene("Main"_intern);
            }

            [[nodiscard]] SceneNode& Root() const {
                return Main().GetRootNode();
            }

            [[nodiscard]] SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(Root(), name));
            }

            [[nodiscard]] SceneNode& Target() const {
                switch (_target) {
                    case SavedTarget::Root:
                        return Root();
                    case SavedTarget::Authored:
                        return Node("Authored");
                    case SavedTarget::Locked:
                        return Node("Locked");
                    case SavedTarget::Generated:
                        return Node("Made");
                    case SavedTarget::BelowGenerated:
                        return Node("Below");
                    case SavedTarget::Instance:
                        return Node("Unit");
                    case SavedTarget::InstanceChild:
                        break;
                }
                return Node("Part");
            }

            void Frames(int count) const {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            void Select(const SceneNode& node) const {
                SelectSceneNodeRequestEvent::Emit(&Main(), &node);
                Frames(3);
            }

            /// The scene `Main` as a second manager makes it from the files of the folder
            void ExpectAFreshLoadToHold(const String& authored, const String& links) const {
                FileSystem files;
                ASSERT_TRUE(files.Mount(MountPoints::config, _folder->Root()));
                ConfigManager configs(files);
                configs.Initialize();
                NodeFileImages images(files);
                const IntrusivePtr<SceneManager> loaded = LoadSceneManagerFromConfig(configs, images);
                loaded->Initialize();
                const SceneNode& root = Require(loaded->GetSceneByName("Main"_intern)).GetRootNode();
                EXPECT_EQ(AuthoredNodesText(root), authored);
                EXPECT_EQ(LinksText(root), links);
            }

            /// The scene as the operation left it goes to the file through the editor's Save, and a fresh load holds what was authored
            void ExpectSavedAsItStands() const {
                const String authored = AuthoredNodesText(Root());
                const String links = LinksText(Root());
                ASSERT_TRUE(_editor->SaveActiveScene());
                EXPECT_FALSE(History().IsDirty(Main()));
                ExpectAFreshLoadToHold(authored, links);
            }

            SavedTarget _target = SavedTarget::Authored;
            UniquePtr<TestTempFolder> _folder;
        };

        class SceneEditorSavedEditsTest : public SavedEditsFixture, public ::testing::WithParamInterface<SavedCell> {
        protected:
            void SetUp() override {
                ASSERT_NO_FATAL_FAILURE(SetUpScene(GetParam().target));
                _index.Arm(*ImGui::GetCurrentContext());
                _dialogs = New<SceneDialogsModel>();
                _dialogs->Initialize();
                Select(Node("Authored"));
                // Whether a card is open is kept by its type: the fields of the next selected node are drawn too, also where they are disabled
                ASSERT_NO_FATAL_FAILURE(ClickItem(Find("TransformComponent##card")));
                Select(Node("Mover"));
                Select(Target());
            }

            void TearDown() override {
                _dialogs.Reset();
                _index.Disarm();
                SavedEditsFixture::TearDown();
            }

            /// The last visible item that @p matches
            [[nodiscard]] const ImGuiItemRecord* FindItem(FunctionRef<bool(const ImGuiItemRecord&)> matches) const {
                const ImGuiItemRecord* found = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && matches(item)) {
                        found = &item;
                    }
                }
                return found;
            }

            [[nodiscard]] const ImGuiItemRecord* Find(StringView part) const {
                return FindItem([part](const ImGuiItemRecord& item) { return StringView(item.label).find(part) != StringView::npos; });
            }

            /// An item of an open menu
            [[nodiscard]] const ImGuiItemRecord* FindInMenu(StringView part) const {
                return FindItem([part](const ImGuiItemRecord& item) { return StringView(item.window).find("##Popup") != StringView::npos && StringView(item.label).find(part) != StringView::npos; });
            }

            [[nodiscard]] ImVec2 RowPoint(const SceneNode& node) const {
                const String suffix = Format(" {}", node.GetName().ToStringView());
                const ImGuiItemRecord* const row = FindItem(
                    [&suffix](const ImGuiItemRecord& item) { return StringView(item.window).find("##hierarchy") != StringView::npos && StringView(item.label).ends_with(StringView(suffix)); });
                if (row == nullptr) {
                    ADD_FAILURE() << "no row of " << node.GetName().CStr();
                    return {};
                }
                return {row->minX + (row->maxX - row->minX) * 0.4f, row->CenterY()};
            }

            void MoveTo(ImVec2 at) const {
                ImGui::GetIO().AddMousePosEvent(at.x, at.y);
                Frames(2);
            }

            void Button(ImGuiMouseButton button, bool down) const {
                ImGui::GetIO().AddMouseButtonEvent(button, down);
                Frame();
            }

            void ClickAt(ImVec2 at, ImGuiMouseButton button = ImGuiMouseButton_Left) const {
                MoveTo(at);
                Button(button, true);
                Button(button, false);
                Frames(2);
            }

            void ClickItem(const ImGuiItemRecord* item) const {
                ASSERT_NE(item, nullptr);
                ClickAt({item->CenterX(), item->CenterY()});
            }

            void PressKey(ImGuiKey key) const {
                ImGui::GetIO().AddKeyEvent(key, true);
                Frame();
                ImGui::GetIO().AddKeyEvent(key, false);
                Frames(2);
            }

            void ClickRowMenu(StringView item) const {
                ClickAt(RowPoint(Target()), ImGuiMouseButton_Right);
                ASSERT_NO_FATAL_FAILURE(ClickItem(FindInMenu(item)));
            }

            /// Mover dragged in the hierarchy onto the middle of the row of the target
            void DragMoverOntoTheTarget() const {
                const ImVec2 from = RowPoint(Node("Mover"));
                const ImVec2 to = RowPoint(Target());
                MoveTo(from);
                Button(ImGuiMouseButton_Left, true);
                for (int i = 1; i <= kDragSteps; ++i) {
                    const float part = static_cast<float>(i) / kDragSteps;
                    MoveTo({from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part});
                }
                ASSERT_NE(ImGui::GetDragDropPayload(), nullptr) << "the row is not dragged";
                Button(ImGuiMouseButton_Left, false);
            }

            /// Ctrl+click on the x of the transform card, a digit and Enter, as far as the field takes them
            void TypeIntoX() const {
                // The first number of the inspector; its name is an item apart
                const ImGuiItemRecord* const field =
                    FindItem([](const ImGuiItemRecord& item) { return StringView(item.window).find("##inspector") != StringView::npos && StringView(item.label) == StringView("##0"); });
                ASSERT_NE(field, nullptr);
                MoveTo({field->CenterX(), field->CenterY()});
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                Button(ImGuiMouseButton_Left, true);
                Button(ImGuiMouseButton_Left, false);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                Frames(2);
                if (ImGui::GetIO().WantTextInput) {
                    ImGui::GetIO().AddInputCharacter('7');
                    Frames(2);
                    PressKey(ImGuiKey_Enter);
                }
            }

            /// Asks for @p operation of the target as a person does. A refused one is asked the same way: its menu item or field is there and disabled
            void Perform(SavedOperation operation) {
                if (operation != SavedOperation::MoveInto) {
                    ASSERT_EQ(_editor->GetInspected().name, Target().GetName().ToStringView()) << "the target is not the inspected node";
                }
                switch (operation) {
                    case SavedOperation::AddChild:
                        ASSERT_NO_FATAL_FAILURE(ClickRowMenu(" Add Child"));
                        _dialogs->Update();
                        _dialogs->RunCommand(EditorCommandIds::kSceneDialogsAddNode.View(), {});
                        break;
                    case SavedOperation::Delete:
                        ASSERT_NO_FATAL_FAILURE(ClickRowMenu(" Delete"));
                        break;
                    case SavedOperation::Duplicate:
                        ASSERT_NO_FATAL_FAILURE(ClickRowMenu(" Duplicate"));
                        break;
                    case SavedOperation::MoveInto:
                        ASSERT_NO_FATAL_FAILURE(DragMoverOntoTheTarget());
                        break;
                    case SavedOperation::Rename:
                        _editor->RenameInspected("Renamed");
                        break;
                    case SavedOperation::Layer:
                        _editor->SetInspectedLayer(kNewLayer);
                        break;
                    case SavedOperation::AddComponent:
                        EditorCommandEvent::Emit(EditorCommandIds::kSceneEditorAddComponent);
                        _dialogs->Update();
                        _dialogs->RunCommand(EditorCommandIds::kSceneDialogsAddComponent.View(), "TextComponent");
                        break;
                    case SavedOperation::RemoveComponent:
                        // The menu of the last card, the quad's
                        ASSERT_NO_FATAL_FAILURE(ClickItem(Find("card_menu")));
                        if (const ImGuiItemRecord* const remove = FindInMenu(" Remove")) {
                            ASSERT_NO_FATAL_FAILURE(ClickItem(remove));
                        }
                        break;
                    case SavedOperation::EditField:
                        ASSERT_NO_FATAL_FAILURE(TypeIntoX());
                        break;
                    case SavedOperation::ToggleEnabled:
                        ASSERT_NO_FATAL_FAILURE(ClickItem(Find("##card_enabled")));
                        break;
                }
                Frames(3);
            }

            ImGuiItemIndex _index;
            IntrusivePtr<SceneDialogsModel> _dialogs;
        };

        class SceneControlSavedEditsTest : public SavedEditsFixture, public ::testing::WithParamInterface<ClientCell> {
        protected:
            void SetUp() override {
                ASSERT_NO_FATAL_FAILURE(SetUpScene(GetParam().target));
                const auto active = [this] { return &Main(); };
                const auto authoring = [] { return true; };
                RegisterSceneControl(_service, active, authoring, &History());
                RegisterSceneNodeControl(_service, active, &History());
                RegisterSceneStructureControl(_service, active, authoring, History());
                RegisterSceneComponentsControl(_service, active, History());
            }

            ControlReply Call(StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
                _service.Drain();
                Frames(3);
                return reply;
            }

            /// The `scene_*` call that does @p operation to the target
            ControlReply Perform(SavedOperation operation) {
                const uint64_t target = Target().GetRuntimeId();
                // The scene root is a parent as `null`: its id names no node
                const String parent = _target == SavedTarget::Root ? String("null") : Format("{}", target);
                switch (operation) {
                    case SavedOperation::AddChild:
                        return Call("scene_add_node", Format(R"({{"name":"Added","parent":{}}})", parent));
                    case SavedOperation::Delete:
                        return Call("scene_remove_node", Format(R"({{"node":{}}})", target));
                    case SavedOperation::Duplicate:
                        return Call("scene_duplicate_node", Format(R"({{"node":{}}})", target));
                    case SavedOperation::MoveInto:
                        return Call("scene_move_node", Format(R"({{"node":{},"parent":{}}})", Node("Mover").GetRuntimeId(), parent));
                    case SavedOperation::Rename:
                        return Call("scene_rename_node", Format(R"({{"node":{},"name":"Renamed"}})", target));
                    case SavedOperation::Layer:
                        return Call("scene_set_node", Format(R"({{"node":{},"layer":{}}})", target, kNewLayer));
                    case SavedOperation::AddComponent:
                        return Call("scene_add_component", Format(R"({{"node":{},"type":"TextComponent"}})", target));
                    case SavedOperation::RemoveComponent:
                        return Call("scene_remove_component", Format(R"({{"node":{},"component":"QuadRendererComponent"}})", target));
                    case SavedOperation::EditField:
                        return Call("scene_set", Format(R"({{"node":{},"component":"TransformComponent","path":"x","value":7}})", target));
                    case SavedOperation::ToggleEnabled:
                        break;
                }
                return Call("scene_set", Format(R"({{"node":{},"component":"QuadRendererComponent","path":"enabled","value":false}})", target));
            }

            ControlService _service;
        };

    }  // namespace

    TEST_P(SceneEditorSavedEditsTest, AnAcceptedEditIsLoadedAsItStandsAndARefusedOneChangesNothing) {
        const String authored = AuthoredNodesText(Root());
        const String every = EveryNodeText(Root());
        ASSERT_FALSE(History().IsDirty(Main()));

        ASSERT_NO_FATAL_FAILURE(Perform(GetParam().operation));

        if (GetParam().outcome == kRefused) {
            EXPECT_EQ(EveryNodeText(Root()), every);
            EXPECT_FALSE(History().IsDirty(Main()));
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
            return;
        }
        ASSERT_NE(AuthoredNodesText(Root()), authored) << "the operation did not reach the scene";
        EXPECT_TRUE(History().IsDirty(Main()));
        ExpectSavedAsItStands();
    }

    INSTANTIATE_TEST_SUITE_P(Cells, SceneEditorSavedEditsTest, ::testing::ValuesIn(CellsOf<SavedCell>(kSavedTable, kHeld)), CellName<SavedCell>);

    TEST_P(SceneControlSavedEditsTest, AnAcceptedWriteIsLoadedAsItStandsAndARefusedOneChangesNothing) {
        const String authored = AuthoredNodesText(Root());
        const String every = EveryNodeText(Root());

        const ControlReply reply = Perform(GetParam().operation);

        const ClientOutcome outcome = GetParam().outcome;
        if (outcome == kNoNode || outcome == kGenerated) {
            EXPECT_EQ(reply.ErrorCode(), outcome == kNoNode ? "node_not_found" : "generated_node");
            EXPECT_EQ(EveryNodeText(Root()), every);
            EXPECT_FALSE(History().IsDirty(Main()));
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
            return;
        }
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        ASSERT_NE(EveryNodeText(Root()), every) << "the call did not reach the scene";
        // What tells the two accepted kinds apart: a step the person can take back, or a write no file ever holds
        EXPECT_EQ(History().IsDirty(Main()), outcome != kUnsaved);
        EXPECT_EQ(History().GetSteps().GetStepCount(), outcome == kUnsaved ? 0u : 1u);
        EXPECT_EQ(AuthoredNodesText(Root()) != authored, outcome != kUnsaved);
        ExpectSavedAsItStands();
    }

    INSTANTIATE_TEST_SUITE_P(Cells, SceneControlSavedEditsTest, ::testing::ValuesIn(CellsOf<ClientCell>(kClientTable, kElsewhere)), CellName<ClientCell>);

}  // namespace BECore::Tests
