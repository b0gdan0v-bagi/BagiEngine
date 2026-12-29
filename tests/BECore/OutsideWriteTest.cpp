// Every editor document under a write of somebody else: whatever the other writer left, and whether the program noticed it, a Save keeps their
// state and loses no edit in silence.

#include <BECore/OutsideWriteCases.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct DocumentEntry {
            const char* name;
            UniquePtr<OutsideWriteDocument> (*make)();
        };

        const DocumentEntry kDocuments[] = {
            {"reflectedConfig", &MakeReflectedConfigCase},
            {"shapedConfig", &MakeShapedConfigCase},
            {"contentRoot", &MakeContentRootCase},
            {"projectManifest", &MakeProjectManifestCase},
            {"fieldHelp", &MakeFieldHelpCase},
            {"scene", &MakeSceneCase},
            {"otherScene", &MakeOtherSceneCase},
            {"nodeFile", &MakeNodeFileCase},
            {"screen", &MakeScreenCase},
            {"material", &MakeMaterialCase},
            {"appDocument", &MakeAppDocumentCase},
            {"spriteLibrary", &MakeSpriteLibraryCase},
            {"stringTable", &MakeStringTableCase},
            {"themes", &MakeThemeCase},
            {"particlePresets", &MakeParticlePresetsCase},
        };

        /// The folder of one document of a case, cleared before and removed after
        struct DocumentFolder {
            explicit DocumentFolder(const String& stem) : path(TestTempPath(stem)) {
                MakeEmptyDirectory(path);
            }
            ~DocumentFolder() {
                RemoveDirectory(path);
            }
            DocumentFolder(const DocumentFolder&) = delete;
            DocumentFolder& operator=(const DocumentFolder&) = delete;

            Path path;
        };

        /// The bytes of @p file, or nothing when there is none
        Optional<String> ReadIfPresent(const Path& file) {
            return PathExists(file) ? Optional<String>(ReadFile(file)) : std::nullopt;
        }

        bool Holds(const Optional<String>& text, StringView mark) {
            return text && text->find(mark.data(), 0, mark.size()) != String::npos;
        }

        void WriteOutside(OutsideWriteDocument& document, OutsideWrite write) {
            switch (write) {
                case OutsideWrite::ValidChange:
                    WriteFile(document.File(), document.OtherText());
                    break;
                case OutsideWrite::BrokenText:
                    WriteFile(document.File(), Format("<<<<<<< ours\n{}=======\n{}>>>>>>> theirs\n", ReadFile(document.File()), document.OtherText()));
                    break;
                case OutsideWrite::FileGone:
                    RemoveFileIfPresent(document.File());
                    break;
                case OutsideWrite::EngineStamp:
                    document.WriteStamp();
                    break;
            }
        }

    }  // namespace

    class OutsideWriteTest : public ::testing::TestWithParam<DocumentEntry> {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    // Without this an adapter whose edit or save does nothing would pass the rule below
    TEST_P(OutsideWriteTest, WithNoOtherWriterASaveWritesTheEditAndACleanOneNothing) {
        for (const bool dirty : {false, true}) {
            SCOPED_TRACE(dirty ? "unsaved" : "clean");
            const DocumentFolder folder(Format("OutsideWriteAlone_{}_{}", GetParam().name, dirty ? 1 : 0));
            const UniquePtr<OutsideWriteDocument> document = GetParam().make();
            ASSERT_NO_FATAL_FAILURE(document->Open(folder.path));
            const Optional<String> before = ReadIfPresent(document->File());
            ASSERT_TRUE(before.has_value());
            ASSERT_FALSE(Holds(before, document->EditMark()));
            if (dirty) {
                document->Edit();
                ASSERT_TRUE(document->IsUnsaved());
            }

            EXPECT_TRUE(document->Save());

            EXPECT_FALSE(document->IsUnsaved());
            EXPECT_EQ(Holds(ReadIfPresent(document->File()), document->EditMark()), dirty);
            if (!dirty) {
                EXPECT_EQ(ReadIfPresent(document->File()), before);
            }
        }
    }

    TEST_P(OutsideWriteTest, ASaveKeepsTheOtherWritersStateAndLosesNoEditInSilence) {
        size_t index = 0;
        for (const OutsideWrite write : EnumUtils<OutsideWrite>::Values()) {
            for (const bool announced : {false, true}) {
                for (const bool dirty : {false, true}) {
                    const DocumentFolder folder(Format("OutsideWrite_{}_{}", GetParam().name, index++));
                    const UniquePtr<OutsideWriteDocument> document = GetParam().make();
                    if (write == OutsideWrite::EngineStamp && !document->HasStamp()) {
                        continue;
                    }
                    SCOPED_TRACE(
                        Format("kind {}, write {}, {}, {}", GetParam().name, EnumUtils<OutsideWrite>::ToString(write), announced ? "announced" : "not announced", dirty ? "unsaved" : "clean").c_str());
                    ASSERT_NO_FATAL_FAILURE(document->Open(folder.path));
                    if (dirty) {
                        document->Edit();
                        ASSERT_TRUE(document->IsUnsaved());
                    }
                    const Optional<String> before = ReadIfPresent(document->File());
                    WriteOutside(*document, write);
                    const Optional<String> theirs = ReadIfPresent(document->File());
                    ASSERT_NE(theirs, before) << "the other writer changed nothing";
                    // Text that only a merge of the two could hold: broken text and a file that is gone have no "both sides"
                    const bool mergeable = write == OutsideWrite::ValidChange || write == OutsideWrite::EngineStamp;
                    if (mergeable) {
                        ASSERT_TRUE(Holds(theirs, document->OtherMark(write)));
                    }
                    if (announced) {
                        document->Announce();
                    }

                    const bool claimed = document->Save();

                    const Optional<String> after = ReadIfPresent(document->File());
                    const bool written = Holds(after, document->EditMark());
                    const bool merged = dirty && mergeable && written && Holds(after, document->OtherMark(write));
                    EXPECT_TRUE(after == theirs || merged) << "the other writer's state is lost, the file holds:\n" << (after ? after->c_str() : "(no file)");
                    // A claimed success owes an account of the edit. A refusal says that nothing was written, not that the edit may go
                    if (claimed) {
                        EXPECT_FALSE(document->IsUnsaved()) << "the save claims success and the edit waits";
                        if (dirty) {
                            // Asked after the save, which is when a note of its answer is there
                            EXPECT_TRUE(written || document->ToldOfDrop()) << "the edit is not in the file, not unsaved, and nobody was told";
                        }
                    } else {
                        EXPECT_EQ(after, theirs) << "the save was refused and wrote";
                        if (dirty) {
                            EXPECT_TRUE(document->IsUnsaved()) << "the save was refused and the edit no longer waits";
                            EXPECT_NE(document->LiveHasEdit(), Optional<bool>(false)) << "the save was refused and dropped the edit";
                        }
                    }
                }
            }
        }
    }

    TEST(OutsideWriteKinds, EveryKindOfEditorDocumentHasAnAdapter) {
        EngineEnvironment::EnsureCoreServices();
        for (const EditorDocumentKind kind : EnumUtils<EditorDocumentKind>::Values()) {
            const bool held = eastl::any_of(eastl::begin(kDocuments), eastl::end(kDocuments), [kind](const DocumentEntry& entry) { return entry.make()->GetKind() == kind; });
            EXPECT_TRUE(held) << "no adapter for " << EditorDocumentKindName(kind).ToStringView().data();
        }
    }

    INSTANTIATE_TEST_SUITE_P(Documents, OutsideWriteTest, ::testing::ValuesIn(kDocuments), [](const ::testing::TestParamInfo<DocumentEntry>& info) { return info.param.name; });

}  // namespace BECore::Tests
