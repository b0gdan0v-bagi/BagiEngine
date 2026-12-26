#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Time/Time.h>
#include <Common/FrameCapture.h>
#include <Common/GlbBuilder.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <cstdlib>
#include <gtest/gtest.h>

/// A 3D scene with shadows, plants in the wind and particles whose origin moves, drawn by a backend: the pictures must not show the move
namespace BECore::Tests::GpuOrigin {

    inline constexpr uint32_t kWidth = 192;
    inline constexpr uint32_t kHeight = 128;
    inline constexpr double kStep = 1.0 / 64.0;
    inline constexpr Vec3 kFar{40960.0f, 0.0f, -20480.0f};  // a multiple of the step of a shift and of the gust size of the wind
    inline const Color kSky{20, 30, 60, 255};

    class Stage {
    public:
        explicit Stage(IRenderer& renderer) : _renderer(renderer) {
            CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&renderer));
            CoreManager::GetResourceManager().ClearCache();
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.4f, -0.5f, 0.0f, 0.4f, -0.5f, 0.0f, 0.4f, 0.5f, 0.0f, -0.4f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const Vector<uint8_t> file = builder.Build(Format(
                R"("materials":[{{"doubleSided":true}}],"meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{},"material":0}}]}}],"nodes":[{{"mesh":0,"translation":[0,0.5,0]}}])",
                square, indices));
            _model = _folder.Write("leaf.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
        }

        ~Stage() {
            _manager.Reset();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetTime().Reset();
        }

        Stage(const Stage&) = delete;
        Stage& operator=(const Stage&) = delete;

        /// The scene with every node @p at further on, the focus of the origin too, so that the first frame moves the origin there; with
        /// @p cascades 0 the shadow is a box about the sun's node
        void Load(const Vec3& at, uint32_t cascades, float gustSize) {
            CoreManager::GetTime().Reset();
            const auto placed = [&at](StringView name, float x, float y, float z, StringView components, StringView turn = {}) {
                return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}">{}</component>{}</components></node>)", name, x + at.x, y, z + at.z, turn,
                              components);
            };
            const String nodes = Format(
                "{}{}{}{}{}{}{}", placed("Focus", 0.0f, 0.0f, 0.0f, R"(<component type="OriginShiftComponent" shiftDistance="100"/>)"),
                placed("Eye", 0.0f, 4.0f, 6.0f, R"(<component type="Camera3DComponent" farPlane="100"/>)", R"(<rotation x="-0.27564" y="0" z="0" w="0.96126"/>)"),
                placed("Sun", 0.0f, 0.0f, 0.0f,
                       Format(R"(<component type="DirectionalLightComponent" castShadow="true" shadowCascades="{}" shadowDistance="30" shadowRadius="8" shadowResolution="512"/>)", cascades),
                       R"(<rotation x="-0.235" y="0.408" z="0.109" w="0.875"/>)"),
                placed("Floor", 0.0f, 0.0f, 0.0f,
                       R"(<component type="MeshRendererComponent" shape="Plane"><size x="24" y="1" z="24"/><material><tint r="70" g="110" b="70" a="255"/></material></component>)"),
                placed("Box", -1.5f, 0.75f, 0.0f, R"(<component type="MeshRendererComponent"><size x="1" y="1.5" z="1"/><material><tint r="160" g="90" b="60" a="255"/></material></component>)"),
                placed("Field", 1.0f, 0.0f, 0.0f,
                       Format(R"(<component type="ModelScatterComponent" bend="0.5" shadowDistance="30" flatSize="0"><models><item model="{}"/></models>)"
                              R"(<places><item scale="1.5"><position x="0" z="0"/></item><item turn="30"><position x="1.25" z="-1.5"/></item></places></component>)",
                              _model)),
                Format("{}{}",
                       placed("Smoke", 0.0f, 0.5f, 1.5f,
                              R"(<component type="ParticleEmitter3DComponent"><effect looping="true" rate="16" maxParticles="32" lifetimeMin="4" lifetimeMax="4" spread="90"/></component>)"),
                       placed("Wind", 0.0f, 0.0f, 0.0f, Format(R"(<component type="WindComponent" strength="1" gusts="1" gustSize="{}"/>)", gustSize))));
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            for (int i = 0; i < 64; ++i) {
                CoreManager::GetTime().Advance(kStep);
                _manager->UpdateAll();
            }
        }

        /// A frame in which the game stands, so that only a shift of the origin can change the picture
        void HeldFrame() {
            CoreManager::GetTime().Hold();
            _manager->UpdateAll();
        }

        Scene& Main() const {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(Main().GetRootNode(), name));
        }

        PixelBuffer Capture() {
            return CaptureFrame(_renderer, kSky, [this] { Main().Draw(); });
        }

    private:
        IRenderer& _renderer;
        TestTempFolder _folder{"gpu_origin"};
        String _model;
        IntrusivePtr<SceneManager> _manager;
    };

    /// The pixels of which a channel differs by more than the drivers round it
    inline size_t CountDifferent(const PixelBuffer& first, const PixelBuffer& second) {
        EXPECT_EQ(first.rgba.size(), second.rgba.size());
        size_t different = 0;
        for (size_t i = 0; i + kPixelChannels <= std::min(first.rgba.size(), second.rgba.size()); i += kPixelChannels) {
            for (size_t channel = 0; channel < kPixelChannels; ++channel) {
                if (std::abs(static_cast<int>(first.rgba[i + channel]) - static_cast<int>(second.rgba[i + channel])) > kPixelTolerance) {
                    ++different;
                    break;
                }
            }
        }
        return different;
    }

    inline void ExpectAShiftBetweenTwoFramesToMoveNothing(IRenderer& renderer) {
        Stage stage(renderer);
        // A gust size that the shift is no multiple of
        ASSERT_NO_FATAL_FAILURE(stage.Load({}, 3, 10.0f));
        const PixelBuffer before = stage.Capture();
        ASSERT_EQ(before.rgba.size(), size_t{kWidth} * kHeight * kPixelChannels);

        // The camera is not the focus, so nothing but the shift moves
        Require(stage.Node("Focus").GetComponent<TransformComponent>()).SetPosition({192.0f, 0.0f, -128.0f});
        stage.HeldFrame();
        ASSERT_EQ(stage.Main().GetOrigin(), Vec3d(192.0, 0.0, -128.0));
        EXPECT_EQ(CountDifferent(before, stage.Capture()), 0u);

        // The picture compared holds shadows
        Require(stage.Node("Sun").GetComponent<DirectionalLightComponent>())._castShadow = false;
        EXPECT_GT(CountDifferent(before, stage.Capture()), size_t{kWidth});
    }

    inline void ExpectASceneFarAwayToLookAsAtTheOrigin(IRenderer& renderer) {
        Stage stage(renderer);
        // A box shadow, since the texel grids of cascades are fixed against places and those of two places need not agree. A gust size that is exact in
        // float, as its inverse is, gives both places one gust field.
        ASSERT_NO_FATAL_FAILURE(stage.Load({}, 0, 8.0f));
        const PixelBuffer near = stage.Capture();
        ASSERT_NO_FATAL_FAILURE(stage.Load(kFar, 0, 8.0f));
        ASSERT_EQ(stage.Main().GetOrigin(), Vec3d(kFar));
        EXPECT_EQ(CountDifferent(near, stage.Capture()), 0u);
    }

}  // namespace BECore::Tests::GpuOrigin
