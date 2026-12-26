// A UI colour as a Luau script holds it: a table of channels and a token, at a member and at a path into the elements of a canvas

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIThemes.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using ScriptTestData::ScriptPalette;

    namespace {

        constexpr Color kLightPrimary{200, 100, 50, 255};
        constexpr Color kLightAccent{20, 40, 60, 255};
        constexpr Color kDarkAccent{220, 210, 30, 255};

        void FillThemes() {
            UIThemes& themes = CoreManager::GetUIThemes();
            themes.Clear();
            themes.Set("light"_intern, "primary", kLightPrimary);
            themes.Set("light"_intern, "accent", kLightAccent);
            themes.Set("dark"_intern, "accent", kDarkAccent);
        }

        class ScriptColorTest : public ScriptSceneTest {
        protected:
            static constexpr StringView kCanvas =
                R"(<component type="UICanvasComponent"><elements><element type="UIElement" name="Box" width="40" height="40" color="@primary"/></elements></component>)";

            ScriptColorTest() : ScriptSceneTest("script_color") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                FillThemes();
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                ScriptSceneTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetUIThemes().Clear();
            }

            /// Runs @p body as the `start` of a script on the node of the canvas, where `canvas` is the component
            void RunOnCanvas(StringView body) {
                WriteScript("paint.luau", Format("function S:start()\nlocal canvas = self:component('UICanvasComponent')\n{}\nself:note('done')\nend", body));
                Load(ScriptNode("Hud", "paint.luau", kCanvas));
                Draw();
                Frame();
                ASSERT_EQ(Script("Hud")._error, "");
                ASSERT_EQ(TakeNotes(), "done");
            }

            void Draw() {
                _manager->SetActiveScene("Main"_intern);
                _renderer->ClearCalls();
                _manager->DrawAll();
            }

            bool Painted(const Color& color) const {
                for (const DrawCall& call : _renderer->calls) {
                    if (call.kind == DrawKind::Rect && ColorsEqual(call.color, color)) {
                        return true;
                    }
                }
                return false;
            }

            UIElement& Box() {
                const IntrusivePtr<UICanvasComponent> canvas = Node("Hud").GetComponent<UICanvasComponent>();
                return Require(Require(canvas).GetRoot().FindByName("Box"_intern));
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(ScriptColorTest, AScriptWritesATokenIntoACanvasAndItFollowsTheTheme) {
        RunOnCanvas(R"(
            local color = bagi.get(canvas, "elements[0].color")
            assert(color.token == "primary" and color.r == 200 and color.g == 100 and color.b == 50 and color.a == 255)
            assert(bagi.get(canvas, "elements[0].color.r") == 200)
            bagi.set(canvas, "elements[0].hoverColor", color)
            assert(bagi.get(canvas, "elements[0].hoverColor").token == "primary")
            bagi.set(canvas, "elements[0].color", "@accent")
        )");

        EXPECT_EQ(Box().hoverColor.token, "primary"_intern);
        EXPECT_EQ(Box().color.token, "accent"_intern);
        EXPECT_TRUE(ColorsEqual(Box().color, kLightAccent));
        Draw();
        EXPECT_TRUE(Painted(kLightAccent));

        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("dark"_intern));
        Draw();
        EXPECT_TRUE(Painted(kDarkAccent));
    }

    TEST_F(ScriptColorTest, ATableOfChannelsIsALiteralAndWhatIsNoColourIsRefused) {
        RunOnCanvas(R"(
            local function refused(code, value)
                local ok, message = pcall(bagi.set, canvas, "elements[0].color", value)
                assert(not ok, "accepted")
                assert(string.find(message, code, 1, true), message)
            end
            refused("out_of_range", "blue")
            refused("out_of_range", { token = "no name" })
            refused("type_mismatch", { token = 1 })
            refused("type_mismatch", { token = "" })
            refused("type_mismatch", { x = 1 })
            refused("type_mismatch", { r = 1, g = 2, b = 3 })
            refused("out_of_range", { r = 1, g = 2, b = 3, a = 300 })
            assert(bagi.get(canvas, "elements[0].color").token == "primary")

            bagi.set(canvas, "elements[0].color", { r = 1, g = 2, b = 3, a = 4 })
            local color = bagi.get(canvas, "elements[0].color")
            assert(color.token == nil and color.r == 1 and color.a == 4)
            bagi.set(canvas, "elements[0].color.r", 9)
        )");

        EXPECT_TRUE(Box().color == UIColor(Color{9, 2, 3, 4}));
    }

    TEST(ScriptColorMemberTest, AColourThatIsAMemberIsReadAndWrittenAsOne) {
        FillThemes();
        ControlRoots roots;
        ScriptHost host{roots};
        LuauVm vm{host};
        ScriptPalette palette;
        const auto handle = host.Attach(TypedRef::Of(palette));
        ASSERT_TRUE(handle.has_value());
        ASSERT_TRUE(vm.SetGlobal("palette", *handle).has_value());

        const auto result = vm.Run("colors", R"(
            assert(palette.fill.r == 10 and palette.fill.a == 40 and palette.fill.token == nil)
            palette.fill = "@primary"
            assert(palette.fill.token == "primary" and palette.fill.g == 100)
            palette.plain = palette.fill
            assert(palette.plain.r == 200)
            palette.fill = { r = 5, g = 6, b = 7, a = 8 }
            assert(not pcall(function() palette.plain = "#000000" end))
            assert(not pcall(function() palette.sealed = "#000000" end))
        )");
        EXPECT_TRUE(result.has_value()) << result.error().c_str();

        EXPECT_TRUE(palette.fill == UIColor(Color{5, 6, 7, 8}));
        EXPECT_TRUE(ColorsEqual(palette.plain, kLightPrimary));
        CoreManager::GetUIThemes().Clear();
    }

}  // namespace BECore::Tests
