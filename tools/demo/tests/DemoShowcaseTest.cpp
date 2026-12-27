#include <BECore/File/File.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Demo/Components/DemoOrbitComponent.h>
#include <Demo/Components/DemoSceneSwitcherComponent.h>
#include <Demo/DemoGame.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <cmath>
#include <gtest/gtest.h>
#include <tests/DemoSceneFixture.h>
#include <tests/DemoSceneQueries.h>

namespace BECore::Demo::Tests {

    namespace {

        /// The models of the scene, made in Blender; a `showcase_*.glb` of that folder that is not here is checked too, a file here that is missing fails
        constexpr StringView kModelNames[] = {"showcase_room.glb",         "showcase_table.glb",         "showcase_chair.glb", "showcase_player_discard.glb", "showcase_player_discard_b.glb",
                                              "showcase_player_phone.glb", "showcase_player_hookah.glb", "showcase_hookah.glb"};
        constexpr StringView kModelPrefix = "showcase_";
        constexpr StringView kModelSuffix = ".glb";

        /// A first budget, not a measurement: the scene runs on a Mac's GPU, in a browser and on a phone, and the lamp's shadow draws it twice
        constexpr size_t kMaxTrianglesPerModel = 30000;
        constexpr size_t kMaxTrianglesOfAllModels = 120000;
        /// What the scene draws, the chair counted four times
        constexpr size_t kMaxTrianglesOfTheScene = 120000;

        constexpr float kOrbitTolerance = 1e-3f;
        constexpr int kOrbitFrames = 96;
        constexpr float kSizeTolerance = 0.02f;
        constexpr float kUnitLengthTolerance = 1e-3f;
        /// How far from where the holding hand has it the drawn mouthpiece may be
        constexpr float kHandTolerance = 0.03f;
        /// The farthest a particle of the hose may go in one frame: the hands move under 0.9 m a second, and a hose that is thrown goes much faster
        constexpr float kMaxParticleStep = 0.06f;
        /// How deep inside the table's box a particle may be: the collider's edges are rounded, the box of the check is not
        constexpr float kTableSkin = 0.02f;
        /// Seconds the hose takes to fall from the shape it is laid in, the rest one of the model
        constexpr float kSettleSeconds = 0.5f;

        /// A smoker who holds the mouthpiece, and when the baked clip `Hose` of the hookah's model shows that hand holding it at rest
        struct Smoker {
            StringView node;
            StringView hand;
            float bakedAt;
        };

        /// East has the hose when the scene starts
        constexpr Smoker kSmokers[] = {{"PlayerEast", "hand.R", 0.0f}, {"PlayerSouth", "hand.L", 12.0f}};

        /// The seconds of its clip at which @p animator takes the hose; none when it names no such moment
        Optional<float> TakeHoseTime(const AnimatorComponent& animator) {
            for (const AnimatorEvent& event : animator._events) {
                if (event.event == DemoShowcaseNames::takeHoseEvent && event.clip == animator._clip) {
                    return event.time;
                }
            }
            return {};
        }

        /// The matrix of the node @p name of @p model at @p time of its clip @p clip, in the model's space
        Mat4 NodeAt(const ModelData& model, StringView clip, StringView name, float time) {
            const Optional<uint32_t> clipIndex = FindClip(model, PoolString::Intern(clip));
            const Optional<uint32_t> node = FindNode(model, PoolString::Intern(name));
            if (!clipIndex || !node) {
                ADD_FAILURE() << String(clip).c_str() << " / " << String(name).c_str() << " is not in the model";
                return Mat4::Identity();
            }
            ModelPose pose;
            ResetToRest(model, pose);
            SampleClip(model.clips[*clipIndex], time, pose);
            Vector<Mat4> world;
            ComputeWorldMatrices(model, pose, world);
            return world[*node];
        }

        /// What the scene counts on of a model: the size of its box in metres, and the height of the lowest point
        struct ModelSize {
            StringView file;
            Vec3 size;
            float bottom;
        };

        /// A player and a chair stand on the same seat transform; a player's box is its rest pose, seated
        constexpr ModelSize kModelSizes[] = {
            {"showcase_room.glb", {6.0f, 2.8f, 6.0f}, 0.0f},     {"showcase_table.glb", {0.92f, 0.8f, 0.92f}, 0.0f},  // the felt is 0.76 m up
            {"showcase_chair.glb", {0.44f, 0.9f, 0.45f}, 0.0f},  {"showcase_player_discard.glb", {0.54f, 1.33f, 0.78f}, 0.0f}, {"showcase_player_hookah.glb", {0.54f, 1.33f, 0.78f}, 0.0f},
            {"showcase_hookah.glb", {0.32f, 0.89f, 0.5f}, 0.0f},  // the rest pose is the hose in East's hand, as the clip starts
        };

        /// The players: the clip each plays, as its model names it
        struct Player {
            StringView node;
            StringView clip;
        };

        constexpr Player kPlayers[] = {{"PlayerSouth", "Share"}, {"PlayerWest", "Phone"}, {"PlayerNorth", "DiscardB"}, {"PlayerEast", "Smoke"}};

        Path AssetsFolder() {
            return Path(BagiContentRoots::kEngine) / "tools" / "demo" / "assets";
        }

        Vector<uint8_t> ReadModelBytes(StringView name) {
            return BECore::Tests::ReadFileBytes(AssetsFolder() / "models" / Path(name));
        }

        std::expected<ModelData, String> ImportModel(const Vector<uint8_t>& bytes) {
            return ImportGlb({bytes.data(), bytes.size()});
        }

        /// The models of the folder: every `showcase_*.glb` on disk, with the names above, so a new file is held to the same rules
        Vector<String> ModelFiles() {
            Vector<String> files;
            for (const StringView name : kModelNames) {
                files.emplace_back(name);
            }
            const Path folder = AssetsFolder() / "models";
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind kind) {
                const bool isModel = kind == FileKind::File && name.starts_with(kModelPrefix) && name.ends_with(kModelSuffix);
                if (isModel && std::find(files.begin(), files.end(), name) == files.end()) {
                    files.emplace_back(name);
                }
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << folder.CStr();
            return files;
        }

        Aabb ModelBox(const ModelData& model) {
            Aabb box{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
            for (const ModelMesh& mesh : model.meshes) {
                box.Extend(mesh.bounds);
            }
            return box;
        }

        size_t TriangleCount(const ModelData& model) {
            size_t count = 0;
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    count += primitive.mesh.indices.size() / 3;
                }
            }
            return count;
        }

        size_t CountOf(const Vector<uint8_t>& bytes, StringView text) {
            const StringView all(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            size_t count = 0;
            for (size_t at = all.find(text); at != StringView::npos; at = all.find(text, at + text.size())) {
                ++count;
            }
            return count;
        }

        bool HasEmissivePrimitive(const ModelData& model) {
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    if (primitive.material && model.materials[*primitive.material].emissiveFactor.LengthSquared() > 0.0f) {
                        return true;
                    }
                }
            }
            return false;
        }

        bool HasBlendedPrimitive(const ModelData& model) {
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    if (primitive.material && model.materials[*primitive.material].alphaMode == ModelAlphaMode::Blend) {
                        return true;
                    }
                }
            }
            return false;
        }

        std::expected<ModelData, String> ImportNamed(StringView name) {
            return ImportModel(ReadModelBytes(name));
        }

        /// The file of a virtual path of the scene: the demo's own assets, then the engine's
        Optional<Path> FindAsset(StringView virtualPath) {
            for (const Path& root : {Path(BagiContentRoots::kEngine) / "tools" / "demo", Path(BagiContentRoots::kEngine)}) {
                const Path file = root / virtualPath;
                if (BECore::Tests::IsFile(file)) {
                    return file;
                }
            }
            return {};
        }

    }  // namespace

    /// The shipped scene file with the showcase on show: the game's own first scene is another one until the demo opens on this
    class DemoShowcaseTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            BECore::Tests::Require(AppManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(DemoShowcaseNames::scene);
            ASSERT_EQ(GetScene().GetName(), DemoShowcaseNames::scene);
        }

        void Frames(int count) {
            for (int i = 0; i < count; ++i) {
                Update();
            }
        }

        template <typename T>
        Vector<IntrusivePtr<T>> All() const {
            Vector<IntrusivePtr<T>> found;
            CollectBelow(GetScene().GetRootNode(), found);
            return found;
        }

        template <typename T>
        static size_t CountEnabled(const Vector<IntrusivePtr<T>>& components) {
            return static_cast<size_t>(eastl::count_if(components.begin(), components.end(), [](const IntrusivePtr<T>& component) { return component->IsEnabled(); }));
        }
    };

    TEST(DemoShowcaseModelsTest, EveryModelImportsWithNoFinding) {
        const Vector<String> files = ModelFiles();
        ASSERT_FALSE(files.empty());
        for (const String& name : files) {
            const auto model = ImportNamed(name);
            ASSERT_TRUE(model.has_value()) << name.c_str() << ": " << model.error().c_str();
            EXPECT_TRUE(model->warnings.empty()) << name.c_str() << ": " << model->warnings.front().c_str();
            EXPECT_GT(TriangleCount(*model), 0u) << name.c_str();
        }
    }

    TEST(DemoShowcaseModelsTest, EveryPrimitiveCarriesItsOwnUnitNormalsFacingOutwards) {
        const Vector<String> files = ModelFiles();
        ASSERT_FALSE(files.empty());
        for (const String& name : files) {
            const Vector<uint8_t> bytes = ReadModelBytes(name);
            const auto model = ImportModel(bytes);
            ASSERT_TRUE(model.has_value()) << name.c_str();
            // An import makes flat normals for a primitive that has none, so the file itself is asked
            size_t primitives = 0;
            for (const ModelMesh& mesh : model->meshes) {
                primitives += mesh.primitives.size();
            }
            EXPECT_EQ(CountOf(bytes, "\"NORMAL\""), primitives) << name.c_str();
            for (const ModelMesh& mesh : model->meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    for (const Vertex3D& vertex : primitive.mesh.vertices) {
                        EXPECT_NEAR(vertex.normal.Length(), 1.0f, kUnitLengthTolerance) << name.c_str();
                    }
                    const Vector<uint32_t>& indices = primitive.mesh.indices;
                    const Vector<Vertex3D>& vertices = primitive.mesh.vertices;
                    size_t inward = 0;
                    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                        const Vertex3D& a = vertices[indices[i]];
                        const Vertex3D& b = vertices[indices[i + 1]];
                        const Vertex3D& c = vertices[indices[i + 2]];
                        const Vec3 geometric = Cross(b.position - a.position, c.position - a.position);
                        if (Dot(geometric, a.normal + b.normal + c.normal) <= 0.0f) {
                            ++inward;
                        }
                    }
                    EXPECT_EQ(inward, 0u) << name.c_str() << ": triangles whose winding disagrees with their normals";
                }
            }
        }
    }

    TEST(DemoShowcaseModelsTest, TheBoxesAreTheSizesTheSceneCountsOn) {
        for (const ModelSize& expected : kModelSizes) {
            const auto model = ImportNamed(expected.file);
            ASSERT_TRUE(model.has_value()) << String(expected.file).c_str();
            const Aabb box = ModelBox(*model);
            const Vec3 size = box.max - box.min;
            EXPECT_NEAR(size.x, expected.size.x, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(size.y, expected.size.y, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(size.z, expected.size.z, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(box.min.y, expected.bottom, kSizeTolerance) << String(expected.file).c_str();
        }
    }

    TEST(DemoShowcaseModelsTest, TheTrianglesStayUnderTheBudget) {
        size_t total = 0;
        for (const String& name : ModelFiles()) {
            const auto model = ImportNamed(name);
            ASSERT_TRUE(model.has_value()) << name.c_str();
            const size_t count = TriangleCount(*model);
            EXPECT_LE(count, kMaxTrianglesPerModel) << name.c_str();
            total += count;
        }
        EXPECT_LE(total, kMaxTrianglesOfAllModels);
    }

    /// The lamp, the phone's screen and the coal are what glows; the hookah's glass and the smoke are seen through
    TEST(DemoShowcaseModelsTest, TheLampThePhoneAndTheCoalGiveOffLightAndTheGlassAndTheSmokeAreSeenThrough) {
        const auto room = ImportNamed("showcase_room.glb");
        const auto phone = ImportNamed("showcase_player_phone.glb");
        const auto hookah = ImportNamed("showcase_hookah.glb");
        ASSERT_TRUE(room.has_value() && phone.has_value() && hookah.has_value());
        EXPECT_TRUE(HasEmissivePrimitive(*room));
        EXPECT_TRUE(HasEmissivePrimitive(*phone));
        EXPECT_FALSE(phone->images.empty()) << "the picture of the match-3 on the screen";
        EXPECT_TRUE(HasEmissivePrimitive(*hookah));
        EXPECT_TRUE(HasBlendedPrimitive(*hookah));
    }

    TEST_F(DemoShowcaseTest, TheCameraHasTheTonemapTheBloomAndTheColourTableAndCirclesTheTable) {
        const auto cameras = All<Camera3DComponent>();
        ASSERT_EQ(cameras.size(), 1u);
        const Camera3DComponent& camera = *cameras.front();
        EXPECT_TRUE(camera.IsEnabled());
        EXPECT_EQ(camera._tonemap, Tonemap::Aces);
        EXPECT_GT(camera._bloomStrength, 0.0f);
        EXPECT_TRUE(camera._fxaa);
        EXPECT_FALSE(camera._lutTexture.Empty());
        EXPECT_TRUE(FindAsset(camera._lutTexture.ToStringView()).has_value()) << camera._lutTexture.CStr();
        const auto orbits = All<DemoOrbitComponent>();
        ASSERT_EQ(orbits.size(), 1u);
        EXPECT_EQ(&orbits.front()->GetNode(), &camera.GetNode());
    }

    /// Only the lamp casts a shadow; the coal's glow flickers through a clip, the tween DemoSceneFixture::kClipTweens counts
    TEST_F(DemoShowcaseTest, TheLampIsTheOnlyShadowAndTheCoalFlickers) {
        const auto lamps = All<DirectionalLightComponent>();
        ASSERT_EQ(lamps.size(), 1u);
        EXPECT_TRUE(lamps.front()->_castShadow);
        EXPECT_EQ(CountEnabled(All<PointLightComponent>()) + CountEnabled(All<SpotLightComponent>()), 4u) << "the lamp's cone, the coal, the phone and the paper lantern";
        EXPECT_NE(Node("CoalGlow").GetComponent<AnimationPlayerComponent>(), nullptr);
    }

    /// The coal's smoke goes on for as long as the scene, and a held frame loop may stop it: it is decoration
    TEST_F(DemoShowcaseTest, TheHookahSmokesForEverAsADecorationWithItsOwnSprite) {
        const auto emitters = All<ParticleEmitter3DComponent>();
        ASSERT_EQ(emitters.size(), 1u);
        const ParticleEmitter3DComponent& smoke = *emitters.front();
        EXPECT_TRUE(smoke.IsEnabled());
        EXPECT_TRUE(smoke._playOnStart);
        EXPECT_TRUE(smoke._effect.looping);
        EXPECT_EQ(smoke._effect.frameClass, ParticleFrameClass::DecorativeLoop);
        EXPECT_TRUE(FindAsset(smoke._effect.texturePath.ToStringView()).has_value()) << smoke._effect.texturePath.CStr();
    }

    /// The room hides the sky, so it only lights; indoors there is no fog
    TEST_F(DemoShowcaseTest, TheSkyIsACookedFileThatLightsButIsNotShownAndThereIsNoFog) {
        const auto environments = All<EnvironmentComponent>();
        ASSERT_EQ(environments.size(), 1u);
        const EnvironmentComponent& environment = *environments.front();
        ASSERT_TRUE(environment.IsEnabled());
        const String cookedName = CookedEnvironmentPath(environment._environment.ToStringView());
        const Path cooked = DemoRoot() / StringView(cookedName);
        ASSERT_TRUE(BECore::Tests::IsFile(cooked)) << cooked.CStr() << ": run BagiTextureCook tools/demo";
        EXPECT_FALSE(environment._showSky);
        EXPECT_FALSE(environment._fogEnabled);
    }

    TEST_F(DemoShowcaseTest, EveryModelOfTheSceneIsAFileThatExistsAndTheTrianglesStayUnderTheBudget) {
        const auto renderers = All<ModelRendererComponent>();
        ASSERT_FALSE(renderers.empty());
        size_t triangles = 0;
        for (const auto& renderer : renderers) {
            const Optional<Path> file = FindAsset(renderer->_model.ToStringView());
            ASSERT_TRUE(file.has_value()) << renderer->GetNode().GetName().CStr() << ": " << renderer->_model.CStr();
            const Vector<uint8_t> bytes = BECore::Tests::ReadFileBytes(*file);
            const auto model = ImportModel(bytes);
            ASSERT_TRUE(model.has_value()) << renderer->_model.CStr();
            triangles += TriangleCount(*model);
        }
        EXPECT_LE(triangles, kMaxTrianglesOfTheScene) << "of " << renderers.size() << " models";
    }

    /// Each player plays a clip its own model has; the two tile players play the same move at different speeds, so they never reach together
    TEST_F(DemoShowcaseTest, EveryPlayerPlaysAClipOfItsModelAndTheTwoTilePlayersKeepApart) {
        for (const Player& player : kPlayers) {
            const auto animator = Node(player.node).GetComponent<AnimatorComponent>();
            const auto renderer = Node(player.node).GetComponent<ModelRendererComponent>();
            ASSERT_NE(animator, nullptr) << String(player.node).c_str();
            ASSERT_NE(renderer, nullptr) << String(player.node).c_str();
            EXPECT_EQ(animator->_clip.ToStringView(), player.clip) << String(player.node).c_str();
            const Optional<Path> file = FindAsset(renderer->_model.ToStringView());
            ASSERT_TRUE(file.has_value()) << renderer->_model.CStr();
            const Vector<uint8_t> bytes = BECore::Tests::ReadFileBytes(*file);
            const auto model = ImportModel(bytes);
            ASSERT_TRUE(model.has_value()) << renderer->_model.CStr();
            EXPECT_TRUE(FindClip(*model, animator->_clip).has_value()) << renderer->_model.CStr() << " has no clip " << animator->_clip.CStr();
            EXPECT_FALSE(model->skins.empty()) << renderer->_model.CStr();
        }
        EXPECT_NE(Node("PlayerSouth").GetComponent<AnimatorComponent>()->_speed, Node("PlayerNorth").GetComponent<AnimatorComponent>()->_speed);
    }

    /// South and East hand the hookah's hose to each other: their clips have one length and one speed, so the hand-overs stay where the two were
    /// animated to meet
    TEST_F(DemoShowcaseTest, TheTwoSmokersPlayOneCycleAndEachNamesWhenItTakesTheHose) {
        constexpr float kDurationTolerance = 1e-3f;
        EXPECT_EQ(Node("Hookah").GetComponent<AnimatorComponent>(), nullptr) << "the baked clip of the hose would write over the rope";
        Optional<float> duration;
        for (const Smoker& smoker : kSmokers) {
            const auto animator = Node(smoker.node).GetComponent<AnimatorComponent>();
            const auto renderer = Node(smoker.node).GetComponent<ModelRendererComponent>();
            ASSERT_NE(animator, nullptr) << String(smoker.node).c_str();
            ASSERT_NE(renderer, nullptr) << String(smoker.node).c_str();
            EXPECT_FLOAT_EQ(animator->_speed, 1.0f) << String(smoker.node).c_str();
            ASSERT_NE(renderer->GetModel(), nullptr) << String(smoker.node).c_str();
            const ModelData& model = renderer->GetModel()->GetData();
            const Optional<uint32_t> clip = FindClip(model, animator->_clip);
            ASSERT_TRUE(clip.has_value()) << animator->_clip.CStr();
            const float length = model.clips[*clip].duration;
            if (!duration) {
                duration = length;
            }
            EXPECT_NEAR(length, *duration, kDurationTolerance) << String(smoker.node).c_str();
            const Optional<float> takes = TakeHoseTime(*animator);
            ASSERT_TRUE(takes.has_value()) << String(smoker.node).c_str();
            EXPECT_LT(*takes, length) << String(smoker.node).c_str();
        }
    }

    /// A whole cycle of the live hose: the mouthpiece sits in the hand that has it as the baked clip had it, the hose stays out of the table and is never thrown
    TEST_F(DemoShowcaseTest, TheHoseGoesFromHandToHandThroughAWholeCycleWithoutPassingThroughTheTable) {
        SceneNode& hookah = Node("Hookah");
        const RopeComponent& rope = BECore::Tests::Require(hookah.GetComponent<RopeComponent>());
        const ModelRendererComponent& hose = BECore::Tests::Require(hookah.GetComponent<ModelRendererComponent>());
        ASSERT_NE(hose.GetModel(), nullptr);
        const Optional<uint32_t> mouthpiece = FindNode(hose.GetModel()->GetData(), "mouthpiece"_intern);
        ASSERT_TRUE(mouthpiece.has_value());
        const Mat4 hookahWorld = BECore::Tests::Require(hookah.GetComponent<TransformComponent>()).GetWorldMatrix();

        // Where each smoker has the mouthpiece, in the space of the hand, as the baked clip says
        Vector<Vec3> offsets;
        Vector<float> takes;
        for (const Smoker& smoker : kSmokers) {
            SceneNode& player = Node(smoker.node);
            const ModelRendererComponent& renderer = BECore::Tests::Require(player.GetComponent<ModelRendererComponent>());
            const AnimatorComponent& animator = BECore::Tests::Require(player.GetComponent<AnimatorComponent>());
            ASSERT_NE(renderer.GetModel(), nullptr);
            const Mat4 hand =
                BECore::Tests::Require(player.GetComponent<TransformComponent>()).GetWorldMatrix() * NodeAt(renderer.GetModel()->GetData(), animator._clip.ToStringView(), smoker.hand, smoker.bakedAt);
            const Vec3 baked = (hookahWorld * NodeAt(hose.GetModel()->GetData(), "Hose", "mouthpiece", smoker.bakedAt)).Column(3).XYZ();
            const Optional<Mat4> inverse = hand.Inverse();
            ASSERT_TRUE(inverse.has_value());
            offsets.push_back(inverse->TransformPoint(baked));
            const Optional<float> time = TakeHoseTime(animator);
            ASSERT_TRUE(time.has_value()) << String(smoker.node).c_str();
            takes.push_back(*time);
        }

        const BoxColliderComponent& top = BECore::Tests::Require(Node("MahjongTable").GetComponent<BoxColliderComponent>());
        const Vec3 center = top.GetOffset();  // the node has no transform of its own
        const Vec3 half = top.GetSize() * 0.5f - Vec3{kTableSkin, kTableSkin, kTableSkin};

        const AnimatorComponent& clock = BECore::Tests::Require(Node("PlayerEast").GetComponent<AnimatorComponent>());
        const ModelData& east = BECore::Tests::Require(Node("PlayerEast").GetComponent<ModelRendererComponent>()).GetModel()->GetData();
        const float cycle = east.clips[BECore::Tests::Require(FindClip(east, clock._clip))].duration;
        const float blend = rope.GetSwitchSeconds() + 2.0f * static_cast<float>(kFrame);
        const int settled = static_cast<int>(kSettleSeconds / kFrame);
        const int frames = static_cast<int>((cycle + kSettleSeconds) / kFrame) + settled;

        Vector<Vec3> previous;
        Array<size_t, 2> held{};
        for (int frame = 0; frame < frames; ++frame) {
            Update();
            const Span<const Vec3> particles = rope.GetParticles();
            ASSERT_FALSE(particles.empty()) << "frame " << frame;
            const float time = clock.GetTime();
            if (frame >= settled) {
                for (size_t i = 0; i < particles.size(); ++i) {
                    const Vec3 from = particles[i] - center;
                    ASSERT_FALSE(std::abs(from.x) < half.x && std::abs(from.y) < half.y && std::abs(from.z) < half.z) << "particle " << i << " is in the table at " << time << " s";
                    ASSERT_LE((particles[i] - previous[i]).Length(), kMaxParticleStep) << "particle " << i << " at " << time << " s, frame " << frame;
                }
            }
            previous.assign(particles.begin(), particles.end());

            // South from its moment until East's, East before and after; while the rope goes over, neither
            const size_t holding = time >= takes[1] && time < takes[0] ? 1 : 0;
            const bool switching = (time >= takes[1] && time < takes[1] + blend) || (time >= takes[0] && time < takes[0] + blend);
            if (switching) {
                continue;
            }
            const Smoker& smoker = kSmokers[holding];
            SceneNode& player = Node(smoker.node);
            const ModelRendererComponent& renderer = BECore::Tests::Require(player.GetComponent<ModelRendererComponent>());
            const Optional<uint32_t> hand = FindNode(renderer.GetModel()->GetData(), PoolString::Intern(smoker.hand));
            ASSERT_TRUE(hand.has_value());
            const Vec3 expected = (BECore::Tests::Require(player.GetComponent<TransformComponent>()).GetWorldMatrix() * renderer.GetNodeMatrices()[*hand]).TransformPoint(offsets[holding]);
            const Vec3 drawn = (hookahWorld * hose.GetNodeMatrices()[*mouthpiece]).Column(3).XYZ();
            ASSERT_LE((drawn - expected).Length(), kHandTolerance) << String(smoker.node).c_str() << " at " << time << " s, frame " << frame;
            ++held[holding];
        }
        // Both had it for a good part of the cycle
        EXPECT_GT(static_cast<double>(held[0]) * kFrame, 0.25 * cycle);
        EXPECT_GT(static_cast<double>(held[1]) * kFrame, 0.25 * cycle);
    }

    /// No words, no 2D character and no 2D effects over the room: the switcher's canvas is the only 2D of the scene
    TEST_F(DemoShowcaseTest, TheSwitcherIsTheOnlyTwoDimensionalNode) {
        EXPECT_TRUE(All<ParticleEmitterComponent>().empty());
        EXPECT_TRUE(All<SkeletonComponent>().empty());
        const auto canvases = All<UICanvasComponent>();
        ASSERT_EQ(canvases.size(), 1u);
        EXPECT_EQ(&canvases.front()->GetNode(), &Node("SceneSwitcher"));
        EXPECT_TRUE(Node("SceneSwitcher").GetComponent<DemoSceneSwitcherComponent>());
    }

    TEST_F(DemoShowcaseTest, TheCameraMovesWithTheFramesAndKeepsItsDistanceFromTheTarget) {
        const auto orbits = All<DemoOrbitComponent>();
        ASSERT_EQ(orbits.size(), 1u);
        const DemoOrbitComponent& orbit = *orbits.front();
        const TransformComponent& camera = BECore::Tests::Require(Node("Camera3D").GetComponent<TransformComponent>());
        Frames(1);
        const Vec3 first = camera.GetPosition();
        Frames(kOrbitFrames);
        const Vec3 later = camera.GetPosition();
        EXPECT_GT((later - first).Length(), 0.01f) << "the camera stands";
        for (const Vec3& at : {first, later}) {
            EXPECT_NEAR(std::hypot(at.x - orbit._target.x, at.z - orbit._target.z), orbit._radius, kOrbitTolerance);
            EXPECT_NEAR(at.y - orbit._target.y, orbit._height, kOrbitTolerance);
        }
    }

    /// The first launch is the showcase; the catalog and the scenes that were the demo's own before it keep one flag each
    TEST_F(DemoShowcaseTest, TheGameOpensOnTheShowcaseUnlessTheCommandLineNamesAnotherScene) {
        struct Launch {
            Vector<String> arguments;
            PoolString scene;
        };
        const Launch launches[] = {
            {{}, DemoShowcaseNames::scene},
            {{"--manual-clock"}, DemoShowcaseNames::scene},
            {{String(DemoNames::catalogFlag)}, DemoNames::scene},
            {{String(DemoNames::tutorialFlag)}, DemoNames::scene},
            {{String(DemoBoardNames::flag)}, DemoBoardNames::scene},
            {{String(DemoPhysicsNames::flag)}, DemoPhysicsNames::scene},
            {{String(DemoPhysics3DNames::flag)}, DemoPhysics3DNames::scene},
            {{String(DemoMeadowNames::flag)}, DemoMeadowNames::scene},
            {{String(DemoNames::catalogFlag), String(DemoPhysics3DNames::flag)}, DemoPhysics3DNames::scene},
        };
        const auto game = AppManager::GetInstance().GetActive();
        ASSERT_NE(game, nullptr);
        for (const Launch& launch : launches) {
            CoreManager::GetCommandLine().Set({launch.arguments.data(), launch.arguments.size()});
            EXPECT_EQ(game->GetSceneName(), launch.scene) << launch.arguments.size() << " arguments";
        }
    }

}  // namespace BECore::Demo::Tests
