// The methods of the engine's components that are open to a script: a call carries each, and they do from a script what they say

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Scripting/ScriptMethodShape.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        struct OpenedMethod {
            StringView type;
            StringView method;
        };

        /// Public script API: a row that fails is a script that no longer runs
        constexpr OpenedMethod kOpened[] = {
            {"AnimatorComponent", "GetTime"},
            {"AnimatorComponent", "IsFinished"},
            {"AnimatorComponent", "SetLayerWeight"},
            {"AnimatorComponent", "SetTime"},
            {"AnimatorComponent", "Stop"},
            {"AudioSourceComponent", "IsPlaying"},
            {"AudioSourceComponent", "Play"},
            {"AudioSourceComponent", "Stop"},
            {"IComponent", "IsEnabled"},
            {"IComponent", "SetEnabled"},
            {"ItemBoardComponent", "FindItemNode"},
            {"ParticleEmitter3DComponent", "Burst"},
            {"ParticleEmitterBaseComponent", "Clear"},
            {"ParticleEmitterBaseComponent", "IsEmitting"},
            {"ParticleEmitterBaseComponent", "Play"},
            {"ParticleEmitterBaseComponent", "Stop"},
            {"ParticleEmitterComponent", "Burst"},
            {"ParticleEmitterComponent", "BurstAtCenter"},
            {"RopeComponent", "SetPin"},
            {"SkeletonComponent", "GetTime"},
            {"SkeletonComponent", "IsFinished"},
            {"SkeletonComponent", "SetLayerWeight"},
            {"SkeletonComponent", "SetTime"},
            {"SkeletonComponent", "Stop"},
            {"UICanvasComponent", "ClearRegions"},
            {"UICanvasComponent", "RemoveRegion"},
            {"UICanvasComponent", "SetRegion"},
        };

        constexpr float kPlaceTolerance = 1.0e-3f;
        constexpr float kOutputWidth = 800.0f;
        constexpr float kOutputHeight = 600.0f;

        class ComponentApiScriptTest : public ScriptSceneTest {
        protected:
            ComponentApiScriptTest() : ScriptSceneTest("component_api") {}

            // The model of a case stays in the cache of the process, under a path the next case uses too
            void TearDown() override {
                _manager.Reset();
                CoreManager::GetResourceManager().ClearCache();
                ScriptSceneTest::TearDown();
            }
        };

    }  // namespace

    TEST(ComponentApiTest, ACallCarriesEveryOpenedMethod) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        for (const OpenedMethod& opened : kOpened) {
            SCOPED_TRACE(Format("{}::{}", opened.type, opened.method).c_str());
            const TypeInfo* type = registry.Find(opened.type);
            ASSERT_NE(type, nullptr);
            const MethodRef found = registry.FindMethod(*type, opened.method);
            ASSERT_TRUE(found);
            ASSERT_TRUE(found.method->callable);
            EXPECT_TRUE(ScriptShapeOf(*found.method, registry).carried);
        }
    }

    TEST_F(ComponentApiScriptTest, SetPinHooksAnEndOfARope) {
        WriteScriptWithCode("pin.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames == 2 then
        local rope = self:find("Rope", "RopeComponent")
        self:note(code(function() rope:SetPin("Middle", { node = "Hook" }, 0) end))
        rope:SetPin("End", { node = "Hook" }, 0)
    end
end)");
        Load(Format("{}{}{}{}{}", kWorld3D, Peg("Left", 0.0f, 5.0f), Peg("Hook", 1.0f, 5.0f), Rope("Left", "", R"(length="2")"), ScriptNode("Actor", "pin.luau")));
        Frame();
        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "bad_arguments");

        Frame();
        const Vec3 end = Require(Node("Rope").GetComponent<RopeComponent>()).GetParticles().back();
        EXPECT_LT(Distance(end, {1.0f, 5.0f, 0.0f}), kPlaceTolerance);
    }

    TEST_F(ComponentApiScriptTest, ASwitchedOffComponentStandsUntilItIsSwitchedOnAgain) {
        WriteScript("switch.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    local emitter = self:component("ParticleEmitterComponent")
    if self.frames == 3 then
        emitter:SetEnabled(false)
        self:note(tostring(emitter:IsEnabled()))
    elseif self.frames == 8 then
        emitter:SetEnabled(true)
    end
end)");
        Load(ScriptNode("Actor", "switch.luau", R"(<component type="ParticleEmitterComponent"><effect looping="true" rate="64" maxParticles="100" lifetimeMin="60" lifetimeMax="60"/></component>)"));
        const auto frames = [this](int count) {
            for (int i = 0; i < count; ++i) {
                Frame();
            }
            return Require(Node("Actor").GetComponent<ParticleEmitterComponent>()).GetLiveCount();
        };

        const size_t switchedOff = frames(3);
        EXPECT_EQ(frames(4), switchedOff);
        EXPECT_GT(frames(6), switchedOff);
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "false");
    }

    TEST_F(ComponentApiScriptTest, ABurstHoldsItsCountToThePoolAndRefusesWhatIsNoNumber) {
        WriteScriptWithCode("burst.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    local white = { r = 255, g = 255, b = 255, a = 255 }
    local flat = self:component("ParticleEmitterComponent")
    local deep = self:component("ParticleEmitter3DComponent")
    if self.frames == 1 then
        flat:BurstAtCenter(-5, white)
        deep:Burst(2, white)
    elseif self.frames == 2 then
        flat:Burst(0, 0, 1000000000, white)
        self:note(code(function() flat:Burst(0, 0, 1e12, white) end))
        self:note(code(function() flat:Burst(0 / 0, 0, 1, white) end))
    elseif self.frames == 3 then
        flat:Clear()
        flat:Play()
        self:note(tostring(flat:IsEmitting()))
        flat:Stop()
        self:note(tostring(flat:IsEmitting()))
    end
end)");
        constexpr StringView kEffect = R"(<effect burstCount="3" maxParticles="16" lifetimeMin="60" lifetimeMax="60"/>)";
        Load(ScriptNode("Actor", "burst.luau",
                        Format(R"(<component type="ParticleEmitterComponent" playOnStart="false">{}</component><component type="ParticleEmitter3DComponent" playOnStart="false">{}</component>)",
                               kEffect, kEffect)));
        const auto flat = [this] { return Require(Node("Actor").GetComponent<ParticleEmitterComponent>()).GetLiveCount(); };

        Frame();
        EXPECT_EQ(flat(), 3u);
        EXPECT_EQ(Require(Node("Actor").GetComponent<ParticleEmitter3DComponent>()).GetLiveCount(), 2u);
        Frame();
        EXPECT_EQ(flat(), 16u);
        Frame();
        EXPECT_EQ(flat(), 0u);
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "bad_arguments bad_arguments true false");
    }

    TEST_F(ComponentApiScriptTest, AClipWrittenToTheFieldsIsSoughtAndReadToItsEnd) {
        const Vector<uint8_t> model = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
        ASSERT_FALSE(model.empty());
        WriteFile(_dir / "rig.glb", StringView(reinterpret_cast<const char*>(model.data()), model.size()));
        WriteScriptWithCode("clip.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames ~= 3 then return end
    local animator = self:component("AnimatorComponent")
    animator.loop = false
    animator.clip = "bend"
    self:note(tostring(animator:SetTime(0.5, "")))
    self:note(tostring(animator:GetTime("")))
    self:note(tostring(animator:IsFinished("")))
    animator:SetTime(1000, "")
    self:note(tostring(animator:IsFinished("")))
    self:note(code(function() animator:SetTime(0 / 0, "") end))
    self:note(code(function() animator:SetLayerWeight("upper", 0 / 0) end))
    self:note(tostring(animator:SetLayerWeight("upper", 7)))
    self:note(tostring(animator:SetLayerWeight("nobody", 1)))
    self:note(tostring(animator:Stop("", -3)))
    self:note(tostring(animator:GetTime("")))
end)");
        Load(ScriptNode("Actor", "clip.luau",
                        Format(R"(<component type="ModelRendererComponent" model="{}"/><component type="AnimatorComponent"><layers><item name="upper" weight="0.5"/></layers></component>)",
                               VirtualPath("rig.glb"))));
        for (int i = 0; i < 3; ++i) {
            Frame();
        }
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "true 0.5 false true bad_arguments bad_arguments true false true 0");
        const AnimatorComponent& animator = Require(Node("Actor").GetComponent<AnimatorComponent>());
        EXPECT_EQ(animator._layers.front().weight, 1.0f);
        EXPECT_TRUE(animator._clip.Empty());
    }

    TEST_F(ComponentApiScriptTest, RegionsAScriptPublishesPlaceTheElementsThatNameThem) {
        WriteScriptWithCode("regions.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    local canvas = self:find("Hud", "UICanvasComponent")
    if self.frames == 1 then
        canvas:SetRegion("plate", { x = 200, y = 100, w = 300, h = 100 })
        self:note(code(function() canvas:SetRegion("plate", { x = 0 / 0, y = 0, w = 1, h = 1 }) end))
    elseif self.frames == 2 then
        self:note(tostring(canvas:RemoveRegion("plate")))
        self:note(tostring(canvas:RemoveRegion("plate")))
    elseif self.frames == 3 then
        canvas:SetRegion("plate", { x = 200, y = 100, w = 300, h = 100 })
        canvas:ClearRegions()
    end
end)");
        Load(Format(
            "{}{}", ScriptNode("Actor", "regions.luau"),
            R"(<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Plate" region="plate" width="50" height="50"/></elements></component></components></node>)"));
        UICanvasComponent& hud = Require(Node("Hud").GetComponent<UICanvasComponent>());
        const auto plateLeft = [&hud] {
            hud.UpdateLayout(kOutputWidth, kOutputHeight);
            return At(hud.GetRoot().children, 0)->rect.x;
        };

        Frame();
        EXPECT_EQ(plateLeft(), 200.0f);
        Frame();
        EXPECT_EQ(plateLeft(), 0.0f);
        Frame();
        EXPECT_TRUE(hud.GetRegions().IsEmpty());
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "bad_arguments true false");
    }

    TEST_F(ComponentApiScriptTest, FindItemNodeAnswersTheNodeOfAShownItemOnly) {
        WriteFile(_dir / "Tile.xml", R"(<node name="Tile"><components><component type="TransformComponent"/></components></node>)");
        WriteScript("items.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames ~= 1 then return end
    local board = self:find("Board", "ItemBoardComponent")
    board:Show({ items = { { key = 7, zone = "Hand", index = 0 } } })
    self:note(board:FindItemNode(7).name)
    self:note(tostring(board:FindItemNode(8)))
end)");
        Load(Format("{}{}", ScriptNode("Actor", "items.luau"), R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"/></components><children>
  <node name="Hand"><components><component type="TransformComponent"/><component type="RowZoneComponent"/></components></node>
</children></node>)"));
        Require(Node("Board").GetComponent<ItemBoardComponent>()).UseNodeLoader(MakeDirectoryNodeLoader(_dir));

        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Tile nil");
    }

    TEST_F(ComponentApiScriptTest, ASourceWithNoClipIsAskedToPlayAndPlaysNothing) {
        WriteScript("sound.luau", R"(
function S:update()
    local source = self:component("AudioSourceComponent")
    source:Play()
    self:note(tostring(source:IsPlaying()))
    source:Stop()
end)");
        Load(ScriptNode("Actor", "sound.luau", R"(<component type="AudioSourceComponent"/>)"));

        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "false");
    }

}  // namespace BECore::Tests
