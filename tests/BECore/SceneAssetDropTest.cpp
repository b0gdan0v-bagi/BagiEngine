#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Text/TextComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneXml = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes/></scene></scenes></SceneManager>)";
        constexpr const char* kBoxFile = R"(<node name="Box"><components>
  <component type="TransformComponent" x="7" y="8"/>
  <component type="RectComponent" width="40" height="20"/>
</components></node>)";
        constexpr const char* kStretchedFile = R"(<node name="Stretched"><components>
  <component type="TransformComponent" x="7" y="8" scaleX="3" scaleY="-2"><rotation x="0" y="0" z="0.25881905" w="0.9659258"/></component>
  <component type="RectComponent" width="40" height="20" pivotX="0.25" pivotY="1"/>
</components></node>)";
        constexpr const char* kMarkerFile = R"(<node name="Marker"><components><component type="TransformComponent" x="7" y="8" scaleX="3"/></components></node>)";
        constexpr const char* kSoundOnlyFile = R"(<node name="Ambience"><components><component type="AudioSourceComponent"/></components></node>)";
        constexpr Vec2 kAt{300.0f, 200.0f};
        constexpr Vec2 kPicture{64.0f, 32.0f};

        /// A node file's text of @p levels nodes one inside another, with @p inside below the deepest
        String NodeChain(size_t levels, StringView inside = {}) {
            String chain(inside);
            for (size_t level = 0; level < levels; ++level) {
                chain = Format(R"(<node name="Link"><children>{}</children></node>)", chain);
            }
            return chain;
        }

        SceneAssetDrop DropOf(AssetKind kind, PoolString path) {
            return SceneAssetDrop{kind, path, kAt, kind == AssetKind::Texture ? kPicture : Vec2{}};
        }

        void ExpectCentred(const SceneNode& node) {
            const Optional<NodeBox> box = FindNodeBox(node);
            ASSERT_TRUE(box);
            const Rect& rect = box->GetUprightRect();
            EXPECT_FLOAT_EQ(rect.x + rect.w * 0.5f, kAt.x);
            EXPECT_FLOAT_EQ(rect.y + rect.h * 0.5f, kAt.y);
        }

        void ExpectComponents(const SceneNode& node, std::initializer_list<StringView> types) {
            const auto& components = node.GetComponents();
            ASSERT_EQ(components.size(), types.size()) << node.GetName().CStr();
            size_t index = 0;
            for (const StringView type : types) {
                EXPECT_EQ(components[index++]->GetTypeMeta().typeName, type) << node.GetName().CStr();
            }
        }

    }  // namespace

    /// An empty scene and a folder of node files that stands for the `config` mount
    class SceneAssetDropTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("scene_asset_drop");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "nodes" / "Box.xml", kBoxFile);
            WriteFile(_dir / "nodes" / "Ambience.xml", kSoundOnlyFile);
            WriteFile(_dir / "nodes" / "Stretched.xml", kStretchedFile);
            WriteFile(_dir / "nodes" / "Marker.xml", kMarkerFile);
            _loader = MakeDirectoryNodeLoader(_dir);
            ASSERT_TRUE(_document.LoadFromString(kSceneXml));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            _manager->Initialize();
            _manager->SetActiveScene("Main"_intern);
        }

        void TearDown() override {
            _manager.Reset();
            _reloaded.Reset();
            RemoveDirectory(_dir);
        }

        Scene& Main(const IntrusivePtr<SceneManager>& manager) const {
            return *manager->GetSceneByName("Main"_intern);
        }

        std::expected<SceneNode*, String> Add(const SceneAssetDrop& drop) {
            return AddSceneNodeOfAsset(Main(_manager), drop, _loader);
        }

        size_t NodeCount() const {
            return Main(_manager).GetRootNode().GetChildren().size();
        }

        /// Writes the scene as the editor's Save does and loads the file the way a game does, node files included
        void SaveAndReload() {
            Vector<String> notes;
            ASSERT_TRUE(WriteSceneToConfig(_document.GetRoot().GetPugiNode(), Main(_manager), &_loader, &notes));
            EXPECT_TRUE(notes.empty());
            ASSERT_TRUE(_document.SaveToFile(_dir / "SceneConfig.xml"));
            ASSERT_TRUE(_saved.LoadFromFile(_dir / "SceneConfig.xml"));
            _reloaded = LoadSceneManager(_saved.GetRoot(), _loader);
            _reloaded->Initialize();
        }

        Path _dir;
        NodeFileLoader _loader;
        XmlDocument _document;
        XmlDocument _saved;
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneManager> _reloaded;
    };

    TEST_F(SceneAssetDropTest, ADroppedPictureBecomesASpriteOfItsSizeThatSurvivesASave) {
        const auto added = Add(DropOf(AssetKind::Texture, "assets/pieces/drop_probe_rook.png"_intern));
        ASSERT_TRUE(added) << added.error().c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectCentred(**added));

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        const auto& nodes = Main(_reloaded).GetRootNode().GetChildren();
        ASSERT_EQ(nodes.size(), 1u);
        EXPECT_EQ(nodes[0]->GetName(), "drop_probe_rook"_intern);
        const Optional<Vec2> size = GetNodeSize(*nodes[0]);
        const IntrusivePtr<SpriteRendererComponent> sprite = nodes[0]->GetComponent<SpriteRendererComponent>();
        ASSERT_TRUE(size);
        ASSERT_TRUE(sprite);
        EXPECT_FLOAT_EQ(size->x, kPicture.x);
        EXPECT_FLOAT_EQ(size->y, kPicture.y);
        ExpectComponents(*nodes[0], {TransformComponent::GetStaticTypeName(), RectComponent::GetStaticTypeName(), SpriteRendererComponent::GetStaticTypeName()});
        EXPECT_EQ(sprite->_texturePath, "assets/pieces/drop_probe_rook.png"_intern);
        ASSERT_NO_FATAL_FAILURE(ExpectCentred(*nodes[0]));
    }

    TEST_F(SceneAssetDropTest, ASecondDropOfAFileGetsAFreeName) {
        const SceneAssetDrop drop = DropOf(AssetKind::Sound, "assets/drop_probe_click.wav"_intern);
        const auto first = Add(drop);
        const auto second = Add(drop);
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);
        EXPECT_NE((*first)->GetName(), (*second)->GetName());
        EXPECT_EQ(NodeCount(), 2u);
    }

    TEST_F(SceneAssetDropTest, ADroppedFontShowsItsNameAndADroppedSoundPlaysItsClip) {
        const auto font = Add(DropOf(AssetKind::Font, "assets/fonts/drop_probe_serif.ttf"_intern));
        const auto sound = Add(DropOf(AssetKind::Sound, "assets/drop_probe_click.wav"_intern));
        ASSERT_TRUE(font) << font.error().c_str();
        ASSERT_TRUE(sound) << sound.error().c_str();

        ASSERT_NO_FATAL_FAILURE(ExpectCentred(**font));
        ExpectComponents(**font, {TransformComponent::GetStaticTypeName(), RectComponent::GetStaticTypeName(), TextComponent::GetStaticTypeName()});
        ExpectComponents(**sound, {AudioSourceComponent::GetStaticTypeName()});
        const IntrusivePtr<TextComponent> text = (*font)->GetComponent<TextComponent>();
        ASSERT_TRUE(text);
        EXPECT_EQ(text->_text, "drop_probe_serif");
        EXPECT_EQ(text->_fontPath, "assets/fonts/drop_probe_serif.ttf"_intern);
        const IntrusivePtr<AudioSourceComponent> audio = (*sound)->GetComponent<AudioSourceComponent>();
        ASSERT_TRUE(audio);
        EXPECT_EQ(audio->_clip, "assets/drop_probe_click.wav"_intern);
    }

    TEST_F(SceneAssetDropTest, ADroppedNodeFileIsSavedAsAReferenceCentredOnThePointer) {
        const auto added = Add(DropOf(AssetKind::Node, "config/nodes/Box.xml"_intern));
        ASSERT_TRUE(added) << added.error().c_str();
        EXPECT_EQ((*added)->GetSourceRef(), "nodes/Box"_intern);
        ASSERT_NO_FATAL_FAILURE(ExpectCentred(**added));

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        const pugi::xml_node saved = _saved.GetRoot().GetPugiNode().child("scenes").child("scene").child("nodes").child("node");
        EXPECT_STREQ(saved.attribute("ref").as_string(), "nodes/Box");
        // The drop writes only the position: the size stays the node file's
        EXPECT_FALSE(saved.child("components").find_child_by_attribute("component", "type", "RectComponent"));
        const auto& nodes = Main(_reloaded).GetRootNode().GetChildren();
        ASSERT_EQ(nodes.size(), 1u);
        EXPECT_EQ(nodes[0]->GetName(), "Box"_intern);
        ASSERT_NO_FATAL_FAILURE(ExpectCentred(*nodes[0]));
    }

    TEST_F(SceneAssetDropTest, ANodeFilePlacedByACommandKeepsThePositionOfTheFile) {
        SceneAssetDrop drop = DropOf(AssetKind::Node, "config/nodes/Box.xml"_intern);
        drop.keepFilePosition = true;
        const auto kept = Add(drop);
        const auto centred = Add(DropOf(AssetKind::Node, "config/nodes/Box.xml"_intern));
        ASSERT_TRUE(kept) << kept.error().c_str();
        ASSERT_TRUE(centred) << centred.error().c_str();

        EXPECT_EQ((*kept)->FindTransform()->GetPosition2D(), (Vec2{7.0f, 8.0f}));
        EXPECT_NE((*centred)->FindTransform()->GetPosition2D(), (Vec2{7.0f, 8.0f}));
        EXPECT_FALSE((*kept)->IsGenerated());
    }

    TEST_F(SceneAssetDropTest, TheDrawnBoxOfAScaledAndTurnedNodeFileIsCentredOnThePointer) {
        const auto stretched = Add(DropOf(AssetKind::Node, "config/nodes/Stretched.xml"_intern));
        const auto marker = Add(DropOf(AssetKind::Node, "config/nodes/Marker.xml"_intern));
        ASSERT_TRUE(stretched) << stretched.error().c_str();
        ASSERT_TRUE(marker) << marker.error().c_str();

        const Optional<NodeBox> box = FindNodeBox(**stretched);
        ASSERT_TRUE(box);
        const Vec2 middle = box->GetBoxToScene().TransformPoint(box->GetSize() * 0.5f);
        EXPECT_NEAR(middle.x, kAt.x, 1e-3f);
        EXPECT_NEAR(middle.y, kAt.y, 1e-3f);
        // A node with no size is a point, and its scale has nothing to move
        EXPECT_EQ((*marker)->FindTransform()->GetPosition2D(), kAt);
    }

    TEST_F(SceneAssetDropTest, ANodeFileWithNoTransformIsAddedAsItIs) {
        const auto added = Add(DropOf(AssetKind::Node, "config/nodes/Ambience.xml"_intern));
        ASSERT_TRUE(added) << added.error().c_str();
        EXPECT_FALSE((*added)->IsGenerated());
        EXPECT_FALSE((*added)->GetComponent<TransformComponent>());
    }

    TEST_F(SceneAssetDropTest, ANodeFileThatComposesPastTheDepthLimitIsNotPlaced) {
        WriteFile(_dir / "nodes" / "Outer.xml", NodeChain(100, R"(<node ref="nodes/Inner"/>)"));
        WriteFile(_dir / "nodes" / "Inner.xml", NodeChain(40));

        const auto added = Add(DropOf(AssetKind::Node, "config/nodes/Outer.xml"_intern));

        ASSERT_FALSE(added);
        EXPECT_NE(added.error().find("nodes/Inner"), String::npos) << added.error().c_str();
        EXPECT_EQ(NodeCount(), 0u);
        EXPECT_FALSE(Main(_manager).IsCutByLimit());
    }

    TEST_F(SceneAssetDropTest, ADropThatCannotBeANodeAddsNothingAndSaysWhy) {
        const SceneAssetDrop refused[] = {
            DropOf(AssetKind::Node, "config/nodes/Missing.xml"_intern),      DropOf(AssetKind::Node, "config/nodes/not a ref.xml"_intern),
            DropOf(AssetKind::Node, "assets/nodes/Box.xml"_intern),          SceneAssetDrop{AssetKind::Texture, "assets/drop_probe_broken.png"_intern, kAt, Vec2{}},
            DropOf(AssetKind::Scene, "config/SceneConfig.xml"_intern),       DropOf(AssetKind::UiDocument, "assets/ui/drop_probe.ui.xml"_intern),
            DropOf(AssetKind::Model, "assets/models/drop_probe.glb"_intern), DropOf(AssetKind::Material, "assets/drop_probe.material.xml"_intern),
        };
        for (const SceneAssetDrop& drop : refused) {
            const auto added = Add(drop);
            ASSERT_FALSE(added) << drop.path.CStr();
            EXPECT_FALSE(added.error().empty()) << drop.path.CStr();
        }
        EXPECT_EQ(NodeCount(), 0u);
    }

}  // namespace BECore::Tests
