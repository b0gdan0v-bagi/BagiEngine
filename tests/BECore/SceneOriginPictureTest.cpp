// The 3D picture of a scene whose origin moves (BECore/Scene/Origin): what the filled Scene3D holds is where the same places are, and nothing that
// is fixed against places (shadow texels, gusts, particles, a placed field) slides.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <cmath>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kStep = 1.0 / 64.0;
        constexpr float kAspect = 16.0f / 9.0f;
        constexpr int kMovingFrames = 48;  // long enough for particles of several ages

        // A multiple of the step of a shift at the focus's distance, and of the gust size of the wind
        constexpr Vec3 kFar{40960.0f, 0.0f, -20480.0f};

        /// What the last Fill() put into the picture, as numbers in scene positions
        struct Picture {
            Vec3d origin;
            Vector<Vec3> points;  // camera, meshes, scattered copies and their roots, particles, lamps
            ShadowCascades cascades;
            WindConstants wind;
        };

        /// The turns of the gusts at the place @p place, as a fraction
        double GustAt(const Picture& picture, const Vec3d& place) {
            const Vec3d at = place - picture.origin;
            const double turns = (at.x * picture.wind.wind.x + at.z * picture.wind.wind.y) * picture.wind.windPhase.z - picture.wind.windPhase.x;
            return turns - std::floor(turns);
        }

        class SceneOriginPictureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetTime().Reset();
                _renderer = New<RecordingRenderer>();
                _renderer->SetGpuDevice(New<RecordingGpuDevice>());
                _renderer->SetImageDecoder(&DecodePngOrJpegImage);
                CoreManager::GetRendererManager().SetRenderer(_renderer);

                GlbBuilder builder;
                const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
                const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
                const Vector<uint8_t> file =
                    builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0,"translation":[0,0.5,0]}}])", square, indices));
                _model = _folder.Write("square.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
                const std::expected<PngImage, String> png = EncodePng(PixelBuffer{2, 1, {90, 0, 0, 255, 255, 255, 255, 255}}, 0);
                ASSERT_TRUE(png);
                _map = _folder.Write("map.png", String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetTime().Reset();
            }

            /// The scene with every node @p at further on, its focus too, so that the first frame shifts the origin there
            void Load(const Vec3& at) {
                const auto placed = [&at](StringView name, float x, float y, float z, StringView components) {
                    return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}">{}</component>{}</components></node>)", name, x + at.x, y, z + at.z,
                                  name == "Eye" || name == "Sun" ? R"(<rotation x="-0.34202" y="0" z="0" w="0.93969"/>)" : "", components);
                };
                const String nodes =
                    Format("{}{}{}{}{}{}{}{}{}", placed("Focus", 0.0f, 0.0f, 0.0f, R"(<component type="OriginShiftComponent" shiftDistance="1000"/>)"),
                           placed("Eye", 1.5f, 6.0f, 10.0f, R"(<component type="Camera3DComponent" farPlane="100"/>)"),
                           placed("Sun", 0.0f, 8.0f, 0.0f, R"(<component type="DirectionalLightComponent" castShadow="true" shadowCascades="3" shadowDistance="40"/>)"),
                           placed("Lamp", 2.25f, 3.0f, 1.0f, R"(<component type="PointLightComponent"/>)"), placed("Box", 1.0f, 0.5f, -2.0f, R"(<component type="MeshRendererComponent"/>)"),
                           placed("Model", -2.0f, 0.0f, 0.5f, Format(R"(<component type="ModelRendererComponent" model="{}"/>)", _model)),
                           placed("Smoke", 0.5f, 0.25f, 1.0f,
                                  R"(<component type="ParticleEmitter3DComponent"><effect looping="true" rate="32" maxParticles="64" lifetimeMin="4" lifetimeMax="4" spread="90"/></component>)"),
                           placed("Field", -4.0f, 0.0f, -4.0f, Format(R"(<component type="ModelScatterComponent" bend="0.5" flatSize="0"><models><item model="{}"/></models></component>)", _model)),
                           placed("Wind", 0.0f, 0.0f, 0.0f, R"(<component type="WindComponent" strength="1" gusts="1" gustSize="10"/>)"));
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes)));
                _manager = LoadTestScenes(reader);
                ASSERT_FALSE(reader.HasErrors());
                _manager->Initialize();
                ModelScatterComponent& field = Require(Node("Field").GetComponent<ModelScatterComponent>());
                field._area = {6.0f, 6.0f};
                field._densityMap = PoolString::Intern(StringView(_map));
                field.OnPropertyWritten("densityMap");
                for (int i = 0; i < kMovingFrames; ++i) {
                    CoreManager::GetTime().Advance(kStep);
                    _manager->UpdateAll();
                }
            }

            Scene& Main() const {
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(Main().GetRootNode(), name));
            }

            Picture Fill() {
                SceneSpatialSystem& system = *Main().FindSystem<SceneSpatialSystem>();
                EXPECT_TRUE(system.Fill(*_renderer));
                const Scene3D& scene = system.GetFilledScene();
                Picture picture;
                picture.origin = Main().GetOrigin();
                picture.points = {scene.camera.position, scene.camera.target};
                for (const MeshInstance& instance : scene.instances) {
                    picture.points.push_back(instance.model.TransformPoint({}));
                    picture.points.push_back(instance.model.TransformPoint({0.5f, 0.5f, 0.5f}));
                }
                EXPECT_FALSE(scene.instanceSets.empty());
                for (const InstanceSet& set : scene.instanceSets) {
                    const Vector<std::byte>& bytes = static_cast<const RecordedGpuBuffer*>(set.instances)->GetBytes();
                    for (size_t offset = 0; offset + sizeof(InstanceData) <= bytes.size(); offset += sizeof(InstanceData)) {
                        InstanceData data;
                        std::memcpy(static_cast<void*>(&data), bytes.data() + offset, sizeof(InstanceData));
                        picture.points.push_back(data.model.TransformPoint({}));
                        picture.points.push_back(data.lights.XYZ());  // of a copy that bends: its root
                    }
                    for (const InstanceGroup& group : set.groups) {
                        picture.points.push_back(group.bounds.min);
                        picture.points.push_back(group.bounds.max);
                    }
                }
                EXPECT_FALSE(scene.billboardGroups.empty());
                for (const BillboardGroup& group : scene.billboardGroups) {
                    for (const Billboard& billboard : group.billboards) {
                        picture.points.push_back(billboard.position);
                    }
                }
                EXPECT_EQ(scene.localLights.size(), 1u);
                for (const LocalLight& light : scene.localLights) {
                    picture.points.push_back(light.position);
                }
                if (scene.light.shadow) {
                    picture.cascades = FitShadowCascades(scene.camera, kAspect, scene.light.direction, *scene.light.shadow, {});
                }
                EXPECT_EQ(picture.cascades.count, 3u);
                picture.wind = MakeWindConstants(scene.wind);
                EXPECT_GT(picture.wind.wind.z, 0.0f);
                return picture;
            }

            /// That the two show the same places the same way. A place may land @p texels of the shadow apart in the clip space of a cascade
            static void ExpectSame(const Picture& before, const Picture& after, double texels) {
                ASSERT_EQ(before.points.size(), after.points.size());
                for (size_t i = 0; i < before.points.size(); ++i) {
                    const Vec3d place = Vec3d(before.points[i]) + before.origin;
                    const Vec3d now = Vec3d(after.points[i]) + after.origin;
                    EXPECT_NEAR((place - now).Length(), 0.0, 0.001) << "point " << i;
                }
                const float tolerance = static_cast<float>(texels * 2.0 / DirectionalShadow::kDefaultResolution);
                for (uint32_t cascade = 0; cascade < before.cascades.count; ++cascade) {
                    // A place in the middle of the view
                    const Vec3d place = Vec3d(before.points[1]) + before.origin;
                    const Vec3 was = before.cascades.viewProjections[cascade].TransformPoint((place - before.origin).ToFloat());
                    const Vec3 is = after.cascades.viewProjections[cascade].TransformPoint((place - after.origin).ToFloat());
                    EXPECT_NEAR(was.x, is.x, tolerance) << "cascade " << cascade;
                    EXPECT_NEAR(was.y, is.y, tolerance) << "cascade " << cascade;
                    EXPECT_NEAR(was.z, is.z, 0.001f) << "cascade " << cascade;
                }
                EXPECT_EQ(before.wind.wind, after.wind.wind);
                const Vec3d place = Vec3d(before.points[0]) + before.origin;
                const double gust = GustAt(before, place) - GustAt(after, place);
                EXPECT_NEAR(gust - std::round(gust), 0.0, 0.001);
                EXPECT_EQ(before.wind.windPhase.y, after.wind.windPhase.y);
            }

            TestTempFolder _folder{"origin_picture"};
            ScopedContentMount _content{_folder.Root()};
            String _model;
            String _map;
            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _manager;
        };

    }  // namespace

    TEST_F(SceneOriginPictureTest, ASceneBuiltFarAwayShowsWhatTheSameOneAtTheOriginDoes) {
        ASSERT_NO_FATAL_FAILURE(Load({}));
        ASSERT_EQ(Main().GetOrigin(), Vec3d{});
        const Picture near = Fill();
        _manager.Reset();
        CoreManager::GetTime().Reset();

        ASSERT_NO_FATAL_FAILURE(Load(kFar));
        ASSERT_EQ(Main().GetOrigin(), Vec3d(kFar));
        const Picture far = Fill();

        // The same scene positions, about another place
        ASSERT_EQ(near.points.size(), far.points.size());
        for (size_t i = 0; i < near.points.size(); ++i) {
            ExpectVecNear(far.points[i], near.points[i], 0.001f);
        }
        ASSERT_EQ(near.cascades.count, far.cascades.count);
        for (uint32_t cascade = 0; cascade < near.cascades.count; ++cascade) {
            // The texels are fixed against places, so the two grids may stand a part of a texel apart
            const float texel = 2.0f / DirectionalShadow::kDefaultResolution;
            const Vec3 point = near.points[1];
            const Vec3 was = near.cascades.viewProjections[cascade].TransformPoint(point);
            const Vec3 is = far.cascades.viewProjections[cascade].TransformPoint(point);
            EXPECT_NEAR(was.x, is.x, texel) << "cascade " << cascade;
            EXPECT_NEAR(was.y, is.y, texel) << "cascade " << cascade;
            EXPECT_NEAR(was.z, is.z, 0.001f) << "cascade " << cascade;
        }
        EXPECT_EQ(near.wind.wind, far.wind.wind);
        EXPECT_NEAR(near.wind.windPhase.x, far.wind.windPhase.x, 0.001f);
    }

    TEST_F(SceneOriginPictureTest, AShiftBetweenTwoFramesMovesNothingAndPlacesNoFieldAgain) {
        ASSERT_NO_FATAL_FAILURE(Load({}));
        const Picture before = Fill();
        // The field is uploaded from where its copies were placed, so the map is not asked for
        RemoveFileIfPresent(Path(_map));
        const LogRecorder log;

        // Neither a multiple of the gust size nor of a texel. The frame is held, so nothing but the shift happens in it
        Require(Node("Focus").GetComponent<TransformComponent>()).SetPosition({1536.0f, 0.0f, -1024.0f});
        CoreManager::GetTime().Hold();
        _manager->UpdateAll();
        ASSERT_EQ(Main().GetOrigin(), Vec3d(1536.0, 0.0, -1024.0));
        const Picture after = Fill();

        ExpectSame(before, after, 0.05);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

}  // namespace BECore::Tests
