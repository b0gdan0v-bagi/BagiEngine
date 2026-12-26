// The chain the guide gives for ground made from nothing (topic `scene3d`), by the control methods alone, until a character stands on it.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kMaterialPath = "assets/terrain/ground.material.xml";
        constexpr StringView kDocument = "material:assets/terrain/ground.material.xml";
        /// The tile as each call takes it; the component takes the same three values
        constexpr StringView kTile = R"("tileSize":{"x":16,"y":16},"minHeight":0,"maxHeight":10)";
        /// The site the hill is levelled to, and where the character is put
        constexpr Vec2 kSite{3.0f, -2.0f};
        constexpr float kSiteHeight = 3.0f;

    }  // namespace

    class TerrainFromNothingTest : public PhysicsContactScene3DTest {
    protected:
        void SetUp() override {
            PhysicsContactScene3DTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            _dir = AbsoluteNormalPath(TestTempDirectory("terrainfromnothing"));
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "assets");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();

            // The tile and its material load through the engine's file system
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _dir / "assets"));

            RegisterControlBuiltins(_service);
            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetEviction([](StringView) {});
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));

            _materials = MakeUnique<MaterialDocumentSource>(_fileSystem, CoreManager::GetShaderLibrary(), CoreManager::GetResourceManager());
            _materialsHandle = _documents.Add(*_materials);
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneStructureControl(_service, [this] { return &Main(); }, [] { return true; }, _history);
        }

        void TearDown() override {
            _widget.Reset();
            _materialsHandle.Reset();
            _materials.reset();
            PhysicsContactScene3DTest::TearDown();
            CoreManager::GetResourceManager().ClearCache();
            FileSystem& engine = CoreManager::GetFileSystem();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : _engineLayers) {
                engine.Mount(MountPoints::assets, layer);
            }
            RemoveDirectory(_dir);
        }

        /// Makes the call, which has to succeed
        void Call(StringView method, StringView params) {
            const ControlReply reply = CallControlText(_service, 1, method, params);
            ASSERT_TRUE(reply.IsOk()) << String(method).c_str() << " " << String(params).c_str() << ": " << reply.ErrorMessage().c_str();
        }

        /// `doc_put` of the texture @p name of the material
        void PutTexture(StringView name, StringView texture, StringView wraps = {}) {
            Call("doc_put", Format(R"({{"document":"{}","path":"textures.{}","value":{{"texturePath":"{}"{}}}}})", kDocument, name, texture, wraps));
        }

        Path _dir;
        FileSystem _fileSystem;
        Vector<Path> _engineLayers;
        ControlService _service;
        ContentDocuments _documents;
        UniquePtr<MaterialDocumentSource> _materials;
        ContentDocumentsHandle _materialsHandle;
        EditorDocuments _panels;
        SceneEditHistory _history;
        IntrusivePtr<AssetInspectorWidget> _widget;
    };

    TEST_F(TerrainFromNothingTest, ACharacterStandsOnAHillWhoseEveryFileACallMade) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));

        ASSERT_NO_FATAL_FAILURE(Call("asset_make", R"({"kind":"heightmap","name":"ground","size":65})"));
        ASSERT_NO_FATAL_FAILURE(Call("terrain_edit", Format(R"({{"path":"assets/terrain/ground.r16",{},"ops":[{{"op":"hill","x":{},"z":{},"radius":7,"height":5}},
            {{"op":"flat","x":{},"z":{},"radius":2,"blend":2,"height":{}}}]}})",
                                                            kTile, kSite.x, kSite.y, kSite.x, kSite.y, kSiteHeight)));
        ASSERT_NO_FATAL_FAILURE(Call("asset_make", R"({"kind":"square","name":"grass","color":"#4a7a3a","size":16})"));
        ASSERT_NO_FATAL_FAILURE(Call("asset_make", R"({"kind":"square","name":"rock","color":"#808080","size":16})"));
        ASSERT_NO_FATAL_FAILURE(Call("terrain_paint", Format(R"({{"path":"assets/terrain/ground_weights.png","heightMap":"assets/terrain/ground.r16",{},"resolution":64,
            "rules":[{{"layer":1,"where":"slope","from":20,"to":35}}]}})",
                                                             kTile)));
        ASSERT_NO_FATAL_FAILURE(Call("doc_open", Format(R"({{"path":"{}","create":"material","of":"Terrain"}})", kMaterialPath)));
        ASSERT_NO_FATAL_FAILURE(PutTexture("weightMap", "assets/terrain/ground_weights.png"));
        constexpr StringView kRepeat = R"(,"wrapU":"Repeat","wrapV":"Repeat")";
        ASSERT_NO_FATAL_FAILURE(PutTexture("layer0", "assets/textures/grass.png", kRepeat));
        ASSERT_NO_FATAL_FAILURE(PutTexture("layer1", "assets/textures/rock.png", kRepeat));
        ASSERT_NO_FATAL_FAILURE(PutTexture("layer2", "assets/textures/grass.png", kRepeat));
        ASSERT_NO_FATAL_FAILURE(PutTexture("layer3", "assets/textures/rock.png", kRepeat));
        ASSERT_NO_FATAL_FAILURE(Call("doc_save", Format(R"({{"document":"{}"}})", kDocument)));

        ASSERT_NO_FATAL_FAILURE(Call("scene_add_node", Format(R"({{"name":"Ground","components":[{{"type":"TransformComponent"}},
            {{"type":"TerrainComponent","heightMap":"assets/terrain/ground.r16","size":{{"x":16,"y":16}},"minHeight":0,"maxHeight":10,"material":{{"materialPath":"{}"}}}},
            {{"type":"RigidBodyComponent","bodyType":"Static"}},{{"type":"TerrainColliderComponent"}}]}})",
                                                              kMaterialPath)));
        ASSERT_NO_FATAL_FAILURE(Call("scene_add_node", Format(R"({{"name":"Hero","components":[{{"type":"TransformComponent","x":{},"y":8,"z":{}}},
            {{"type":"CharacterControllerComponent"}},{{"type":"CapsuleColliderComponent","radius":0.3,"height":1.8}}]}})",
                                                              kSite.x, kSite.y)));
        Step(5 * kStepsPerSecond);

        const float ground = Require(FindTerrainHeight(Main(), kSite.x, kSite.y));
        EXPECT_NEAR(ground, kSiteHeight, 0.01f);
        // The capsule of 1.8 m has its node in its middle
        EXPECT_NEAR(Require(Node("Hero").FindTransform()).GetPosition().y, ground + 0.9f, 0.05f);

        const ResourceHandle<MaterialResource> material = CoreManager::GetResourceManager().Load<MaterialResource>(kMaterialPath);
        ASSERT_TRUE(material);
        const MaterialAsset& asset = material->GetAsset();
        EXPECT_EQ(asset.shader, "Terrain"_intern);
        ASSERT_EQ(asset.textures.size(), 5u);
        for (const MaterialTexture& texture : asset.textures) {
            const TextureWrap wrap = texture.name == "weightMap"_intern ? TextureWrap::Clamp : TextureWrap::Repeat;
            EXPECT_EQ(texture.wrapU, wrap) << texture.name.CStr();
            EXPECT_EQ(texture.wrapV, wrap) << texture.name.CStr();
            EXPECT_TRUE(IsFile(_dir / texture.texturePath.ToStringView())) << texture.name.CStr();
        }
    }

}  // namespace BECore::Tests
