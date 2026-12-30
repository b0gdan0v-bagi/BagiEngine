#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/SceneEditorSaveTypes.h>
#include <BECore/SceneGeneratedNodesTypes.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UINodeFileSave.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/ToastRecorder.h>
#include <Events/SceneEvents.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/UINodeFileSession.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <Widgets/Viewport/ViewportUIGizmos.h>

namespace BECore::Tests {

    namespace {

        constexpr float kSavedRotation = 37.5f;
        constexpr float kSavedPivotX = 0.25f;
        constexpr float kSavedPivotY = 0.75f;

        // Three scenes in the order Menu, Game, Credits. Menu has no view size, Game has two nodes (one on layer -1) and a
        // RectComponent whose width is 0 (not the default 1), Credits has a node of its own.
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Menu"><nodes>
    <node name="Title"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="300" height="50"/>
      <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Game" viewWidth="840" viewHeight="800"><nodes>
    <node name="Board" layer="-1"><components>
      <component type="TransformComponent" x="100" y="80"/>
      <component type="RectComponent" width="0" height="640"/>
      <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
    </components></node>
    <node name="Piece"><components>
      <component type="TransformComponent" x="5" y="6"/>
      <component type="RectComponent" width="7" height="8"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Credits"><nodes>
    <node name="Names"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="3" height="4"/>
      <component type="QuadRendererComponent"><color r="200" g="100" b="50" a="128"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kGameComment = " The game itself ";
        constexpr const char* kCreditsComment = " Credits come last ";

        constexpr float kMovedX = 123.5f;
        constexpr int32_t kPieceLayer = 2;
        constexpr float kViewWidth = 840.0f;
        constexpr float kViewHeight = 800.0f;

        /// The `<scene>` of @p configRoot whose `name` is @p name, or an invalid node
        pugi::xml_node FindSceneElement(pugi::xml_node configRoot, const char* name) {
            for (pugi::xml_node el = configRoot.child("scenes").child("scene"); el; el = el.next_sibling("scene")) {
                if (StringView{el.attribute("name").as_string()} == name) {
                    return el;
                }
            }
            return {};
        }

        /// The `name` of every `<scene>` of @p configRoot in file order, joined with commas ("Menu,Game,Credits")
        String SceneOrder(pugi::xml_node configRoot) {
            String order;
            for (pugi::xml_node el = configRoot.child("scenes").child("scene"); el; el = el.next_sibling("scene")) {
                if (!order.empty()) {
                    order.append(",");
                }
                order.append(el.attribute("name").as_string());
            }
            return order;
        }

        size_t CountScenes(pugi::xml_node configRoot) {
            size_t count = 0;
            for (pugi::xml_node el = configRoot.child("scenes").child("scene"); el; el = el.next_sibling("scene")) {
                ++count;
            }
            return count;
        }

        /// True when @p node or something below it has an attribute called @p name
        bool HasAttributeBelow(pugi::xml_node node, const char* name) {
            if (node.attribute(name)) {
                return true;
            }
            for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
                if (HasAttributeBelow(child, name)) {
                    return true;
                }
            }
            return false;
        }

        constexpr const char* kBoxFile = R"(<node name="Box" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="30" height="40"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
</components></node>)";

        constexpr const char* kPanelFile = R"(<node name="Panel"><components>
  <component type="TransformComponent" x="10" y="20"/>
  <component type="RectComponent" width="200" height="100"/>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Title" x="8" y="8" width="184" height="30" fontSize="24">
        <components>
          <component type="UITextComponent" text="Base"/>
        </components>
      </element>
    </elements>
  </component>
</components></node>)";

        // A screen as a game keeps it in a node file: the canvas hidden until code shows it, its elements nested
        constexpr const char* kSetupFile = R"(<node name="Setup"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" visible="false">
    <elements>
      <element type="UIElement" name="Plate" width="200" height="100">
        <children>
          <element type="UIElement" name="Seat" width="10" height="10"/>
          <element type="UIElement" name="Title" width="50" height="10"><components><component type="UITextComponent" text="Base"/></components></element>
        </children>
      </element>
    </elements>
  </component>
</components></node>)";

        // The canvas shown and `Seat` hidden, as a save wrote it before overrides could name a single element
        constexpr const char* kSetupWholeListRef = R"(<node ref="nodes/Setup"><components><component type="UICanvasComponent" visible="true"><elements>)"
                                                   R"(<element type="UIElement" name="Plate" width="200" height="100"><children>)"
                                                   R"(<element type="UIElement" name="Seat" width="10" height="10" visible="false"/>)"
                                                   R"(<element type="UIElement" name="Title" width="50" height="10"><components><component type="UITextComponent" text="Base"/></components></element>)"
                                                   R"(</children></element></elements></component></components></node>)";

        // A node file with child nodes
        constexpr const char* kTreeFile = R"(<node name="Tree"><children>
  <node name="Label"><components><component type="TransformComponent" x="2"/></components></node>
  <node name="Other"><components><component type="TransformComponent" x="3"/></components></node>
</children></node>)";

        // Scene Main: an instance, an inline node, an instance with overrides (written the way BuildNodeReference writes them), an instance of a second file.
        // Scene Other holds one instance, saved by nobody.
        constexpr const char* kBoxOverrideRef = R"(<node ref="nodes/Box" name="BoxB" layer="3"><components><component type="TransformComponent" x="100"/></components></node>)";
        constexpr const char* kSplitScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node ref="nodes/Box"/>
    <node name="Plain"><components>
      <component type="TransformComponent" x="5" y="6"/>
      <component type="RectComponent" width="7" height="8"/>
    </components></node>
    <node ref="nodes/Box" name="BoxB" layer="3"><components><component type="TransformComponent" x="100"/></components></node>
    <node ref="nodes/Panel"/>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes>
    <node ref="nodes/Box" name="OtherBox"/>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr float kEditedX = 77.0f;
        constexpr int32_t kEditedLayer = 5;

        /// The library entry of the sprite of kHandWrittenXml
        PoolString HandWrittenSprite() {
            return "EditorSaveProbe"_intern;
        }

        // A scene as a person writes it: an attribute order of its own, an explicit default, comments inside, an override that equals the node file
        // (`y`), a sprite by its id alone. The tags are spelled as XmlDocument writes them, which it needs to keep the layout of a file
        constexpr const char* kHandWrittenXml = R"(<SceneManager>
  <scenes>
    <scene name="Main" type="Scene" viewHeight="600" viewWidth="800">
      <!-- drawn in this order -->
      <nodes>

        <!-- behind everything -->
        <node layer="-1" name="Back">
          <components>
            <component type="TransformComponent" y="0" x="0" />
            <component type="RectComponent" width="800" height="600" />
            <component type="SpriteRendererComponent" spriteId="EditorSaveProbe" />
          </components>
        </node>
        <node ref="nodes/Box" layer="3" name="BoxB">
          <components>
            <!-- right of the first -->
            <component type="TransformComponent" x="100" y="2" />
          </components>
        </node>
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)";

        /// The i-th `<node>` of the `<nodes>` of the `<scene>` called @p sceneName
        pugi::xml_node SavedNode(pugi::xml_node configRoot, const char* sceneName, size_t index) {
            pugi::xml_node node = FindSceneElement(configRoot, sceneName).child("nodes").first_child();
            for (size_t i = 0; i < index && node; ++i) {
                node = node.next_sibling();
            }
            return node;
        }

        // The layer and x that kNestedScenesXml gives `Inner`
        constexpr int32_t kInnerLayer = 2;
        constexpr float kInnerX = 123.5f;
        constexpr const char* kNestedScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Left"><children>
      <node name="Inner" layer="2"><components>
        <component type="TransformComponent" x="123.5" y="6"/>
        <component type="RectComponent" width="7" height="8"/>
      </components><children>
        <node name="Deep"/>
      </children></node>
      <node name="Last"/>
    </children></node>
    <node name="Right"/>
  </nodes></scene>
</scenes></SceneManager>)";

        // The tags that kTaggedScenesXml gives `Top` and `Nested`
        constexpr int32_t kTopTag = 7;
        constexpr int32_t kNestedTag = 9;
        constexpr const char* kTaggedScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node type="TaggedTestNode" name="Top" tag="7"><children>
      <node type="TaggedTestNode" name="Nested" tag="9"/>
      <node type="TaggedTestNode" name="Untagged" tag="0"/>
    </children></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// `Game` holds a canvas written in the scene itself, no node file
        constexpr const char* kInlineCanvasXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Menu"><nodes/></scene>
  <scene type="Scene" name="Game"><nodes>
    <node name="Board"><components>
      <component type="UICanvasComponent"><elements><element type="UIElement" name="Dragged"/></elements></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        SceneNode* FindTopLevelNode(Scene& scene, PoolString name) {
            for (const auto& node : scene.GetRootNode().GetChildren()) {
                if (node->GetName() == name) {
                    return node.Get();
                }
            }
            return nullptr;
        }

    }  // namespace

    /**
     * The save path of the Scene Editor without ImGui: WriteSceneToConfig writes the active scene into a SceneConfig
     * document, XmlDocument::SaveToFile writes the file and a second SceneManager loads it back. The test owns the document
     * (loaded from a string) and its file in a temporary directory. ConfigManager::SaveConfig is not used: it would overwrite
     * the SceneConfig.xml of the repository.
     */
    class SceneEditorSaveTest : public ::testing::Test {
    protected:
        void SetUp() override {
            // One directory per test: ctest runs the tests in parallel processes, and SetUp clears the directory
            _dir = TestTempDirectory("BagiEngineSceneEditorSaveTest");
            RemoveDirectory(_dir);
            MakeDirectory(_dir);
        }

        void TearDown() override {
            // Destroying the scenes drops the components' event connections
            _manager.Reset();
            _reloaded.Reset();
            RemoveDirectory(_dir);
        }

        Path SavedPath() const {
            return _dir / "SceneConfig.xml";
        }

        /// Loads the document and builds the scenes from the same text, the way the game does from SceneConfig. The XML
        /// loader drops comments, so the ones a hand-written file carries are put into the document afterwards, before
        /// Game and before Credits. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadScenes() {
            ASSERT_TRUE(_document.LoadFromString(kScenesXml));

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();

            pugi::xml_node scenes = ConfigRoot().child("scenes");
            scenes.insert_child_before(pugi::node_comment, FindSceneElement(ConfigRoot(), "Game")).set_value(kGameComment);
            scenes.insert_child_before(pugi::node_comment, FindSceneElement(ConfigRoot(), "Credits")).set_value(kCreditsComment);
        }

        /// The document element of the config, `<SceneManager>`: what ConfigManager::GetConfig("SceneConfig") hands to the editor
        pugi::xml_node ConfigRoot() const {
            return _document.GetRoot().GetPugiNode();
        }

        Scene& GetScene(const char* name) const {
            return *_manager->GetSceneByName(PoolString::Intern(name));
        }

        /// Saves the document to the temporary file and loads the file into a new SceneManager (_reloaded). Use through ASSERT_NO_FATAL_FAILURE.
        void SaveAndReload() {
            ASSERT_TRUE(_document.SaveToFile(SavedPath()));

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromFile(SavedPath()));
            _reloaded = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _reloaded->Initialize();
        }

        /// Like LoadScenes() for a document of the test's own (no comments are put in). Use through ASSERT_NO_FATAL_FAILURE.
        void LoadOwnScenes(const char* xml) {
            ASSERT_TRUE(_document.LoadFromString(xml));

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        /// Takes the element of a scene out of the document, so that the next save writes it anew, in the normal form. Use through ASSERT_NO_FATAL_FAILURE.
        void DropSceneElement(const char* name) {
            ASSERT_TRUE(ConfigRoot().child("scenes").remove_child(FindSceneElement(ConfigRoot(), name)));
        }

        /// A scene of the reloaded manager, which the test has checked is there
        Scene& Reloaded(const char* name) const {
            return *_reloaded->GetSceneByName(PoolString::Intern(name));
        }

        XmlDocument _document;
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneManager> _reloaded;
        Path _dir;
    };

    TEST_F(SceneEditorSaveTest, OnlyTheActiveSceneIsReplaced) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        Scene& game = *_manager->GetActiveScene();
        ASSERT_EQ(game.GetName(), "Game"_intern);

        // The edits of a user in the editor: rename a node, change its layer, change a field, add a node with a component
        SceneNode* piece = FindTopLevelNode(game, "Piece"_intern);
        ASSERT_NE(piece, nullptr);
        piece->SetName("Pawn"_intern);
        piece->SetLayer(kPieceLayer);
        SceneNode* board = FindTopLevelNode(game, "Board"_intern);
        ASSERT_NE(board, nullptr);
        auto boardTransform = board->GetComponent<TransformComponent>();
        ASSERT_TRUE(boardTransform);
        MoveToX(*boardTransform, kMovedX);
        auto banner = game.GetRootNode().AddChild("Banner"_intern);
        banner->SetGenerated(false);  // what the editor's "Add node" makes is authored
        auto bannerQuad = New<QuadRendererComponent>();
        bannerQuad->_color = Color{9, 8, 7, 6};
        banner->AddComponent(bannerQuad);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_EQ(SceneOrder(ConfigRoot()), "Menu,Game,Credits");
        ASSERT_NE(_reloaded->GetSceneByName("Menu"_intern), nullptr);
        ASSERT_NE(_reloaded->GetSceneByName("Game"_intern), nullptr);
        ASSERT_NE(_reloaded->GetSceneByName("Credits"_intern), nullptr);

        // Game has the edits, the untouched node as it was, the width 0 and the layer -1 among them
        const auto& gameNodes = Reloaded("Game").GetRootNode().GetChildren();
        ASSERT_EQ(gameNodes.size(), 3u);
        EXPECT_EQ(gameNodes[0]->GetName(), "Board"_intern);
        EXPECT_EQ(gameNodes[0]->GetLayer(), -1);
        auto savedBoard = gameNodes[0]->GetComponent<TransformComponent>();
        ASSERT_TRUE(savedBoard);
        EXPECT_FLOAT_EQ(savedBoard->GetPosition2D().x, kMovedX);
        EXPECT_FLOAT_EQ(savedBoard->GetPosition2D().y, 80.0f);
        const Optional<Vec2> savedBoardSize = GetNodeSize(*gameNodes[0]);
        ASSERT_TRUE(savedBoardSize);
        EXPECT_FLOAT_EQ(savedBoardSize->x, 0.0f);
        EXPECT_FLOAT_EQ(savedBoardSize->y, 640.0f);
        auto savedBoardQuad = gameNodes[0]->GetComponent<QuadRendererComponent>();
        ASSERT_TRUE(savedBoardQuad);
        EXPECT_EQ(savedBoardQuad->_color.g, 2);
        EXPECT_EQ(gameNodes[1]->GetName(), "Pawn"_intern);
        EXPECT_EQ(gameNodes[1]->GetLayer(), kPieceLayer);
        EXPECT_EQ(gameNodes[2]->GetName(), "Banner"_intern);
        EXPECT_EQ(gameNodes[2]->GetLayer(), 0);
        auto savedBannerQuad = gameNodes[2]->GetComponent<QuadRendererComponent>();
        ASSERT_TRUE(savedBannerQuad);
        EXPECT_EQ(savedBannerQuad->_color.r, 9);
        EXPECT_EQ(savedBannerQuad->_color.a, 6);

        const auto& menuNodes = Reloaded("Menu").GetRootNode().GetChildren();
        ASSERT_EQ(menuNodes.size(), 1u);
        EXPECT_EQ(menuNodes[0]->GetName(), "Title"_intern);
        auto title = menuNodes[0]->GetComponent<TransformComponent>();
        ASSERT_TRUE(title);
        EXPECT_FLOAT_EQ(title->GetPosition2D().x, 10.0f);
        EXPECT_FLOAT_EQ(GetNodeSize(*menuNodes[0]).value_or(Vec2{}).x, 300.0f);

        const auto& creditsNodes = Reloaded("Credits").GetRootNode().GetChildren();
        ASSERT_EQ(creditsNodes.size(), 1u);
        EXPECT_EQ(creditsNodes[0]->GetName(), "Names"_intern);
        const Optional<Vec2> namesSize = GetNodeSize(*creditsNodes[0]);
        ASSERT_TRUE(namesSize);
        EXPECT_FLOAT_EQ(namesSize->y, 4.0f);
        auto namesQuad = creditsNodes[0]->GetComponent<QuadRendererComponent>();
        ASSERT_TRUE(namesQuad);
        EXPECT_EQ(namesQuad->_color.r, 200);
        EXPECT_EQ(namesQuad->_color.a, 128);
    }

    TEST_F(SceneEditorSaveTest, TheRotationTheBlendModeAndTheFlipsSurviveASave) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        Scene& game = *_manager->GetActiveScene();
        SceneNode* board = FindTopLevelNode(game, "Board"_intern);
        ASSERT_NE(board, nullptr);
        auto transform = board->GetComponent<TransformComponent>();
        ASSERT_TRUE(transform);
        transform->SetRotationDegrees(kSavedRotation);
        ASSERT_TRUE(SetNodePivot(*board, {kSavedPivotX, kSavedPivotY}));
        Require(board->GetComponent<QuadRendererComponent>())._blend = BlendMode::Add;
        auto sprite = New<SpriteRendererComponent>();
        sprite->_blend = BlendMode::Multiply;
        sprite->_flipX = true;
        sprite->_flipY = true;
        board->AddComponent(sprite);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        SceneNode* saved = FindTopLevelNode(Reloaded("Game"), "Board"_intern);
        ASSERT_NE(saved, nullptr);
        auto savedTransform = saved->GetComponent<TransformComponent>();
        ASSERT_TRUE(savedTransform);
        EXPECT_FLOAT_EQ(savedTransform->GetRotationDegrees(), kSavedRotation);
        const Optional<Vec2> savedPivot = GetNodePivot(*saved);
        ASSERT_TRUE(savedPivot);
        EXPECT_FLOAT_EQ(savedPivot->x, kSavedPivotX);
        EXPECT_FLOAT_EQ(savedPivot->y, kSavedPivotY);
        EXPECT_EQ(Require(saved->GetComponent<QuadRendererComponent>())._blend, BlendMode::Add);
        auto savedSprite = saved->GetComponent<SpriteRendererComponent>();
        ASSERT_TRUE(savedSprite);
        EXPECT_EQ(savedSprite->_blend, BlendMode::Multiply);
        EXPECT_TRUE(savedSprite->_flipX);
        EXPECT_TRUE(savedSprite->_flipY);

        // A node that did not set them keeps the defaults that mean no effect
        const SceneNode& titleNode = *Reloaded("Menu").GetRootNode().GetChildren()[0];
        const auto title = titleNode.GetComponent<TransformComponent>();
        ASSERT_TRUE(title);
        EXPECT_FLOAT_EQ(title->GetRotationDegrees(), 0.0f);
        const Optional<Vec2> titlePivot = GetNodePivot(titleNode);
        ASSERT_TRUE(titlePivot);
        EXPECT_FLOAT_EQ(titlePivot->x, 0.5f);
        EXPECT_FLOAT_EQ(titlePivot->y, 0.5f);
    }

    TEST_F(SceneEditorSaveTest, TheOtherScenesAreKeptVerbatim) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        const String menuBefore = XmlTextIndented(FindSceneElement(ConfigRoot(), "Menu"));
        const String creditsBefore = XmlTextIndented(FindSceneElement(ConfigRoot(), "Credits"));
        ASSERT_FALSE(menuBefore.empty());
        ASSERT_FALSE(creditsBefore.empty());

        _manager->SetActiveScene("Game"_intern);
        Require(FindTopLevelNode(*_manager->GetActiveScene(), "Piece"_intern)).SetName("Pawn"_intern);
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        EXPECT_EQ(XmlTextIndented(FindSceneElement(ConfigRoot(), "Menu")), menuBefore);
        const pugi::xml_node credits = FindSceneElement(ConfigRoot(), "Credits");
        EXPECT_EQ(XmlTextIndented(credits), creditsBefore);

        // The comments sit where they were: before Game and before Credits
        const pugi::xml_node creditsComment = credits.previous_sibling();
        ASSERT_EQ(creditsComment.type(), pugi::node_comment);
        EXPECT_STREQ(creditsComment.value(), kCreditsComment);
        const pugi::xml_node game = FindSceneElement(ConfigRoot(), "Game");
        ASSERT_EQ(game.previous_sibling().type(), pugi::node_comment);
        EXPECT_STREQ(game.previous_sibling().value(), kGameComment);
        EXPECT_TRUE(game.next_sibling() == creditsComment);
    }

    TEST_F(SceneEditorSaveTest, TheCommentsAroundAndInsideTheSavedSceneStay) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        pugi::xml_node scenes = ConfigRoot().child("scenes");
        ConfigRoot().insert_child_before(pugi::node_comment, scenes).set_value(" before the scenes ");
        scenes.append_child(pugi::node_comment).set_value(" after the last scene ");
        FindSceneElement(ConfigRoot(), "Game").prepend_child(pugi::node_comment).set_value(" inside the scene ");
        _manager->SetActiveScene("Game"_intern);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        EXPECT_EQ(SceneOrder(ConfigRoot()), "Menu,Game,Credits");
        ASSERT_EQ(scenes.previous_sibling().type(), pugi::node_comment);
        EXPECT_STREQ(scenes.previous_sibling().value(), " before the scenes ");
        ASSERT_EQ(scenes.last_child().type(), pugi::node_comment);
        EXPECT_STREQ(scenes.last_child().value(), " after the last scene ");
        const pugi::xml_node game = FindSceneElement(ConfigRoot(), "Game");
        ASSERT_EQ(game.previous_sibling().type(), pugi::node_comment);
        EXPECT_STREQ(game.previous_sibling().value(), kGameComment);
        ASSERT_EQ(game.first_child().type(), pugi::node_comment);
        EXPECT_STREQ(game.first_child().value(), " inside the scene ");
    }

    TEST_F(SceneEditorSaveTest, TheSceneKeepsItsPlace) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());

        for (const char* name : {"Game", "Menu", "Credits"}) {
            SCOPED_TRACE(name);
            _manager->SetActiveScene(PoolString::Intern(name));
            ASSERT_EQ(_manager->GetActiveScene(), &GetScene(name));
            ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));
            ASSERT_NO_FATAL_FAILURE(SaveAndReload());

            EXPECT_EQ(SceneOrder(ConfigRoot()), "Menu,Game,Credits");
            ASSERT_NE(_reloaded->GetSceneByName(PoolString::Intern(name)), nullptr);
        }

        // The first scene of the saved file is the one that is active after a load
        EXPECT_EQ(_reloaded->GetActiveScene(), &Reloaded("Menu"));
    }

    TEST_F(SceneEditorSaveTest, ASceneWithoutAnElementIsAppended) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);

        pugi::xml_node scenes = ConfigRoot().child("scenes");
        ASSERT_TRUE(scenes.remove_child(FindSceneElement(ConfigRoot(), "Game")));
        ASSERT_EQ(SceneOrder(ConfigRoot()), "Menu,Credits");
        const String menuBefore = XmlTextIndented(FindSceneElement(ConfigRoot(), "Menu"));
        const String creditsBefore = XmlTextIndented(FindSceneElement(ConfigRoot(), "Credits"));

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        EXPECT_EQ(SceneOrder(ConfigRoot()), "Menu,Credits,Game");
        EXPECT_EQ(XmlTextIndented(FindSceneElement(ConfigRoot(), "Menu")), menuBefore);
        EXPECT_EQ(XmlTextIndented(FindSceneElement(ConfigRoot(), "Credits")), creditsBefore);
        EXPECT_EQ(StringView{scenes.last_child().attribute("name").as_string()}, "Game");

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_EQ(Reloaded("Game").GetRootNode().GetChildren().size(), 2u);
    }

    TEST_F(SceneEditorSaveTest, AMissingScenesElementIsCreated) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);

        ASSERT_TRUE(ConfigRoot().remove_child("scenes"));
        ASSERT_FALSE(ConfigRoot().child("scenes"));

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        EXPECT_TRUE(ConfigRoot().child("scenes"));
        EXPECT_EQ(SceneOrder(ConfigRoot()), "Game");
        EXPECT_EQ(CountScenes(ConfigRoot()), 1u);

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_EQ(Reloaded("Game").GetRootNode().GetChildren().size(), 2u);
    }

    TEST_F(SceneEditorSaveTest, SceneAttributesComeFromSerialize) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        Scene& game = *_manager->GetActiveScene();
        ASSERT_NO_FATAL_FAILURE(DropSceneElement("Game"));
        ASSERT_NO_FATAL_FAILURE(DropSceneElement("Menu"));
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));

        // Every attribute the reflection writes for the scene is on the saved element with the same value. No field is
        // named here, so a new reflected field of Scene is covered by this case as well.
        XmlSerializer serialized;
        game.Serialize(serialized);
        const pugi::xml_node expected = serialized.GetRootNode();
        ASSERT_TRUE(expected.first_attribute());

        const pugi::xml_node saved = FindSceneElement(ConfigRoot(), "Game");
        ASSERT_TRUE(saved);
        for (pugi::xml_attribute attr = expected.first_attribute(); attr; attr = attr.next_attribute()) {
            SCOPED_TRACE(attr.name());
            ASSERT_TRUE(saved.attribute(attr.name()));
            EXPECT_STREQ(saved.attribute(attr.name()).value(), attr.value());
        }

        // The type is the class name of the scene, not a literal
        EXPECT_EQ(StringView{saved.attribute("type").as_string()}, game.GetTypeMeta().typeName);

        // A scene with a view keeps it, one without a view comes back without one
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_FLOAT_EQ(Reloaded("Game").GetViewWidth(), kViewWidth);
        EXPECT_FLOAT_EQ(Reloaded("Game").GetViewHeight(), kViewHeight);

        _manager->SetActiveScene("Menu"_intern);
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));
        // The contract of the defaults: an attribute equal to the one of a default scene is absent, and absent loads as that default
        const pugi::xml_node savedMenu = FindSceneElement(ConfigRoot(), "Menu");
        EXPECT_FALSE(savedMenu.attribute("viewWidth"));
        EXPECT_FALSE(savedMenu.attribute("viewHeight"));
        EXPECT_TRUE(savedMenu.attribute("name"));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_FLOAT_EQ(Reloaded("Menu").GetViewWidth(), 0.0f);
        EXPECT_FLOAT_EQ(Reloaded("Menu").GetViewHeight(), 0.0f);
        EXPECT_FLOAT_EQ(Reloaded("Game").GetViewWidth(), kViewWidth);
    }

    TEST_F(SceneEditorSaveTest, ViewVariantsRoundTripAndASceneWithoutThemSavesNone) {
        constexpr const char* xml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Responsive" viewWidth="1280" viewHeight="720">
    <viewVariants>
      <view name="Portrait" when="orientation:portrait" width="720" height="1280"/>
      <view when="minAspect:2;maxHeight:600" width="1600" height="500"/>
    </viewVariants>
    <nodes><node name="Piece"><components><component type="TransformComponent" x="5" y="6"/><component type="RectComponent" width="7" height="8"/></components></node></nodes>
  </scene>
  <scene type="Scene" name="Plain" viewWidth="400" viewHeight="300"><nodes>
    <node name="Piece"><components><component type="TransformComponent" x="1" y="2"/><component type="RectComponent" width="3" height="4"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(xml));
        _manager->SetActiveScene("Responsive"_intern);
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        const pugi::xml_node list = FindSceneElement(ConfigRoot(), "Responsive").child("viewVariants");
        ASSERT_TRUE(list);
        const pugi::xml_node portrait = list.first_child();
        EXPECT_STREQ(portrait.name(), "view");
        EXPECT_STREQ(portrait.attribute("name").as_string(), "Portrait");
        EXPECT_STREQ(portrait.attribute("when").as_string(), "orientation:portrait");
        EXPECT_FLOAT_EQ(portrait.attribute("width").as_float(), 720.0f);
        EXPECT_FLOAT_EQ(portrait.attribute("height").as_float(), 1280.0f);
        const pugi::xml_node wide = portrait.next_sibling();
        ASSERT_TRUE(wide);
        EXPECT_FALSE(wide.attribute("name"));
        EXPECT_STREQ(wide.attribute("when").as_string(), "minAspect:2;maxHeight:600");

        // The plain scene saves no list, not even an empty one
        _manager->SetActiveScene("Plain"_intern);
        ASSERT_NO_FATAL_FAILURE(DropSceneElement("Plain"));
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));
        EXPECT_FALSE(FindSceneElement(ConfigRoot(), "Plain").child("viewVariants"));

        // Saving again gives the same document, and the file loads back with the same views
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), GetScene("Responsive")));
        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        Scene& reloaded = Reloaded("Responsive");
        EXPECT_FLOAT_EQ(reloaded.GetViewWidth(), 1280.0f);
        auto renderer = BECore::New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        renderer->width = 600.0f;
        renderer->height = 900.0f;
        reloaded.Draw();
        EXPECT_EQ(reloaded.GetActiveView().name, "Portrait"_intern);
        EXPECT_FLOAT_EQ(reloaded.GetViewHeight(), 1280.0f);
        renderer->width = 1600.0f;
        renderer->height = 500.0f;
        reloaded.Draw();
        EXPECT_EQ(reloaded.GetActiveView().index, 1);
        EXPECT_FLOAT_EQ(reloaded.GetViewWidth(), 1600.0f);
        CoreManager::GetRendererManager().SetRenderer({});
        EXPECT_EQ(Reloaded("Plain").GetActiveView().index, -1);
    }

    TEST_F(SceneEditorSaveTest, TheNodesKeepTheirShortShape) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        ASSERT_NO_FATAL_FAILURE(DropSceneElement("Game"));
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), *_manager->GetActiveScene()));

        // A node is written with what differs from a fresh one, not as Scene::Serialize writes it: no `type` on a plain SceneNode, no layer 0
        const pugi::xml_node saved = FindSceneElement(ConfigRoot(), "Game");
        ASSERT_TRUE(saved.child("nodes"));
        EXPECT_FALSE(HasAttributeBelow(saved.child("nodes"), "enabled"));

        const pugi::xml_node board = saved.child("nodes").first_child();
        ASSERT_TRUE(board);
        EXPECT_STREQ(board.attribute("name").as_string(), "Board");
        EXPECT_EQ(board.attribute("layer").as_int(), -1);
        EXPECT_FALSE(board.attribute("type"));
        const pugi::xml_node piece = board.next_sibling();
        ASSERT_TRUE(piece);
        EXPECT_FALSE(piece.attribute("layer"));
        EXPECT_STREQ(board.child("components").first_child().attribute("type").as_string(), "TransformComponent");
    }

    TEST_F(SceneEditorSaveTest, AFieldOfANodeSubclassSurvivesASaveAndALoad) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kTaggedScenesXml));
        ASSERT_NO_FATAL_FAILURE(DropSceneElement("Main"));

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), GetScene("Main")));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        const SceneNode& top = Require(FindTopLevelNode(Reloaded("Main"), "Top"_intern));
        EXPECT_EQ(Require(top.Cast<TaggedTestNode>()).tag, kTopTag);
        ASSERT_EQ(top.GetChildren().size(), 2u);
        EXPECT_EQ(Require(top.GetChildren()[0]->Cast<TaggedTestNode>()).tag, kNestedTag);
        EXPECT_EQ(Require(top.GetChildren()[1]->Cast<TaggedTestNode>()).tag, 0);

        const pugi::xml_node untagged = SavedNode(ConfigRoot(), "Main", 0).child("children").last_child();
        EXPECT_STREQ(untagged.attribute("name").as_string(), "Untagged");
        EXPECT_FALSE(untagged.attribute("tag"));
    }

    TEST_F(SceneEditorSaveTest, ADuplicateKeepsTheNodeSubclassAndItsField) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kTaggedScenesXml));
        Scene& scene = GetScene("Main");

        const IntrusivePtr<SceneNode> copy = scene.DuplicateNode(Require(FindTopLevelNode(scene, "Top"_intern)));

        ASSERT_TRUE(copy);
        EXPECT_EQ(Require(copy->Cast<TaggedTestNode>()).tag, kTopTag);
        ASSERT_EQ(copy->GetChildren().size(), 2u);
        EXPECT_EQ(Require(copy->GetChildren()[0]->Cast<TaggedTestNode>()).tag, kNestedTag);
    }

    TEST_F(SceneEditorSaveTest, SavingTwiceGivesTheSameDocument) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        Scene& game = *_manager->GetActiveScene();

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));

        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);
        EXPECT_EQ(CountScenes(ConfigRoot()), 3u);
    }

    /**
     * A scene made of node files: the nodes of `nodes/Box` and `nodes/Panel` in a temporary folder, the scenes loaded with LoadSceneManager (so
     * the nodes remember their file) and the saved document loaded the same way.
     */
    class SceneEditorSaveReferencesTest : public SceneEditorSaveTest {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            SceneEditorSaveTest::SetUp();
            WriteFile(_dir / "nodes" / "Box.xml", kBoxFile);
            WriteFile(_dir / "nodes" / "Panel.xml", kPanelFile);
            _loader = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            SceneEditorSaveTest::TearDown();
            CoreManager::GetTextureLibrary().Remove(HandWrittenSprite());
        }

        /// Loads the document and the scenes (through the node files); the active scene is Main. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadSplitScenes() {
            ASSERT_TRUE(_document.LoadFromString(kSplitScenesXml));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            _manager->Initialize();
            ASSERT_NE(_manager->GetSceneByName("Main"_intern), nullptr);
            ASSERT_NE(_manager->GetSceneByName("Other"_intern), nullptr);
            _manager->SetActiveScene("Main"_intern);
        }

        /// Saves the document and loads the file the way a game does, node files included. Use through ASSERT_NO_FATAL_FAILURE.
        void SaveAndReloadSplit() {
            ASSERT_TRUE(_document.SaveToFile(SavedPath()));
            ASSERT_TRUE(_reloadedDocument.LoadFromFile(SavedPath()));
            _reloaded = LoadSceneManager(_reloadedDocument.GetRoot(), _loader);
            _reloaded->Initialize();
            ASSERT_NE(_reloaded->GetSceneByName("Main"_intern), nullptr);
        }

        bool Save(Scene& scene) {
            return WriteSceneToConfig(ConfigRoot(), scene, &_loader, &_notes);
        }

        /// Loads the node file `nodes/Setup` and a scene Main whose only node is @p reference. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadSetupScene(const char* reference) {
            WriteFile(_dir / "nodes" / "Setup.xml", kSetupFile);
            ASSERT_TRUE(_document.LoadFromString(SceneConfigText(reference)));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            _manager->Initialize();
            ASSERT_NE(_manager->GetSceneByName("Main"_intern), nullptr);
        }

        /// The element `Plate/<child>` of the canvas of the only node of @p scene
        static UIElement& SetupElement(Scene& scene, size_t child) {
            const auto canvas = Require(scene.GetRootNode().GetChildren().front().Get()).GetComponent<UICanvasComponent>();
            return Require(At(Require(At(Require(canvas)._elements, 0)).children, child));
        }

        /// The live scene and the one loaded from the saved file hold the same nodes: order, name, layer, node file, components
        void ExpectReloadedEqualsLive(const char* sceneName) {
            const auto& live = GetScene(sceneName).GetRootNode().GetChildren();
            const auto& loaded = Reloaded(sceneName).GetRootNode().GetChildren();
            ASSERT_EQ(live.size(), loaded.size());
            for (size_t i = 0; i < live.size(); ++i) {
                SCOPED_TRACE(live[i]->GetName().CStr());
                EXPECT_EQ(live[i]->GetName(), loaded[i]->GetName());
                EXPECT_EQ(live[i]->GetLayer(), loaded[i]->GetLayer());
                EXPECT_EQ(live[i]->GetSourceRef(), loaded[i]->GetSourceRef());
                EXPECT_EQ(ComponentTexts(*live[i]), ComponentTexts(*loaded[i]));
            }
        }

        SceneNode& Child(const char* sceneName, size_t index) {
            return *GetScene(sceneName).GetRootNode().GetChildren()[index];
        }

        /// Writes kHandWrittenXml to the saved path and loads the document and the scenes from that file. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadHandWrittenFile() {
            WriteFile(SavedPath(), kHandWrittenXml);
            ASSERT_TRUE(_document.LoadFromFile(SavedPath()));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            _manager->Initialize();
            ASSERT_NE(_manager->GetSceneByName("Main"_intern), nullptr);
        }

        NodeFileLoader _loader;
        XmlDocument _reloadedDocument;
        Vector<String> _notes;
    };

    TEST_F(SceneEditorSaveReferencesTest, AnUntouchedSplitSceneKeepsItsReferences) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        constexpr size_t kReferenceIndices[] = {0, 2, 3};
        Vector<String> before;
        for (const size_t index : kReferenceIndices) {
            before.push_back(XmlText(SavedNode(ConfigRoot(), "Main", index)));
        }

        ASSERT_TRUE(Save(GetScene("Main")));

        // Every reference has the text it had, a bare one stays bare, and the file does not learn the node file of a node
        for (size_t i = 0; i < before.size(); ++i) {
            EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", kReferenceIndices[i])), before[i]);
        }
        EXPECT_FALSE(HasAttributeBelow(ConfigRoot(), "sourceRef"));
        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Box\"/>");
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 2)), kBoxOverrideRef);

        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
    }

    TEST_F(SceneEditorSaveReferencesTest, AnEditOfAnInstanceIsSavedAsTheOverrideOnly) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());

        // A field of the first instance, the name and the layer of the third, the title of the canvas of the fourth
        MoveToX(Require(Child("Main", 0).GetComponent<TransformComponent>()), kEditedX);
        SceneNode& box = Child("Main", 2);
        box.SetName("Crate"_intern);
        box.SetLayer(kEditedLayer);
        Require(Child("Main", 3).GetComponent<UICanvasComponent>())._elements[0]->name = "Heading"_intern;

        ASSERT_TRUE(Save(GetScene("Main")));
        EXPECT_TRUE(_notes.empty());

        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Box\"><components><component type=\"TransformComponent\" x=\"77\"/></components></node>");
        const pugi::xml_node third = SavedNode(ConfigRoot(), "Main", 2);
        EXPECT_STREQ(third.attribute("ref").as_string(), "nodes/Box");
        EXPECT_STREQ(third.attribute("name").as_string(), "Crate");
        EXPECT_EQ(third.attribute("layer").as_int(), kEditedLayer);
        EXPECT_EQ(third.child("components").first_child().attribute("x").as_int(), 100);
        const pugi::xml_node fourth = SavedNode(ConfigRoot(), "Main", 3);
        EXPECT_STREQ(fourth.attribute("ref").as_string(), "nodes/Panel");
        EXPECT_FALSE(fourth.attribute("name"));
        const pugi::xml_node canvas = fourth.child("components").child("component");
        EXPECT_STREQ(canvas.child("patch-remove").attribute("at-path").value(), "elements[Title]");
        EXPECT_STREQ(canvas.child("patch-add").attribute("at-path").value(), "elements[Heading]");
        EXPECT_FALSE(canvas.child("elements"));
        EXPECT_FALSE(canvas.attribute("space"));

        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
        EXPECT_EQ(Reloaded("Main").GetRootNode().GetChildren()[2]->GetName(), "Crate"_intern);
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInlineNodeNextToInstancesStaysInline) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        MoveToX(Require(Child("Main", 1).GetComponent<TransformComponent>()), kEditedX);

        ASSERT_TRUE(Save(GetScene("Main")));

        const pugi::xml_node plain = SavedNode(ConfigRoot(), "Main", 1);
        EXPECT_STREQ(plain.attribute("name").as_string(), "Plain");
        EXPECT_FALSE(plain.attribute("ref"));
        EXPECT_EQ(plain.child("components").first_child().attribute("x").as_int(), static_cast<int>(kEditedX));
        EXPECT_TRUE(_notes.empty());

        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
        EXPECT_TRUE(Reloaded("Main").GetRootNode().GetChildren()[1]->GetSourceRef().Empty());
    }

    TEST_F(SceneEditorSaveReferencesTest, ADeletedInstanceDisappearsAndANewOneTakesItsPlace) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        Scene& main = GetScene("Main");
        main.GetRootNode().RemoveChild(&Child("Main", 0));
        ASSERT_EQ(main.GetRootNode().GetChildren().size(), 3u);

        // A node of the file put first, with an override, the way code would
        pugi::xml_document reference;
        pugi::xml_node referenceEl = reference.append_child("node");
        referenceEl.append_attribute("ref").set_value("nodes/Box");
        referenceEl.append_attribute("name").set_value("Added");
        const auto added = main.InstantiateNode(referenceEl, _loader, nullptr, 0);
        ASSERT_TRUE(added);
        added->SetGenerated(false);  // stands for an instance the user put there

        ASSERT_TRUE(Save(main));
        EXPECT_TRUE(_notes.empty());

        const pugi::xml_node nodes = FindSceneElement(ConfigRoot(), "Main").child("nodes");
        EXPECT_EQ(XmlText(nodes.first_child()), "<node ref=\"nodes/Box\" name=\"Added\"/>");
        size_t count = 0;
        for (pugi::xml_node node = nodes.first_child(); node; node = node.next_sibling()) {
            ++count;
        }
        EXPECT_EQ(count, 4u);

        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
        EXPECT_EQ(Reloaded("Main").GetRootNode().GetChildren()[0]->GetSourceRef(), "nodes/Box"_intern);
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInstanceThatGainedAndLostAComponentStaysAReference) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        SceneNode& box = Child("Main", 0);
        box.AddComponent(New<SpriteRendererComponent>());
        box.RemoveComponent("QuadRendererComponent"_intern);

        ASSERT_TRUE(Save(GetScene("Main")));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Box\"><patch-remove at-path=\"components[type=QuadRendererComponent]\"/>"
                                                               "<patch-add at-path=\"components[type=SpriteRendererComponent]\"><component type=\"SpriteRendererComponent\"/></patch-add></node>");
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(Save(GetScene("Main")));
        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
    }

    TEST_F(SceneEditorSaveReferencesTest, AChangeNoReferenceCanSayIsWrittenInlineWithANote) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        SceneNode& box = Child("Main", 0);
        const IntrusivePtr<IComponent> transform = box.GetComponent("TransformComponent");
        box.RemoveComponent("TransformComponent"_intern);
        box.AddComponent(transform);

        ASSERT_TRUE(Save(GetScene("Main")));

        ASSERT_EQ(_notes.size(), 1u);
        EXPECT_NE(_notes[0].find("node 'Box': written inline"), String::npos) << _notes[0].c_str();
        EXPECT_NE(_notes[0].find("order"), String::npos) << _notes[0].c_str();
        EXPECT_FALSE(SavedNode(ConfigRoot(), "Main", 0).attribute("ref"));

        // The data is kept, the link to the file is not; the other instances are still references
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        const auto& loaded = Reloaded("Main").GetRootNode().GetChildren();
        EXPECT_TRUE(loaded[0]->GetSourceRef().Empty());
        EXPECT_EQ(ComponentTexts(*loaded[0]), ComponentTexts(box));
        EXPECT_EQ(loaded[2]->GetSourceRef(), "nodes/Box"_intern);
    }

    TEST_F(SceneEditorSaveReferencesTest, WithoutALoaderEveryInstanceIsWrittenInlineWithANote) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), GetScene("Main"), nullptr, &_notes));

        EXPECT_EQ(_notes.size(), 3u);
        EXPECT_FALSE(HasAttributeBelow(FindSceneElement(ConfigRoot(), "Main"), "ref"));
        // Nothing of the file is lost, only the links
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        const auto& live = GetScene("Main").GetRootNode().GetChildren();
        const auto& loaded = Reloaded("Main").GetRootNode().GetChildren();
        ASSERT_EQ(live.size(), loaded.size());
        for (size_t i = 0; i < live.size(); ++i) {
            EXPECT_TRUE(loaded[i]->GetSourceRef().Empty());
            EXPECT_EQ(ComponentTexts(*live[i]), ComponentTexts(*loaded[i]));
        }
    }

    TEST_F(SceneEditorSaveReferencesTest, ANodeFileThatIsGoneGivesAnInlineNodeAndANote) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        RemoveFileIfPresent(_dir / "nodes" / "Panel.xml");

        ASSERT_TRUE(Save(GetScene("Main")));

        ASSERT_EQ(_notes.size(), 1u);
        EXPECT_NE(_notes[0].find("node 'Panel'"), String::npos) << _notes[0].c_str();
        const pugi::xml_node panel = SavedNode(ConfigRoot(), "Main", 3);
        EXPECT_FALSE(panel.attribute("ref"));
        EXPECT_TRUE(panel.child("components").find_child_by_attribute("type", "UICanvasComponent").child("elements"));
        EXPECT_TRUE(SavedNode(ConfigRoot(), "Main", 0).attribute("ref"));
    }

    TEST_F(SceneEditorSaveReferencesTest, TheOtherScenesKeepTheirReferencesVerbatim) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        const String otherBefore = XmlTextIndented(FindSceneElement(ConfigRoot(), "Other"));
        const pugi::xml_node otherEl = FindSceneElement(ConfigRoot(), "Other");
        otherEl.parent().insert_child_before(pugi::node_comment, otherEl).set_value(kCreditsComment);

        ASSERT_TRUE(Save(GetScene("Main")));

        EXPECT_EQ(XmlTextIndented(FindSceneElement(ConfigRoot(), "Other")), otherBefore);
        EXPECT_EQ(SceneOrder(ConfigRoot()), "Main,Other");
        EXPECT_EQ(FindSceneElement(ConfigRoot(), "Other").previous_sibling().type(), pugi::node_comment);
    }

    TEST_F(SceneEditorSaveReferencesTest, AUIEditIsSavedIntoTheNodeFileAndTheSceneKeepsABareReference) {
        constexpr const char* kCommentedPanel = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- The panel: keep these comments. -->
<node name="Panel">
  <components>
    <component type="TransformComponent" x="10" y="20"/>
    <component type="RectComponent" width="200" height="100"/>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
      <elements>
        <!-- the title -->
        <element type="UIElement" name="Title"
                 x="8" y="8"
                 width="184" height="30" fontSize="24">
          <components>
            <component type="UITextComponent" text="Base"/>
          </components>
        </element>
      </elements>
    </component>
  </components>
</node>
)";
        constexpr float kEditedTitleX = 33.0f;
        const Path panelPath = _dir / "nodes" / "Panel.xml";
        WriteFile(panelPath, kCommentedPanel);
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());

        UICanvasComponent& canvas = *Child("Main", 3).GetComponent<UICanvasComponent>();
        const IntrusivePtr<UIElement> title = canvas._elements[0];
        title->style.rect.x = UILength::Px(kEditedTitleX);

        // What UINodeFileSession does, over the temporary folder
        const auto read = [&](StringView ref, String& text, String&) {
            text = ReadFile(_dir / Format("{}.xml", ref).c_str());
            return true;
        };
        const auto write = [&](StringView ref, StringView text, String&) {
            WriteFile(_dir / Format("{}.xml", ref).c_str(), String(text).c_str());
            return true;
        };
        const UINodeFileIo io{read, write};
        const Vector<IntrusivePtr<UIElement>> edited = {title};
        const UINodeFileReport report = SaveUIRectsToNodeFiles(GetScene("Main"), Span<const IntrusivePtr<UIElement>>(edited.data(), edited.size()), io);
        EXPECT_EQ(report.filesWritten, 1u);
        EXPECT_EQ(report.elementsPatched, 1u);
        EXPECT_TRUE(report.notes.empty());
        ASSERT_TRUE(Save(GetScene("Main")));

        // The file differs from the original in the one start tag; the comments stay
        String fileText;
        String ignored;
        ASSERT_TRUE(read("nodes/Panel", fileText, ignored));
        EXPECT_NE(fileText, String(kCommentedPanel));
        EXPECT_NE(fileText.find("<!-- The panel: keep these comments. -->"), String::npos);
        EXPECT_NE(fileText.find("<!-- the title -->"), String::npos);
        EXPECT_NE(fileText.find("x=\"33\" y=\"8\""), String::npos) << fileText.c_str();
        EXPECT_NE(fileText.find("width=\"184\" height=\"30\" fontSize=\"24\""), String::npos);

        // The scene file no longer carries an override
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 3)), "<node ref=\"nodes/Panel\"/>");
        EXPECT_TRUE(_notes.empty());

        // A reload through the saved file lays the element out as the edited one did
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        const SceneNode& reloadedPanel = *Reloaded("Main").GetRootNode().GetChildren()[3];
        const UICanvasComponent* reloadedCanvas = reloadedPanel.GetComponent<UICanvasComponent>().Get();
        ASSERT_NE(reloadedCanvas, nullptr);
        ASSERT_FALSE(reloadedCanvas->_elements.empty());
        EXPECT_EQ(reloadedCanvas->_elements[0]->style.rect, title->style.rect);
    }

    TEST_F(SceneEditorSaveReferencesTest, ADragOfTheViewportIsSavedAsTheOneStartTagOfTheElement) {
        constexpr const char* kCommentedPanel = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- The panel: keep these comments. -->
<node name="Panel">
  <components>
    <component type="TransformComponent" x="10" y="20"/>
    <component type="RectComponent" width="200" height="100"/>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
      <elements>
        <!-- the title -->
        <element type="UIElement" name="Title"
                 x="8" y="8"
                 width="184" height="30" fontSize="24">
          <components>
            <component type="UITextComponent" text="Base"/>
          </components>
        </element>
      </elements>
    </component>
  </components>
</node>
)";
        constexpr float kOutputWidth = 800.0f;
        constexpr float kOutputHeight = 600.0f;
        const Path panelPath = _dir / "nodes" / "Panel.xml";
        WriteFile(panelPath, kCommentedPanel);
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());

        SceneNode& panel = Child("Main", 3);
        const IntrusivePtr<UICanvasComponent> canvas = panel.GetComponent<UICanvasComponent>();
        ASSERT_TRUE(canvas);
        canvas->UpdateLayout(kOutputWidth, kOutputHeight);
        const IntrusivePtr<UIElement> title = canvas->_elements[0];

        // The drag as the viewport runs it: the press, a frame, the release; the commit is what the editor notes for the Save
        UIElementEditSession session;
        UIElementDragInput input;
        input.pointer = {20.0f, 20.0f};
        input.snap = false;
        ASSERT_TRUE(session.BeginHandle(GetScene("Main"), panel, *canvas, *title, UIDragHandle::Body, input.pointer));
        input.pointer = {45.0f, 20.0f};
        session.Update(input);
        session.Finish();
        ASSERT_FALSE(session.IsActive());
        EXPECT_EQ(title->style.rect.x, UILength::Px(33.0f));

        const auto read = [&](StringView ref, String& text, String&) {
            text = ReadFile(_dir / Format("{}.xml", ref).c_str());
            return true;
        };
        const auto write = [&](StringView ref, StringView text, String&) {
            WriteFile(_dir / Format("{}.xml", ref).c_str(), String(text).c_str());
            return true;
        };
        const UINodeFileIo io{read, write};
        const Vector<IntrusivePtr<UIElement>> edited = {title};
        const UINodeFileReport report = SaveUIRectsToNodeFiles(GetScene("Main"), Span<const IntrusivePtr<UIElement>>(edited.data(), edited.size()), io);
        EXPECT_EQ(report.elementsPatched, 1u);

        String fileText;
        String ignored;
        ASSERT_TRUE(read("nodes/Panel", fileText, ignored));
        String expected = String(kCommentedPanel);
        const size_t at = expected.find("x=\"8\" y=\"8\"");
        ASSERT_NE(at, String::npos);
        expected.replace(at, String("x=\"8\"").size(), "x=\"33\"");
        EXPECT_EQ(fileText, expected);
    }

    TEST_F(SceneEditorSaveReferencesTest, SavingTwiceGivesTheSameDocument) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        MoveToX(Require(Child("Main", 0).GetComponent<TransformComponent>()), kEditedX);

        ASSERT_TRUE(Save(GetScene("Main")));
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(Save(GetScene("Main")));

        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);
        EXPECT_EQ(CountScenes(ConfigRoot()), 2u);
    }

    /// The entry's reproduction: a save of a hand-written file shows in a diff what was changed and nothing else
    TEST_F(SceneEditorSaveReferencesTest, ASaveOfAHandWrittenFileTouchesOnlyTheLineOfTheChangedField) {
        SpriteEntry entry;
        entry.name = HandWrittenSprite();
        entry.texturePath = "assets/editor_save_probe.png"_intern;
        entry.srcRect = Rect{0.0f, 0.0f, 16.0f, 16.0f};
        CoreManager::GetTextureLibrary().AddOrUpdate(eastl::move(entry));
        ASSERT_NO_FATAL_FAILURE(LoadHandWrittenFile());

        ASSERT_TRUE(Save(GetScene("Main")));
        ASSERT_TRUE(_document.SaveToFile(SavedPath()));
        EXPECT_EQ(ReadFile(SavedPath()), kHandWrittenXml);

        MoveToX(Require(Child("Main", 0).GetComponent<TransformComponent>()), kEditedX);
        ASSERT_TRUE(Save(GetScene("Main")));
        ASSERT_TRUE(_document.SaveToFile(SavedPath()));

        String expected = kHandWrittenXml;
        constexpr StringView kOldX = "x=\"0\"";
        const size_t at = expected.find(kOldX.data());
        ASSERT_NE(at, String::npos);
        expected.replace(at, kOldX.size(), "x=\"77\"");
        EXPECT_EQ(ReadFile(SavedPath()), expected);
        EXPECT_TRUE(_notes.empty());
    }

    TEST_F(SceneEditorSaveReferencesTest, AShownCanvasWithAHiddenDeepElementIsOneAttributeAndOnePatchAndTheRestFollowsTheNodeFile) {
        ASSERT_NO_FATAL_FAILURE(LoadSetupScene(R"(<node ref="nodes/Setup"/>)"));
        Scene& scene = GetScene("Main");

        ASSERT_TRUE(UICanvasComponent::SetVisibleByName(scene, "Setup"_intern, true));
        ASSERT_TRUE(UICanvasComponent::SetElementVisibleByName(scene, "Seat"_intern, false));
        ASSERT_TRUE(Save(scene));

        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Setup\"><components><component type=\"UICanvasComponent\" visible=\"true\">"
                                                               "<patch-set at-path=\"elements[Plate].children[Seat]\" visible=\"false\"/></component></components></node>");
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));

        String later(kSetupFile);
        later.replace(later.find("Base"), 4, "Later");
        WriteFile(_dir / "nodes" / "Setup.xml", later);
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());

        EXPECT_FALSE(SetupElement(Reloaded("Main"), 0).style.visible);
        const Vector<String> texts = ComponentTexts(*Reloaded("Main").GetRootNode().GetChildren().front());
        EXPECT_TRUE(eastl::any_of(texts.begin(), texts.end(), [](const String& text) { return text.find("text=\"Later\"") != String::npos; }));
    }

    TEST_F(SceneEditorSaveReferencesTest, AWholeListOverrideStaysUntilItsCanvasIsEditedAndThenBecomesPatches) {
        ASSERT_NO_FATAL_FAILURE(LoadSetupScene(kSetupWholeListRef));
        Scene& scene = GetScene("Main");
        const String before = XmlText(ConfigRoot());

        ASSERT_TRUE(Save(scene));

        EXPECT_EQ(XmlText(ConfigRoot()), before);

        ASSERT_TRUE(UICanvasComponent::SetElementVisibleByName(scene, "Title"_intern, false));
        ASSERT_TRUE(Save(scene));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Setup\"><components><component type=\"UICanvasComponent\" visible=\"true\">"
                                                               "<patch-set at-path=\"elements[Plate].children[Seat]\" visible=\"false\"/>"
                                                               "<patch-set at-path=\"elements[Plate].children[Title]\" visible=\"false\"/></component></components></node>");
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));

        // A change back to what the node file says takes its patch away
        ASSERT_TRUE(UICanvasComponent::SetElementVisibleByName(scene, "Seat"_intern, true));
        ASSERT_TRUE(Save(scene));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Setup\"><components><component type=\"UICanvasComponent\" visible=\"true\">"
                                                               "<patch-set at-path=\"elements[Plate].children[Title]\" visible=\"false\"/></component></components></node>");
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ASSERT_NO_FATAL_FAILURE(ExpectReloadedEqualsLive("Main"));
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInstanceStaysAsItLivesWhenItsNodeFileChangedBeforeTheSave) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        String changed = kBoxFile;
        constexpr StringView kOldX = "x=\"1\"";
        const size_t at = changed.find(kOldX.data());
        ASSERT_NE(at, String::npos);
        changed.replace(at, kOldX.size(), "x=\"9\"");
        WriteFile(_dir / "nodes" / "Box.xml", changed);

        ASSERT_TRUE(Save(GetScene("Main")));

        // The bare reference now has to say what the live node holds; the one that overrides `x` already says it
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), R"(<node ref="nodes/Box"><components><component type="TransformComponent" x="1"/></components></node>)");
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 2)), kBoxOverrideRef);
        EXPECT_TRUE(_notes.empty());
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        ExpectReloadedEqualsLive("Main");
    }

    TEST_F(SceneEditorSaveTest, ChildNodesAreSavedNestedInFileOrder) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        Scene& game = *_manager->GetActiveScene();
        SceneNode* board = FindTopLevelNode(game, "Board"_intern);
        ASSERT_NE(board, nullptr);

        // A runtime AddChild (the editor's "Add Child"), a grandchild with a component and a sibling after it
        auto first = board->AddChild("First"_intern);
        first->SetGenerated(false);
        auto grandchild = first->AddChild("Grand"_intern);
        grandchild->SetGenerated(false);
        auto quad = New<QuadRendererComponent>();
        quad->_color = Color{4, 5, 6, 255};
        grandchild->AddComponent(quad);
        auto second = board->AddChild("Second"_intern);
        second->SetGenerated(false);
        second->SetLayer(kPieceLayer);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), game));

        const pugi::xml_node boardEl = SavedNode(ConfigRoot(), "Game", 0);
        const pugi::xml_node childrenEl = boardEl.child("children");
        ASSERT_TRUE(childrenEl);
        EXPECT_TRUE(boardEl.child("components"));
        EXPECT_TRUE(boardEl.child("components").next_sibling() == childrenEl);
        EXPECT_STREQ(childrenEl.first_child().attribute("name").as_string(), "First");
        EXPECT_STREQ(childrenEl.first_child().next_sibling().attribute("name").as_string(), "Second");
        EXPECT_EQ(childrenEl.first_child().next_sibling().attribute("layer").as_int(), kPieceLayer);
        EXPECT_FALSE(childrenEl.first_child().child("components"));
        EXPECT_STREQ(childrenEl.first_child().child("children").first_child().attribute("name").as_string(), "Grand");
        // A node without children writes no <children>
        EXPECT_FALSE(SavedNode(ConfigRoot(), "Game", 1).child("children"));

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        SceneNode* savedBoard = FindTopLevelNode(Reloaded("Game"), "Board"_intern);
        ASSERT_NE(savedBoard, nullptr);
        ASSERT_EQ(savedBoard->GetChildren().size(), 2u);
        EXPECT_EQ(savedBoard->GetChildren()[0]->GetName(), "First"_intern);
        EXPECT_EQ(savedBoard->GetChildren()[1]->GetName(), "Second"_intern);
        EXPECT_EQ(savedBoard->GetChildren()[1]->GetLayer(), kPieceLayer);
        ASSERT_EQ(savedBoard->GetChildren()[0]->GetChildren().size(), 1u);
        const auto& savedGrand = savedBoard->GetChildren()[0]->GetChildren()[0];
        EXPECT_EQ(savedGrand->GetParent(), savedBoard->GetChildren()[0].Get());
        ASSERT_TRUE(savedGrand->GetComponent<QuadRendererComponent>());
        EXPECT_EQ(Require(savedGrand->GetComponent<QuadRendererComponent>())._color.g, 5);
    }

    TEST_F(SceneEditorSaveTest, ALoadedNestedTreeSurvivesASaveUnchanged) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kNestedScenesXml));
        Scene& main = GetScene("Main");

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_EQ(TreeOf(Reloaded("Main").GetRootNode()), TreeOf(main.GetRootNode()));
        EXPECT_EQ(TreeOf(main.GetRootNode()), "Left Inner. Deep.. Last. Right");
        const SceneNode* inner = FindNodeBelow(Reloaded("Main").GetRootNode(), "Inner");
        ASSERT_NE(inner, nullptr);
        EXPECT_EQ(inner->GetLayer(), kInnerLayer);
        EXPECT_FLOAT_EQ(Require(inner->GetComponent<TransformComponent>()).GetPosition2D().x, kInnerX);
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));
        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);
    }

    TEST_F(SceneEditorSaveTest, TheEditorFlagsAreNotSaved) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kNestedScenesXml));
        Scene& main = GetScene("Main");
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));
        const String plain = XmlTextIndented(ConfigRoot());

        // Tree: Left (Inner (Deep), Last), Right
        ASSERT_FALSE(main.GetRootNode().GetChildren().empty());
        SceneNode& left = *main.GetRootNode().GetChildren()[0];
        ASSERT_FALSE(left.GetChildren().empty());
        SceneNode* inner = left.GetChildren()[0].Get();
        ASSERT_EQ(inner->GetName(), "Inner"_intern);
        inner->SetEditorFlags(EditorFlags::Hidden | EditorFlags::Locked);
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));

        EXPECT_EQ(XmlTextIndented(ConfigRoot()), plain);
    }

    TEST_F(SceneEditorSaveReferencesTest, ChildrenOfAnInstanceArePatchesAndTheRestFollowsTheNodeFile) {
        WriteFile(_dir / "nodes" / "Tree.xml", kTreeFile);
        ASSERT_TRUE(_document.LoadFromString(SceneConfigText(R"(<node ref="nodes/Tree"/>)")));
        _manager = LoadSceneManager(_document.GetRoot(), _loader);
        _manager->Initialize();
        SceneNode& label = Require(FindNodeBelow(Child("Main", 0), "Label"));
        MoveToX(Require(label.GetComponent<TransformComponent>()), kEditedX);
        label.AddChild("Mark"_intern)->SetGenerated(false);

        ASSERT_TRUE(Save(GetScene("Main")));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Tree\"><patch-set at-path=\"children[Label].components[type=TransformComponent]\" x=\"77\"/>"
                                                               "<patch-add at-path=\"children[Label].children[Mark]\"><node name=\"Mark\"/></patch-add></node>");
        const String once = XmlTextIndented(ConfigRoot());
        ASSERT_TRUE(Save(GetScene("Main")));
        EXPECT_EQ(XmlTextIndented(ConfigRoot()), once);
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        EXPECT_EQ(AuthoredNodesText(Reloaded("Main").GetRootNode()), AuthoredNodesText(GetScene("Main").GetRootNode()));

        String later(kTreeFile);
        later.replace(later.find("x=\"3\""), 5, "x=\"9\"");
        WriteFile(_dir / "nodes" / "Tree.xml", later);
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        const SceneNode& other = Require(FindNodeBelow(Reloaded("Main").GetRootNode(), "Other"));
        EXPECT_FLOAT_EQ(Require(other.GetComponent<TransformComponent>()).GetPosition2D().x, 9.0f);
    }

    TEST_F(SceneEditorSaveReferencesTest, ASaveKeepsThePatchesOfAReferenceThatItDoesNotChange) {
        WriteFile(_dir / "nodes" / "Tree.xml", kTreeFile);
        ASSERT_TRUE(_document.LoadFromString(SceneConfigText(R"(<node ref="nodes/Tree"><patch-add at-path="children[Last]"><node name="Last"/></patch-add>
<!-- ghost --><patch-set at-path="children[Ghost]" layer="1"/><!-- label --><patch-set layer="2" at-path="children[name=Label]"/></node>)")));
        _manager = LoadSceneManager(_document.GetRoot(), _loader);
        _manager->Initialize();
        SceneNode& tree = Child("Main", 0);
        Require(FindNodeBelow(tree, "Label")).SetLayer(5);
        const IntrusivePtr<SceneNode> first = tree.AddChild("First"_intern);
        first->SetGenerated(false);
        ASSERT_TRUE(GetScene("Main").MoveNode(*first, &tree, 2));

        ASSERT_TRUE(Save(GetScene("Main")));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)),
                  "<node ref=\"nodes/Tree\"><patch-add at-path=\"children[First]\"><node name=\"First\"/></patch-add><patch-add at-path=\"children[Last]\"><node name=\"Last\"/></patch-add>"
                  "<!-- ghost --><patch-set at-path=\"children[Ghost]\" layer=\"1\"/><!-- label --><patch-set layer=\"5\" at-path=\"children[name=Label]\"/></node>");
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        EXPECT_EQ(AuthoredNodesText(Reloaded("Main").GetRootNode()), AuthoredNodesText(GetScene("Main").GetRootNode()));
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInstanceAddedUnderAnInstanceIsAReferenceInItsPatch) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        Scene& main = GetScene("Main");
        pugi::xml_document reference;
        reference.append_child("node").append_attribute("ref").set_value("nodes/Box");
        const auto instance = main.InstantiateNode(reference.document_element(), _loader, &Child("Main", 0));
        ASSERT_TRUE(instance);
        instance->SetGenerated(false);

        ASSERT_TRUE(Save(main));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), R"(<node ref="nodes/Box"><patch-add at-path="children[Box]"><node ref="nodes/Box" name="Box"/></patch-add></node>)");
        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        EXPECT_EQ(AuthoredNodesText(Reloaded("Main").GetRootNode()), AuthoredNodesText(main.GetRootNode()));
        EXPECT_EQ(Require(At(Reloaded("Main").GetRootNode().GetChildren()[0]->GetChildren(), 0)).GetSourceRef(), "nodes/Box"_intern);
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInstanceUnderAnInlineNodeIsAReference) {
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        Scene& main = GetScene("Main");
        pugi::xml_document reference;
        reference.append_child("node").append_attribute("ref").set_value("nodes/Box");
        const auto instance = main.InstantiateNode(reference.document_element(), _loader, &Child("Main", 1));
        ASSERT_TRUE(instance);
        instance->SetGenerated(false);  // stands for an instance the user put there

        ASSERT_TRUE(Save(main));

        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 1).child("children")), R"(<children><node ref="nodes/Box" name="Box"/></children>)");
        EXPECT_FALSE(HasAttributeBelow(ConfigRoot(), "sourceRef"));

        ASSERT_NO_FATAL_FAILURE(SaveAndReloadSplit());
        const SceneNode& loaded = Require(At(Reloaded("Main").GetRootNode().GetChildren()[1]->GetChildren(), 0));
        EXPECT_EQ(loaded.GetSourceRef(), "nodes/Box"_intern);
        EXPECT_EQ(ComponentTexts(loaded), ComponentTexts(*Child("Main", 1).GetChildren()[0]));
    }

    TEST_F(SceneEditorSaveReferencesTest, TheNodeFilePatchGoesToTheContentOverlayAndTheSourceStaysAsItWas) {
        constexpr float kFirstX = 33.0f;
        constexpr float kSecondX = 44.0f;
        const Path root = _dir / "root";
        const Path source = root / "config" / "nodes" / "Panel.xml";
        const Path overlayCopy = _dir / "overlay" / "config" / "nodes" / "Panel.xml";
        WriteFile(source, kPanelFile);
        FileSystem fileSystem;
        fileSystem.AddContentRoot(root);
        ASSERT_TRUE(fileSystem.SetContentOverlay(_dir / "overlay"));
        fileSystem.Initialize();
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        const IntrusivePtr<UIElement> title = Child("Main", 3).GetComponent<UICanvasComponent>()->_elements[0];
        UINodeFileSession session;

        title->style.rect.x = UILength::Px(kFirstX);
        session.Note(title);
        EXPECT_EQ(session.Save(GetScene("Main"), fileSystem).filesWritten, 1u);
        EXPECT_EQ(ReadFile(source), String(kPanelFile));
        EXPECT_NE(ReadFile(overlayCopy).find("x=\"33\""), String::npos);

        // The second save patches the overlay's copy: a lookup finds it before the source
        title->style.rect.x = UILength::Px(kSecondX);
        session.Note(title);
        EXPECT_EQ(session.Save(GetScene("Main"), fileSystem).filesWritten, 1u);
        EXPECT_EQ(ReadFile(source), String(kPanelFile));
        EXPECT_NE(ReadFile(overlayCopy).find("x=\"44\""), String::npos);
    }

    /// The split scenes loaded as the editor loads them: through the images of a file system over the temporary folder, which a NodeFileSync applies changes to
    class SceneEditorNodeFileSaveTest : public SceneEditorSaveReferencesTest {
    protected:
        void SetUp() override {
            SceneEditorSaveReferencesTest::SetUp();
            // A file that is read through a file system says its content version
            WriteNodeFile("Box", kBoxFile);
            WriteNodeFile("Panel", kPanelFile);
            ASSERT_TRUE(_files.Mount(MountPoints::config, _dir));
            _loader = _images.MakeLoader();
            ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
            EngineEnvironment::UseSceneManager(_manager);
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetPlaySession().BeginEditing();
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetSceneEditHistory().Clear();
            EngineEnvironment::UseSceneManager({});
            SceneEditorSaveReferencesTest::TearDown();
        }

        void WriteNodeFile(StringView name, const char* text) const {
            String versioned = text;
            versioned.insert(versioned.find('>'), Format(R"( contentVersion="{}")", kContentVersion));
            WriteFile(_dir / "nodes" / Format("{}.xml", name), versioned);
        }

        FileSystem _files;
        NodeFileImages _images{_files};
        NodeFileSync _sync{_images};
    };

    TEST_F(SceneEditorNodeFileSaveTest, ARectSavedIntoItsNodeFileIsNoOverrideOfTheSceneAndStaysUndoable) {
        constexpr float kEditedTitleX = 33.0f;
        Scene& scene = GetScene("Main");
        const IntrusivePtr<UICanvasComponent> canvas = Child("Main", 3).GetComponent<UICanvasComponent>();
        ASSERT_TRUE(canvas);
        const IntrusivePtr<UIElement> title = canvas->_elements[0];
        const UILength authored = title->style.rect.x;
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        SceneEditCapture capture;
        IComponent* const edited[] = {canvas.Get()};
        history.BeginEdit(scene, capture, edited);
        title->style.rect.x = UILength::Px(kEditedTitleX);
        ASSERT_TRUE(history.CommitEdit(scene, capture, "Move the title"));
        UINodeFileSession session;
        session.Note(title);

        // As the editor's Save does it
        ASSERT_EQ(session.Save(scene, _files).filesWritten, 1u);
        EXPECT_EQ(_sync.Apply(), 0u) << "the file holds what the instance holds";
        ASSERT_TRUE(Save(scene));

        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 3)), "<node ref=\"nodes/Panel\"/>");
        history.Undo(scene);
        EXPECT_EQ(title->style.rect.x, authored);
    }

    namespace {

        // The canonical spelling of Save's output: fields in reflection order, none of them a default, no view size on the scene
        constexpr const char* kCanonicalScenesXml =
            R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>)"
            R"(<node name="Hero" layer="2"><components>)"
            R"(<component type="TransformComponent" x="10" y="20"><rotation x="0" y="0" z="0.38268343" w="0.9238795"/></component><component type="RectComponent" width="300" height="50"/>)"
            R"(<component type="QuadRendererComponent"><color r="0" g="255" b="0" a="255"/></component>)"
            R"(<component type="SpriteRendererComponent" spriteId="Hero" flipX="true"/>)"
            R"(</components><children><node name="Shadow"><components><component type="TransformComponent"/><component type="RectComponent" width="5"/></components></node></children></node>)"
            R"(<node name="Empty"/>)"
            R"(</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kMakerScenesXml = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>)"
                                                R"(<node name="Maker"><components><component type="GeneratingTestComponent" count="3"/></components></node>)"
                                                R"(<node name="Plain"/>)"
                                                R"(</nodes></scene></scenes></SceneManager>)";

        constexpr size_t kMadeParts = 3;

        size_t CountNodeElements(pugi::xml_node node) {
            size_t count = 0;
            for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
                count += (StringView{child.name()} == "node" ? 1u : 0u) + CountNodeElements(child);
            }
            return count;
        }

        SceneNode& MakerNode(Scene& scene) {
            SceneNode* maker = FindTopLevelNode(scene, "Maker"_intern);
            EXPECT_NE(maker, nullptr);
            return Require(maker);
        }

    }  // namespace

    /// What Save leaves out: a node made at run time is made again at the next load, a default field loads as the default
    TEST_F(SceneEditorSaveTest, GeneratedNodesAreNotWrittenAndDoNotMultiplyAcrossSaves) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kMakerScenesXml));
        Scene& main = GetScene("Main");
        ASSERT_EQ(MakerNode(main).GetChildren().size(), kMadeParts);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));
        const String first = XmlTextIndented(ConfigRoot());

        const pugi::xml_node nodes = FindSceneElement(ConfigRoot(), "Main").child("nodes");
        EXPECT_EQ(CountNodeElements(nodes), 2u);
        EXPECT_FALSE(nodes.first_child().child("children"));

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        ASSERT_EQ(MakerNode(Reloaded("Main")).GetChildren().size(), kMadeParts);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), Reloaded("Main")));
        EXPECT_EQ(XmlTextIndented(ConfigRoot()), first);
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_EQ(MakerNode(Reloaded("Main")).GetChildren().size(), kMadeParts);
    }

    TEST_F(SceneEditorSaveTest, OnlyTheAuthoredChildrenOfANodeAreWritten) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kMakerScenesXml));
        Scene& main = GetScene("Main");
        SceneNode& maker = MakerNode(main);
        maker.AddChild("Mine"_intern)->SetGenerated(false);

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));

        const pugi::xml_node children = SavedNode(ConfigRoot(), "Main", 0).child("children");
        ASSERT_TRUE(children);
        EXPECT_STREQ(children.first_child().attribute("name").as_string(), "Mine");
        EXPECT_FALSE(children.first_child().next_sibling());

        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_EQ(MakerNode(Reloaded("Main")).GetChildren().size(), kMadeParts + 1);
    }

    TEST_F(SceneEditorSaveTest, AnAuthoredNodeUnderAGeneratedOneIsNotWrittenAndIsNoted) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kMakerScenesXml));
        Scene& main = GetScene("Main");
        SceneNode& part = *MakerNode(main).GetChildren()[0];
        part.AddChild("Deep"_intern)->SetGenerated(false);
        Vector<String> notes;

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main, nullptr, &notes));

        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes[0].find("node 'Deep'"), String::npos) << notes[0].c_str();
        EXPECT_NE(notes[0].find("made at run time"), String::npos) << notes[0].c_str();
        EXPECT_EQ(CountNodeElements(FindSceneElement(ConfigRoot(), "Main").child("nodes")), 2u);
    }

    TEST_F(SceneEditorSaveTest, TheCountOfNodesLeftOutIsOfTheTopmostAuthoredOnes) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kMakerScenesXml));
        Scene& main = GetScene("Main");
        EXPECT_EQ(CountAuthoredNodesLeftOut(main.GetRootNode()), 0u);
        SceneNode& part = *MakerNode(main).GetChildren()[0];
        const IntrusivePtr<SceneNode> deep = part.AddChild("Deep"_intern);
        deep->SetGenerated(false);
        deep->AddChild("Deeper"_intern)->SetGenerated(false);

        EXPECT_EQ(CountAuthoredNodesLeftOut(main.GetRootNode()), 1u);
    }

    TEST_F(SceneEditorSaveReferencesTest, AGeneratedInstanceOfANodeFileWithChildrenLeavesNothingToCount) {
        WriteFile(_dir / "nodes" / "Group.xml", R"(<node name="Group"><children><node name="Part"/></children></node>)");
        ASSERT_NO_FATAL_FAILURE(LoadSplitScenes());
        Scene& main = GetScene("Main");
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(R"(<node ref="nodes/Group"/>)"));

        const auto instance = main.InstantiateNode(reference.document_element(), _loader);
        ASSERT_TRUE(instance);
        ASSERT_TRUE(instance->IsGenerated());
        ASSERT_EQ(instance->GetChildren().size(), 1u);

        EXPECT_EQ(CountAuthoredNodesLeftOut(main.GetRootNode()), 0u);
    }

    TEST_F(SceneEditorSaveReferencesTest, AnInstanceWhoseComponentMakesChildrenIsStillAReference) {
        WriteFile(_dir / "nodes" / "Maker.xml", R"(<node name="Maker"><components><component type="GeneratingTestComponent" count="2"/></components></node>)");
        ASSERT_TRUE(_document.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node ref="nodes/Maker"/></nodes></scene></scenes></SceneManager>)"));
        _manager = LoadSceneManager(_document.GetRoot(), _loader);
        _manager->Initialize();
        Scene& main = GetScene("Main");
        ASSERT_EQ(Child("Main", 0).GetChildren().size(), 2u);

        ASSERT_TRUE(Save(main));

        EXPECT_EQ(XmlText(SavedNode(ConfigRoot(), "Main", 0)), "<node ref=\"nodes/Maker\"/>");
        EXPECT_TRUE(_notes.empty());
    }

    /// The contract: unedited input in its canonical spelling is saved as the same `<scene>` text (the whole file is not promised: pugixml rewrites the spacing between elements)
    TEST_F(SceneEditorSaveTest, AnUneditedSceneInCanonicalSpellingIsWrittenBackAsItWas) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kCanonicalScenesXml));
        const String before = XmlText(FindSceneElement(ConfigRoot(), "Main"));

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), GetScene("Main")));

        EXPECT_EQ(XmlText(FindSceneElement(ConfigRoot(), "Main")), before);
    }

    TEST_F(SceneEditorSaveTest, AnEditOfOneFieldChangesOnlyThatFieldInTheOutput) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kCanonicalScenesXml));
        String expected = XmlText(FindSceneElement(ConfigRoot(), "Main"));
        constexpr StringView kOldX = "x=\"10\"";
        const size_t at = expected.find(kOldX.data());
        ASSERT_NE(at, String::npos);
        expected.replace(at, kOldX.size(), "x=\"11\"");

        Scene& main = GetScene("Main");
        MoveToX(*Require(FindTopLevelNode(main, "Hero"_intern)).GetComponent<TransformComponent>(), 11.0f);
        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));

        EXPECT_EQ(XmlText(FindSceneElement(ConfigRoot(), "Main")), expected);
    }

    TEST_F(SceneEditorSaveTest, ADisabledComponentIsSavedAsEnabledFalseAndAnEnabledOneWithoutTheAttribute) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kCanonicalScenesXml));
        Scene& main = GetScene("Main");
        const auto transform = Require(FindTopLevelNode(main, "Hero"_intern)).GetComponent<TransformComponent>();
        ASSERT_TRUE(transform);
        transform->SetEnabled(false);
        String expected = XmlText(FindSceneElement(ConfigRoot(), "Main"));
        // An attribute that the element did not have is written after its last one
        constexpr StringView kLastAttribute = "y=\"20\"";
        const size_t at = expected.find(kLastAttribute.data());
        ASSERT_NE(at, String::npos);
        expected.insert(at + kLastAttribute.size(), " enabled=\"false\"");

        ASSERT_TRUE(WriteSceneToConfig(ConfigRoot(), main));

        EXPECT_EQ(XmlText(FindSceneElement(ConfigRoot(), "Main")), expected);
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        const SceneNode& hero = Require(FindTopLevelNode(Reloaded("Main"), "Hero"_intern));
        EXPECT_FALSE(Require(hero.GetComponent<TransformComponent>()).IsEnabled());
    }

    /// RemoveSceneFromConfig over a ConfigManager of its own, whose SceneConfig is a file of the test's folder
    class SceneEditorRemoveSceneTest : public SceneEditorSaveTest {
    protected:
        static constexpr StringView kConfigText = R"(<?xml version="1.0"?>
<SceneManager contentVersion="{}">
  <scenes>
    <!-- the first -->
    <scene type="Scene" name="Game"><nodes><node name="Board"/></nodes></scene>
    <!-- the menu -->
    <scene type="Scene" name="Menu"><nodes><node name="Title"/></nodes></scene>
    <scene type="Scene" name="Credits"/>
  </scenes>
</SceneManager>
)";

        void SetUp() override {
            SceneEditorSaveTest::SetUp();
            WriteFile(SavedPath(), Format(kConfigText, kContentVersion));
            ASSERT_TRUE(_files.Mount(MountPoints::config, _dir));
            _configs.Initialize();
        }

        [[nodiscard]] pugi::xml_node CachedScene(StringView name) {
            return BECore::FindSceneElement(_configs.GetConfig(ConfigNames::scene).GetPugiNode(), name);
        }

        FileSystem _files;
        ConfigManager _configs{_files};
    };

    TEST_F(SceneEditorRemoveSceneTest, OnlyTheElementOfTheSceneLeavesTheFile) {
        ASSERT_TRUE(RemoveSceneFromConfig(_configs, "Menu").has_value());

        const String after = ReadFile(SavedPath());
        EXPECT_EQ(after.find("Menu\""), String::npos);
        EXPECT_EQ(after.find("Title"), String::npos);
        for (const StringView kept : {"<!-- the first -->", "<!-- the menu -->", R"(name="Game")", R"(<node name="Board")", R"(name="Credits")"}) {
            EXPECT_NE(after.find(kept.data()), String::npos) << String(kept.data(), kept.size()).c_str() << " in\n" << after.c_str();
        }
        EXPECT_FALSE(CachedScene("Menu"));
    }

    TEST_F(SceneEditorRemoveSceneTest, ASceneWithNoElementIsNoErrorAndTheFileIsNotWritten) {
        const String before = ReadFile(SavedPath());

        ASSERT_TRUE(RemoveSceneFromConfig(_configs, "Unsaved").has_value());

        EXPECT_EQ(ReadFile(SavedPath()), before);
    }

    TEST_F(SceneEditorRemoveSceneTest, AFailedWriteIsAnErrorAndTheElementStaysInItsPlace) {
        // A folder where the file was: the write cannot replace it
        ASSERT_TRUE(RemoveFile(SavedPath().View()));
        MakeDirectory(SavedPath() / "taken");

        EXPECT_FALSE(RemoveSceneFromConfig(_configs, "Menu").has_value());

        const pugi::xml_node menu = CachedScene("Menu");
        ASSERT_TRUE(menu);
        EXPECT_EQ(StringView(menu.next_sibling("scene").attribute("name").as_string()), "Credits");
        EXPECT_EQ(StringView(menu.previous_sibling("scene").attribute("name").as_string()), "Game");
    }

    /// The unsaved mark of the Scene Editor itself, which needs the engine services
    class SceneEditorUnsavedTest : public SceneEditorSaveTest {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            SceneEditorSaveTest::SetUp();
            // The mark is the history's, which lasts as long as the process
            CoreManager::GetSceneEditHistory().Clear();
        }

        void TearDown() override {
            // While the editor's scenes are there: a Stop puts them back
            CoreManager::GetPlaySession().Stop();
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            SceneEditorSaveTest::TearDown();
            CoreManager::GetSceneEditHistory().Clear();
        }

        /// The editor's widget over `Game`, the active scene
        IntrusivePtr<SceneEditorWidget> EditGame() {
            _manager->SetActiveScene("Game"_intern);
            EngineEnvironment::UseSceneManager(_manager);
            const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
            XmlDeserializer config;
            EXPECT_TRUE(editor->Initialize(config));
            return editor;
        }

        /// A finished drag in the viewport of the element `Dragged` of the top node `Board` of `Game`: one step of the history
        void DragElementOfBoard() {
            Scene& game = GetScene("Game");
            SceneNode& board = Require(FindTopLevelNode(game, "Board"_intern));
            const IntrusivePtr<UIElement> element(Require(board.GetComponent<UICanvasComponent>()).GetRoot().FindByName("Dragged"_intern));
            ASSERT_TRUE(element);
            const UIRectSpec start = element->style.rect;
            UIRectDragEvent::Emit(UIRectDragPhase::Begin, &game, &board, element.Get(), start, start, true);
            element->style.rect.x.value += 10.0f;
            UIRectDragEvent::Emit(UIRectDragPhase::Commit, &game, &board, element.Get(), start, element->style.rect, true);
        }
    };

    TEST_F(SceneEditorUnsavedTest, AControlWriteIsUnsavedForANodeOfTheActiveSceneThatSaveWrites) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        EngineEnvironment::UseSceneManager(_manager);
        const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
        XmlDeserializer config;
        ASSERT_TRUE(editor->Initialize(config));
        Scene& game = GetScene("Game");
        SceneNode& board = Require(FindTopLevelNode(game, "Board"_intern));
        const IntrusivePtr<SceneNode> spawned = game.CreateNode("Spawned"_intern, &board);
        const IntrusivePtr<SceneNode> below = game.CreateNode("Below"_intern, spawned.Get());
        below->SetGenerated(false);
        Scene& menu = GetScene("Menu");

        SceneEvents::SceneNodeEditedEvent::Emit(&game, spawned.Get());
        SceneEvents::SceneNodeEditedEvent::Emit(&game, below.Get());
        SceneEvents::SceneNodeEditedEvent::Emit(&menu, &Require(FindTopLevelNode(menu, "Title"_intern)));
        EXPECT_FALSE(editor->GetInspected().dirty);

        SceneEvents::SceneNodeEditedEvent::Emit(&game, &board);

        EXPECT_TRUE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorUnsavedTest, ASaveByAControlClientClearsTheFlagOfTheActiveSceneUnlessNodeFileEditsWait) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);
        EngineEnvironment::UseSceneManager(_manager);
        const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
        XmlDeserializer config;
        ASSERT_TRUE(editor->Initialize(config));
        Scene& game = GetScene("Game");
        SceneNode& board = Require(FindTopLevelNode(game, "Board"_intern));
        SceneEvents::SceneNodeEditedEvent::Emit(&game, &board);

        SceneEvents::SceneSavedEvent::Emit(&GetScene("Menu"));
        EXPECT_TRUE(editor->GetInspected().dirty);
        SceneEvents::SceneSavedEvent::Emit(&game);
        EXPECT_FALSE(editor->GetInspected().dirty);

        // A drag in the only instance of a node file waits for the editor's own Save, which writes that file
        board.SetSourceRef("nodes/Board"_intern);
        board.AddComponent(New<UICanvasComponent>());
        Require(board.GetComponent<UICanvasComponent>()).GetRoot().AddChild("Dragged"_intern);
        DragElementOfBoard();
        SceneEvents::SceneSavedEvent::Emit(&game);

        EXPECT_TRUE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorUnsavedTest, ASaveByAControlClientClearsTheMarkOfARectWrittenIntoTheSceneFileAfterAPlay) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kInlineCanvasXml));
        const IntrusivePtr<SceneEditorWidget> editor = EditGame();
        DragElementOfBoard();
        PlaySession& session = CoreManager::GetPlaySession();
        session.BeginEditing();
        session.Play(true);
        _manager->SetActiveScene("Menu"_intern);
        session.Stop();
        ASSERT_TRUE(editor->GetInspected().dirty) << "the drag was not saved yet";

        SceneEvents::SceneSavedEvent::Emit(&GetScene("Game"));

        EXPECT_FALSE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorUnsavedTest, ASaveByAControlClientClearsTheMarkOfARectThatWasTakenBackOrRedone) {
        ASSERT_NO_FATAL_FAILURE(LoadOwnScenes(kInlineCanvasXml));
        const IntrusivePtr<SceneEditorWidget> editor = EditGame();
        Scene& game = GetScene("Game");
        DragElementOfBoard();
        SceneEvents::SceneSavedEvent::Emit(&game);
        EXPECT_FALSE(editor->GetInspected().dirty);

        CoreManager::GetSceneEditHistory().Undo(game);
        ASSERT_TRUE(editor->GetInspected().dirty);
        SceneEvents::SceneSavedEvent::Emit(&game);
        EXPECT_FALSE(editor->GetInspected().dirty);

        CoreManager::GetSceneEditHistory().Redo(game);
        ASSERT_TRUE(editor->GetInspected().dirty);
        SceneEvents::SceneSavedEvent::Emit(&game);
        EXPECT_FALSE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorUnsavedTest, DuringAPlayTheSceneIsBlockedAndSaveAllLeavesItUnwritten) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        const IntrusivePtr<SceneEditorWidget> editor = EditGame();
        Scene& game = GetScene("Game");
        SceneEvents::SceneNodeEditedEvent::Emit(&game, &Require(FindTopLevelNode(game, "Board"_intern)));
        PlaySession& session = CoreManager::GetPlaySession();
        session.BeginEditing();
        session.Play(true);
        EditorDocuments& documents = CoreManager::GetEditorDocuments();

        const EditorUnsavedDocuments playing = documents.CollectUnsaved();
        documents.SaveAll();

        EXPECT_TRUE(playing.saveable.empty());
        ASSERT_EQ(playing.blocked.size(), 1u);
        EXPECT_EQ(playing.blocked.front().id, "scene:Game");
        EXPECT_TRUE(editor->GetInspected().dirty);

        session.Stop();
        EXPECT_EQ(documents.CollectUnsaved().saveable.size(), 1u);
    }

    TEST_F(SceneEditorUnsavedTest, ASavedSceneStaysCleanThroughAPlayThatShowsAnotherOne) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        const IntrusivePtr<SceneEditorWidget> editor = EditGame();
        Scene& game = GetScene("Game");
        SceneEvents::SceneNodeEditedEvent::Emit(&game, &Require(FindTopLevelNode(game, "Board"_intern)));
        SceneEvents::SceneSavedEvent::Emit(&game);
        PlaySession& session = CoreManager::GetPlaySession();
        session.BeginEditing();
        session.Play(true);
        _manager->SetActiveScene("Menu"_intern);
        // What the inspector does for the scene it shows during the Play
        CoreManager::GetSceneEditHistory().Bind(GetScene("Menu"));
        session.Stop();

        EXPECT_FALSE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorUnsavedTest, AFailedSaveAsksForOneErrorToastAndStaysDirty) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        WriteFile(SavedPath(), kScenesXml);
        FileSystem files;
        ASSERT_TRUE(files.Mount(MountPoints::config, _dir));
        ConfigManager configs{files};
        configs.Initialize();
        const IntrusivePtr<SceneEditorWidget> editor = EditGame();
        editor->SetConfigManager(configs);
        Scene& game = GetScene("Game");
        SceneEvents::SceneNodeEditedEvent::Emit(&game, &Require(FindTopLevelNode(game, "Board"_intern)));
        // A folder where the file was: the write cannot replace it
        ASSERT_TRUE(RemoveFile(SavedPath().View()));
        MakeDirectory(SavedPath() / "taken");
        const ToastRecorder toasts;

        EditorCommandEvent::Emit(EditorCommandIds::kSceneSave);

        EXPECT_EQ(toasts.Texts(ToastLevel::Error), (Vector<String>{"Scene save failed"}));
        EXPECT_TRUE(editor->GetInspected().dirty);

        // The way of the other panels, which ask the editor to save
        EXPECT_FALSE(editor->SaveActiveScene());

        EXPECT_EQ(toasts.Texts(ToastLevel::Error), (Vector<String>{"Scene save failed", "Scene save failed"}));
        EXPECT_TRUE(editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorSaveTest, AnInvalidRootIsRejected) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes());
        _manager->SetActiveScene("Game"_intern);

        EXPECT_FALSE(WriteSceneToConfig(pugi::xml_node{}, *_manager->GetActiveScene()));
    }

}  // namespace BECore::Tests
