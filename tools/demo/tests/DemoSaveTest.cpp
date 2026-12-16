#include <BECore/Config/XmlDocument.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Text/TextComponent.h>
#include <BECore/UI/UIStrings.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Demo/DemoGame.h>
#include <Events/InputEvents.h>
#include <Stress/Components/StressStateComponent.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kTitle = "Title";
        constexpr const char* kTypedText = "Hello, scene";
        constexpr int kSomeFrames = 24;
        constexpr float kStressViewWidth = 1920.0f;  // the view of every stress scene, which the RmlUi documents are laid out for
        constexpr float kStressViewHeight = 1080.0f;

    }  // namespace

    /**
     * The save of the shipped scene file, which is written by hand in places: what the editor's Save leaves in a diff. A copy of the
     * file in a temporary folder is saved over, because XmlDocument::SaveToFile keeps the layout of the file that is there.
     */
    class DemoSaveTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            _dir = BECore::Tests::TestTempDirectory("BagiEngineDemoSaveTest");
            BECore::Tests::MakeEmptyDirectory(_dir);
            _shipped = BECore::Tests::ReadFile(DemoRoot() / "config" / "SceneConfig.xml");
            BECore::Tests::WriteFile(SavedPath(), _shipped);
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            // The panels of the scenes were drawn with no string table, and the keys they missed are recorded for the whole process
            CoreManager::GetUIStrings().Clear();
            BECore::Tests::RemoveDirectory(_dir);
        }

        Path SavedPath() const {
            return _dir / "SceneConfig.xml";
        }

        /// Types a new title and saves; the file may differ from the shipped one in that attribute alone. Use through ASSERT_NO_FATAL_FAILURE.
        void ExpectOnlyTheTitleLineChanges() {
            auto& title = Component<TextComponent>(kTitle);
            const String oldAttribute = Format("text=\"{}\"", title._text);
            title._text = kTypedText;

            XmlDocument document;
            ASSERT_TRUE(document.LoadFromFile(SavedPath()));
            Vector<String> notes;
            const NodeFileLoader loader = MakeDirectoryNodeLoader(DemoRoot() / "config");
            ASSERT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), GetScene(), &loader, &notes));
            ASSERT_TRUE(document.SaveToFile(SavedPath()));
            EXPECT_TRUE(notes.empty()) << notes.front().c_str();

            String expected = _shipped;
            const size_t at = expected.find(oldAttribute);
            ASSERT_NE(at, String::npos) << oldAttribute.c_str();
            expected.replace(at, oldAttribute.size(), Format("text=\"{}\"", kTypedText));
            EXPECT_EQ(BECore::Tests::ReadFile(SavedPath()), expected);
        }

        /// Shows the stress scene of @p row, builds its field, types a count into its state and saves: the file may differ in that attribute alone
        /// (what the field generates is not written). Use through ASSERT_NO_FATAL_FAILURE.
        void ExpectOnlyTheCountOfAStressSceneChanges(const DemoStressScene& row) {
            const PoolString scene = PoolString::Intern(row.scene);
            _renderer->width = kStressViewWidth;
            _renderer->height = kStressViewHeight;
            GiveDevice();
            BECore::Tests::Require(GameManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(scene);
            ASSERT_EQ(GetScene().GetName(), scene);
            for (int i = 0; i < kSomeFrames; ++i) {
                Update();
                Draw();
            }
            Component<Stress::StressStateComponent>(DemoStressNames::stateNode.View())._count = row.count + 1;

            XmlDocument document;
            ASSERT_TRUE(document.LoadFromFile(SavedPath()));
            Vector<String> notes;
            const NodeFileLoader loader = MakeDirectoryNodeLoader(DemoRoot() / "config");
            ASSERT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), GetScene(), &loader, &notes));
            ASSERT_TRUE(document.SaveToFile(SavedPath()));
            EXPECT_TRUE(notes.empty()) << notes.front().c_str();

            // The first `count` after the scene's own element is the one of its state: no other node of the copies has such an attribute
            String expected = _shipped;
            const size_t sceneAt = expected.find(Format("<scene type=\"Scene\" name=\"{}\"", row.scene));
            ASSERT_NE(sceneAt, String::npos) << row.scene.data();
            const String oldAttribute = Format("count=\"{}\"", row.count);
            const size_t at = expected.find(oldAttribute, sceneAt);
            ASSERT_NE(at, String::npos) << oldAttribute.c_str();
            expected.replace(at, oldAttribute.size(), Format("count=\"{}\"", row.count + 1));
            const String saved = BECore::Tests::ReadFile(SavedPath());
            if (scene == Stress::StressNames::physics || scene == Stress::StressNames::physics3d || scene == Stress::StressNames::cube) {
                // The scene sets what depends on its count while it runs (the physics' world scale (the 3D one's room for bodies) and the pose and speed of the shaken box; the cube's
                // turn, which it writes into the Field transform): a Save of a run takes them, as with a running tween, and the editor refuses a Save
                // during Play. The balls are what must not be written
                EXPECT_EQ(CountOf(saved, "<node "), CountOf(expected, "<node ")) << "generated nodes were saved";
                EXPECT_NE(saved.find(Format("count=\"{}\"", row.count + 1)), String::npos);
            } else {
                EXPECT_EQ(saved, expected) << row.scene.data();
            }
        }

        static size_t CountOf(const String& text, const char* part) {
            const size_t length = std::strlen(part);
            size_t count = 0;
            for (size_t at = text.find(part); at != String::npos; at = text.find(part, at + length)) {
                ++count;
            }
            return count;
        }

        Path _dir;
        String _shipped;
    };

    TEST_F(DemoSaveTest, ASaveAfterADrawChangesOnlyTheEditedLine) {
        LoadScene();
        Draw();
        ASSERT_NO_FATAL_FAILURE(ExpectOnlyTheTitleLineChanges());
    }

    /// The tweens are off: a running one moves its node, and a save takes the place of that moment
    TEST_F(DemoSaveTest, ASaveAfterSomeFramesWithoutTweensChangesOnlyTheEditedLine) {
        LoadScene();
        Update();  // the machine of the toggle starts, and from then on it takes the toggle's action
        InputEvents::ActionEvent::Emit(DemoNames::animateAction, PoolString::Intern(DemoNames::off));
        ASSERT_EQ(TweensState(), "stopped"_intern);
        for (int i = 0; i < kSomeFrames; ++i) {
            Update();
            Draw();
        }
        // The Dissolve cell's clip is not the toggle's and writes its material while it runs: a Save of a run takes that value, as with a running tween,
        // and the editor refuses a Save during Play
        Component<AnimationPlayerComponent>("SpriteDissolve").Stop();
        Component<SpriteRendererComponent>("SpriteDissolve")._material.x = 0.0f;
        ASSERT_NO_FATAL_FAILURE(ExpectOnlyTheTitleLineChanges());
    }

    /// The camera's orbit, the crystal's spin and the lantern's flicker write while they run: a Save of a run takes their poses, as with a running tween, and
    /// must keep every node and write no note
    TEST_F(DemoSaveTest, ASaveOfTheShowcaseAfterSomeFramesKeepsEveryNode) {
        LoadScene();
        BECore::Tests::Require(GameManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(DemoShowcaseNames::scene);
        ASSERT_EQ(GetScene().GetName(), DemoShowcaseNames::scene);
        for (int i = 0; i < kSomeFrames; ++i) {
            Update();
        }

        XmlDocument document;
        ASSERT_TRUE(document.LoadFromFile(SavedPath()));
        Vector<String> notes;
        const NodeFileLoader loader = MakeDirectoryNodeLoader(DemoRoot() / "config");
        ASSERT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), GetScene(), &loader, &notes));
        ASSERT_TRUE(document.SaveToFile(SavedPath()));
        EXPECT_TRUE(notes.empty()) << notes.front().c_str();
        const String saved = BECore::Tests::ReadFile(SavedPath());
        EXPECT_EQ(CountOf(saved, "<node "), CountOf(_shipped, "<node ")) << "a node was added or lost";
        EXPECT_EQ(CountOf(saved, "ref=\"nodes/ShowcasePine\""), CountOf(_shipped, "ref=\"nodes/ShowcasePine\"")) << "a pine turned into an inline node";
    }

    TEST_F(DemoSaveTest, ASaveOfAStressSceneAfterItsFieldIsBuiltChangesOnlyTheEditedCount) {
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            if (!IsOffered(row)) {
                continue;
            }
            LoadScene();
            ASSERT_NO_FATAL_FAILURE(ExpectOnlyTheCountOfAStressSceneChanges(row));
            BECore::Tests::WriteFile(SavedPath(), _shipped);
            DemoSceneFixture::TearDown();
        }
    }

}  // namespace BECore::Demo::Tests
