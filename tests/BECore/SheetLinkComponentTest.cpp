// SheetLinkComponent: the values of the project's calculation sheets written into fields of the components of its node

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Text/TextComponent.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <BECore/Values/Sheet/SheetLinkComponent.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>

namespace BECore::Tests {

    namespace {

        /// force * arm: 10 N*m at 2 kN
        String Press(StringView force) {
            return Format(R"(<Sheet>
  <inputs><input name="force" value="{}" unit="kN"/><input name="arm" value="5" unit="mm"/><input name="half" value="2.5"/></inputs>
  <formulas><formula name="torque" unit="N*m" expr="force * arm"/></formulas>
</Sheet>)",
                          force);
        }

        class SheetLinkComponentTest : public ScriptSceneTest {
        protected:
            SheetLinkComponentTest() : ScriptSceneTest("sheet_link") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                WriteFile(_sheets.Root() / "Press.xml", Press("2"));
                _config = MakeUnique<ScopedShippedConfig>(_sheets.Root());
                CoreManager::GetSheets().Initialize();
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                _config.reset();
                // Drops the sheets of this folder and their variables
                CoreManager::GetSheets().Initialize();
                ScriptSceneTest::TearDown();
            }

            /// Load() whose scenes are those of the program, which Frame() updates
            void Start(StringView nodes) {
                Load(nodes);
                EngineEnvironment::UseSceneManager(_manager);
            }

            /// A frame with its tasks, which write the links, and then the scenes' update
            void Frame() {
                CoreManager::GetTime().Advance(kStep);
                EngineEnvironment::UpdateGame(FrameKind::Running);
            }

            void ChangeSheet(StringView text) {
                WriteFile(_sheets.Root() / "Press.xml", text);
                CoreManager::GetConfigManager().TakeInFile("config/Press.xml");
            }

            static String Link(StringView value, StringView component, StringView field) {
                return Format(R"(<item value="{}" component="{}" field="{}"/>)", value, component, field);
            }

            static String Linked(StringView name, StringView components, StringView links) {
                return Format(R"(<node name="{}"><components>{}<component type="SheetLinkComponent"><links>{}</links></component></components></node>)", name, components, links);
            }

            double Read(StringView node, StringView component, StringView field) {
                const auto value = GetProperty(TypedRef::Of(Require(Node(node).GetComponent(component))), field);
                if (!value.has_value() || !std::holds_alternative<double>(*value)) {
                    ADD_FAILURE() << String(field).c_str() << " is no number";
                    return 0.0;
                }
                return std::get<double>(*value);
            }

            const SheetLinkComponent& Links(StringView node) {
                return Require(Node(node).GetComponent<SheetLinkComponent>());
            }

            /// What content_validate is told, one `field: message` a problem
            Vector<String> Problems(StringView node) {
                ComponentProblems problems;
                Links(node).ReportProblems(Node(node), problems);
                Vector<String> said;
                for (const ComponentProblem& problem : problems.GetAll()) {
                    said.push_back(Format("{}: {}", problem.field, problem.message));
                }
                return said;
            }

            TestTempFolder _sheets{"sheet_link_config"};
            UniquePtr<ScopedShippedConfig> _config;
        };

        constexpr StringView kTransform = R"(<component type="TransformComponent" x="1"/>)";

    }  // namespace

    TEST_F(SheetLinkComponentTest, AValueIsWrittenIntoANumberAndATextFieldAndFollowsTheSheet) {
        Start(Linked("Actor", Format(R"({}<component type="TextComponent"/>)", kTransform), Link("Press.torque", "TransformComponent", "x") + Link("Press.torque", "TextComponent", "text")));
        Frame();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 10.0);
        const auto text = GetProperty(TypedRef::Of(Require(Node("Actor").GetComponent("TextComponent"))), "text");
        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(std::get<String>(*text), "10");
        EXPECT_EQ(Links("Actor")._warning, "");
        EXPECT_TRUE(Problems("Actor").empty());
        EXPECT_FALSE(CoreManager::GetSceneEditHistory().IsDirty()) << "the write is no edit";

        ChangeSheet(Press("3"));
        Frame();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 15.0);

        // What the Stop of a Play puts back is what the fields held when it started
        ASSERT_TRUE(SetProperty(TypedRef::Of(Require(Node("Actor").GetComponent("TransformComponent"))), "x", PropertyValue(1.0)).has_value());
        ScenesRestoredEvent::Emit();
        Frame();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 15.0);
    }

    TEST_F(SheetLinkComponentTest, AnEditedSceneIsWrittenTooAndASleepingLinkWaitsToBeWoken) {
        CoreManager::GetPlaySession().BeginEditing();
        Start(Linked("Actor", kTransform, Link("Press.torque", "TransformComponent", "x")));
        Require(Node("Actor").GetComponent<SheetLinkComponent>()).SetEnabled(false);
        Frame();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 1.0);

        Require(Node("Actor").GetComponent<SheetLinkComponent>()).SetEnabled(true);
        Frame();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 10.0);
        CoreManager::GetPlaySession().Reset();
    }

    TEST_F(SheetLinkComponentTest, ADeclaredFieldOfAScriptIsReachedAndTheScriptSeesIt) {
        // The declarations are read from the text, so they stand in the class's own table and not in WriteScript()'s
        WriteFile(_dir / "press.luau", "local S = { fields = { torquePerForce = 0 } }\nfunction S:update() self:find('Log', 'ScriptProbeComponent'):Note('k:' .. self.torquePerForce) end\nreturn S\n");
        Start(Linked("Actor", Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath("press.luau")), Link("Press.torque", "ScriptComponent", "values.torquePerForce")));
        Frame();
        TakeNotes();
        Frame();
        EXPECT_EQ(TakeNotes(), "k:10");

        ChangeSheet(Press("4"));
        Frame();
        TakeNotes();
        Frame();
        EXPECT_EQ(TakeNotes(), "k:20");
    }

    TEST_F(SheetLinkComponentTest, ALinkThatWritesNothingIsAWarningAndTheFieldKeepsWhatItHad) {
        const String links = Link("Press.torqe", "TransformComponent", "x") + Link("Press.torque", "Nothing", "x") + Link("Press.torque", "TransformComponent", "speed") +
                             Link("Press.torque", "TransformComponent", "enabled") + Link("Press.half", "TransformComponent", "x");
        Start(Linked("Actor", kTransform, links));
        Frame();

        const String& warning = Links("Actor")._warning;
        EXPECT_TRUE(Has(warning, "links[0]: sheet 'Press' has no row 'torqe'")) << warning.c_str();
        EXPECT_TRUE(Has(warning, "links[1]: the node has no component 'Nothing'")) << warning.c_str();
        EXPECT_TRUE(Has(warning, "links[2]: 'TransformComponent' has no field 'speed'")) << warning.c_str();
        EXPECT_TRUE(Has(warning, "links[3]: field 'enabled' of 'TransformComponent' takes no number")) << warning.c_str();
        EXPECT_FALSE(Has(warning, "links[4]")) << warning.c_str();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 2.5);

        const Vector<String> problems = Problems("Actor");
        ASSERT_EQ(problems.size(), 4u);
        EXPECT_TRUE(Has(problems[0], "links[0]: ")) << problems[0].c_str();

        // A sheet with an error has no value to write
        ChangeSheet("<Sheet><formulas><formula name=\"half\" expr=\"nothing\"/></formulas></Sheet>");
        Frame();
        EXPECT_TRUE(Has(Links("Actor")._warning, "links[4]: sheet 'Press' has no values")) << Links("Actor")._warning.c_str();
        EXPECT_EQ(Read("Actor", "TransformComponent", "x"), 2.5);
    }

    TEST_F(SheetLinkComponentTest, AWriteTheFieldRefusesIsAWarningToo) {
        // A range and a readonly field refuse as they refuse a client
        Start(Linked("Actor", Format(R"({}<component type="AnimationPlayerComponent" speed="2" playOnStart="false"/><component type="ScriptComponent"/>)", kTransform),
                     Link("Press.force", "AnimationPlayerComponent", "speed") + Link("Press.force", "ScriptComponent", "error")));
        ChangeSheet(Press("500"));
        Frame();

        EXPECT_EQ(Read("Actor", "AnimationPlayerComponent", "speed"), 2.0);
        const String& warning = Links("Actor")._warning;
        EXPECT_TRUE(Has(warning, "links[0]: ")) << warning.c_str();
        EXPECT_TRUE(Has(warning, "links[1]: ")) << warning.c_str();
        const Vector<String> problems = Problems("Actor");
        ASSERT_EQ(problems.size(), 1u);
        EXPECT_TRUE(Has(problems[0], "links: links[0]")) << problems[0].c_str();
    }

}  // namespace BECore::Tests
