// The scripts of the guide that name no node (tools/control/guide/scripts.md), run as they are written there

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/ScriptSceneFixture.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptGuideRecipeTest : public ScriptSceneTest {
        protected:
            ScriptGuideRecipeTest() : ScriptSceneTest("sguide") {}

            /// The first Lua block below @p heading, written as the script file @p name
            void WriteRecipe(StringView heading, const char* name) {
                const Path root = AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent());
                const String text = ReadFile(root / "tools" / "control" / "guide" / "scripts.md");
                const StringView guide(text);
                constexpr StringView kOpen = "```lua\n";
                const size_t recipe = guide.find(heading);
                ASSERT_NE(recipe, StringView::npos);
                const size_t open = guide.find(kOpen, recipe);
                ASSERT_NE(open, StringView::npos);
                const size_t end = guide.find("\n```", open + kOpen.size());
                ASSERT_NE(end, StringView::npos);
                WriteFile(_dir / name, guide.substr(open + kOpen.size(), end - open - kOpen.size()));
            }

            /// A node with a transform at @p x and the script @p script with the stored @p values
            String RecipeNode(StringView name, const char* script, StringView values = {}, float x = 0.0f) const {
                return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}"/><component type="ScriptComponent" script="{}">{}</component></components></node>)", name, x,
                              VirtualPath(script), values.empty() ? String() : Format("<values>{}</values>", values));
            }

            static String Entry(StringView name, StringView type, StringView value) {
                return Format(R"(<item name="{}" type="{}" value="{}"/>)", name, type, value);
            }

            static void Send(const char* action, const SceneNode& node) {
                InputEvents::ActionEvent::Emit(PoolString::Intern(action), PoolString{}, node.GetNodeId());
            }
        };

    }  // namespace

    TEST_F(ScriptGuideRecipeTest, TheLeverSaysTheLinkItLacksAndOpensTheDoorItIsGiven) {
        ASSERT_NO_FATAL_FAILURE(WriteRecipe("## A component that knows no names", "lever.luau"));
        WriteScript("ear.luau", R"(
function S:start()
    self:listen("pulled", function(_, lever, by) self:note(lever.name .. " by " .. by.name) end)
end)");
        Load(Format(R"({}{}{}<node name="Door" refId="d1"/>)", RecipeNode("Ear", "ear.luau"), RecipeNode("Free", "lever.luau"), RecipeNode("Lever", "lever.luau", Entry("door", "node", "d1"))));
        Frame();

        EXPECT_TRUE(Has(Script("Free")._error, "Lever: set the field door")) << Script("Free")._error.c_str();
        ASSERT_EQ(Script("Lever")._error, "");

        Send("Pull", Node("Lever"));

        EXPECT_EQ(Script("Lever")._error, "");
        EXPECT_FALSE(Node("Door").IsVisible());
        EXPECT_EQ(TakeNotes(), "Lever by Lever");
    }

    TEST_F(ScriptGuideRecipeTest, ACopyOfTheEnemyWorksWithValuesAndAPlaceOfItsOwn) {
        ASSERT_NO_FATAL_FAILURE(WriteRecipe("## Many objects of one kind", "enemy.luau"));
        WriteScript("rule.luau", R"(
function S:start()
    self:listen("died", function() self:note("died") end)
end)");
        Load(Format("{}{}", RecipeNode("Rule", "rule.luau"), RecipeNode("Enemy", "enemy.luau", Entry("hp", "number", "1"), 100.0f)));
        const IntrusivePtr<SceneNode> copy = Require(_manager->GetSceneByName("Main"_intern)).DuplicateNode(Node("Enemy"));
        ASSERT_TRUE(copy);
        Require(copy->FindTransform()).SetPosition2D({500.0f, 0.0f});
        ScriptComponent& copied = Require(copy->GetComponent<ScriptComponent>());
        ASSERT_TRUE(SetProperty(TypedRef::Of(copied), "values.hp", PropertyValue(2.0)));
        copied.OnPropertyWritten("values");

        for (int i = 0; i < 32; ++i) {
            Frame();
        }

        // Each walks about its own start, by the reach of the recipe
        constexpr float kFar = 41.0f;
        EXPECT_NEAR(Require(Node("Enemy").FindTransform()).GetPosition2D().x, 100.0f, kFar);
        EXPECT_NEAR(Require(copy->FindTransform()).GetPosition2D().x, 500.0f, kFar);

        Send("Hit", Node("Enemy"));
        Send("Hit", *copy);
        Frame();

        EXPECT_EQ(FindNodeBelow(Root(), "Enemy"), nullptr);
        ASSERT_NE(FindNodeBelow(Root(), "Enemy (copy)"), nullptr);
        EXPECT_EQ(TakeNotes(), "died");

        Send("Hit", *copy);
        Frame();

        EXPECT_EQ(FindNodeBelow(Root(), "Enemy (copy)"), nullptr);
        EXPECT_EQ(TakeNotes(), "died");
    }

}  // namespace BECore::Tests
