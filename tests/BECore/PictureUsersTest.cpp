#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/AssetInspector/PictureUsers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="byPath"/><node name="bySprite"/><node name="byPacked"/><node name="spriteOfAnother"/><node name="unknownSprite"/>
    <node name="disabled"/><node name="meshBody"/><node name="meshFace"/><node name="planeFace"/><node name="emitter"/>
  </nodes></scene>
</scenes></SceneManager>)";

        /// A component of @p TComponent added to the node @p name, its fields left to the case
        template <typename TComponent>
        TComponent& AddTo(Scene& scene, const char* name) {
            const IntrusivePtr<TComponent> component = New<TComponent>();
            Require(FindNodeBelow(scene.GetRootNode(), name)).AddComponent(component);
            return *component;
        }

        SpriteEntry MakeEntry(const char* name, const char* texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(texture);
            return entry;
        }

    }  // namespace

    class PictureUsersTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(PictureUsersTest, ANodeDrawsAPictureByItsSpriteWhenTheLibraryHasItAndByItsPathOtherwise) {
        const PoolString picture = "assets/users_board.png"_intern;
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("users_drawn", "assets/users_board.png"));
        SpriteEntry packed = MakeEntry("users_packed", "assets/users_atlas.png");
        packed.atlas = SpriteAtlasLink{};
        packed.atlas->name = "users_group"_intern;
        packed.atlas->source = SpriteSource{};
        packed.atlas->source->texturePath = picture;
        library.AddOrUpdate(std::move(packed));
        library.AddOrUpdate(MakeEntry("users_elsewhere", "assets/users_other.png"));

        XmlDeserializer scenes;
        ASSERT_TRUE(scenes.LoadFromString(kScenesXml));
        const IntrusivePtr<SceneManager> manager = New<SceneManager>();
        manager->Deserialize(scenes);
        ASSERT_FALSE(scenes.HasErrors());
        manager->Initialize();
        manager->SetActiveScene("Main"_intern);
        Scene& scene = Require(manager->GetActiveScene());
        AddTo<SpriteRendererComponent>(scene, "byPath")._texturePath = picture;
        AddTo<SpriteRendererComponent>(scene, "bySprite")._spriteId = "users_drawn"_intern;
        AddTo<SpriteRendererComponent>(scene, "byPacked")._spriteId = "users_packed"_intern;
        SpriteRendererComponent& overridden = AddTo<SpriteRendererComponent>(scene, "spriteOfAnother");
        overridden._spriteId = "users_elsewhere"_intern;
        overridden._texturePath = picture;
        SpriteRendererComponent& unknown = AddTo<SpriteRendererComponent>(scene, "unknownSprite");
        unknown._spriteId = "users_gone"_intern;
        unknown._texturePath = picture;
        SpriteRendererComponent& disabled = AddTo<SpriteRendererComponent>(scene, "disabled");
        disabled._texturePath = picture;
        disabled.SetEnabled(false);
        AddTo<MeshRendererComponent>(scene, "meshBody")._material.texturePath = picture;
        MeshRendererComponent& face = AddTo<MeshRendererComponent>(scene, "meshFace");
        face._faceMaterial = MeshRendererMaterial{};
        face._faceMaterial->spriteId = "users_drawn"_intern;
        MeshRendererComponent& plane = AddTo<MeshRendererComponent>(scene, "planeFace");
        plane._shape = MeshShape::Plane;
        plane._faceMaterial = face._faceMaterial;
        AddTo<ParticleEmitterComponent>(scene, "emitter")._effect.texturePath = picture;

        const auto names = [&](PoolString shown) {
            Vector<String> found;
            ForEachNodeDrawingPicture(scene.GetRootNode(), library, shown, [&found](SceneNode& node) { found.push_back(String(node.GetName().ToStringView())); });
            return found;
        };
        EXPECT_EQ(names(picture), (Vector<String>{"byPath", "bySprite", "byPacked", "unknownSprite", "meshBody", "meshFace", "emitter"}));
        EXPECT_EQ(names("assets/users_atlas.png"_intern), Vector<String>{"byPacked"});
        EXPECT_EQ(names("assets/users_none.png"_intern), Vector<String>{});
    }

}  // namespace BECore::Tests
