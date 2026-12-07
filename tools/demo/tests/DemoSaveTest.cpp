#include <BECore/Config/XmlDocument.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Text/TextComponent.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kTitle = "Title";
        constexpr const char* kTypedText = "Hello, scene";
        constexpr int kSomeFrames = 24;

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
        ASSERT_NO_FATAL_FAILURE(ExpectOnlyTheTitleLineChanges());
    }

}  // namespace BECore::Demo::Tests
