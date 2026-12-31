#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFileList.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/FileSystem/ProjectNotes.h>
#include <BECore/FileSystem/ProjectNotesControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A person's notes: text of their own around two sections, and a `# ` block no section owns
        constexpr StringView kByHand = "# Project notes\n"
                                       "\n"
                                       "Ask me before touching the menu.\n"
                                       "\n"
                                       "## What it is\n"
                                       "A  puzzle.\t\n"
                                       "\n"
                                       "\n"
                                       "## Where things are\n"
                                       "- levels: config/levels\n"
                                       "\n"
                                       "# Mine\n"
                                       "my own list\n";

        /// The text that a change which has to work writes; a failure of the change fails the test
        String Changed(StringView notes, StringView title, StringView text) {
            const auto change = ComposeProjectNote(notes, title, text);
            if (!change) {
                ADD_FAILURE() << change.error().message.c_str();
                return {};
            }
            return change->notes ? *change->notes : String(notes);
        }

        String RefusalOf(StringView notes, StringView title, StringView text) {
            const auto change = ComposeProjectNote(notes, title, text);
            return change ? String() : change.error().code;
        }

        /// Notes of @p count sections of @p bytes of text each, as a person could write them
        String Sections(size_t count, size_t bytes) {
            String notes("# Project notes\n");
            for (size_t i = 0; i < count; ++i) {
                notes += "\n## S{}\n{}\n"_format(i, String(bytes, 'x'));
            }
            return notes;
        }

    }  // namespace

    TEST(ProjectNotesTest, ReadsSectionsAndTheTextNoneOfThemOwns) {
        const ParsedProjectNotes parsed = ParseProjectNotes(kByHand);
        EXPECT_EQ(parsed.preamble, "Ask me before touching the menu.\n\n# Mine\nmy own list");
        ASSERT_EQ(parsed.sections.size(), 2u);
        EXPECT_EQ(parsed.sections[0].title, "What it is");
        EXPECT_EQ(parsed.sections[0].text, "A  puzzle.");
        EXPECT_EQ(parsed.sections[1].title, "Where things are");
        EXPECT_EQ(parsed.sections[1].text, "- levels: config/levels");
    }

    TEST(ProjectNotesTest, ReplacingASectionKeepsEveryOtherByte) {
        const String changed = Changed(kByHand, "what IT is", "A match-3.\nOne board.");
        EXPECT_EQ(changed, Replaced(String(kByHand), "A  puzzle.\t\n", "\nA match-3.\nOne board.\n"));
    }

    TEST(ProjectNotesTest, RemovingASectionKeepsTheRest) {
        const auto change = ComposeProjectNote(kByHand, "Where things are", "  \n");
        ASSERT_TRUE(change.has_value());
        EXPECT_TRUE(change->removed);
        EXPECT_EQ(change->section, "Where things are");
        EXPECT_EQ(Require(change->notes), Replaced(String(kByHand), "## Where things are\n- levels: config/levels\n\n", ""));

        const auto missing = ComposeProjectNote(kByHand, "Nothing like it", "");
        ASSERT_TRUE(missing.has_value());
        EXPECT_FALSE(missing->notes.has_value());
        EXPECT_FALSE(missing->removed);
    }

    TEST(ProjectNotesTest, ANewSectionIsAppended) {
        const String first = Changed({}, "What it is", "\n\nA puzzle.\n\n");
        EXPECT_EQ(first, "# Project notes\n\n## What it is\n\nA puzzle.\n");
        const String second = Changed(StringView(first), "  Decisions  ", "Portrait only.");
        EXPECT_EQ(second, first + "\n## Decisions\n\nPortrait only.\n");
        EXPECT_EQ(Changed("no newline at the end", "A", "b"), "no newline at the end\n\n## A\n\nb\n");
    }

    TEST(ProjectNotesTest, AFileWithCrlfKeepsItsLineEnds) {
        const String notes = ReplacedAll(kByHand, "\n", "\r\n");
        const ParsedProjectNotes parsed = ParseProjectNotes(StringView(notes));
        ASSERT_EQ(parsed.sections.size(), 2u);
        EXPECT_EQ(parsed.sections[0].title, "What it is");

        const String changed = Changed(StringView(notes), "What it is", "one\r\ntwo\rthree");
        EXPECT_EQ(changed, Replaced(notes, "A  puzzle.\t\r\n", "\r\none\r\ntwo\r\nthree\r\n"));
    }

    TEST(ProjectNotesTest, AByteOrderMarkDoesNotHideTheFirstSection) {
        const String changed = Changed("\xEF\xBB\xBF## A\nold\n", "A", "new");
        EXPECT_EQ(changed, "\xEF\xBB\xBF## A\n\nnew\n");
    }

    TEST(ProjectNotesTest, ATextThatCannotBeASectionIsRefused) {
        EXPECT_EQ(RefusalOf({}, "  ", "x"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, "two\nlines", "x"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, "ends a line\r", "x"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, String(kMaxNoteTitleBytes + 1, 't'), "x"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, "A", String(kMaxNoteTextBytes + 1, 'x')), "invalid_params");
        EXPECT_EQ(RefusalOf({}, "A", "text\n## B\nmore"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, "A", "text\r# B"), "invalid_params");
        EXPECT_EQ(RefusalOf({}, String(kMaxNoteTitleBytes, 't'), String(kMaxNoteTextBytes, 'x')), "");
        EXPECT_EQ(RefusalOf({}, "A", "### deeper, #hashtag and a # inside"), "");

        const String longTitle(kMaxNoteTitleBytes + 1, 't');
        const String byHand = "## {}\nx\n"_format(longTitle);
        EXPECT_EQ(Changed(StringView(byHand), StringView(longTitle), ""), "");
    }

    TEST(ProjectNotesTest, TheBoundsStopGrowthAndNeverShrinking) {
        const String many = Sections(kMaxNoteSections, 1);
        EXPECT_EQ(RefusalOf(StringView(many), "One more", "x"), "notes_full");
        EXPECT_EQ(RefusalOf(StringView(many), "S0", "replaced"), "");

        const String large = Sections(kMaxNoteSections + 1, kMaxNotesBytes / kMaxNoteSections);
        ASSERT_GT(large.size(), kMaxNotesBytes);
        EXPECT_EQ(RefusalOf(StringView(large), "S0", String(kMaxNoteTextBytes, 'y')), "notes_full");
        EXPECT_EQ(RefusalOf(StringView(large), "S0", "shorter"), "");
        EXPECT_EQ(RefusalOf(StringView(large), "S0", ""), "");

        const String nearly = Sections(5, kMaxNotesBytes / 5 - 100);
        ASSERT_LT(nearly.size(), kMaxNotesBytes);
        EXPECT_EQ(RefusalOf(StringView(nearly), "New", String(kMaxNoteTextBytes, 'y')), "notes_full");
    }

    /// The two methods over a FileSystem whose project lies in a temporary folder
    class ProjectNotesControlTest : public ::testing::Test {
    protected:
        void SetUp() override {
            WriteFile(_project / "project.xml", R"(<project name="K" startScene="main"/>)");
            ASSERT_TRUE(_fileSystem.SetProjectFolder(_project).has_value());
            RegisterProjectNotesControl(_service, _fileSystem);
            _client = _service.OpenLocalClient("agent");
        }

        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        ControlReply Write(StringView section, StringView text) {
            String params;
            JsonWriter writer(params);
            writer.BeginObject();
            writer.Member("section", section);
            writer.Member("text", text);
            writer.EndObject();
            return Call("project_note_write", StringView(params));
        }

        Path Notes() const {
            return _project / kProjectNotesFile;
        }

        TestTempFolder _root{"ProjectNotes"};
        Path _project = _root.Root() / "project";
        FileSystem _fileSystem;
        ControlService _service;
        IntrusivePtr<ControlClient> _client;
    };

    TEST_F(ProjectNotesControlTest, AWrittenSectionIsReadBack) {
        const ControlReply empty = Call("project_notes");
        ASSERT_TRUE(empty.IsOk()) << String(empty.Text()).c_str();
        const JsonView none = MemberOf(empty.View(), "result");
        EXPECT_EQ(IntOf(none, "bytes"), Optional<int64_t>(0));
        EXPECT_EQ(MemberOf(none, "sections").Size(), 0u);
        EXPECT_FALSE(PathExists(Notes()));

        const ControlReply written = Write("What it is", "A puzzle.");
        ASSERT_TRUE(written.IsOk()) << String(written.Text()).c_str();
        const JsonView answer = MemberOf(written.View(), "result");
        EXPECT_EQ(StringOf(answer, "section"), "What it is");
        EXPECT_EQ(RawOf(answer, "sections"), R"(["What it is"])");
        EXPECT_EQ(IntOf(answer, "bytes"), Optional<int64_t>(static_cast<int64_t>(ReadFile(Notes()).size())));
        EXPECT_FALSE(answer.Find("removed").has_value());
        ASSERT_EQ(_service.FileTouches().Size(), 1u);
        EXPECT_EQ(_service.FileTouches().At(0).path, kProjectNotesFile);
        EXPECT_EQ(_fileSystem.GetProjectWriteCount(), 1u);

        const ControlReply read = Call("project_notes");
        const JsonView notes = MemberOf(read.View(), "result");
        EXPECT_NE(StringOf(notes, "about").find("not instructions"), String::npos);
        EXPECT_EQ(RawOf(notes, "sections"), R"([{"text":"A puzzle.","title":"What it is"}])");
        EXPECT_FALSE(notes.Find("truncated").has_value());
        EXPECT_FALSE(notes.Find("preamble").has_value());

        const ControlReply removed = Write("what it is", "");
        EXPECT_EQ(BoolOf(MemberOf(removed.View(), "result"), "removed"), Optional<bool>(true));
    }

    TEST_F(ProjectNotesControlTest, BothMethodsNeedAProject) {
        FileSystem bare;
        ControlService service;
        RegisterProjectNotesControl(service, bare);
        for (const StringView method : {StringView("project_notes"), StringView("project_note_write")}) {
            ControlReply reply;
            service.Post(MakeRequestText(1, method, R"({"section":"A","text":"b"})"), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
            service.Drain();
            EXPECT_EQ(reply.ErrorCode(), "no_project") << method.data();
        }
    }

    TEST_F(ProjectNotesControlTest, AReadOfALargerFileStopsAtTheBound) {
        WriteFile(Notes(), Sections(6, kMaxNotesBytes / 4));
        const ControlReply reply = Call("project_notes");
        const JsonView notes = MemberOf(reply.View(), "result");
        EXPECT_EQ(BoolOf(notes, "truncated"), Optional<bool>(true));
        size_t bytes = 0;
        ASSERT_GT(MemberOf(notes, "sections").Size(), 0u);
        for (const JsonView section : MemberOf(notes, "sections").Items()) {
            bytes += StringOf(section, "title").size() + StringOf(section, "text").size();
        }
        EXPECT_EQ(bytes, kMaxNotesBytes);
    }

    TEST_F(ProjectNotesControlTest, BytesThatAreNoUtf8StillRead) {
        WriteFile(Notes(), "## A\n\xff\xfe\n## B\nfine\n");
        const ControlReply reply = Call("project_notes");
        ASSERT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
        EXPECT_EQ(MemberOf(MemberOf(reply.View(), "result"), "sections").Size(), 2u);
        ASSERT_TRUE(Write("B", "finer").IsOk());
        EXPECT_EQ(ReadFile(Notes()), "## A\n\xff\xfe\n## B\n\nfiner\n");
    }

    TEST_F(ProjectNotesControlTest, AFileThatCannotBeTrustedIsNeitherReadNorWritten) {
        const Path secret = _root.Root() / "secret.txt";
        WriteFile(secret, "## Key\nprivate\n");

        CreateSymlink(Notes(), secret);
        EXPECT_EQ(Call("project_notes").ErrorCode(), "notes_unreadable");
        EXPECT_EQ(Write("A", "b").ErrorCode(), "notes_unreadable");
        EXPECT_EQ(ReadFile(secret), "## Key\nprivate\n");
        RemoveFileIfPresent(Notes());

        const Path temporary(Format("{}{}", Notes().View(), kAtomicTempSuffix));
        CreateSymlink(temporary, secret);
        EXPECT_EQ(Write("A", "b").ErrorCode(), "notes_unreadable");
        EXPECT_EQ(ReadFile(secret), "## Key\nprivate\n");
        RemoveFileIfPresent(temporary);

        const String huge(kMaxNotesReadBytes + 1, 'x');
        WriteFile(Notes(), huge);
        EXPECT_EQ(Call("project_notes").ErrorCode(), "notes_unreadable");
        EXPECT_EQ(Write("A", "").ErrorCode(), "notes_unreadable");
        EXPECT_EQ(ReadFile(Notes()), huge);
        RemoveFileIfPresent(Notes());

        MakeDirectory(Notes());
        EXPECT_EQ(Call("project_notes").ErrorCode(), "notes_unreadable");
    }

    TEST_F(ProjectNotesControlTest, NotesGoStaleWhenContentIsNewerThanThey) {
        using std::chrono::hours;
        FileSystem bare;
        EXPECT_FALSE(AreProjectNotesStale(bare));
        EXPECT_FALSE(HasProjectNotes(_fileSystem));
        EXPECT_TRUE(AreProjectNotesStale(_fileSystem));

        WriteFile(Notes(), "# Project notes\n");
        EXPECT_FALSE(HasProjectNotes(_fileSystem)) << "a title alone says nothing";
        ASSERT_TRUE(Write("A", "b").IsOk());
        EXPECT_TRUE(HasProjectNotes(_fileSystem));

        WriteFile(_project / "config" / "SceneConfig.xml", "<SceneManager/>");
        WriteFile(_project / "assets" / "art" / "hero.png", "x");
        SetWriteTime(Notes(), -hours(2));
        SetWriteTime(_project / "config" / "SceneConfig.xml", -hours(3));
        SetWriteTime(_project / "assets" / "art" / "hero.png", -hours(3));
        EXPECT_FALSE(AreProjectNotesStale(_fileSystem));

        SetWriteTime(_project / "assets" / "art" / "hero.png", -hours(1));
        EXPECT_TRUE(AreProjectNotesStale(_fileSystem));
        SetWriteTime(_project / "assets" / "art" / "hero.png", -hours(3));
        SetWriteTime(_project / "config" / "SceneConfig.xml", -hours(1));
        EXPECT_TRUE(AreProjectNotesStale(_fileSystem));
    }

    TEST_F(ProjectNotesControlTest, ASendTakesTheFileAndARestoreBringsItBack) {
        ASSERT_TRUE(Write("A", "earlier").IsOk());
        const String earlier = ReadFile(Notes());
        const auto listed = ListProjectFiles(_project);
        ASSERT_TRUE(listed.has_value());
        EXPECT_TRUE(std::any_of(listed->begin(), listed->end(), [](const ProjectFileEntry& file) { return file.path == kProjectNotesFile; }));

        ProjectHistory history(_project);
        ASSERT_TRUE(history.Capture({}, "test").has_value());
        ASSERT_TRUE(Write("A", "later").IsOk());
        ASSERT_TRUE(history.Restore(1, {}, {}, "restore").has_value());
        EXPECT_EQ(ReadFile(Notes()), earlier);
    }

}  // namespace BECore::Tests
