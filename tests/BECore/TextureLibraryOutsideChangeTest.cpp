// An edit of TextureLibrary.xml made outside the program: the library takes it in, a save does not write over it, and the Sprite Library panel says what happened.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kQueen = R"(<sprite name="queen" texturePath="assets/queen.png"/>)";
        constexpr StringView kOutside = R"(<sprite name="outside" texturePath="assets/outside.png"/>)";

        String LibraryText(StringView sprites) {
            return Format("<?xml version=\"1.0\"?>\n<root>\n  <sprites>\n    {}\n  </sprites>\n</root>\n", sprites);
        }

        SpriteEntry EntryOf(StringView name) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            return entry;
        }

        class WarningRecorder : public SubscriptionHolder {
        public:
            WarningRecorder() {
                Subscribe<EditorToastEvent, &WarningRecorder::OnToast>(this);
            }

            int warnings = 0;

        private:
            void OnToast(const EditorToastEvent& event) {
                if (event.level == ToastLevel::Warning) {
                    ++warnings;
                }
            }
        };

    }  // namespace

    /// A following library and the panel's model over a TextureLibrary.xml in a temporary folder; no watcher runs, so a change is read by a ReloadConfig alone
    class TextureLibraryOutsideChange : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            WriteOutside(kQueen);
            _config = MakeUnique<ScopedShippedConfig>(Path(_temp.PathOf("config")));
            _library.Initialize();
            _library.FollowConfig();
            MakeModel();
        }

        void MakeModel() {
            _model = New<SpriteLibraryPanelModel>();
            _model->UseLibrary(&_library, [](TextureLibrary& library) { return library.Save(); });
            _model->Initialize();
            _model->Update();
        }

        void TearDown() override {
            _model.Reset();
            _config.reset();
        }

        void WriteOutside(StringView sprites) {
            WriteFile(Path(_temp.PathOf("config/TextureLibrary.xml")), LibraryText(sprites));
        }

        void WriteOutsideSprite() {
            WriteOutside(Format("{}{}", kQueen, kOutside));
        }

        [[nodiscard]] String FileText() const {
            return ReadFile(Path(_temp.PathOf("config/TextureLibrary.xml")));
        }

        static bool Reload() {
            return CoreManager::GetConfigManager().ReloadConfig(ConfigNames::textureLibrary);
        }

        bool Has(StringView name) const {
            return _library.GetSprite(PoolString::Intern(name)) != nullptr;
        }

        void Run(PoolString command) {
            EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
            _model->Update();
        }

        /// A client's write through the document, with no Update of the panel around it
        [[nodiscard]] bool RenameFirstSprite() {
            return _model->GetDocument().Set({.path = "sprites[0].name"}, PropertyValue{String("renamed")}).has_value();
        }

        /// An edit of the panel that nothing has saved
        void AddSprite() {
            Run(EditorCommandIds::kSpriteLibraryAdd);
            ASSERT_TRUE(_model->IsDirty());
        }

        /// What the Accept of the Generate panel does to the library: a sprite and a save the panel did not ask for
        void SaveByAnotherWriter() {
            _library.AddOrUpdate(EntryOf("rook"));
            ASSERT_TRUE(_library.Save());
        }

        /// A rect dragged on the preview of the selected sprite, the first
        void DragRect(const Rect& rect) {
            _model->Select(0);
            _model->NoteDraggedRect(rect);
            _model->EndUpdate();
        }

        [[nodiscard]] float QueenWidth() const {
            const SpriteEntry* queen = _library.GetSprite("queen"_intern);
            return queen != nullptr ? queen->srcRect.w : -1.0f;
        }

        TestTempFolder _temp{"texture_library_outside"};
        UniquePtr<ScopedShippedConfig> _config;
        TextureLibrary _library;
        IntrusivePtr<SpriteLibraryPanelModel> _model;
    };

    TEST_F(TextureLibraryOutsideChange, AReloadedFileIsReadIntoTheLibraryAndSurvivesASave) {
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());

        ASSERT_TRUE(Has("outside"));
        _library.AddOrUpdate(EntryOf("rook"));
        ASSERT_TRUE(_library.Save());
        EXPECT_NE(FileText().find("name=\"outside\""), String::npos);
        EXPECT_NE(FileText().find("name=\"rook\""), String::npos);
    }

    TEST_F(TextureLibraryOutsideChange, ASaveOverAChangedFileWritesNothing) {
        WriteOutsideSprite();
        const String outside = FileText();
        _library.AddOrUpdate(EntryOf("rook"));

        const uint32_t saves = _library.GetSaveCount();

        EXPECT_FALSE(_library.Save());
        EXPECT_EQ(_library.GetSaveCount(), saves);
        EXPECT_EQ(FileText(), outside);
        // The cached document was not patched by the refused save
        EXPECT_EQ(CoreManager::GetConfigManager().GetConfig(ConfigNames::textureLibrary).GetPugiNode().child("sprites").find_child_by_attribute("sprite", "name", "rook"), pugi::xml_node());

        ASSERT_TRUE(_library.SaveOverDisk());
        EXPECT_NE(FileText().find("name=\"rook\""), String::npos);
        EXPECT_EQ(FileText().find("name=\"outside\""), String::npos);
    }

    TEST_F(TextureLibraryOutsideChange, ARereadDropsThePanelsEditsAndSaysSo) {
        const WarningRecorder toasts;
        AddSprite();
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());
        _model->Update();

        EXPECT_FALSE(_model->IsDirty());
        EXPECT_FALSE(_model->GetView().dirty);
        EXPECT_TRUE(Has("outside"));
        EXPECT_FALSE(Has("new_sprite"));
        EXPECT_EQ(toasts.warnings, 1);
    }

    TEST_F(TextureLibraryOutsideChange, AClientsWriteBeforeThePanelSawTheRereadIsSaved) {
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());

        ASSERT_TRUE(RenameFirstSprite());
        ASSERT_TRUE(_model->GetDocument().Save().has_value());
        EXPECT_NE(FileText().find("name=\"renamed\""), String::npos);
        EXPECT_NE(FileText().find("name=\"outside\""), String::npos);
    }

    TEST_F(TextureLibraryOutsideChange, ASaveWhoseEditsARereadDroppedIsNotAnsweredAsSaved) {
        ASSERT_TRUE(RenameFirstSprite());
        WriteOutsideSprite();
        const String outside = FileText();
        ASSERT_TRUE(Reload());

        EXPECT_FALSE(_model->GetDocument().Save().has_value());
        EXPECT_EQ(FileText(), outside);
    }

    TEST_F(TextureLibraryOutsideChange, ACommandBeforeThePanelSawTheRereadIsSaved) {
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());

        const PoolString add = EditorCommandIds::kSpriteLibraryAdd;
        ASSERT_TRUE(_model->RunCommand(add.ToStringView(), {}));
        ASSERT_TRUE(_model->SaveLibrary());
        EXPECT_NE(FileText().find("name=\"new_sprite\""), String::npos);
    }

    TEST_F(TextureLibraryOutsideChange, ARefusedSaveOfThePanelSaysWhyAndReloadTakesTheFile) {
        AddSprite();
        WriteOutsideSprite();

        EXPECT_FALSE(_model->SaveLibrary());
        EXPECT_TRUE(_model->IsDirty());
        EXPECT_FALSE(_model->GetView().saveError.empty());
        EXPECT_TRUE(_model->GetView().changedOnDisk);

        Run(EditorCommandIds::kSpriteLibraryReloadLibrary);
        EXPECT_FALSE(_model->IsDirty());
        EXPECT_TRUE(_model->GetView().saveError.empty());
        EXPECT_FALSE(_model->GetView().changedOnDisk);
        EXPECT_TRUE(Has("outside"));
    }

    TEST_F(TextureLibraryOutsideChange, SaveOverWritesThePanelsEditsAfterARefusal) {
        AddSprite();
        WriteOutsideSprite();
        const String outside = FileText();

        // Nothing was refused yet
        Run(EditorCommandIds::kSpriteLibrarySaveOverDisk);
        EXPECT_EQ(FileText(), outside);

        EXPECT_FALSE(_model->SaveLibrary());
        Run(EditorCommandIds::kSpriteLibrarySaveOverDisk);
        EXPECT_FALSE(_model->IsDirty());
        EXPECT_TRUE(_model->GetView().saveError.empty());
        EXPECT_NE(FileText().find("name=\"new_sprite\""), String::npos);
    }

    TEST_F(TextureLibraryOutsideChange, AReloadOfAFileThatCannotBeReadKeepsTheEdits) {
        AddSprite();
        WriteFile(Path(_temp.PathOf("config/TextureLibrary.xml")), "<<<<<<< ours\n<root/>\n=======\n<root/>\n>>>>>>> theirs\n");
        const String conflict = FileText();
        EXPECT_FALSE(_model->SaveLibrary());

        Run(EditorCommandIds::kSpriteLibraryReloadLibrary);
        EXPECT_TRUE(_model->IsDirty());
        EXPECT_FALSE(_model->GetView().saveError.empty());
        EXPECT_TRUE(Has("new_sprite"));
        EXPECT_EQ(FileText(), conflict);
    }

    TEST_F(TextureLibraryOutsideChange, ADocSaveAfterThePanelDroppedTheEditsIsRefusedOnce) {
        ASSERT_TRUE(RenameFirstSprite());
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());
        _model->Update();

        EXPECT_FALSE(_model->GetDocument().Save().has_value());
        EXPECT_TRUE(_model->GetDocument().Save().has_value());
    }

    TEST_F(TextureLibraryOutsideChange, ADocSaveAfterThePanelSavedPastTheDropIsNotRefused) {
        ASSERT_TRUE(RenameFirstSprite());
        WriteOutsideSprite();
        ASSERT_TRUE(Reload());
        AddSprite();
        ASSERT_TRUE(_model->SaveLibrary());

        EXPECT_TRUE(_model->GetDocument().Save().has_value());
    }

    TEST_F(TextureLibraryOutsideChange, AFailedReloadOfACleanLibraryKeepsSayingSo) {
        WriteFile(Path(_temp.PathOf("config/TextureLibrary.xml")), "<<<<<<< ours\n");

        Run(EditorCommandIds::kSpriteLibraryReloadLibrary);
        _model->Update();

        EXPECT_FALSE(_model->GetView().saveError.empty());
    }

    TEST_F(TextureLibraryOutsideChange, ARefusalGoesWhenTheEditIsUndone) {
        ASSERT_TRUE(RenameFirstSprite());
        WriteOutsideSprite();
        EXPECT_FALSE(_model->SaveLibrary());
        ASSERT_TRUE(_model->GetView().changedOnDisk);

        ASSERT_TRUE(_model->GetDocument().JumpTo(0).has_value());
        _model->Update();

        EXPECT_FALSE(_model->IsDirty());
        EXPECT_TRUE(_model->GetView().saveError.empty());
        EXPECT_FALSE(_model->GetView().changedOnDisk);
    }

    // "Save over" does nothing with nothing to save, so it is not offered
    TEST_F(TextureLibraryOutsideChange, AnUndoAfterAFailedReloadTakesSaveOverAndKeepsTheSentence) {
        ASSERT_TRUE(RenameFirstSprite());
        WriteFile(Path(_temp.PathOf("config/TextureLibrary.xml")), "<<<<<<< ours\n");
        EXPECT_FALSE(_model->SaveLibrary());
        Run(EditorCommandIds::kSpriteLibraryReloadLibrary);
        ASSERT_TRUE(_model->GetView().changedOnDisk);

        ASSERT_TRUE(_model->GetDocument().JumpTo(0).has_value());
        _model->Update();

        EXPECT_FALSE(_model->IsDirty());
        EXPECT_FALSE(_model->GetView().saveError.empty());
        EXPECT_FALSE(_model->GetView().changedOnDisk);
    }

    TEST_F(TextureLibraryOutsideChange, SaveAllReportsTheEditsItsOwnLookDropped) {
        // Registered before the panel's source, so it writes first: the file is read again between the rows of Save All and the library's saver
        _model.Reset();
        const EditorDocumentsHandle other = CoreManager::GetEditorDocuments().Add(
            [](Vector<EditorDocumentState>& out) {
                EditorDocumentState state;
                state.id = "a:first";
                state.dirty = true;
                out.push_back(std::move(state));
            },
            [this](StringView) {
                WriteOutsideSprite();
                EXPECT_TRUE(Reload());
            });

        MakeModel();
        AddSprite();

        CoreManager::GetEditorDocuments().SaveAll();

        const Vector<String>& lost = CoreManager::GetEditorDocuments().GetLost();
        EXPECT_NE(eastl::find(lost.begin(), lost.end(), String("library:sprites")), lost.end());
    }

    TEST_F(TextureLibraryOutsideChange, ASaveByAnotherWriterMarksTheSavedPoint) {
        DragRect({1.0f, 2.0f, 30.0f, 40.0f});
        ASSERT_TRUE(_model->IsDirty());

        SaveByAnotherWriter();
        _model->Update();
        EXPECT_FALSE(_model->IsDirty());

        ASSERT_TRUE(_model->GetDocument().JumpTo(0).has_value());
        _model->Update();
        EXPECT_TRUE(_model->IsDirty());

        ASSERT_TRUE(_model->SaveLibrary());
        // The file, read back, has the rect of before the drag
        ASSERT_TRUE(Reload());
        ASSERT_TRUE(Has("rook"));
        EXPECT_EQ(QueenWidth(), 0.0f);
    }

    TEST_F(TextureLibraryOutsideChange, AnUndoRightAfterAnotherWritersSaveIsUnsaved) {
        DragRect({1.0f, 2.0f, 30.0f, 40.0f});
        SaveByAnotherWriter();

        EXPECT_EQ(_model->JumpTo(0), EditResult::Applied);
        _model->Update();

        EXPECT_TRUE(_model->IsDirty());
    }

    TEST_F(TextureLibraryOutsideChange, ADragRightAfterAnotherWritersSaveStaysUnsaved) {
        SaveByAnotherWriter();

        DragRect({1.0f, 2.0f, 30.0f, 40.0f});
        _model->Update();

        EXPECT_TRUE(_model->IsDirty());
    }

    TEST(TextureLibraryOfCoreManager, ReadsAgainOnAReloadOfItsConfig) {
        EngineEnvironment::EnsureCoreServices();
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        const uint32_t read = library.GetReadCount();

        ConfigEvents::ConfigChangedEvent::Emit(ConfigNames::textureLibrary, ConfigEvents::ConfigChangeCause::Reloaded);

        EXPECT_GT(library.GetReadCount(), read);
    }

}  // namespace BECore::Tests
