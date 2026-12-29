// What the editor lets a person do to a node survives a Save and a fresh load: the operations of the hierarchy and of the inspector crossed with the kinds
// of node, each through the door the person uses. A refused operation changes nothing.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneEditorFileHarness.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/EditorCommands.h>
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

        Vector<SavedCell> SavedCells() {
            Vector<SavedCell> cells;
            for (const SavedRow& row : kSavedTable) {
                for (size_t i = 0; i < eastl::size(row.outcomes); ++i) {
                    if (row.outcomes[i] != kHeld) {
                        cells.push_back({row.operation, static_cast<SavedTarget>(i), row.outcomes[i]});
                    }
                }
            }
            return cells;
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

        class SceneEditorSavedEditsTest : public ::testing::TestWithParam<SavedCell>, protected SceneEditorFileHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = MakeUnique<TestTempFolder>("saved_edits");
                _folder->Write("SceneConfig.xml",
                               Format(R"(<SceneManager contentVersion="{}"><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", kContentVersion, kNodes));
                _folder->Write("nodes/Unit.xml", Format(R"(<node name="Unit" contentVersion="{}">{}</node>)", kContentVersion, kUnitBody));
                ASSERT_NO_FATAL_FAILURE(Start(_folder->Root(), {.open = true, .nodeFiles = true}));
                _index.Arm(*ImGui::GetCurrentContext());
                _dialogs = New<SceneDialogsModel>();
                _dialogs->Initialize();

                SceneNode& made = Require(Node("Host").AddChild("Made"_intern).Get());
                AddBodyComponents(made);
                SceneNode& below = Require(made.AddChild("Below"_intern).Get());
                below.SetGenerated(false);
                AddBodyComponents(below);
                Node("Locked").SetEditorFlags(EditorFlags::Locked);
                if (GetParam().target == SavedTarget::Root) {
                    AddBodyComponents(Root());
                }

                Select(Node("Authored"));
                // Whether a card is open is kept by its type: the fields of the next selected node are drawn too, also where they are disabled
                ASSERT_NO_FATAL_FAILURE(ClickItem(Find("TransformComponent##card")));
                Select(Node("Mover"));
                Select(Target());
            }

            void TearDown() override {
                _dialogs.Reset();
                _index.Disarm();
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
                switch (GetParam().target) {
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

            UniquePtr<TestTempFolder> _folder;
            ImGuiItemIndex _index;
            IntrusivePtr<SceneDialogsModel> _dialogs;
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
        const String edited = AuthoredNodesText(Root());
        const String links = LinksText(Root());
        ASSERT_NE(edited, authored) << "the operation did not reach the scene";
        EXPECT_TRUE(History().IsDirty(Main()));
        ASSERT_TRUE(_editor->SaveActiveScene());
        EXPECT_FALSE(History().IsDirty(Main()));
        ExpectAFreshLoadToHold(edited, links);
    }

    INSTANTIATE_TEST_SUITE_P(Cells, SceneEditorSavedEditsTest, ::testing::ValuesIn(SavedCells()), [](const ::testing::TestParamInfo<SavedCell>& info) {
        const String name = "{}Of{}"_format(EnumUtils<SavedOperation>::ToString(info.param.operation), EnumUtils<SavedTarget>::ToString(info.param.target));
        return std::string(name.c_str(), name.size());  //-NoStd: the name generator of gtest
    });

}  // namespace BECore::Tests
