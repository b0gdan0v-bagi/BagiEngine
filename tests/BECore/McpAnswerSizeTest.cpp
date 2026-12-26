// The byte count of the answers an agent reads first: `editor_commands`, `list_types` and `scene_tree` with no more than their defaults. Each ceiling is what the real method gives now, rounded up.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Bytes of the `result` of each answer, measured and rounded up to the next 250 (list_types counts the test executable's registry); raising one needs a reason, see kHowToCut
        constexpr size_t kEditorCommandsBytes = 1250;
        constexpr size_t kListTypesBytes = 1500;
        // Per node of `scene_tree`, rounded up to the next 10, three components listed; the default answer of the largest scene is this times SceneControlLimits::kDefaultTreeNodes
        constexpr size_t kTreeBytesPerNode = 140;

        constexpr size_t kGroups = 6;
        constexpr size_t kCellsPerGroup = 10;

        constexpr const char* kHowToCut = "These answers are read by every agent before its first real call. Cut before raising a ceiling: shorten the member names or the hint "
                                          "of the method, drop what the answer repeats, then set the constant to the new size rounded up.";

        /// The scene `Main` of @p groups groups of @p cells nodes, each cell with three components
        String BoardNodes(size_t groups, size_t cells) {
            String nodes = R"(<node name="Board"><children>)";
            for (size_t group = 0; group < groups; ++group) {
                nodes += Format(R"(<node name="Row{}" layer="1"><children>)", group);
                for (size_t cell = 0; cell < cells; ++cell) {
                    nodes += Format(R"(<node name="Cell{}" layer="2"><components><component type="TransformComponent" x="1" y="2"/>)"
                                    R"(<component type="RectComponent" width="3" height="4"/><component type="QuadRendererComponent"/></components></node>)",
                                    cell);
                }
                nodes += "</children></node>";
            }
            nodes += "</children></node>";
            return nodes;
        }

        class McpAnswerSizeEditorTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                RegisterControlBuiltins(service);
                RegisterEditorCommandControl(service, [this] { return Span<const EditorCommand>(rows.data(), rows.size()); }, [] { return Vector<String>(); });
                for (const EditorCommand& row : GetEditorCommands()) {
                    rows.push_back(row);
                }
            }

            void TearDown() override {
                UnregisterEditorCommandControl(service);
            }

            size_t ResultBytes(StringView method) {
                const ControlReply reply = CallControlText(service, 1, method, "{}");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return reply.Result().Raw().size();
            }

            ControlService service;
            Vector<EditorCommand> rows;
        };

        class McpAnswerSizeSceneTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(BoardNodes(kGroups, kCellsPerGroup));
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                RegisterSceneControl(_service, [this] { return _scene; }, {}, &_history);
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
        };

    }  // namespace

    TEST_F(McpAnswerSizeEditorTest, TheGroupsOfEditorCommandsStayWithinTheirCeiling) {
        const size_t bytes = ResultBytes("editor_commands");
        EXPECT_LE(bytes, kEditorCommandsBytes) << "editor_commands with no argument is " << bytes << " bytes, ceiling " << kEditorCommandsBytes << ". " << kHowToCut;
    }

    TEST_F(McpAnswerSizeEditorTest, TheSummaryOfListTypesStaysWithinItsCeiling) {
        const size_t bytes = ResultBytes("list_types");
        EXPECT_LE(bytes, kListTypesBytes) << "list_types with no argument is " << bytes << " bytes, ceiling " << kListTypesBytes << ". " << kHowToCut;
    }

    TEST_F(McpAnswerSizeSceneTest, ANodeOfTheTreeCostsNoMoreThanItsCeiling) {
        const ControlReply reply = CallControlText(_service, 1, "scene_tree", {});
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const size_t nodes = MemberOf(reply.Result(), "nodes").Size();
        ASSERT_GE(nodes, kGroups * kCellsPerGroup);
        const size_t perNode = (reply.Result().Raw().size() + nodes - 1) / nodes;
        EXPECT_LE(perNode, kTreeBytesPerNode) << "scene_tree costs " << perNode << " bytes a node (" << nodes << " nodes), ceiling " << kTreeBytesPerNode << "; a scene of "
                                              << SceneControlLimits::kDefaultTreeNodes << " nodes, the default limit, is then at most " << kTreeBytesPerNode * SceneControlLimits::kDefaultTreeNodes
                                              << " bytes. " << kHowToCut;
    }

}  // namespace BECore::Tests
