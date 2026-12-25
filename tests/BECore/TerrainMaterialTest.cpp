#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/Material/MaterialEdits.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kEnvironmentWidth = 4;
        constexpr uint32_t kEnvironmentHeight = 2;

        Vector<PoolString> TextureNamesOf(const ShaderReflection& reflection) {
            Vector<PoolString> names;
            for (const String& name : reflection.textureNames) {
                names.push_back(PoolString::Intern(name));
            }
            return names;
        }

    }  // namespace

    class TerrainMaterialTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(TerrainMaterialTest, TheStockFamilyBindsTheEnvironmentOfTheSceneWithAndWithoutAShadow) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        RecordingRenderer renderer;
        const IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        renderer.SetGpuDevice(device);
        const Vector<uint16_t> texels((kEnvironmentWidth * kEnvironmentHeight) * kHdrImageComponents, 0);
        const IntrusivePtr<ITexture> sky = renderer.CreateHdrTexture({kEnvironmentWidth, kEnvironmentHeight, 1, texels});
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        MaterialAsset asset;
        asset.shader = "Terrain"_intern;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("terrain.material.xml"_intern, std::move(asset));
        Material surface;
        material->Apply(surface);
        Scene3D scene;
        scene.instances.push_back(MeshInstance{cube.Get(), surface, Mat4::Identity()});
        Renderer3D renderer3D;

        for (const bool shadowed : {false, true}) {
            for (const bool hasSky : {false, true}) {
                SCOPED_TRACE(Format("shadowed {}, sky {}", shadowed, hasSky).c_str());
                scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : Optional<DirectionalShadow>();
                scene.environment.reset();
                if (hasSky) {
                    scene.environment = Environment3D{.specular = sky, .showSky = false};
                }
                device->draws.clear();

                ASSERT_TRUE(renderer3D.Render(renderer, scene, PassDesc{}).has_value());

                ASSERT_TRUE(device->errors.empty()) << device->errors.front().c_str();
                const RecordedDraw& lit = Back(device->draws);
                const PoolString shader = lit.pipeline->GetDesc().shader;
                EXPECT_EQ(shader.ToStringView(), shadowed ? StringView("TerrainShadowed") : StringView("Terrain"));
                const Vector<PoolString> names = TextureNamesOf(Require(CoreManager::GetShaderLibrary().Resolve(shader)).reflection);
                const auto slot = static_cast<size_t>(eastl::find(names.begin(), names.end(), "environmentMap"_intern) - names.begin());
                ASSERT_LT(slot, names.size());
                if (hasSky) {
                    EXPECT_EQ(lit.textures[slot], sky.Get());
                } else {
                    ASSERT_NE(lit.textures[slot], nullptr) << "a white texture stands in";
                    EXPECT_NE(lit.textures[slot], sky.Get());
                }
            }
        }
    }

    TEST_F(TerrainMaterialTest, TheStockFamilyTakesTheAmbientOcclusionOfTheScene) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        RecordingRenderer renderer;
        const IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        renderer.SetGpuDevice(device);
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        MaterialAsset asset;
        asset.shader = "Terrain"_intern;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("ground.material.xml"_intern, std::move(asset));
        Material surface;
        material->Apply(surface);
        Scene3D scene;
        scene.instances.push_back(MeshInstance{cube.Get(), surface, Mat4::Identity()});
        scene.ambientOcclusion.strength = 1.0f;
        Renderer3D renderer3D;

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "plain");
            scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : Optional<DirectionalShadow>();
            device->draws.clear();

            ASSERT_TRUE(renderer3D.Render(renderer, scene, PassDesc{}).has_value());

            ASSERT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            const RecordedDraw& lit = Back(device->draws);
            const Vector<PoolString> names = TextureNamesOf(Require(CoreManager::GetShaderLibrary().Resolve(lit.pipeline->GetDesc().shader)).reflection);
            const auto slot = static_cast<size_t>(eastl::find(names.begin(), names.end(), "ambientOcclusionMap"_intern) - names.begin());
            ASSERT_LT(slot, names.size());
            EXPECT_NE(lit.targetTextures[slot], nullptr) << "the result of the occlusion passes";
        }
    }

    TEST_F(TerrainMaterialTest, TheEditorOffersNoTextureThatTheSceneFills) {
        ShaderReflection shader;
        shader.textureNames = {"weightMap", "shadowMap", "environmentMap", "ambientOcclusionMap"};

        const Vector<MaterialEdits::TextureRow> rows = MaterialEdits::ListTextures(MaterialAsset{}, &shader);

        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows.front().item.name, "weightMap"_intern);
    }

}  // namespace BECore::Tests
