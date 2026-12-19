#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSheet = "assets/sprite_save_probe.png";
        const Rect kCell{64.0f, 32.0f, 16.0f, 8.0f};

        constexpr const char* kIdNode = R"(<node name="Icon"><components>
  <component type="SpriteRendererComponent" spriteId="SpriteSaveProbe"/>
</components></node>)";

        constexpr const char* kPathNode = R"(<node name="Icon"><components>
  <component type="SpriteRendererComponent" texturePath="assets/own.png"><srcRect x="1" y="2" w="3" h="4"/></component>
</components></node>)";

        // A node as an editor save of before wrote it: the id and, next to it, a path and a rect that the library has moved away from
        constexpr const char* kStaleNode = R"(<node name="Icon"><components>
  <component type="SpriteRendererComponent" spriteId="SpriteSaveProbe" texturePath="assets/old.png"><srcRect x="1" y="2" w="3" h="4"/></component>
</components></node>)";

        constexpr const char* kUnknownIdNode = R"(<node name="Icon"><components>
  <component type="SpriteRendererComponent" spriteId="SpriteSaveMissing" texturePath="assets/own.png"><srcRect x="1" y="2" w="3" h="4"/></component>
</components></node>)";

        // A child that holds an id and one that holds a path of its own
        constexpr const char* kHolderNode = R"(<node name="Holder"><children>
  <node name="Icon"><components><component type="SpriteRendererComponent" spriteId="SpriteSaveProbe"/></components></node>
  <node name="Own"><components><component type="SpriteRendererComponent" texturePath="assets/own.png"><srcRect x="1" y="2" w="3" h="4"/></component></components></node>
</children></node>)";

        PoolString ProbeSprite() {
            return "SpriteSaveProbe"_intern;
        }

        PoolString OtherSprite() {
            return "SpriteSaveOther"_intern;
        }

        void PutSprite(PoolString name, const Rect& cell) {
            SpriteEntry entry;
            entry.name = name;
            entry.texturePath = PoolString::Intern(kSheet);
            entry.srcRect = cell;
            CoreManager::GetTextureLibrary().AddOrUpdate(eastl::move(entry));
        }

        void PutProbeSprite(const Rect& cell) {
            PutSprite(ProbeSprite(), cell);
        }

        SpriteRendererComponent& SpriteOf(const SceneNode& node) {
            return Require(node.GetComponent<SpriteRendererComponent>());
        }

    }  // namespace

    /// A scene `Main` with one node, attached, so a sprite with an id has taken its path and rect from the library
    class SceneSpriteSaveTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            PutProbeSprite(kCell);
            _dir = TestTempDirectory("BagiSceneSpriteSaveTest");
            RemoveDirectory(_dir);
            WriteFile(_dir / "nodes" / "Icon.xml", kIdNode);
            WriteFile(_dir / "nodes" / "Own.xml", kPathNode);
            WriteFile(_dir / "nodes" / "Holder.xml", kHolderNode);
            _loader = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetTextureLibrary().Remove(ProbeSprite());
            CoreManager::GetTextureLibrary().Remove(OtherSprite());
            RemoveDirectory(_dir);
        }

        SceneNode& LoadNode(const char* nodeXml) {
            EXPECT_TRUE(_document.load_string(SceneConfigText(nodeXml).c_str()));
            _manager = LoadSceneManager(XmlNode{_document.document_element()}, _loader);
            _manager->Initialize();
            return Require(At(Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren(), 0));
        }

        String Reference(const SceneNode& node) {
            pugi::xml_document out;
            const pugi::xml_node nodesEl = out.append_child("nodes");
            String reason;
            EXPECT_TRUE(BuildNodeReference(node, _loader, nodesEl, reason)) << reason.c_str();
            return XmlText(nodesEl.first_child());
        }

        /// Saves the scene into the document it was loaded from, loads that again and gives the sprite of the loaded node
        SpriteRendererComponent& SaveAndReload() {
            Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
            EXPECT_TRUE(WriteSceneToConfig(_document.document_element(), scene, &_loader, &_notes));
            _manager = LoadSceneManager(XmlNode{_document.document_element()}, _loader);
            _manager->Initialize();
            return SpriteOf(Require(At(Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren(), 0)));
        }

        pugi::xml_node SavedSprite() const {
            return _document.document_element().child("scenes").child("scene").child("nodes").child("node").child("components").child("component");
        }

        Vector<String> _notes;
        Path _dir;
        NodeFileLoader _loader;
        pugi::xml_document _document;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneSpriteSaveTest, AnAttachedSpriteWithAnIdIsWrittenWithoutTheFieldsTheLibraryGave) {
        const SceneNode& node = LoadNode(kIdNode);
        const SpriteRendererComponent& sprite = SpriteOf(node);
        ASSERT_EQ(sprite._texturePath.ToStringView(), kSheet);
        ASSERT_EQ(sprite._srcRect.w, kCell.w);

        for (const bool skipDefaults : {true, false}) {
            pugi::xml_document inNode;
            AppendNodeElement(inNode, node, NodeWriteOptions{.skipDefaults = skipDefaults});
            pugi::xml_document alone;
            AppendComponentElement(alone, sprite, NodeWriteOptions{.skipDefaults = skipDefaults});

            const pugi::xml_node nodeComponent = inNode.child("node").child("components").child("component");
            for (const pugi::xml_node written : {nodeComponent, alone.child("component")}) {
                EXPECT_STREQ(written.attribute("spriteId").value(), "SpriteSaveProbe");
                EXPECT_FALSE(written.attribute("texturePath")) << XmlText(written).c_str();
                EXPECT_FALSE(written.child("srcRect")) << XmlText(written).c_str();
            }
        }
    }

    TEST_F(SceneSpriteSaveTest, ASpriteWithoutAnIdKeepsItsPathAndRect) {
        const SceneNode& node = LoadNode(kPathNode);

        pugi::xml_document out;
        AppendNodeElement(out, node, NodeWriteOptions{.skipDefaults = true});

        const pugi::xml_node written = out.child("node").child("components").child("component");
        EXPECT_STREQ(written.attribute("texturePath").value(), "assets/own.png");
        EXPECT_EQ(written.child("srcRect").attribute("h").as_int(), 4) << XmlText(written).c_str();
    }

    TEST_F(SceneSpriteSaveTest, AnInstanceOfANodeFileWithASpriteIdIsABareReference) {
        const SceneNode& node = LoadNode(R"(<node ref="nodes/Icon"/>)");
        ASSERT_EQ(SpriteOf(node)._texturePath.ToStringView(), kSheet);

        EXPECT_EQ(Reference(node), R"(<node ref="nodes/Icon"/>)");
    }

    TEST_F(SceneSpriteSaveTest, AnIdGivenToAnInstanceIsItsOnlyOverride) {
        const SceneNode& node = LoadNode(R"(<node ref="nodes/Own"/>)");
        SpriteRendererComponent& sprite = SpriteOf(node);
        sprite._spriteId = ProbeSprite();
        sprite.ReloadTexture();

        EXPECT_EQ(Reference(node), R"(<node ref="nodes/Own"><components><component type="SpriteRendererComponent" spriteId="SpriteSaveProbe"/></components></node>)");
    }

    TEST_F(SceneSpriteSaveTest, TheSpriteOfAChildIsComparedByTheFieldsTheLiveOneSaves) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Holder"/>)");
        EXPECT_EQ(Reference(node), R"(<node ref="nodes/Holder"/>)");

        SpriteRendererComponent& sprite = SpriteOf(Require(FindNodeBelow(node, "Own")));
        sprite._spriteId = ProbeSprite();
        sprite.ReloadTexture();

        EXPECT_EQ(Reference(node), R"(<node ref="nodes/Holder"><patch-set at-path="children[Own].components[type=SpriteRendererComponent]" spriteId="SpriteSaveProbe"/></node>)");
    }

    TEST_F(SceneSpriteSaveTest, ADuplicateAndASaveKeepThePathAndTheRectOfAnIdTheLibraryLacks) {
        const SceneNode& node = LoadNode(kUnknownIdNode);
        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));

        const IntrusivePtr<SceneNode> copy = scene.DuplicateNode(node);
        const SpriteRendererComponent& duplicate = SpriteOf(Require(copy));
        EXPECT_EQ(duplicate._texturePath.ToStringView(), "assets/own.png");
        EXPECT_EQ(duplicate._srcRect.w, 3.0f);

        const SpriteRendererComponent& reloaded = SaveAndReload();
        EXPECT_EQ(reloaded._texturePath.ToStringView(), "assets/own.png");
        EXPECT_EQ(reloaded._srcRect.w, 3.0f);
    }

    TEST_F(SceneSpriteSaveTest, ADuplicateTakesWhatTheLibraryGivesForTheId) {
        const SceneNode& node = LoadNode(kIdNode);
        const Rect moved{0.0f, 0.0f, 4.0f, 4.0f};
        PutProbeSprite(moved);

        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
        const IntrusivePtr<SceneNode> copy = scene.DuplicateNode(node);

        const SpriteRendererComponent& sprite = SpriteOf(Require(copy));
        EXPECT_EQ(sprite._spriteId, ProbeSprite());
        EXPECT_EQ(sprite._texturePath.ToStringView(), kSheet);
        EXPECT_EQ(sprite._srcRect.w, moved.w);
    }

    TEST_F(SceneSpriteSaveTest, AnotherIdOnAnElementWithLibraryFieldsLoadsWhatTheNewIdGives) {
        const Rect other{0.0f, 0.0f, 4.0f, 4.0f};
        PutSprite(OtherSprite(), other);
        SpriteOf(LoadNode(kStaleNode))._spriteId = OtherSprite();

        const SpriteRendererComponent& loaded = SaveAndReload();

        EXPECT_EQ(loaded._spriteId, OtherSprite());
        EXPECT_EQ(loaded._texturePath.ToStringView(), kSheet);
        EXPECT_EQ(loaded._srcRect.w, other.w);
        EXPECT_TRUE(_notes.empty());
    }

    TEST_F(SceneSpriteSaveTest, AClearedIdIsSavedWithThePathAndRectTheSpriteHolds) {
        SpriteOf(LoadNode(kStaleNode))._spriteId = {};

        const SpriteRendererComponent& loaded = SaveAndReload();

        EXPECT_FALSE(SavedSprite().attribute("spriteId"));
        EXPECT_STREQ(SavedSprite().attribute("texturePath").value(), kSheet);
        EXPECT_EQ(loaded._srcRect.w, kCell.w);
        EXPECT_TRUE(_notes.empty());
    }

    TEST_F(SceneSpriteSaveTest, AnElementThatWouldLoadAsAnotherSceneIsRewrittenWholeWithANote) {
        // The sprite takes the whole texture, which a save does not write: the stale rect of the element would come back with the cleared id
        PutProbeSprite(Rect{});
        SpriteOf(LoadNode(kStaleNode))._spriteId = {};

        const SpriteRendererComponent& loaded = SaveAndReload();

        EXPECT_FALSE(SavedSprite().child("srcRect"));
        EXPECT_EQ(loaded._srcRect.w, 0.0f);
        ASSERT_EQ(_notes.size(), 1u);
        EXPECT_NE(_notes[0].find("rewritten whole"), String::npos) << _notes[0].c_str();
    }

}  // namespace BECore::Tests
