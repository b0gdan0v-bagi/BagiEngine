// Every editor document after a save that could not write, a folder standing in place of its file: whatever is done next, the live object, the file
// and the unsaved mark agree, and an edit goes away only when somebody asked for that.

#include <BECore/OutsideWriteCases.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What is done after the failed save
        CORE_ENUM(NextAct, uint8_t, Reload, Discard, SwitchAway, UndoRedo, UnblockAndSave)

        constexpr uint8_t Bit(NextAct act) {
            return static_cast<uint8_t>(1u << static_cast<uint8_t>(act));
        }

        constexpr uint8_t kAlways = Bit(NextAct::UnblockAndSave);
        constexpr uint8_t kClient = kAlways | Bit(NextAct::Reload) | Bit(NextAct::UndoRedo);
        constexpr uint8_t kForm = kAlways | Bit(NextAct::Reload) | Bit(NextAct::Discard);
        constexpr uint8_t kAll = kForm | Bit(NextAct::SwitchAway) | Bit(NextAct::UndoRedo);

        struct Sequenced {
            const char* name;
            UniquePtr<OutsideWriteDocument> (*make)();
            uint8_t acts;  ///< The NextAct bits of what the kind has
        };

        const Sequenced kSequenced[] = {
            {"reflectedConfig", &MakeReflectedConfigCase, kAll},
            {"shapedConfig", &MakeShapedConfigCase, kClient},
            {"contentRoot", &MakeContentRootCase, kClient},
            {"projectManifest", &MakeProjectManifestCase, kClient},
            {"fieldHelp", &MakeFieldHelpCase, kForm | Bit(NextAct::SwitchAway)},
            {"scene", &MakeSceneCase, kAll},
            {"nodeFile", &MakeNodeFileCase, kClient},
            {"screen", &MakeScreenCase, kClient},
            {"material", &MakeMaterialCase, kClient},
            {"appDocument", &MakeAppDocumentCase, kAlways | Bit(NextAct::Discard) | Bit(NextAct::SwitchAway) | Bit(NextAct::UndoRedo)},
            {"spriteLibrary", &MakeSpriteLibraryCase, kForm | Bit(NextAct::SwitchAway)},  // an Add is in no history
            {"stringTable", &MakeStringTableCase, kForm},
            {"themes", &MakeThemeCase, kForm | Bit(NextAct::SwitchAway)},
            {"particlePresets", &MakeParticlePresetsCase, kAlways | Bit(NextAct::Reload)},
        };

        bool Holds(StringView text, StringView mark) {
            return String(text).find(mark.data(), 0, mark.size()) != String::npos;
        }

        /// "Clean" means that the live object is what the file loads as; a folder in place of the file holds no edit
        void ExpectAgreement(OutsideWriteDocument& document) {
            const Optional<bool> live = document.LiveHasEdit();
            if (live && !document.IsUnsaved()) {
                const bool onDisk = IsFile(document.File()) && Holds(ReadFile(document.File()), document.EditMark());
                EXPECT_EQ(*live, onDisk) << "nothing is unsaved, and the live object is not what the file holds";
            }
        }

        /// After what asked for no drop: the edit still waits
        void ExpectKept(OutsideWriteDocument& document) {
            EXPECT_TRUE(document.IsUnsaved()) << "the edit is in no file and the mark is gone";
            EXPECT_NE(document.LiveHasEdit(), Optional<bool>(false)) << "the edit was dropped with nobody asking";
        }

        void Do(OutsideWriteDocument& document, NextAct act) {
            switch (act) {
                case NextAct::Reload:
                    document.Reload();
                    ExpectKept(document);
                    break;
                case NextAct::Discard:
                    document.Discard();
                    if (const Optional<bool> live = document.LiveHasEdit()) {
                        EXPECT_EQ(document.IsUnsaved(), *live) << "the mark does not say what became of the edit";
                    }
                    break;
                case NextAct::SwitchAway:
                    document.SwitchAndBack();
                    ExpectKept(document);
                    break;
                case NextAct::UndoRedo:
                    if (document.Undo()) {
                        EXPECT_NE(document.LiveHasEdit(), Optional<bool>(true));
                        ExpectAgreement(document);
                        EXPECT_TRUE(document.Redo());
                    }
                    ExpectKept(document);
                    break;
                case NextAct::UnblockAndSave:
                    break;
            }
        }

    }  // namespace

    class FailedSaveSequenceTest : public ::testing::TestWithParam<Sequenced> {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_P(FailedSaveSequenceTest, WhatFollowsKeepsTheLiveObjectTheFileAndTheMarkInAgreement) {
        for (const NextAct act : EnumUtils<NextAct>::Values()) {
            if ((GetParam().acts & Bit(act)) == 0) {
                continue;
            }
            SCOPED_TRACE(Format("kind {}, then {}", GetParam().name, EnumUtils<NextAct>::ToString(act)).c_str());
            const Path folder = TestTempPath(Format("FailedSave_{}_{}", GetParam().name, static_cast<int>(act)));
            MakeEmptyDirectory(folder);
            {
                const UniquePtr<OutsideWriteDocument> document = GetParam().make();
                ASSERT_NO_FATAL_FAILURE(document->Open(folder));
                document->Edit();
                ASSERT_TRUE(document->IsUnsaved());
                const Path file = document->File();
                const String original = ReadFile(file);

                RemoveFileIfPresent(file);
                MakeEmptyDirectory(file);
                EXPECT_FALSE(document->Save()) << "a save that wrote nothing claims success";
                ExpectKept(*document);

                Do(*document, act);
                ExpectAgreement(*document);
                EXPECT_TRUE(IsFolder(file)) << "something wrote where the file cannot be";

                RemoveDirectory(file);
                WriteFile(file, original);
                const Optional<bool> live = document->LiveHasEdit();
                EXPECT_TRUE(live.has_value());
                EXPECT_TRUE(document->Save());
                EXPECT_FALSE(document->IsUnsaved());
                EXPECT_EQ(Holds(ReadFile(file), document->EditMark()), live.value_or(true)) << "the file does not hold what the live object showed";
                ExpectAgreement(*document);
            }
            RemoveDirectory(folder);
        }
    }

    INSTANTIATE_TEST_SUITE_P(Documents, FailedSaveSequenceTest, ::testing::ValuesIn(kSequenced), [](const ::testing::TestParamInfo<Sequenced>& info) { return info.param.name; });

}  // namespace BECore::Tests
