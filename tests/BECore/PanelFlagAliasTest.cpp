#include <BECore/Logger/LogEvent.h>
#include <BECore/PanelFlagAliasProbe.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Generated/PanelFlagAliasProbe.gen.hpp>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/ArtGen/ArtGenPanelViews.h>
#include <Widgets/ArtGen/Inbox/ArtInboxPanelModel.h>
#include <Widgets/ArtGen/Sources/ArtSourcesPanelModel.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/EditorLayout/EditorDialogsModel.h>
#include <Widgets/EditorLayout/HistoryPanelModel.h>
#include <Widgets/EditorLayout/MainMenuModel.h>
#include <Widgets/EditorLayout/PreferencesPanelModel.h>
#include <Widgets/Export/ExportPanelModel.h>
#include <Widgets/Feedback/ActivityPanelModel.h>
#include <Widgets/McpConnect/McpConnectPanelModel.h>
#include <Widgets/Projects/NewAppPanelModel.h>
#include <Widgets/Projects/ProjectsPanelModel.h>
#include <Widgets/Projects/SendProjectPanelModel.h>
#include <Widgets/RemoteEditor/AttachPanelModel.h>
#include <Widgets/Scenarios/ScenariosPanelModel.h>
#include <Widgets/SceneEditor/FieldHelpPanelModel.h>
#include <Widgets/SceneEditor/SceneEditorPanelModel.h>
#include <Widgets/SceneEditor/ScenesPanelModel.h>
#include <Widgets/Shaders/ShadersPanelModel.h>
#include <Widgets/StringTable/StringTablePanelModel.h>
#include <Widgets/Terminal/TerminalChatModel.h>
#include <Widgets/TextureEditor/SpriteAtlasPanel.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <Widgets/ThemeEditor/ThemeEditorPanelModel.h>
#include <Widgets/Todo/TodoEntriesModel.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <Widgets/Todo/TodoWorkersModel.h>
#include <Widgets/Viewport/ViewportToolbarModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        void Empty(String& field) {
            field.clear();
        }
        void Empty(PoolString& field) {
            field = PoolString{};
        }
        template <typename T>
        void Empty(Vector<T>& field) {
            field.clear();
        }

        void Fill(String& field) {
            field = "x";
        }
        void Fill(PoolString& field) {
            field = "flag-alias"_intern;
        }
        template <typename T>
        void Fill(Vector<T>& field) {
            field.emplace_back();
        }

        bool Truth(PanelBindingReader& reader, const PanelDataSources& sources, StringView path, bool negated = false) {
            const PanelBinding binding{String("v"), String(path), negated};
            bool value = false;
            EXPECT_EQ(reader.ReadTruth(sources, binding, value), PanelReadStatus::Ok) << String(path).c_str();
            return value;
        }

        /// The old flag @p flag of a view says of @p field what the flag said: whether it holds anything
        template <typename TView, typename TField>
        void ExpectAlias(StringView flag, TField TView::* field) {
            TView view;
            PanelDataSources sources;
            const PanelSourceHandle handle = sources.Register("v", [&view] { return TypedRef::Of(view); });
            PanelBindingReader reader;
            Empty(view.*field);
            EXPECT_FALSE(Truth(reader, sources, flag)) << String(flag).c_str();
            EXPECT_TRUE(Truth(reader, sources, flag, true)) << String(flag).c_str();
            Fill(view.*field);
            EXPECT_TRUE(Truth(reader, sources, flag)) << String(flag).c_str();
            EXPECT_FALSE(Truth(reader, sources, flag, true)) << String(flag).c_str();
        }

        class PanelFlagAliasTest : public ::testing::Test {
        protected:
            void SetUp() override {
                handle = sources.Register("v", [this] { return TypedRef::Of(probe); });
            }

            PanelReadStatus Status(StringView path) {
                bool value = false;
                return reader.ReadTruth(sources, PanelBinding{String("v"), String(path)}, value);
            }

            FlagAliasProbe probe;
            PanelDataSources sources;
            PanelSourceHandle handle;
            PanelBindingReader reader;
        };

    }  // namespace

    TEST_F(PanelFlagAliasTest, EveryRemovedFlagReadsTheFieldItStoodFor) {
        ExpectAlias("hasError", &FlagAliasProbe::error);
        ExpectAlias("hasOwner", &FlagAliasProbe::owner);
        ExpectAlias("hasRows", &FlagAliasProbe::rows);
        ExpectAlias("hasBridgeError", &ArtGenServiceView::bridgeError);
        ExpectAlias("hasReason", &ArtGenServiceView::reason);
        ExpectAlias("hasNote", &ArtGenGpuView::note);
        ExpectAlias("hasNotice", &ArtGenGpuView::notice);
        ExpectAlias("hasError", &ArtGenGpuView::error);
        ExpectAlias("hasCurrent", &ArtGenSetupView::current);
        ExpectAlias("hasLog", &ArtGenSetupView::log);
        ExpectAlias("hasDoneLog", &ArtGenSetupView::doneLog);
        ExpectAlias("hasSetupError", &ArtGenSetupView::setupError);
        ExpectAlias("hasMessage", &ArtGenPresetView::message);
        ExpectAlias("hasBaseError", &ArtGenPresetView::baseError);
        ExpectAlias("hasMore", &ArtGenPresetRefView::moreText);
        ExpectAlias("hasNote", &ArtGenRunView::noteText);
        ExpectAlias("hasRequestError", &ArtGenRunView::requestError);
        ExpectAlias("hasEstimate", &ArtGenRunView::estimateText);
        ExpectAlias("hasSpent", &ArtGenRunView::spentText);
        ExpectAlias("hasSpend", &ArtGenPriceView::spend);
        ExpectAlias("hasSummary", &ArtGenAcceptView::summary);
        ExpectAlias("hasMessage", &ArtGenAcceptView::message);
        ExpectAlias("hasPreview", &ArtGenSoundAcceptView::previewText);
        ExpectAlias("hasPreviewError", &ArtGenSoundAcceptView::previewError);
        ExpectAlias("hasOrders", &ArtInboxPanelView::orders);
        ExpectAlias("hasRemote", &ArtInboxPanelView::remote);
        ExpectAlias("hasNotice", &ArtInboxPanelView::notice);
        ExpectAlias("hasMadeFor", &ArtInboxPickedView::madeFor);
        ExpectAlias("hasMessage", &ArtInboxPickedView::message);
        ExpectAlias("hasWarning", &ArtSourcesPanelView::warning);
        ExpectAlias("hasRows", &TodoEntriesView::rows);
        ExpectAlias("hasAbout", &TodoEntriesView::aboutText);
        ExpectAlias("hasBlockedBy", &TodoEntriesView::blockedBy);
        ExpectAlias("hasBlocks", &TodoEntriesView::blocks);
        ExpectAlias("hasHistoryText", &TodoEntriesView::historyText);
        ExpectAlias("hasGone", &TodoEntriesView::goneText);
        ExpectAlias("hasNotice", &TodoEntriesView::notice);
        ExpectAlias("hasTagHint", &TodoPanelView::tagHint);
        ExpectAlias("hasFormError", &TodoPanelView::formError);
        ExpectAlias("hasNotice", &TodoPanelView::notice);
        ExpectAlias("hasSignInPage", &TodoPanelView::signInPage);
        ExpectAlias("hasSignInText", &TodoPanelView::signInText);
        ExpectAlias("hasStoreNote", &TodoWorkersView::storeNote);
        ExpectAlias("hasError", &TodoWorkersView::errorText);
        ExpectAlias("hasRows", &TodoWorkersView::rows);
        ExpectAlias("hasMcpText", &TerminalChatPanelView::mcpText);
        ExpectAlias("hasClient", &TerminalChatPanelView::clientText);
        ExpectAlias("hasError", &McpConnectPanelView::error);
        ExpectAlias("hasRows", &McpConnectPanelView::rows);
        ExpectAlias("hasError", &NewAppPanelView::error);
        ExpectAlias("hasError", &ProjectsPanelView::error);
        ExpectAlias("hasBuilds", &ProjectsPanelView::builds);
        ExpectAlias("hasBuildsLine", &ProjectsPanelView::buildsLine);
        ExpectAlias("hasStatus", &ProjectsPanelView::status);
        ExpectAlias("hasReady", &ProjectsPanelView::ready);
        ExpectAlias("hasUnsaved", &SendProjectPanelView::unsaved);
        ExpectAlias("hasWarning", &SendProjectPanelView::warning);
        ExpectAlias("hasStatus", &SendProjectPanelView::status);
        ExpectAlias("hasSent", &SendProjectPanelView::sent);
        ExpectAlias("hasWarning", &EditorDialogsView::warning);
        ExpectAlias("hasError", &EditorDialogsView::error);
        ExpectAlias("hasDocument", &HistoryPanelView::document);
        ExpectAlias("hasRows", &HistoryPanelView::rows);
        ExpectAlias("hasCaptureProblem", &HistoryPanelView::captureProblem);
        ExpectAlias("hasPoints", &HistoryPanelView::points);
        ExpectAlias("hasOutcome", &HistoryPanelView::outcome);
        ExpectAlias("hasChanges", &HistoryPanelView::changes);
        ExpectAlias("hasLayouts", &MainMenuView::layouts);
        ExpectAlias("hasError", &PreferencesPanelView::error);
        ExpectAlias("hasRefusal", &PreferencesPanelView::refusal);
        ExpectAlias("hasHotkeysMessage", &PreferencesPanelView::hotkeysMessage);
        ExpectAlias("hasFindings", &ExportPanelView::findings);
        ExpectAlias("hasDeviceNote", &ExportPanelView::deviceNote);
        ExpectAlias("hasDeviceSummary", &ExportPanelView::deviceSummary);
        ExpectAlias("hasRows", &ActivityPanelView::rows);
        ExpectAlias("hasRows", &ScenariosPanelView::rows);
        ExpectAlias("hasError", &ScenariosPanelView::error);
        ExpectAlias("hasStatus", &ScenariosPanelView::status);
        ExpectAlias("hasReport", &ScenariosPanelView::report);
        ExpectAlias("hasKinds", &AppDocumentsView::kinds);
        ExpectAlias("hasRows", &AppDocumentsView::rows);
        ExpectAlias("hasError", &AppDocumentsView::error);
        ExpectAlias("hasConfirmError", &AppDocumentsView::confirmError);
        ExpectAlias("hasProblem", &AssetChangeView::problem);
        ExpectAlias("hasProblem", &AssetMakeView::problem);
        ExpectAlias("hasChoices", &AssetMakeView::choices);
        ExpectAlias("hasMessage", &AssetBrowserView::message);
        ExpectAlias("hasError", &AttachPanelView::error);
        ExpectAlias("hasProblems", &ShadersPanelView::problems);
        ExpectAlias("hasReferences", &StringTablePanelView::references);
        ExpectAlias("hasLeftPlaces", &StringTablePanelView::leftPlaces);
        ExpectAlias("hasSaveError", &SpriteLibraryPanelView::saveError);
        ExpectAlias("hasDropMessage", &SpriteLibraryPanelView::dropMessage);
        ExpectAlias("hasStatus", &SpriteAtlasView::status);
        ExpectAlias("hasRows", &ScenesView::rows);
        ExpectAlias("hasTemplateError", &ScenesView::templateError);
        ExpectAlias("hasError", &ScenesView::error);
        ExpectAlias("hasRows", &FieldHelpPanelView::rows);
        ExpectAlias("hasRefusal", &SceneEditorPanelView::refusalText);
        ExpectAlias("hasCanvases", &ViewportToolbarView::canvases);
        ExpectAlias("hasPairs", &ThemeEditorPanelView::pairs);
    }

    TEST_F(PanelFlagAliasTest, AFieldOfTheFlagsOwnNameWinsOverTheAlias) {
        probe.kept = "x";
        EXPECT_FALSE(Truth(reader, sources, "hasKept"));
        probe.kept.clear();
        probe.hasKept = true;
        EXPECT_TRUE(Truth(reader, sources, "hasKept"));
    }

    TEST_F(PanelFlagAliasTest, TheNamedFieldComesBeforeItsText) {
        probe.noteText = "x";
        EXPECT_FALSE(Truth(reader, sources, "hasNote"));
        probe.note = "x";
        probe.noteText.clear();
        EXPECT_TRUE(Truth(reader, sources, "hasNote"));
        // A number is no text or list, so the text beside it is what the flag stood for
        probe.size = 1;
        EXPECT_FALSE(Truth(reader, sources, "hasSize"));
        probe.sizeText = "1 KB";
        EXPECT_TRUE(Truth(reader, sources, "hasSize"));
    }

    TEST_F(PanelFlagAliasTest, ANameThatStandsForNothingStaysUnreadable) {
        for (const StringView path : {StringView("hasMissing"), StringView("hasCount"), StringView("has"), StringView("hasty"), StringView("isError")}) {
            EXPECT_EQ(Status(path), PanelReadStatus::BadPath) << String(path).c_str();
        }
    }

    TEST_F(PanelFlagAliasTest, TheOtherReadsDoNotTakeTheAlias) {
        probe.error = "x";
        bool value = false;
        String scratch;
        StringView text;
        const PanelBinding binding{String("v"), String("hasError")};
        EXPECT_EQ(reader.ReadBool(sources, binding, value), PanelReadStatus::BadPath);
        EXPECT_EQ(reader.ReadText(sources, binding, scratch, text), PanelReadStatus::BadPath);
    }

    TEST_F(PanelFlagAliasTest, TheFieldToBindIsNamedOnceAndASteadyReadAllocatesNothing) {
        LogRecorder log;
        probe.error = "x";
        const PanelBinding binding{String("v"), String("hasError")};
        bool value = false;
        const auto read = [&] { EXPECT_EQ(reader.ReadTruth(sources, binding, value), PanelReadStatus::Ok); };
        read();
        read();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'v.hasError'", "'v.error'"}), 1u);
        ExpectNoAllocations(read);
    }

}  // namespace BECore::Tests
