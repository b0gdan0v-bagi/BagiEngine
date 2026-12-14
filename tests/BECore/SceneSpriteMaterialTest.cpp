#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kFlash = "assets/materials/SpriteFlash.material.xml";
        constexpr const char* kGray = "assets/materials/SpriteGrayscale.material.xml";

        // Two sprites of the flash material with a value each, one of another material and one without
        constexpr const char* kNodes = R"(
<node name="First"><components>
  <component type="TransformComponent" x="0" y="0"/>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"><material materialPath="assets/materials/SpriteFlash.material.xml" x="0.25"/></component>
</components></node>
<node name="Second"><components>
  <component type="TransformComponent" x="20" y="0"/>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"><material materialPath="assets/materials/SpriteFlash.material.xml" x="0.5"/></component>
</components></node>
<node name="Other"><components>
  <component type="TransformComponent" x="40" y="0"/>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"><material materialPath="assets/materials/SpriteGrayscale.material.xml"/></component>
</components></node>
<node name="Plain"><components>
  <component type="TransformComponent" x="60" y="0"/>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"/>
</components></node>)";

        constexpr const char* kFlashNode = R"(<node name="Flash"><components>
  <component type="TransformComponent"/>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"><material materialPath="assets/materials/SpriteFlash.material.xml" x="0.5"/></component>
</components></node>)";

    }  // namespace

    class SceneSpriteMaterialTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->canDrawMaterials = true;
            _renderer->SetBatchingEnabled(true);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _dir = TestTempDirectory("BagiSceneSpriteMaterialTest");
            RemoveDirectory(_dir);
            WriteFile(_dir / "nodes" / "Flash.xml", kFlashNode);
            _loader = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            _manager.Reset();
            _texture.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().Evict(kFlash);
            CoreManager::GetResourceManager().Evict(kGray);
            RemoveDirectory(_dir);
        }

        /// The scene `Main` of @p nodes; every sprite gets one shared texture, so that only its material can break a batch
        void Load(const char* nodes) {
            ASSERT_TRUE(_document.load_string(SceneConfigText(nodes).c_str()));
            Reload();
        }

        void Reload() {
            _manager = LoadSceneManager(XmlNode{_document.document_element()}, _loader);
            _manager->Initialize();
            _texture = MakeTexture(*_renderer, 4, 4);
            for (const auto& node : GetScene().GetRootNode().GetChildren()) {
                SpriteOf(node->GetName().CStr()).SetTexture(_texture);
            }
        }

        Scene& GetScene() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        SpriteRendererComponent& SpriteOf(StringView name) {
            return Require(Node(name).GetComponent<SpriteRendererComponent>());
        }

        void Draw() {
            _renderer->ClearCalls();
            GetScene().Draw();
        }

        /// The values of the first vertex of the only draw of the last Draw()
        Vec4 DrawnValues() const {
            const DrawCall& call = At(_renderer->calls, 0);
            return At(call.data, 0).values;
        }

        void SaveAndReload() {
            ASSERT_TRUE(WriteSceneToConfig(_document.document_element(), GetScene(), &_loader, &_notes));
            Reload();
        }

        pugi::xml_node SavedSprite(const char* node) const {
            const pugi::xml_node nodes = _document.document_element().child("scenes").child("scene").child("nodes");
            return nodes.find_child_by_attribute("node", "name", node).child("components").find_child_by_attribute("component", "type", "SpriteRendererComponent");
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<ITexture> _texture;
        IntrusivePtr<SceneManager> _manager;
        pugi::xml_document _document;
        NodeFileLoader _loader;
        Vector<String> _notes;
        Path _dir;
    };

    TEST_F(SceneSpriteMaterialTest, SpritesOfOneMaterialAreOneBatchAndAnotherMaterialIsCounted) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_NO_FATAL_FAILURE(Load(kNodes));
        Draw();

        ASSERT_EQ(_renderer->calls.size(), 3u);
        const DrawCall& flash = _renderer->calls[0];
        EXPECT_EQ(flash.material, SpriteOf("First")._material.GetResource());
        ASSERT_EQ(flash.quads, 2u);
        EXPECT_EQ(At(flash.data, 0).values.x, 0.25f);
        EXPECT_EQ(Back(flash.data).values.x, 0.5f);
        EXPECT_EQ(_renderer->calls[1].material, SpriteOf("Other")._material.GetResource());
        EXPECT_EQ(_renderer->calls[2].material, nullptr) << "the sprite after it does not inherit the material";

        const RenderCounters counters = _renderer->TakeRenderCounters();
        EXPECT_EQ(counters.batchBreaks[static_cast<size_t>(BatchBreak::Material)], 2u);
    }

    TEST_F(SceneSpriteMaterialTest, AShearedSpriteIsDrawnWithItsMaterial) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        constexpr const char* kSheared = R"(<node name="Stretched"><components>
  <component type="TransformComponent" scaleX="2"/>
</components><children><node name="Turned"><components>
  <component type="TransformComponent"><rotation z="0.38268343" w="0.92387953"/></component>
  <component type="RectComponent" width="10" height="10"/>
  <component type="SpriteRendererComponent"><material materialPath="assets/materials/SpriteFlash.material.xml" x="0.75"/></component>
</components></node></children></node>)";
        ASSERT_TRUE(_document.load_string(SceneConfigText(kSheared).c_str()));
        _manager = LoadSceneManager(XmlNode{_document.document_element()}, _loader);
        _manager->Initialize();
        _texture = MakeTexture(*_renderer, 4, 4);
        SpriteOf("Turned").SetTexture(_texture);
        Draw();

        ASSERT_EQ(_renderer->calls.size(), 1u);
        EXPECT_EQ(_renderer->calls[0].material, SpriteOf("Turned")._material.GetResource());
        EXPECT_EQ(DrawnValues().x, 0.75f);
    }

    TEST_F(SceneSpriteMaterialTest, AClipTrackMovesAValueOfTheSprite) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_NO_FATAL_FAILURE(Load(kFlashNode));
        TweenManager tweens;
        ClipBindReport report;
        const auto handle = PlayClip(tweens, Node("Flash"), ClipOf({FloatTrack("component/SpriteRendererComponent/material.x", {Key(0.0f, 0.0f), Key(1.0f, 1.0f)})}), {}, &report);

        tweens.Advance(0.25f);
        Draw();

        EXPECT_EQ(report.skipped, 0u);
        EXPECT_EQ(DrawnValues().x, 0.25f);
    }

    TEST_F(SceneSpriteMaterialTest, AWrittenPathTakesTheNewMaterial) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_NO_FATAL_FAILURE(Load(kFlashNode));
        SpriteRendererComponent& sprite = SpriteOf("Flash");

        sprite._material.materialPath = PoolString::Intern(kGray);
        sprite.OnPropertyWritten("material");
        Draw();
        EXPECT_EQ(At(_renderer->calls, 0).material, CoreManager::GetResourceManager().Load<MaterialResource>(kGray).Get());

        // As the inspector says it: no field name
        sprite._material.materialPath = PoolString{};
        sprite.OnPropertyWritten({});
        Draw();
        EXPECT_EQ(At(_renderer->calls, 0).material, nullptr);
    }

    TEST_F(SceneSpriteMaterialTest, ASaveKeepsTheMaterialAndASpriteWithoutOneWritesNone) {
        ASSERT_NO_FATAL_FAILURE(Load(kNodes));
        SpriteOf("First")._material.y = 2.0f;
        SpriteOf("Other")._material = {};
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        const SpriteMaterial& first = SpriteOf("First")._material;
        EXPECT_EQ(first.materialPath.ToStringView(), kFlash);
        EXPECT_EQ(first.x, 0.25f);
        EXPECT_EQ(first.y, 2.0f);
        EXPECT_TRUE(SpriteOf("Other")._material.materialPath.Empty()) << "a cleared material stays cleared";
        EXPECT_FALSE(SavedSprite("Plain").child("material"));
    }

    TEST_F(SceneSpriteMaterialTest, AnInstanceThatClearsTheMaterialOfItsNodeFileStaysWithoutOne) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Flash"/>)"));
        SpriteOf("Flash")._material = {};
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        const pugi::xml_node saved = _document.document_element().child("scenes").child("scene").child("nodes").child("node");
        EXPECT_STREQ(saved.attribute("ref").value(), "nodes/Flash") << "the link to the node file is kept";
        EXPECT_TRUE(SpriteOf("Flash")._material.materialPath.Empty());
    }

    TEST_F(SceneSpriteMaterialTest, AWarmFrameWithAnAnimatedValueAllocatesNothing) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_NO_FATAL_FAILURE(Load(kNodes));
        TweenManager tweens;
        const auto handle = PlayClip(tweens, Node("First"), ClipOf({FloatTrack("component/SpriteRendererComponent/material.x", {Key(0.0f, 0.0f), Key(1.0f, 1.0f)})}));
        const auto frame = [&] {
            tweens.Advance(1.0f / 64.0f);
            Draw();
        };
        constexpr int kWarmFrames = 4;
        for (int i = 0; i < kWarmFrames; ++i) {
            frame();
        }
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
