#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/ShaderTestSupport.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIImageComponent.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kFlash = "assets/materials/SpriteFlash.material.xml";

        constexpr const char* kElements = R"(
  <elements>
    <element type="UIElement" name="Flashing" x="10" y="10" width="48" height="48">
      <components><component type="UIImageComponent" sprite="TestIcon" tint="255,0,0,255"><material materialPath="assets/materials/SpriteFlash.material.xml" x="0.5"/></component></components>
    </element>
    <element type="UIElement" name="Plain" x="100" y="10" width="48" height="48">
      <components><component type="UIImageComponent" sprite="TestIcon"/></components>
    </element>
  </elements>)";

    }  // namespace

    class UIImageMaterialTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            _renderer->canDrawMaterials = true;
            const String scene = Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
<component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">{}</component>
</components></node></nodes></scene></scenes></SceneManager>)",
                                        kElements);
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene));
            ASSERT_TRUE(_canvas);
            _icon = MakeTexture(*_renderer, 4, 4);
            for (const char* name : {"Flashing", "Plain"}) {
                Image(name).GetSprite().SetTexture(_icon);
            }
        }

        void TearDown() override {
            _icon.Reset();
            UISceneFixture::TearDown();
            CoreManager::GetResourceManager().Evict(kFlash);
        }

        UIImageComponent& Image(const char* name) {
            return Require(El(name).GetComponent<UIImageComponent>());
        }

        void Frame() {
            _renderer->ClearCalls();
            Draw();
        }

        /// The draws of the two pictures, in order: the one with the material is drawn as geometry
        Vector<DrawCall> Pictures() const {
            Vector<DrawCall> found;
            for (const DrawCall& call : _renderer->calls) {
                if (call.texture == _icon.Get()) {
                    found.push_back(call);
                }
            }
            return found;
        }

        IntrusivePtr<ITexture> _icon;
    };

    TEST_F(UIImageMaterialTest, ThePictureIsDrawnWithItsMaterialValuesAndTintAndItsNeighbourWithout) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        Frame();

        const Vector<DrawCall> pictures = Pictures();
        ASSERT_EQ(pictures.size(), 2u);
        EXPECT_EQ(pictures[0].material, Image("Flashing").material.GetResource());
        ASSERT_NE(pictures[0].material, nullptr);
        EXPECT_EQ(At(pictures[0].data, 0).values.x, 0.5f);
        EXPECT_EQ(pictures[0].color.r, 255);
        EXPECT_EQ(pictures[0].color.g, 0) << "the tint still applies";
        EXPECT_EQ(pictures[1].kind, DrawKind::Texture);
        EXPECT_EQ(pictures[1].material, nullptr);
    }

    TEST_F(UIImageMaterialTest, AWrittenPathIsTakenAtTheNextDraw) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        Frame();
        Image("Flashing").material.materialPath = PoolString{};
        Image("Plain").material.materialPath = PoolString::Intern(kFlash);
        Frame();

        const Vector<DrawCall> pictures = Pictures();
        ASSERT_EQ(pictures.size(), 2u);
        EXPECT_EQ(pictures[0].material, nullptr);
        EXPECT_EQ(pictures[1].material, Image("Plain").material.GetResource());
        EXPECT_NE(pictures[1].material, nullptr);
    }

    TEST_F(UIImageMaterialTest, AWarmFrameAllocatesNothing) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        constexpr int kWarmFrames = 4;
        for (int i = 0; i < kWarmFrames; ++i) {
            Frame();
        }
        ExpectNoAllocations([&] {
            Image("Flashing").material.x += 0.125f;
            Frame();
        });
    }

    TEST_F(UIImageMaterialTest, AScreenFileTakesAMaterialThroughASaveAndALoad) {
        constexpr StringView kScreenPath = "assets/ui/hud.ui.xml";
        const TestTempFolder temp{"BagiEngineUIImageMaterialTest"};
        const Path file = Path(temp.PathOf("assets/ui/hud.ui.xml").c_str());
        WriteFile(file, R"(<ui><elements><element type="UIElement" name="Icon"><components><component type="UIImageComponent" sprite="TestIcon"/></components></element></elements></ui>)");
        FileSystem fileSystem;
        fileSystem.AddContentRoot(Path(temp.PathOf("").c_str()));
        fileSystem.Initialize();
        const auto address = [](StringView path) {
            ContentAddress at;
            at.path = String(path);
            return at;
        };

        UIFileDocument written(fileSystem, PoolString::Intern(kScreenPath));
        ASSERT_TRUE(written.Set(address("elements[0].components[0].material.materialPath"), PropertyValue(std::in_place_type<String>, String(kFlash))));
        ASSERT_TRUE(written.Set(address("elements[0].components[0].material.x"), PropertyValue(std::in_place_type<double>, 0.5)));
        ASSERT_TRUE(written.Save());

        UIFileDocument read(fileSystem, PoolString::Intern(kScreenPath));
        const auto path = read.Get(address("elements[0].components[0].material.materialPath"));
        const auto value = read.Get(address("elements[0].components[0].material.x"));
        ASSERT_TRUE(path && value) << ReadFile(file).c_str();
        EXPECT_TRUE(*path == PropertyValue(std::in_place_type<String>, String(kFlash))) << ReadFile(file).c_str();
        EXPECT_TRUE(*value == PropertyValue(std::in_place_type<double>, 0.5)) << ReadFile(file).c_str();
    }

}  // namespace BECore::Tests
