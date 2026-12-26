// The global `input` of a script (LuauHost/LuauBinding): the action map as a ScriptComponent reads it

#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <LuauHost/LuauVm.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Over the engine's `InputActions`: `Jump` on Space, `MoveX` on the arrows
        class ScriptComponentInputTest : public ScriptSceneTest {
        protected:
            ScriptComponentInputTest() : ScriptSceneTest("script_input") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                CoreManager::GetInputMap().Reload();
            }

            void TearDown() override {
                CoreManager::GetInputMap().ReleaseAll();
                CoreManager::GetCursorCapture().Reset();
                ScriptSceneTest::TearDown();
            }

            static void Press(SDL_Scancode scancode, SDL_Keycode key) {
                CoreManager::GetInputMap().DispatchKeyDown(scancode, key, SDL_KMOD_NONE, false, InputSource::Control);
            }

            static void Release(SDL_Scancode scancode, SDL_Keycode key) {
                CoreManager::GetInputMap().DispatchKeyUp(scancode, key, SDL_KMOD_NONE, InputSource::Control);
            }

            float X(StringView node) {
                return Require(Node(node).GetComponent<TransformComponent>()).GetPosition().x;
            }
        };

    }  // namespace

    TEST_F(ScriptComponentInputTest, AScriptMovesByTheAxisAndHearsThePressOfAKey) {
        WriteScript("player.luau", R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction(event) self:note(event.action .. ":" .. tostring(input:down(event.action))) end
function S:update()
    local t = self:component("TransformComponent")
    t.x = t.x + input:axis("MoveX") * 10
end)");
        Load(ScriptNode("Actor", "player.luau"));
        Frame();
        EXPECT_FLOAT_EQ(X("Actor"), 0.0f);

        Press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        Frame();
        EXPECT_FLOAT_EQ(X("Actor"), 10.0f);

        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        EXPECT_EQ(TakeNotes(), "Jump:true");
        EXPECT_EQ(Script("Actor")._error, "");

        Release(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Release(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        Frame();
        EXPECT_FLOAT_EQ(X("Actor"), 10.0f);
        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptComponentInputTest, AScriptAsksForTheCursorAndGivesItBack) {
        WriteScriptWithCode("cursor.luau", R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction()
    if input:down("Jump") then input:captureCursor() end
end
function S:update()
    if input:axis("MoveX") > 0 then input:releaseCursor() end
    if not self.tried then
        self.tried = true
        self:note(code(function() input.captureCursor() end))
        self:note(code(function() input.releaseCursor() end))
    end
end)");
        Load(ScriptNode("Actor", "cursor.luau"));
        Frame();
        EXPECT_EQ(TakeNotes(), "bad_arguments bad_arguments");
        EXPECT_FALSE(CoreManager::GetCursorCapture().IsRequested());

        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        EXPECT_TRUE(CoreManager::GetCursorCapture().IsRequested());

        Press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        Frame();
        EXPECT_FALSE(CoreManager::GetCursorCapture().IsRequested());
        EXPECT_EQ(Script("Actor")._error, "");
    }

    TEST_F(ScriptComponentInputTest, TheSameMouseMovementTurnsAsFarOverFramesOfAnyLength) {
        WriteScript("look.luau", R"(
function S:update(dt)
    local t = self:component("TransformComponent")
    t.x = t.x + input:axis("LookX")
end)");
        Load(ScriptNode("Actor", "look.luau"));
        const auto move = [this](float dx, double dt) {
            CoreManager::GetInputMap().AddMouseMovement(dx, 0.0f);
            CoreManager::GetInputMap().LatchMouseMovement();
            CoreManager::GetTime().Advance(dt);
            Require(_manager).UpdateAll();
        };

        move(12.0f, kStep * 8.0);
        EXPECT_FLOAT_EQ(X("Actor"), 12.0f);

        for (int i = 0; i < 3; ++i) {
            move(4.0f, kStep);
        }
        move(0.0f, kStep);
        EXPECT_FLOAT_EQ(X("Actor"), 24.0f);
        EXPECT_EQ(Script("Actor")._error, "");
    }

    TEST_F(ScriptComponentInputTest, ANameThatIsNotMappedAndANonTextAreRefused) {
        WriteScript("refused.luau", R"(
function S:start()
    local function refused(call)
        local ok, message = pcall(call)
        self:note(ok and "accepted" or message)
    end
    refused(function() return input:down("NoSuchNameOfScriptInput") end)
    refused(function() return input:axis("Jump") end)
    refused(function() return input:down("MoveX") end)
    refused(function() return input:down(7) end)
    refused(function() return input.axis("MoveX") end)
    refused(function() return input:down(string.rep("x", 200)) end)
end)");
        Load(ScriptNode("Actor", "refused.luau"));
        Frame();

        ASSERT_EQ(Script("Actor")._error, "");
        const Vector<String>& notes = Log().notes;
        ASSERT_EQ(notes.size(), 6u);
        EXPECT_TRUE(Has(notes[0], "not_found: there is no action 'NoSuchNameOfScriptInput'")) << notes[0].c_str();
        EXPECT_TRUE(Has(notes[1], "not_found: there is no axis 'Jump'")) << notes[1].c_str();
        EXPECT_TRUE(Has(notes[2], "not_found: there is no action 'MoveX'")) << notes[2].c_str();
        EXPECT_TRUE(Has(notes[3], "bad_arguments: input:down")) << notes[3].c_str();
        EXPECT_TRUE(Has(notes[4], "bad_arguments: input:axis")) << notes[4].c_str();
        EXPECT_LT(notes[5].size(), 200u) << "the name is cut as client text is";
        EXPECT_FALSE(PoolString::Find(StringView{"NoSuchNameOfScriptInput"}).has_value()) << "a refused name is not interned";
    }

    TEST_F(ScriptComponentInputTest, AWarmReadOfTheMapAllocatesNothing) {
        ControlRoots roots;
        ScriptHost host(roots);
        LuauVm vm(host);
        ASSERT_TRUE(vm.Run("read", "held = 0 function read() if input:down('Jump') then held = held + input:axis('MoveX') end end").has_value());
        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        const auto read = [&vm] { EXPECT_TRUE(vm.CallGlobal("read").has_value()); };
        read();
        read();
        vm.SetGarbageCollection(false);
        const LuauMemoryStats before = vm.GetMemoryStats();

        ExpectNoAllocations([&read] {
            for (int i = 0; i < 16; ++i) {
                read();
            }
        });

        const LuauMemoryStats after = vm.GetMemoryStats();
        vm.SetGarbageCollection(true);
        EXPECT_EQ(after.allocations, before.allocations);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
    }

}  // namespace BECore::Tests
