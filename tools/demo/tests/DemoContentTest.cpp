#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Values/ValueLinkScope.h>
#include <Common/ConfigFilesCheck.h>
#include <Common/ContentFilesCheck.h>
#include <Games/GamesConfig.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        void CollectSpriteIds(const SceneNode& node, Vector<PoolString>& ids) {
            if (auto sprite = node.GetComponent<SpriteRendererComponent>(); sprite && !sprite->_spriteId.Empty()) {
                ids.push_back(sprite->_spriteId);
            }
            if (auto emitter = node.GetComponent<ParticleEmitterComponent>(); emitter && !emitter->_effect.spriteId.Empty()) {
                ids.push_back(emitter->_effect.spriteId);
            }
            for (const auto& child : node.GetChildren()) {
                CollectSpriteIds(*child, ids);
            }
        }

    }  // namespace

    using DemoContentTest = DemoSceneFixture;

    TEST_F(DemoContentTest, TheContentFilesAreAtTheCurrentVersion) {
        BECore::Tests::ExpectContentFilesAtCurrentVersion(DemoRoot() / "config");
    }

    TEST_F(DemoContentTest, TheConfigsAreCleanUnderTheStrictMode) {
        // Reading the scene file loads the screen documents of its canvases, and the resource manager keeps a load that failed: with no mount the
        // cases that run after this one in the same process would find their screens empty
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount("assets"_intern, DemoRoot() / "assets"));
        const Vector<BECore::Tests::ConfigReader> readers{
            {"ApplicationConfig", [](IDeserializer& d) { ApplicationConfig{}.Deserialize(d); }},
            {"GamesConfig", [](IDeserializer& d) { GamesConfig{}.Deserialize(d); }},
            {"DemoBoardBindings",
             [](IDeserializer& d) {
                 const ValueLinkScope scope("DemoBoardBindings");
                 BindingsDocument{}.Deserialize(d);
             }},
            {"DemoBindings",
             [](IDeserializer& d) {
                 const ValueLinkScope scope("DemoBindings");
                 BindingsDocument{}.Deserialize(d);
             }},
            {"DemoTutorial",
             [](IDeserializer& d) {
                 const ValueLinkScope scope("DemoTutorial");
                 TutorialLibrary{}.Deserialize(d);
             }},
            {"SceneConfig", [](IDeserializer& d) { New<SceneManager>()->Deserialize(d); }},
            {"TextureLibrary", [](IDeserializer& d) { TextureLibrary{}.Load(d); }},
        };
        const Vector<BECore::Tests::HandReadConfig> byHand{{"UIStrings", "UIStrings::LoadFromXml reads it, DemoTutorialTest loads it"},
                                                           {"EditorConfig", "a type of the editor's widgets, which DemoTests does not link; ChatViewLayoutTest of BagiEngineTests reads it"}};
        BECore::Tests::ExpectConfigFilesClean(DemoRoot() / "config", readers, byHand);
    }

    TEST_F(DemoContentTest, EveryBindingsDocumentLinks) {
        const Vector<String> problems = CheckBindingsFolder(DemoRoot() / "config");

        EXPECT_TRUE(problems.empty()) << problems.front().c_str();
    }

    TEST_F(DemoContentTest, EverySpriteOfTheSceneIsInTheLibrary) {
        LoadScene();
        Vector<PoolString> ids;
        CollectSpriteIds(GetScene().GetRootNode(), ids);
        ASSERT_FALSE(ids.empty());
        for (const PoolString id : ids) {
            EXPECT_NE(CoreManager::GetTextureLibrary().GetSprite(id), nullptr) << id.CStr();
        }
    }

    TEST_F(DemoContentTest, EveryTextureOfTheLibraryIsAFileOfTheDemo) {
        TextureLibrary library;
        LoadSpriteLibrary(library);
        ASSERT_FALSE(library.GetAll().empty());
        for (const SpriteEntry& entry : library.GetAll()) {
            EXPECT_TRUE(BECore::Tests::IsFile(DemoRoot() / entry.texturePath.ToStringView())) << entry.name.CStr() << ": " << entry.texturePath.CStr();
        }
    }

}  // namespace BECore::Demo::Tests
