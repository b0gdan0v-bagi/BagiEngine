#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 32.0;  // a power of two, so the sums of frames are exact

        // Nothing but emitters and the camera. "Manual" stands still (speed 0) and bursts when told or on the action "Puff3D", "OneShot" fires by itself,
        // "Loop" emits once played, "Partial" says one end of one curve and nothing else of its lengths
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Smoke"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" z="8"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Manual"><components>
      <component type="TransformComponent" x="1" y="2" z="3"/>
      <component type="ParticleEmitter3DComponent" playOnStart="false" burstAction="Puff3D" lit="true">
        <effect burstCount="5" maxParticles="16" lifetimeMin="1" lifetimeMax="1" speedMin="0" speedMax="0" blend="Add"><size from="0.5" to="0.5"/></effect>
      </component>
    </components></node>
    <node name="OneShot"><components>
      <component type="ParticleEmitter3DComponent"><effect burstCount="3" lifetimeMin="0.25" lifetimeMax="0.25"/></component>
    </components></node>
    <node name="Loop"><components>
      <component type="TransformComponent"/>
      <component type="ParticleEmitter3DComponent" playOnStart="false"><effect looping="true" rate="32" maxParticles="64" lifetimeMin="1" lifetimeMax="1"/></component>
    </components></node>
    <node name="Partial"><components>
      <component type="ParticleEmitter3DComponent" playOnStart="false"><effect burstCount="4"><size from="0.5"/></effect></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class ParticleEmitter3DComponentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _device = New<RecordingGpuDevice>();
            _renderer = New<RecordingRenderer>();
            _renderer->SetGpuDevice(_device);
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kSceneXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Smoke"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        ParticleEmitter3DComponent& Emitter(StringView node) const {
            return Require(Node(node).GetComponent<ParticleEmitter3DComponent>());
        }

        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();  // an emitter made it as the scene loaded
        }

        void Frame() {
            CoreManager::GetTime().Advance(kFrame);
            _manager->UpdateAll();
        }

        /// The groups of the next picture
        const Vector<BillboardGroup>& Fill() {
            System().Fill(*_renderer);
            return System().GetFilledScene().billboardGroups;
        }

        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(ParticleEmitter3DComponentTest, WhatAFileLeavesOutOfTheLengthsIsInWorldUnits) {
        const ParticleEffect& partial = Emitter("Partial")._effect;
        EXPECT_EQ(partial.burstCount, 4);
        EXPECT_FLOAT_EQ(partial.size.from, 0.5f);
        EXPECT_FLOAT_EQ(partial.size.to, 0.0f);
        EXPECT_FLOAT_EQ(partial.speedMin, 0.4f);
        EXPECT_FLOAT_EQ(partial.speedMax, 1.2f);
        const ParticleEffect& untouched = Emitter("OneShot")._effect;
        EXPECT_FLOAT_EQ(untouched.size.from, 0.2f);
    }

    TEST_F(ParticleEmitter3DComponentTest, ASavedEmitterLoadsBackWithTheSameEffect) {
        ParticleEmitter3DComponent& source = Emitter("Partial");
        // The 2D defaults are not this component's, so they are values to keep
        source._effect.speedMin = ParticleEffect{}.speedMin;
        source._effect.speedMax = ParticleEffect{}.speedMax;
        source._effect.gravityZ = 2.0f;

        pugi::xml_document document;
        AppendComponentElement(document, source, {.skipDefaults = true});
        const IntrusivePtr<IComponent> loaded = DeserializeComponent(document.document_element(), "a saved emitter");
        ASSERT_TRUE(loaded);
        const ParticleEmitter3DComponent& copy = Require(loaded->Cast<ParticleEmitter3DComponent>());
        EXPECT_FALSE(copy._playOnStart);
        EXPECT_EQ(copy._effect.burstCount, 4);
        EXPECT_FLOAT_EQ(copy._effect.speedMin, ParticleEffect{}.speedMin);
        EXPECT_FLOAT_EQ(copy._effect.speedMax, ParticleEffect{}.speedMax);
        EXPECT_FLOAT_EQ(copy._effect.gravityZ, 2.0f);
        EXPECT_FLOAT_EQ(copy._effect.size.from, 0.5f);
        EXPECT_FLOAT_EQ(copy._effect.size.to, 0.0f);
    }

    TEST_F(ParticleEmitter3DComponentTest, ASceneOfEmittersAloneDrawsABurstAtTheNodeWithItsSpriteAndBlend) {
        EXPECT_FALSE(System().Fill(*_renderer)) << "nothing lives yet";

        ParticleEmitter3DComponent& emitter = Emitter("Manual");
        const Array<uint8_t, 4> pixel{255, 255, 255, 255};
        const IntrusivePtr<ITexture> texture = _renderer->CreateTexture(pixel.data(), 1, 1);
        emitter.SetTexture(texture);
        emitter.Burst();

        ASSERT_TRUE(System().Fill(*_renderer));
        const Vector<BillboardGroup>& groups = System().GetFilledScene().billboardGroups;
        ASSERT_EQ(groups.size(), 1u);
        EXPECT_EQ(groups[0].texture, texture.Get());
        EXPECT_EQ(groups[0].blend, BlendMode::Add);
        EXPECT_TRUE(groups[0].lit);
        ASSERT_EQ(groups[0].billboards.size(), 5u);
        EXPECT_EQ(groups[0].billboards[0].position, Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(groups[0].billboards[0].size, Vec2(0.5f, 0.5f));

        _manager->DrawAll();
        EXPECT_TRUE(_device->errors.empty()) << (_device->errors.empty() ? "" : _device->errors.front().c_str());
        ASSERT_EQ(_device->draws.size(), 1u);
        EXPECT_EQ(_device->draws[0].pipeline->GetDesc().shader, ShaderIds::particle3D);
        EXPECT_EQ(_device->draws[0].instanceCount, 5u);
        EXPECT_EQ(_device->draws[0].textures[0], texture.Get());
    }

    TEST_F(ParticleEmitter3DComponentTest, PlayOnStartTheActionAndTheFrameDemandWorkAsIn2D) {
        ParticleEmitter3DComponent& oneShot = Emitter("OneShot");
        EXPECT_TRUE(oneShot.NeedsFrames()) << "playing, the schedule has not fired yet";
        Frame();
        EXPECT_EQ(oneShot.GetLiveCount(), 3u);
        EXPECT_FALSE(oneShot.IsEmitting());

        InputEvents::ActionEvent::Emit("Puff3D"_intern);
        EXPECT_EQ(Emitter("Manual").GetLiveCount(), 5u);

        for (int i = 0; i < 8; ++i) {
            Frame();
        }
        EXPECT_EQ(oneShot.GetLiveCount(), 0u);
        EXPECT_FALSE(oneShot.NeedsFrames());

        ParticleEmitter3DComponent& loop = Emitter("Loop");
        loop.Play();
        Frame();
        EXPECT_EQ(loop.GetLiveCount(), 1u);
        loop.Stop();
        EXPECT_TRUE(loop.NeedsFrames()) << "the live one finishes";
        loop.Clear();
        EXPECT_FALSE(loop.NeedsFrames());
    }

    TEST_F(ParticleEmitter3DComponentTest, AParticleStaysWhereItsNodeWasAtItsBirth) {
        Emitter("OneShot").Clear();  // or the frame below fires it
        ParticleEmitter3DComponent& emitter = Emitter("Manual");
        emitter.Burst(1);
        Require(Node("Manual").FindTransform()).SetPosition({-4.0f, 0.0f, 0.0f});
        emitter.Burst(1);
        Frame();

        const Vector<BillboardGroup>& groups = Fill();
        ASSERT_EQ(groups.size(), 1u);
        ASSERT_EQ(groups[0].billboards.size(), 2u);
        EXPECT_EQ(groups[0].billboards[0].position, Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(groups[0].billboards[1].position, Vec3(-4.0f, 0.0f, 0.0f));
    }

    TEST_F(ParticleEmitter3DComponentTest, AHiddenOrDisabledEmitterIsNotDrawnAndADisabledOneIsFrozen) {
        ParticleEmitter3DComponent& emitter = Emitter("Manual");
        emitter.Burst();
        ASSERT_EQ(Fill().size(), 1u);

        Node("Manual").SetVisible(false);
        EXPECT_TRUE(Fill().empty());
        Node("Manual").SetVisible(true);

        emitter.SetEnabled(false);
        EXPECT_TRUE(Fill().empty());
        EXPECT_FALSE(emitter.NeedsFrames());
        for (int i = 0; i < 64; ++i) {
            Frame();
        }
        EXPECT_EQ(emitter.GetLiveCount(), 5u) << "no time passed for it";

        emitter.SetEnabled(true);
        EXPECT_EQ(Fill().size(), 1u);
    }

    TEST_F(ParticleEmitter3DComponentTest, ARemovedEmitterTakesItsBillboardsWithIt) {
        Emitter("OneShot").Clear();  // or the frame below fires it
        Emitter("Loop").Play();
        Frame();
        ASSERT_EQ(Fill().size(), 1u);

        Node("Loop").RemoveComponent("ParticleEmitter3DComponent"_intern);
        EXPECT_TRUE(System().GetFilledScene().billboardGroups.empty()) << "they spanned its memory";
        Frame();
        EXPECT_FALSE(System().Fill(*_renderer));
    }

    TEST_F(ParticleEmitter3DComponentTest, ASteadyFillAllocatesNothing) {
        ParticleEmitter3DComponent& emitter = Emitter("Loop");
        emitter.Play();
        for (int i = 0; i < 16; ++i) {
            Frame();
        }
        SceneSpatialSystem& system = System();
        ASSERT_TRUE(system.Fill(*_renderer));
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

}  // namespace BECore::Tests
