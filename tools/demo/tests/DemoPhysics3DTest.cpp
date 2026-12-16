// The 3D physics scene of `BagiDemo --physics3d` (config/SceneConfig.xml, config/nodes/Demo*3D.xml, Components/DemoPhysics3DFieldComponent): the shipped content under
// fixed steps, the objects poured by a press of the pointer and by the panel's button, the mesh terrain they land on, and the determinism reference
// (data/DemoPhysics3DReference.txt). The demo's configs are not mounted in the test environment: the node files and the words are read from the source folder.
//
// There is no scenario with a picture of this scene (tests/scenarios): a headless run has no 3D renderer, so a screenshot of it would be of an empty window.
// The renderer here has a recording GPU device instead, which is enough for the scene to draw once and for the pointer to pick on what it draws.

#include <BECore/Application/CommandLine.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Renderer/Render3D/LutTexture.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <BECore/UI/UIStrings.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Demo/Components/DemoPhysics3DFieldComponent.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/ConvexHullColliderComponent.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Components/WeldJointComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld3D.h>
#include <bit>
#include <cmath>
#include <numbers>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::Require;

    namespace {

        /// The test environment has no picture decoder, so a `texturePath` of the scene's boxes would be a logged error: this stands in for it with a white
        /// texture, as the scene's pictures are not what the cases look at
        class PictureStandIn : public IResourceLoader {
        public:
            static constexpr uint32_t kSide = 4;
            static constexpr size_t kBytesPerPixel = 4;

            [[nodiscard]] bool CanLoad(StringView extension) const override {
                return extension == ".png";
            }

            Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
                co_return LoadSync(path);
            }

            IntrusivePtr<IResource> LoadSync(PoolString) override {
                return New<BECore::Tests::RecordedTexture>(Vector<uint8_t>(static_cast<size_t>(kSide) * kSide * kBytesPerPixel, 255), kSide, kSide);
            }
        };

        /// The loader is registered once per process: the resource manager has no way to take one back
        void UsePictureStandIn() {
            static const bool registered = [] {
                CoreManager::GetResourceManager().RegisterLoader(New<PictureStandIn>());
                return true;
            }();
            static_cast<void>(registered);
        }

        constexpr const char* kField = "PhysicsField3D";
        constexpr const char* kPanel = "Physics3DPanel";
        constexpr const char* kPortion = "Physics3DPortion";
        constexpr int kSecond = 60;  // fixed steps
        constexpr int kDeterminismSteps = 600;
        // The bodies the scene starts with: the terrain, four walls, the gallows and the ten parts of the figure that hangs from it
        constexpr int32_t kSceneBodies = 16;
        constexpr const char* kFigure = "Puppet";
        constexpr const char* kFigureTorso = "Torso";
        constexpr int32_t kFigureJoints = 10;
        constexpr float kFigureRope = 0.5f;  // the most the rope of the figure lets out (config/SceneConfig.xml)
        // The highest the centre of a part may come to the terrain under the gallows: a hill and half the longest part
        constexpr float kClearOfTheGround = 0.6f;
        // How far the solver may leave two anchors that a joint holds together
        constexpr float kJointSlack = 0.05f;
        constexpr float kPixelsFromTop = 1.0f;
        // The camera of the scene (config/SceneConfig.xml): 13 m up and 12 m in front of the middle, pitched down by 2 * asin(0.390731)
        constexpr float kCameraHeight = 13.0f;
        constexpr float kCameraDistance = 12.0f;
        constexpr float kCameraPitch = 46.0f * std::numbers::pi_v<float> / 180.0f;
        constexpr float kGroundHeight = 0.5f;
        // What a miss of the reference prints ahead of the lines of the run
        constexpr const char* kMissAdvice = "The numbers differ from tools/demo/tests/data/DemoPhysics3DReference.txt. Unless the scene was changed on purpose, a build or a piece of math "
                                            "changed (a fused multiply-add, a libm call, the order of creation, Jolt's math) until shown otherwise: a miss is no reason to update "
                                            "the file until the cause is known. The lines of this run:";

        template <typename T>
        bool HasBelow(const SceneNode& node) {
            if (node.GetComponent<T>()) {
                return true;
            }
            return eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [](const auto& child) { return HasBelow<T>(*child); });
        }

        /// The components of type T on @p node and below it, in tree order
        template <typename T>
        void CollectBelow(const SceneNode& node, Vector<IntrusivePtr<T>>& found) {
            if (auto component = node.GetComponent<T>()) {
                found.push_back(eastl::move(component));
            }
            for (const auto& child : node.GetChildren()) {
                CollectBelow<T>(*child, found);
            }
        }

        bool IsColoured(const Color& color) {
            return color.r != 255 || color.g != 255 || color.b != 255;
        }

        /// The bits of the position and of the rotation of every body that can move, a line per body in tree order
        void AppendBodies(const SceneNode& node, String& lines) {
            if (const auto body = node.GetComponent<RigidBodyComponent>(); body && body->GetBodyType() != RigidBodyType::Static) {
                const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
                const Vec3 position = transform.GetPosition();
                const Quat& rotation = transform.GetRotation();
                lines += Format("{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y),
                                std::bit_cast<uint32_t>(position.z), std::bit_cast<uint32_t>(rotation.x), std::bit_cast<uint32_t>(rotation.y), std::bit_cast<uint32_t>(rotation.z),
                                std::bit_cast<uint32_t>(rotation.w));
            }
            for (const auto& child : node.GetChildren()) {
                AppendBodies(*child, lines);
            }
        }

        /// The lines of the file @p path without its comments
        String ReferenceLines(const Path& path) {
            const String text = BECore::Tests::ReadFile(path);
            String lines;
            StringView rest = text;
            while (!rest.empty()) {
                const size_t end = rest.find('\n');
                const StringView line = rest.substr(0, end);
                rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
                if (!line.empty() && line.front() != '#') {
                    lines.append(line.data(), line.size());
                    lines.push_back('\n');
                }
            }
            return lines;
        }

        /// The joint of a part of the figure, of one of the three kinds it has; none for the gallows
        const JointComponent* FindJoint(const SceneNode& node) {
            if (const auto rope = node.GetComponent<DistanceJointComponent>()) {
                return rope.Get();
            }
            if (const auto weld = node.GetComponent<WeldJointComponent>()) {
                return weld.Get();
            }
            return node.GetComponent<RevoluteJointComponent>().Get();
        }

        /// Where the point @p anchor of @p node, a child of a node at the scene's origin, is in the scene
        Vec3 ScenePoint(const SceneNode& node, const Vec3& anchor) {
            const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
            return transform.GetPosition() + transform.GetRotation().Rotate(anchor);
        }

        /// @p scene without the text of the figure, which stands between its node and the panel's; empty when either is missing
        String WithoutTheFigure(const String& scene) {
            const size_t from = scene.find("<node name=\"Puppet\">");
            const size_t to = scene.find("<node name=\"Physics3DPanel\"");
            if (from == String::npos || to == String::npos || to < from) {
                return {};
            }
            return scene.substr(0, from) + scene.substr(to);
        }

        /// The direction of the brightest texel of level 0 of the cooked sky, by the sum of its channels
        Vec3 BrightestDirection(const EnvironmentData& sky) {
            constexpr size_t kChannels = 4;  // RGBA half floats
            float brightest = -1.0f;
            size_t at = 0;
            for (size_t texel = 0; texel < static_cast<size_t>(sky.width) * sky.height; ++texel) {
                const size_t first = texel * kChannels;
                const float sum = HalfToFloat(sky.texels[first]) + HalfToFloat(sky.texels[first + 1]) + HalfToFloat(sky.texels[first + 2]);
                if (sum > brightest) {
                    brightest = sum;
                    at = texel;
                }
            }
            const Vec2 uv{(static_cast<float>(at % sky.width) + 0.5f) / static_cast<float>(sky.width), (static_cast<float>(at / sky.width) + 0.5f) / static_cast<float>(sky.height)};
            return EquirectDirection(uv);
        }

        bool IsWhole(float value) {
            return value == std::floor(value);
        }

    }  // namespace

    class DemoPhysics3DTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            const auto arguments = CoreManager::GetCommandLine().GetArguments();
            _arguments.assign(arguments.begin(), arguments.end());
            const Vector<String> physicsFlag{String(DemoPhysics3DNames::flag)};
            CoreManager::GetCommandLine().Set({physicsFlag.data(), physicsFlag.size()});

            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());

            UsePictureStandIn();
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            ASSERT_EQ(GetScene().GetName(), DemoPhysics3DNames::scene);
            GiveDevice();
            GiveTextures();
            _field = Node(kField).GetComponent<DemoPhysics3DFieldComponent>();
            ASSERT_TRUE(_field);
            _field->UseNodeLoader(MakeDirectoryNodeLoader(DemoRoot() / "config"));
            _log.emplace();
        }

        void TearDown() override {
            _log.reset();
            _field.Reset();
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
        }

        /// @p count updates of one fixed step each
        void Steps(int count) {
            Time& time = CoreManager::GetTime();
            for (int i = 0; i < count; ++i) {
                time.Advance(time.GetFixedDeltaTime());
                _manager->UpdateAll();
            }
        }

        /// One portion by the button, then kDeterminismSteps fixed steps
        String RunToTheReference() {
            ClickOn(Component<UICanvasComponent>(kPanel), kPortion);
            Steps(kDeterminismSteps);
            EXPECT_EQ(World() ? World()->GetStepCount() : 0u, static_cast<uint64_t>(kDeterminismSteps));
            String lines;
            AppendBodies(GetScene().GetRootNode(), lines);
            return lines;
        }

        const PhysicsWorld3D* World() const {
            return GetScene().FindSystem<PhysicsWorld3D>();
        }

        /// A left click on the output at (@p x, @p y), after a draw so that the pointer targets are those of the picture
        void PressAt(float x, float y, uint8_t button = SDL_BUTTON_LEFT) {
            Draw();
            CoreManager::GetUIInput().DispatchMouseButtonDown(BECore::Tests::Button(x, y, true, button));
            CoreManager::GetUIInput().DispatchMouseButtonUp(BECore::Tests::Button(x, y, false, button));
        }

        void PressPortion() {
            ClickOn(Component<UICanvasComponent>(kPanel), kPortion);
        }

        /// What the field holds that it poured, the oldest first
        Vector<IntrusivePtr<SceneNode>> Objects() const {
            Vector<IntrusivePtr<SceneNode>> objects;
            for (const auto& child : Node(kField).GetChildren()) {
                if (child->IsGenerated()) {
                    objects.push_back(child);
                }
            }
            return objects;
        }

        void ExpectNothingLogged() {
            LogEvent::Flush();
            for (const LogLevel level : {LogLevel::Warning, LogLevel::Error}) {
                const Vector<String> messages = Require(_log).Messages(level, {});
                EXPECT_TRUE(messages.empty()) << messages.front().c_str();
            }
        }

        Vector<String> _arguments;
        Optional<BECore::Tests::LogRecorder> _log;
        IntrusivePtr<DemoPhysics3DFieldComponent> _field;
    };

    // A body or a shape that the physics refuses is logged, so a clean log says the content is taken whole
    TEST_F(DemoPhysics3DTest, TheWorldRunsTheSceneWithoutAProblem) {
        Steps(3 * kSecond);

        ASSERT_NE(World(), nullptr);
        EXPECT_TRUE(World()->IsBuilt());
        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_EQ(report.bodies, kSceneBodies);
        ExpectNothingLogged();
    }

    // The camera opts in to the post chain (config/SceneConfig.xml); a frame draws with the table loaded and a clean log
    TEST_F(DemoPhysics3DTest, TheCameraDrawsThroughTheTonemapWithTheBloomFxaaVignetteAndTheColourTable) {
        Vector<IntrusivePtr<Camera3DComponent>> cameras;
        CollectBelow(GetScene().GetRootNode(), cameras);
        ASSERT_EQ(cameras.size(), 1u);
        const Camera3DComponent& camera = *cameras.front();
        EXPECT_NE(camera._tonemap, Tonemap::None);
        EXPECT_GT(camera._bloomStrength, 0.0f);
        EXPECT_TRUE(camera._fxaa);
        EXPECT_GT(camera._vignetteStrength, 0.0f);
        EXPECT_GT(camera._lutStrength, 0.0f);
        ASSERT_FALSE(camera._lutTexture.Empty());

        Steps(1);
        Draw();

        const SceneSpatialSystem* const spatial = GetScene().FindSystem<SceneSpatialSystem>();
        ASSERT_NE(spatial, nullptr);
        const PostSettings& post = spatial->GetFilledScene().post;
        EXPECT_NE(post.tonemap, Tonemap::None);
        EXPECT_GT(post.bloom.strength, 0.0f);
        EXPECT_TRUE(post.ldr.fxaa);
        EXPECT_NE(post.ldr.grade.lut, nullptr);
        ExpectNothingLogged();
    }

    // The table is a file of the demo that is a strip: the PNG header gives its size without a decoder
    TEST_F(DemoPhysics3DTest, TheColourTableOfTheCameraIsAStripFileOfTheDemo) {
        Vector<IntrusivePtr<Camera3DComponent>> cameras;
        CollectBelow(GetScene().GetRootNode(), cameras);
        ASSERT_EQ(cameras.size(), 1u);
        const Path file = DemoRoot() / cameras.front()->_lutTexture.ToStringView();
        ASSERT_TRUE(BECore::Tests::IsFile(file)) << file.CStr();

        constexpr size_t kWidthAt = 16;  // the IHDR chunk follows the 8-byte signature, 4 bytes of length and 4 of type
        constexpr size_t kHeaderBytes = 24;
        const Vector<uint8_t> bytes = BECore::Tests::ReadFileBytes(file);
        ASSERT_GE(bytes.size(), kHeaderBytes);
        const auto bigEndian = [&bytes](size_t at) { return (uint32_t{bytes[at]} << 24) | (uint32_t{bytes[at + 1]} << 16) | (uint32_t{bytes[at + 2]} << 8) | uint32_t{bytes[at + 3]}; };
        EXPECT_TRUE(IsLutStrip(bigEndian(kWidthAt), bigEndian(kWidthAt + 4))) << bigEndian(kWidthAt) << " x " << bigEndian(kWidthAt + 4);
    }

    // Exactly one point and one spot lamp, both on and with a colour that is not white
    TEST_F(DemoPhysics3DTest, ThePointLampAndTheSpotLampAreColouredAndDrawWithoutAProblem) {
        Vector<IntrusivePtr<PointLightComponent>> points;
        Vector<IntrusivePtr<SpotLightComponent>> spots;
        CollectBelow(GetScene().GetRootNode(), points);
        CollectBelow(GetScene().GetRootNode(), spots);

        ASSERT_EQ(points.size(), 1u);
        ASSERT_EQ(spots.size(), 1u);
        EXPECT_TRUE(points.front()->IsEnabled());
        EXPECT_TRUE(spots.front()->IsEnabled());
        EXPECT_TRUE(IsColoured(points.front()->_color));
        EXPECT_TRUE(IsColoured(spots.front()->_color));

        Steps(1);
        Draw();
        ExpectNothingLogged();
    }

    // The sky is the generated file of the demo, cooked and current: a changed generator or cook version fails here until BagiTextureCook ran again
    TEST_F(DemoPhysics3DTest, TheEnvironmentNamesACookedSkyThatIsCurrent) {
        Vector<IntrusivePtr<EnvironmentComponent>> environments;
        CollectBelow(GetScene().GetRootNode(), environments);
        ASSERT_EQ(environments.size(), 1u);
        const EnvironmentComponent& environment = *environments.front();
        EXPECT_TRUE(environment.IsEnabled());
        ASSERT_FALSE(environment._environment.Empty());

        const Path source = DemoRoot() / environment._environment.ToStringView();
        ASSERT_TRUE(BECore::Tests::IsFile(source)) << source.CStr();
        const String cookedName = CookedEnvironmentPath(environment._environment.ToStringView());
        const Path cooked = DemoRoot() / StringView(cookedName);
        ASSERT_TRUE(BECore::Tests::IsFile(cooked)) << cooked.CStr() << ": run BagiTextureCook tools/demo";

        const Vector<uint8_t> sourceBytes = BECore::Tests::ReadFileBytes(source);
        const Vector<uint8_t> cookedBytes = BECore::Tests::ReadFileBytes(cooked);
        const Span<const uint8_t> sourceView{sourceBytes.data(), sourceBytes.size()};
        const Optional<String> stored = ReadEnvironmentSourceKey({cookedBytes.data(), cookedBytes.size()});
        ASSERT_TRUE(stored.has_value());
        EXPECT_EQ(*stored, EnvironmentSourceKey({&sourceView, 1})) << "the cooked sky is not of the committed .hdr: run BagiTextureCook tools/demo";
        const auto read = ReadEnvironmentFile({cookedBytes.data(), cookedBytes.size()});
        EXPECT_TRUE(read.has_value()) << (read ? "" : read.error().c_str());
    }

    // The sun of the picture and the light that casts the shadow must be one: the sky's brightest texel looks where the node Sun's light comes from
    TEST_F(DemoPhysics3DTest, TheSunOfTheSkyIsWhereTheShadowCastingLightComesFrom) {
        Vector<IntrusivePtr<EnvironmentComponent>> environments;
        CollectBelow(GetScene().GetRootNode(), environments);
        ASSERT_EQ(environments.size(), 1u);
        const String cookedName = CookedEnvironmentPath(environments.front()->_environment.ToStringView());
        const Path cooked = DemoRoot() / StringView(cookedName);
        const Vector<uint8_t> bytes = BECore::Tests::ReadFileBytes(cooked);
        const auto sky = ReadEnvironmentFile({bytes.data(), bytes.size()});
        ASSERT_TRUE(sky.has_value()) << sky.error().c_str();

        const auto sun = Node("Sun").GetComponent<DirectionalLightComponent>();
        ASSERT_TRUE(sun);
        const Vec3 towardTheSun = -sun->MakeLight().direction;
        const Vec3 seen = BrightestDirection(*sky);
        constexpr float kMostDegrees = 3.0f;  // a texel of the 256-wide sky is 1.4 degrees
        const float angle = std::acos(std::clamp(Dot(seen, towardTheSun.Normalized()), -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
        EXPECT_LT(angle, kMostDegrees) << "the sky's sun and the light differ: see SUN_AZIMUTH_DEGREES of assets/make_sky.py";
    }

    // A frame draws with the sky loaded from the file and the fog set, and logs nothing
    TEST_F(DemoPhysics3DTest, AFrameDrawsWithTheSkyAndTheFog) {
        Steps(1);
        Draw();

        const SceneSpatialSystem* const spatial = GetScene().FindSystem<SceneSpatialSystem>();
        ASSERT_NE(spatial, nullptr);
        const Scene3D& scene = spatial->GetFilledScene();
        ASSERT_TRUE(scene.environment.has_value());
        EXPECT_NE(scene.environment->specular, nullptr);
        EXPECT_TRUE(scene.environment->showSky);
        EXPECT_GT(scene.fog.density, 0.0f);
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysics3DTest, TheHangingFigureSwingsAndStaysTogether) {
        const TransformComponent& torso = Require(Node(kFigureTorso).GetComponent<TransformComponent>());
        const Vec3 start = torso.GetPosition();
        Steps(kSecond / 2);
        EXPECT_GT((torso.GetPosition() - start).Length(), 0.1f) << "the figure does not move";

        Steps(6 * kSecond);

        int32_t joints = 0;
        for (const auto& part : Node(kFigure).GetChildren()) {
            const JointComponent* const joint = FindJoint(*part);
            if (!joint) {
                continue;  // the gallows
            }
            ++joints;
            const auto first = FindSceneNodeByPath(GetScene().GetRootNode(), joint->GetBodyA());
            const auto second = FindSceneNodeByPath(GetScene().GetRootNode(), joint->GetBodyB());
            ASSERT_TRUE(first && *first && second && *second) << part->GetName().CStr();
            const float apart = (ScenePoint(**first, joint->GetAnchorA()) - ScenePoint(**second, joint->GetAnchorB())).Length();
            const float most = part->GetComponent<DistanceJointComponent>() ? kFigureRope + kJointSlack : kJointSlack;
            EXPECT_LT(apart, most) << part->GetName().CStr();
            EXPECT_GT(Require(part->GetComponent<TransformComponent>()).GetPosition().y, kClearOfTheGround) << part->GetName().CStr();
        }
        EXPECT_EQ(joints, kFigureJoints);
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysics3DTest, TheButtonDropsTheFirstObjectAfterTheFirstStepAndThenOnePerStep) {
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        ASSERT_EQ(Objects().size(), 0u);

        Steps(1);
        EXPECT_EQ(Objects().size(), 1u);
        // Objects drop one at a time, a few steps apart
        size_t last = 1;
        for (int step = 0; step < 12 * 8 && Objects().size() < static_cast<size_t>(_field->_portion); ++step) {
            Steps(1);
            EXPECT_LE(Objects().size(), last + 1) << "two objects dropped in one step";
            last = Objects().size();
        }

        EXPECT_EQ(Objects().size(), static_cast<size_t>(_field->_portion));
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysics3DTest, APortionHasEveryKindAndEachKindHasItsColliderInTheWorld) {
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(12 * 8);
        ASSERT_EQ(Objects().size(), static_cast<size_t>(_field->_portion));

        bool sphere = false;
        bool box = false;
        bool capsule = false;
        bool hull = false;
        for (const auto& object : Objects()) {
            sphere |= object->GetComponent<SphereColliderComponent>() != nullptr;
            box |= object->GetComponent<BoxColliderComponent>() != nullptr;
            capsule |= object->GetComponent<CapsuleColliderComponent>() != nullptr;
            hull |= object->GetComponent<ConvexHullColliderComponent>() != nullptr;
        }
        EXPECT_TRUE(sphere && box && capsule && hull);
        EXPECT_TRUE(HasBelow<MeshColliderComponent>(Node("Terrain")));
        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_EQ(report.bodies, kSceneBodies + _field->_portion) << "a body of the portion was refused";
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysics3DTest, APressAtTheMiddleOfThePictureStartsObjectsAtWholeMetresOverThePointTheRayGives) {
        PressAt(kOutputWidth * 0.5f, kOutputHeight * 0.5f);

        Steps(1);

        const Vector<IntrusivePtr<SceneNode>> objects = Objects();
        ASSERT_EQ(objects.size(), 1u);
        const Vec3 start = Require(objects.front()->GetComponent<TransformComponent>()).GetPosition();
        // The ray goes down the camera's pitch from its height: where it meets the plane of the ground, in metres in front of the middle
        const float hitZ = kCameraDistance - (kCameraHeight - kGroundHeight) / std::tan(kCameraPitch);
        EXPECT_TRUE(IsWhole(start.x) && IsWhole(start.z)) << start.x << ", " << start.z;
        EXPECT_GE(start.x, -1.0f);
        EXPECT_LE(start.x, 0.0f);
        EXPECT_GE(start.z, hitZ - 1.0f - 0.01f);
        EXPECT_LE(start.z, hitZ + 0.01f);
        // The object has fallen for the step it was made in
        EXPECT_NEAR(start.y, _field->_spawnHeight, 0.05f);
    }

    TEST_F(DemoPhysics3DTest, APressOfAnotherButtonOrOnAnElementOfThePanelPoursNothing) {
        PressAt(kOutputWidth * 0.5f, kOutputHeight * 0.5f, SDL_BUTTON_RIGHT);
        Steps(12);
        EXPECT_EQ(Objects().size(), 0u) << "a right press poured";

        // The hint of the panel is a UI element over the field: the press is the interface's
        const Rect& hint = ElementOf(Component<UICanvasComponent>(kPanel), "Physics3DHint").rect;
        const Rect target = Component<UICanvasComponent>(kPanel).GetLayout().GetResolved().transform.ToOutput(hint.x, hint.y, hint.w, hint.h);
        PressAt(target.x + target.w * 0.5f, target.y + target.h * 0.5f);
        Steps(12);
        EXPECT_EQ(Objects().size(), 0u) << "a press on the panel poured";
    }

    TEST_F(DemoPhysics3DTest, APressBeyondTheEdgeOfTheGroundPoursNothing) {
        // The first row of the picture looks down a shallow slope that meets no ground: the plane under the terrain ends 30 m from the middle
        PressAt(kOutputWidth * 0.5f, kPixelsFromTop);

        Steps(12);

        EXPECT_EQ(Objects().size(), 0u);
    }

    TEST_F(DemoPhysics3DTest, PastTheCapTheOldestObjectsGo) {
        _field->_portion = 5;
        _field->_maxObjects = 8;
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(12 * 8);
        ASSERT_EQ(Objects().size(), 5u);
        const IntrusivePtr<SceneNode> first = Objects().front();

        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(12 * 8);

        EXPECT_EQ(Objects().size(), 8u);
        EXPECT_EQ(first->TryGetScene(), nullptr);
        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_EQ(report.bodies, kSceneBodies + 8) << "the body of a removed object stayed in the world";
    }

    // The terrain is a model that the mesh collider takes: with no collider the objects would fall for ever, since nothing else is under them
    TEST_F(DemoPhysics3DTest, APortionComesToRestOnTheTerrain) {
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(12 * 8 + 8 * kSecond);

        const Vector<IntrusivePtr<SceneNode>> objects = Objects();
        ASSERT_EQ(objects.size(), static_cast<size_t>(_field->_portion));
        for (const auto& object : objects) {
            const Vec3 at = Require(object->GetComponent<TransformComponent>()).GetPosition();
            EXPECT_GT(at.y, 0.0f) << object->GetName().CStr() << " went through the terrain";
            EXPECT_LT(at.y, _field->_spawnHeight - 3.0f) << object->GetName().CStr() << " did not fall";
            EXPECT_LT(std::abs(at.x), 6.0f) << object->GetName().CStr();
            EXPECT_LT(std::abs(at.z), 6.0f) << object->GetName().CStr();
        }
        EXPECT_GT(PhysicsSimulation::GetInstance().MakeReport().contacts, 0);
        ExpectNothingLogged();
    }

    // The ramp climbs toward -Z, so a ball that the button drops on it rolls toward +Z
    TEST_F(DemoPhysics3DTest, ABallDroppedOnTheRampRollsDownIt) {
        _field->_portion = 1;
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(1);
        ASSERT_EQ(Objects().size(), 1u);
        const TransformComponent& ball = Require(Objects().front()->GetComponent<TransformComponent>());
        const float startZ = ball.GetPosition().z;

        Steps(6 * kSecond);

        EXPECT_GT(ball.GetPosition().z, startZ + 1.5f) << "the ball did not roll down";
        EXPECT_GT(ball.GetPosition().y, 0.0f);
    }

    TEST_F(DemoPhysics3DTest, APourAndSixHundredStepsGiveTheReference) {
        const Path file = DemoRoot() / "tests" / "data" / "DemoPhysics3DReference.txt";
        const String first = RunToTheReference();

        EXPECT_EQ(first, ReferenceLines(file)) << kMissAdvice << "\n" << first.c_str();

        TearDown();
        ASSERT_NO_FATAL_FAILURE(SetUp());
        EXPECT_EQ(RunToTheReference(), first) << "a second run of the scene differs from the first";
    }

    // The poured objects are made from node files at run time: the editor's Save would turn each into a node of the scene file.
    // The figure's bodies have moved since the load, so its nodes are written with their new poses and are left out of the comparison
    TEST_F(DemoPhysics3DTest, ASaveAfterAPourWritesNoneOfTheObjects) {
        const Path dir = BECore::Tests::TestTempDirectory("BagiEngineDemoPhysics3DTest");
        BECore::Tests::MakeEmptyDirectory(dir);
        const Path saved = dir / "SceneConfig.xml";
        const String shipped = BECore::Tests::ReadFile(DemoRoot() / "config" / "SceneConfig.xml");
        BECore::Tests::WriteFile(saved, shipped);
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Steps(12 * 8);
        ASSERT_EQ(Objects().size(), static_cast<size_t>(_field->_portion));

        XmlDocument document;
        ASSERT_TRUE(document.LoadFromFile(saved));
        Vector<String> notes;
        const NodeFileLoader loader = MakeDirectoryNodeLoader(DemoRoot() / "config");
        ASSERT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), GetScene(), &loader, &notes));
        ASSERT_TRUE(document.SaveToFile(saved));

        EXPECT_TRUE(notes.empty()) << notes.front().c_str();
        const String kept = WithoutTheFigure(shipped);
        ASSERT_FALSE(kept.empty());
        EXPECT_EQ(WithoutTheFigure(BECore::Tests::ReadFile(saved)), kept);
        BECore::Tests::RemoveDirectory(dir);
    }

}  // namespace BECore::Demo::Tests
