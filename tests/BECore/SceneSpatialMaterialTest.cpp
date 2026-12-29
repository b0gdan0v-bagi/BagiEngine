#include <BECore/Animation/TweenManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Widgets/ContentReferences.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        // "Tile" has a body from a file and a face from a sprite of an atlas; "Plain" has no face material of its own
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components><component type="TransformComponent" z="10"/><component type="Camera3DComponent"/></components></node>
    <node name="Tile"><components>
      <component type="TransformComponent"/>
      <component type="MeshRendererComponent">
        <material texturePath="evictprobe/SpatialBody.evictprobe"><tint r="255" g="0" b="0" a="255"/></material>
        <faceMaterial spriteId="SpatialFace"><tint r="0" g="0" b="255" a="255"/></faceMaterial>
      </component>
    </components></node>
    <node name="Plain"><components>
      <component type="TransformComponent" x="3"/>
      <component type="MeshRendererComponent"><size x="2" y="2" z="2"/><material spriteId="SpatialFace"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr Vec4 kWholeTexture{0.0f, 0.0f, 1.0f, 1.0f};
        constexpr Vec4 kTopRightQuarter{0.5f, 0.0f, 0.5f, 0.5f};
        constexpr Color kHalfRed{128, 0, 0, 255};

        /// A tint of half the red (128 of 255) over the picture of the tile's face
        constexpr const char* kHalfFaceMaterial = R"(
<Material>
  <parameters><item name="tint" x="0.5019608" y="1" z="1"/></parameters>
  <textures><item name="baseColor" spriteId="SpatialFace"/></textures>
</Material>)";

    }  // namespace

    class SceneSpatialMaterialTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(_manager->GetSceneByName("Space"_intern)->GetRootNode(), name));
        }

        MeshRendererComponent& Mesh(StringView node) const {
            return Require(Node(node).GetComponent<MeshRendererComponent>());
        }

        /// The draws of the next frame: the body and the face of the tile, then those of the plain box
        const Vector<RecordedDraw>& Draw() {
            _device->draws.clear();
            _device->NewFrame();
            _manager->GetSceneByName("Space"_intern)->Draw();
            EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
            return _device->draws;
        }

        /// Gives the body of @p node the material file at @p path, as an inspector's write does
        void SetMaterial(StringView node, StringView path) const {
            MeshRendererComponent& mesh = Mesh(node);
            mesh._material.materialPath = PoolString::Intern(path);
            mesh.OnPropertyWritten("material");
        }

        static InstanceData InstanceOf(const RecordedDraw& draw) {
            return draw.InstanceAs<InstanceData>(0);
        }

        static constexpr size_t kTileBody = 0;
        static constexpr size_t kTileFace = 1;
        static constexpr size_t kPlainBody = 2;
        static constexpr size_t kPlainFace = 3;

        // Made before the scene, which loads them at its start
        EvictProbeSprite _face{"SpatialFace", Rect{8.0f, 0.0f, 8.0f, 8.0f}};  // the top right quarter of a 16 by 16 texture
        EvictProbeSprite _body{"SpatialBody"};                                // for its file
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneSpatialMaterialTest, TheFaceAndTheBodyHaveTheirOwnAndAnAtlasSpriteShowsItsPart) {
        const auto& draws = Draw();

        ASSERT_EQ(draws.size(), 4u);
        ASSERT_NE(draws[kTileBody].textures[0], nullptr);
        ASSERT_NE(draws[kTileFace].textures[0], nullptr);
        EXPECT_NE(draws[kTileBody].textures[0], draws[kTileFace].textures[0]);
        EXPECT_EQ(InstanceOf(draws[kTileBody]).tint, Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        EXPECT_EQ(InstanceOf(draws[kTileFace]).tint, Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        EXPECT_EQ(InstanceOf(draws[kTileBody]).uvRect, kWholeTexture);
        EXPECT_EQ(InstanceOf(draws[kTileFace]).uvRect, kTopRightQuarter);
    }

    TEST_F(SceneSpatialMaterialTest, AFaceWithoutAMaterialOfItsOwnTakesTheBodys) {
        const auto& draws = Draw();

        ASSERT_EQ(draws.size(), 4u);
        EXPECT_EQ(draws[kPlainFace].textures[0], draws[kPlainBody].textures[0]);
        EXPECT_EQ(draws[kPlainFace].textures[0], draws[kTileFace].textures[0]) << "the same sprite";
        EXPECT_EQ(InstanceOf(draws[kPlainFace]).uvRect, kTopRightQuarter);
    }

    TEST_F(SceneSpatialMaterialTest, AWrittenMaterialIsLoadedAndAnUnknownSpriteIsOneError) {
        const ITexture* const fromSprite = At(Draw(), kTileFace).textures[0];
        MeshRendererComponent& tile = Mesh("Tile");
        LogRecorder log;

        Require(tile._faceMaterial ? &*tile._faceMaterial : nullptr).spriteId = "NoSuchSpatialSprite"_intern;
        tile.OnPropertyWritten("faceMaterial");
        tile.OnPropertyWritten({});  // the inspector, after a write of any field
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"MeshRendererComponent", "NoSuchSpatialSprite"}), 1u);
        const auto& draws = Draw();
        EXPECT_NE(At(draws, kTileFace).textures[0], fromSprite);

        tile._faceMaterial.reset();
        tile.OnPropertyWritten({});
        const auto& bare = Draw();

        EXPECT_EQ(At(bare, kTileFace).textures[0], At(bare, kTileBody).textures[0]);
    }

    TEST_F(SceneSpatialMaterialTest, ATintMultipliesTheMaterialFilesAndATextureOfTheComponentReplacesItsOwn) {
        const TestTempFolder folder("spatialmaterial");
        const ScopedContentMount mount(folder.Root());
        const String path = folder.Write("half.material.xml", kHalfFaceMaterial);
        const ITexture* const ownTexture = At(Draw(), kTileBody).textures[0];

        SetMaterial("Tile", path);
        const auto& draws = Draw();

        ASSERT_EQ(draws.size(), 4u);
        EXPECT_EQ(draws[kTileBody].textures[0], ownTexture);
        EXPECT_EQ(InstanceOf(draws[kTileBody]).uvRect, kWholeTexture);
        EXPECT_EQ(InstanceOf(draws[kTileBody]).tint, ColorToLinear(kHalfRed));
        EXPECT_EQ(InstanceOf(draws[kTileFace]).tint, Vec4(0.0f, 0.0f, 1.0f, 1.0f)) << "a face with a material of its own";

        Mesh("Tile")._material.texturePath = {};
        Mesh("Tile").ReloadTextures();
        const auto& bare = Draw();

        EXPECT_EQ(At(bare, kTileBody).textures[0], At(bare, kTileFace).textures[0]) << "the material's sprite";
        EXPECT_EQ(InstanceOf(At(bare, kTileBody)).uvRect, kTopRightQuarter);
    }

    TEST_F(SceneSpatialMaterialTest, AMaterialFileThatIsNotThereLeavesTheSurfaceAndIsNamedByTheContentCheck) {
        const Vec4 tint = InstanceOf(At(Draw(), kTileBody)).tint;
        LogRecorder log;

        SetMaterial("Tile", "assets/no_such_spatial.material.xml");
        const auto& draws = Draw();
        Mesh("Tile").OnPropertyWritten({});
        LogEvent::Flush();

        EXPECT_EQ(InstanceOf(At(draws, kTileBody)).tint, tint);
        EXPECT_EQ(log.Count(LogLevel::Error, {"no_such_spatial.material.xml"}), 1u);
        Vector<String> broken;
        ContentReferenceSources sources;
        sources.files = &CoreManager::GetFileSystem();
        FindBrokenReferences([this](IPropertyVisitor& visitor) { Mesh("Tile").AcceptPropertyVisitor(visitor); }, sources,
                             [&broken](StringView field, StringView /*message*/) { broken.emplace_back(field.data(), field.size()); });
        EXPECT_NE(std::find(broken.begin(), broken.end(), "material.materialPath"), broken.end());
    }

    TEST_F(SceneSpatialMaterialTest, TweensOfPositionAndRotationMoveWhatIsDrawn) {
        const Mat4 before = InstanceOf(At(Draw(), kTileBody)).model;
        TweenManager tweens;
        const IntrusivePtr<TransformComponent> transform = Node("Tile").GetComponent<TransformComponent>();
        const Quat quarterTurn = Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> / 2.0f);
        tweens.Start<Vec3>(transform->GetPosition(), {0.0f, 4.0f, 0.0f}, {.duration = 1.0f}, [transform](const Vec3& position) { transform->SetPosition(position); });
        tweens.Start<Quat>(transform->GetRotation(), quarterTurn, {.duration = 1.0f}, [transform](const Quat& rotation) { transform->SetRotation(rotation); });

        tweens.Advance(0.5f);
        const Mat4 halfway = InstanceOf(At(Draw(), kTileBody)).model;
        tweens.Advance(0.5f);
        const Mat4 after = InstanceOf(At(Draw(), kTileBody)).model;

        EXPECT_NE(halfway, before);
        EXPECT_NE(after, halfway);
        ExpectVecNear(after.TransformPoint({}), {0.0f, 4.0f, 0.0f});
        ExpectVecNear(after.TransformDirection({1.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -1.0f});
    }

    TEST_F(SceneSpatialMaterialTest, ContentValidationNamesASizeThatDrawsNothingAndAnUnknownSprite) {
        MeshRendererComponent& plain = Mesh("Plain");
        const auto problemsOf = [this, &plain] {
            ComponentProblems problems;
            plain.ReportProblems(Node("Plain"), problems);
            return problems.GetAll();
        };
        EXPECT_TRUE(problemsOf().empty());

        plain._size.y = 0.0f;
        const Vector<ComponentProblem> flatBox = problemsOf();
        plain._shape = MeshShape::Plane;

        ASSERT_EQ(flatBox.size(), 1u);
        EXPECT_EQ(flatBox[0].field, "size");
        EXPECT_TRUE(problemsOf().empty()) << "a plane has no height";

        // The sprite of a material is a reference like any other, in the face of a material that may be absent too
        MeshRendererComponent& tile = Mesh("Tile");
        Require(tile._faceMaterial ? &*tile._faceMaterial : nullptr).spriteId = "NoSuchSpatialSprite"_intern;
        Vector<String> broken;
        ContentReferenceSources sources;
        sources.library = &CoreManager::GetTextureLibrary();
        FindBrokenReferences([&tile](IPropertyVisitor& visitor) { tile.AcceptPropertyVisitor(visitor); }, sources,
                             [&broken](StringView field, StringView /*message*/) { broken.emplace_back(field.data(), field.size()); });

        ASSERT_EQ(broken.size(), 1u);
        EXPECT_EQ(broken[0], "faceMaterial.spriteId");
    }

}  // namespace BECore::Tests
