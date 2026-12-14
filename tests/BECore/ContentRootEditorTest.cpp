#include "ContentRootEditorTest.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/Edit/CommandHistory.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ContentRootEditorTest.gen.hpp>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>

namespace BECore::Tests {

    using namespace RootEditorTestData;

    namespace {

        constexpr StringView kMount = "assets";
        constexpr StringView kGemName = "game/gems/ruby";

        constexpr StringView kGemText = R"(<asset>
  <!-- the note of the designer -->
  <sim>
    <EdGemDoc id="1" kind="ruby">
      <rules>
        <rule label="a" weight="2" />
        <rule label="b" weight="4" />
      </rules>
    </EdGemDoc>
  </sim>
  <visual>
    <Looks tint="vivid-tint" />
  </visual>
</asset>
)";

        ContentRoot MakeRoot() {
            ContentRoot root;
            root.name = "game";
            root.mount = kMount;
            root.folder = "content";
            root.types.push_back(ContentRootFolderOf<EdGemDoc>("gems"));
            root.types.push_back(ContentRootFolderOf<EdLevelDoc>("levels"));
            return root;
        }

        /// The document of @p text opened as a file, so that a save lays it out like the file
        struct DocumentFile {
            explicit DocumentFile(const Path& file, StringView text) : path(file) {
                WriteFile(path, text);
                EXPECT_TRUE(document.LoadFromFile(path));
            }

            pugi::xml_node Root() {
                return document.GetRoot().GetPugiNode();
            }

            XmlDocument document;
            Path path;
        };

        EdGemDoc& GemOf(const ReflectedConfigDocument& document) {
            return *static_cast<EdGemDoc*>(Require(document.GetRoot()).object.Get());
        }

        EditResult StepTo(CommandHistory& history, ReflectedConfigDocument& document, size_t position) {
            return history.JumpTo(position, [&document](IEditCommand& command, EditSide side) { return document.ApplyEdit(static_cast<ConfigEditCommand&>(command), side); });
        }

        /// The text of the object the loader reads from @p text, and the empty text when it cannot
        String ReadBack(const ContentRoot& root, StringView text) {
            auto reader = OpenContentXml(root, root.types[0], "ruby", text);
            EXPECT_TRUE(reader.has_value()) << (reader ? "" : reader.error().c_str());
            if (!reader) {
                return {};
            }
            const String described = root.types[0].cooker.describe(root.types[0].cooker, reader->Reader());
            Vector<String> findings;
            reader->Finish(findings);
            EXPECT_TRUE(findings.empty()) << (findings.empty() ? "" : findings[0].c_str());
            return described;
        }

    }  // namespace

    class ContentRootEditor : public ::testing::Test {
    protected:
        void SetUp() override {
            _folder = TestTempDirectory("rootedit");
            MakeEmptyDirectory(_folder);
            _roots.Register(MakeRoot());
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        Path _folder;
        ContentCookRegistry _cookers;
        ContentRootRegistry _roots;
    };

    TEST_F(ContentRootEditor, AFieldAndAListItemAreEditedUndoneAndRedoneAndSavedIntoTheTypeElementOnly) {
        DocumentFile file(_folder / "ruby.asset.xml", kGemText);
        auto opened = ReflectedConfigDocument::Open(kGemName, file.Root(), _cookers, _roots);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        EdGemDoc& gem = GemOf(document);
        ASSERT_EQ(gem.rules.size(), 2U);
        EXPECT_EQ(document.GetRoot()->type->Name(), "EdGemDoc");
        EXPECT_FALSE(document.IsDirty());

        gem.id = 7;
        document.NoteChange();
        gem.rules[1].weight = 9;
        document.NoteChange();
        EXPECT_TRUE(document.IsDirty());
        EXPECT_EQ(StepTo(history, document, history.GetPosition() - 1), EditResult::Applied);
        EXPECT_EQ(gem.rules[1].weight, 4);
        EXPECT_EQ(StepTo(history, document, history.GetPosition() + 1), EditResult::Applied);
        EXPECT_EQ(gem.rules[1].weight, 9);
        EXPECT_EQ(gem.id, 7);

        document.Apply();
        EXPECT_FALSE(document.IsDirty());
        const Path copy = _folder / "copy.asset.xml";
        ASSERT_TRUE(file.document.SaveToFile(copy));

        const String saved = ReadFile(copy);
        EXPECT_EQ(ChangedLines(kGemText, saved).size(), 2U) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the note of the designer -->"), String::npos);
        EXPECT_NE(saved.find("<Looks tint=\"vivid-tint\" />"), String::npos);
        const ContentRoot& root = Require(_roots.Find("game"));
        const String fromSaved = ReadBack(root, saved);
        EXPECT_NE(fromSaved.find("id=\"7\""), String::npos) << fromSaved.c_str();
        EXPECT_NE(fromSaved.find("weight=\"9\""), String::npos) << fromSaved.c_str();
        EXPECT_EQ(fromSaved.find("weight=\"4\""), String::npos) << fromSaved.c_str();
    }

    TEST_F(ContentRootEditor, ADocumentOfAnotherTypeFolderGetsThatFoldersTypeAndAPlainConfigNameIsUnchanged) {
        DocumentFile level(_folder / "first.asset.xml", R"(<asset><sim><EdLevelDoc limit="30"/></sim></asset>)");
        const auto opened = ReflectedConfigDocument::Open("game/levels/first", level.Root(), _cookers, _roots);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        EXPECT_EQ(opened->GetRoot()->type->Name(), "EdLevelDoc");

        DocumentFile plain(_folder / "Plain.xml", R"(<Plain limit="3"/>)");
        const auto refused = ReflectedConfigDocument::Open("Plain", plain.Root(), _cookers, _roots);
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error(), "no reflected type is registered for this config");
    }

    TEST_F(ContentRootEditor, ADocumentWithoutItsPartOrObjectOrOfAFolderThatIsNotAnObjectStaysText) {
        DocumentFile noPart(_folder / "a.asset.xml", R"(<asset><visual/></asset>)");
        DocumentFile noObject(_folder / "b.asset.xml", R"(<asset><sim><EdLevelDoc limit="1"/></sim></asset>)");
        DocumentFile broken(_folder / "c.asset.xml", R"(<asset><sim><EdGemDoc id="seven"/></sim></asset>)");

        const auto first = ReflectedConfigDocument::Open(kGemName, noPart.Root(), _cookers, _roots);
        const auto second = ReflectedConfigDocument::Open(kGemName, noObject.Root(), _cookers, _roots);
        const auto third = ReflectedConfigDocument::Open(kGemName, broken.Root(), _cookers, _roots);

        ASSERT_FALSE(first.has_value());
        EXPECT_EQ(first.error(), "no <sim> object");
        ASSERT_FALSE(second.has_value());
        EXPECT_EQ(second.error(), "no <sim> object");
        ASSERT_FALSE(third.has_value());
        EXPECT_NE(third.error().find("id"), String::npos) << third.error().c_str();
    }

    /// A manager over a tree with a content root, the way the Config Editor sees it
    class ContentRootEditorSession : public ContentRootEditor {
    protected:
        void SetUp() override {
            ContentRootEditor::SetUp();
            _tree.MountSources(kMount);
        }

        CookTestTree _tree;
    };

    TEST_F(ContentRootEditorSession, ASessionEditsASourceDocumentAsObjectsAndSavesItAndACookedOneIsReadOnlyText) {
        _tree.WriteIn(0, kMount, "content/gems/ruby.asset.xml", kGemText);
        EdGemDoc cooked;
        cooked.id = 5;
        WriteContentBin(_tree.SourceRoot(0, kMount) / "content" / "gems" / "baked.asset.bin", "EdGemDoc", cooked);
        ConfigManager manager(_tree.Sources());
        manager.Initialize();
        manager.LoadContentRoots(_roots);

        ConfigDocumentSession session(manager, "game/gems/ruby"_intern, _cookers, _roots);
        ASSERT_NE(session.GetDocument(), nullptr) << session.GetTextModeNote().c_str();
        GemOf(*session.GetDocument()).id = 11;
        session.GetDocument()->NoteChange();
        EXPECT_TRUE(session.HasUnsavedEdits());
        ASSERT_TRUE(session.Save());

        EXPECT_FALSE(session.HasUnsavedEdits());
        const String saved = ReadFile(_tree.SourceRoot(0, kMount) / "content" / "gems" / "ruby.asset.xml");
        EXPECT_NE(saved.find("id=\"11\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<visual>"), String::npos);
        ConfigDocumentSession baked(manager, "game/gems/baked"_intern, _cookers, _roots);
        EXPECT_EQ(baked.GetDocument(), nullptr);
        EXPECT_NE(baked.GetTextModeNote().find("a cooked file is read-only"), String::npos) << baked.GetTextModeNote().c_str();
    }

}  // namespace BECore::Tests
