#include <Apps/AppsConfig.h>
#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Values/ValueLinkScope.h>
#include <Common/ConfigFilesCheck.h>
#include <Common/ContentFilesCheck.h>
#include <tests/DemoSceneFixture.h>

#if BE_WITH_EDITOR
#include <Widgets/EditorLayout/IconTable.h>
#endif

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
            {"AppsConfig", [](IDeserializer& d) { AppsConfig{}.Deserialize(d); }},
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
        const Vector<BECore::Tests::HandReadConfig> byHand{{"UIStrings", "UIStrings::LoadFromXml reads it, DemoTutorialTest loads it"}};
        BECore::Tests::ExpectConfigFilesClean(DemoRoot() / "config", readers, byHand);
    }

#if BE_WITH_EDITOR
    TEST_F(DemoContentTest, EveryIconAComponentNamesIsARowOfTheEditorsTable) {
        for (const ClassMeta& meta : AbstractFactory<IComponent>::GetInstance().GetRegisteredTypes()) {
            if (!meta.icon.empty()) {
                EXPECT_NE(FindIcon(meta.icon), nullptr) << meta.typeName.data() << " names '" << meta.icon.data() << "'";
            }
        }
    }
#endif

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

    TEST_F(DemoContentTest, EveryTextureOfTheLibraryIsAFileOfTheDemoOrTheEngine) {
        TextureLibrary library;
        LoadSpriteLibrary(library);
        ASSERT_FALSE(library.GetAll().empty());
        for (const SpriteEntry& entry : library.GetAll()) {
            // The engine's assets/ stay mounted under the demo's: the puppet's picture is the engine's and is not copied
            const bool found = BECore::Tests::IsFile(DemoRoot() / entry.texturePath.ToStringView()) || BECore::Tests::IsFile(Path(BagiContentRoots::kEngine) / entry.texturePath.ToStringView());
            EXPECT_TRUE(found) << entry.name.CStr() << ": " << entry.texturePath.CStr();
        }
    }

    TEST_F(DemoContentTest, EverySpriteOfThePuppetSkeletonIsInTheLibrary) {
        XmlDeserializer deserializer;
        const Path file = Path(BagiContentRoots::kEngine) / "assets" / "skeleton" / "puppet.skeleton.xml";
        ASSERT_TRUE(deserializer.LoadFromFile(file)) << file.CStr();
        const auto skeleton = ReadSkeletonData(deserializer);
        ASSERT_TRUE(skeleton.has_value()) << skeleton.error().c_str();
        TextureLibrary library;
        LoadSpriteLibrary(library);

        size_t attachments = 0;
        for (const SkeletonSkin& skin : skeleton->skins) {
            for (const SkeletonSkinEntry& entry : skin.entries) {
                ++attachments;
                EXPECT_NE(library.GetSprite(entry.attachment.sprite), nullptr) << entry.attachment.sprite.CStr();
            }
        }
        ASSERT_GT(attachments, 0u);
    }

}  // namespace BECore::Demo::Tests
