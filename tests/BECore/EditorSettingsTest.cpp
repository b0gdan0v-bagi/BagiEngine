#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Utils/Environment.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/JsonDoc.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/Viewport/ViewportCapture.h>
#ifdef _WIN32
#include <BECore/Utils/WideText.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef RemoveDirectory  // the macro takes the name of the test helper
#endif

namespace BECore::Tests {

    namespace {

        using namespace EditorCommandIds;

        constexpr KeyChord kCtrlK{ImGuiKey_K, kChordModCtrl};
        constexpr KeyChord kCtrlP{ImGuiKey_P, kChordModCtrl};
        constexpr KeyChord kCtrlS{ImGuiKey_S, kChordModCtrl};

        /// A written file read back through its own tape; it fails the test when the text is not JSON
        class JsonFile {
        public:
            explicit JsonFile(const String& text) : _doc(MakeUnique<JsonDoc>(StringView(text.c_str(), text.size()))) {
                EXPECT_TRUE(_doc->IsParsed()) << text.c_str();
            }

            [[nodiscard]] JsonView Root() const {
                return _doc->Root();
            }

        private:
            UniquePtr<JsonDoc> _doc;
        };

        /// The value at @p path, each step a member of the one before; a view that is not valid when one is missing
        JsonView Under(const JsonFile& file, std::initializer_list<StringView> path) {
            JsonView at = file.Root();
            for (const StringView key : path) {
                at = at.Find(key).value_or(JsonView());
            }
            return at;
        }

        /// The decoded text of the string at @p path; empty when there is none
        String TextUnder(const JsonFile& file, std::initializer_list<StringView> path) {
            String text;
            Under(file, path).ReadText(text);
            return text;
        }

        // A folder of its own per test and per process, made empty and removed at the end
        class EditorSettingsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _directory = TestTempDirectory("EditorSettings");
                MakeEmptyDirectory(_directory);
            }

            void TearDown() override {
                RemoveDirectory(_directory);
            }

            void WriteFile(const char* name, StringView text) const {
                Tests::WriteFile(_directory / name, text);
            }

            [[nodiscard]] String ReadFile(const char* name) const {
                return Tests::ReadFile(_directory / name);
            }

            [[nodiscard]] bool Exists(const char* name) const {
                return PathExists(_directory / name);
            }

            [[nodiscard]] JsonFile ReadJsonFile(const char* name) const {
                return JsonFile(ReadFile(name));
            }

            Path _directory;
        };

    }  // namespace

    TEST_F(EditorSettingsTest, MissingFilesGiveTheDefaultsAndWriteNothing) {
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences(), EditorPreferences{});
        for (const EditorCommand& command : GetEditorCommands()) {
            EXPECT_EQ(settings.GetHotkeys().GetChord(command.id), command.defaultChord);
        }
        EXPECT_FALSE(Exists("preferences.json"));
        EXPECT_FALSE(Exists("hotkeys.json"));
    }

    TEST_F(EditorSettingsTest, PreferencesRoundTrip) {
        EditorPreferences changed;
        changed.fontScale = 1.25f;
        changed.viewportGrid = true;
        changed.viewportGridStep = 48;

        EditorSettings writer(_directory);
        writer.SetPreferences(changed);
        ASSERT_TRUE(writer.SavePreferences());
        EXPECT_TRUE(writer.GetLastSaveError().empty());

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_EQ(reader.GetPreferences(), changed);
        EXPECT_EQ(Under(ReadJsonFile("preferences.json"), {"version"}).AsInt64(), 1);
    }

    TEST_F(EditorSettingsTest, HotkeysRoundTrip) {
        EditorSettings writer(_directory);
        ASSERT_EQ(writer.GetHotkeys().Assign(kSceneSave, kCtrlK).status, AssignStatus::Assigned);
        ASSERT_TRUE(writer.GetHotkeys().Unbind(kFileQuit));
        ASSERT_EQ(writer.GetHotkeys().AssignSwapping(kTextureSave, kCtrlP).status, AssignStatus::Assigned);
        ASSERT_TRUE(writer.SaveHotkeys());

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_EQ(reader.GetHotkeys().GetChord(kSceneSave), kCtrlK);
        EXPECT_EQ(reader.GetHotkeys().GetChord(kTextureSave), kCtrlP);
        EXPECT_FALSE(reader.GetHotkeys().GetChord(kViewCommandPalette).has_value());
        EXPECT_EQ(reader.GetHotkeys().GetChord(kConfigSave), writer.GetHotkeys().GetChord(kConfigSave));
    }

    TEST_F(EditorSettingsTest, OnlyNonDefaultHotkeysAreWritten) {
        EditorSettings settings(_directory);
        ASSERT_TRUE(settings.GetHotkeys().Unbind(kFileQuit));
        ASSERT_EQ(settings.GetHotkeys().Assign(kSceneSave, kCtrlK).status, AssignStatus::Assigned);
        ASSERT_TRUE(settings.SaveHotkeys());

        const JsonFile file = ReadJsonFile("hotkeys.json");
        ASSERT_TRUE(Under(file, {"bindings"}).IsObject());
        EXPECT_EQ(Under(file, {"bindings"}).Size(), 1u);  // file.quit had no default chord, so unbinding it changes nothing
        EXPECT_EQ(TextUnder(file, {"bindings", "scene.save"}), "Ctrl+K");

        ASSERT_TRUE(settings.GetHotkeys().Unbind(kViewPreferences));
        ASSERT_TRUE(settings.SaveHotkeys());
        const JsonFile again = ReadJsonFile("hotkeys.json");
        EXPECT_EQ(Under(again, {"bindings"}).Size(), 2u);
        EXPECT_EQ(TextUnder(again, {"bindings", "view.preferences"}), "");
        EXPECT_TRUE(Under(again, {"bindings", "view.preferences"}).IsString());

        settings.GetHotkeys().ResetAll();
        ASSERT_TRUE(settings.SaveHotkeys());
        {
            const JsonFile file = ReadJsonFile("hotkeys.json");
            ASSERT_TRUE(Under(file, {"bindings"}).IsObject());
            EXPECT_EQ(Under(file, {"bindings"}).Size(), 0u);
        }
    }

    TEST_F(EditorSettingsTest, AnEntryEqualToTheDefaultIsNotWrittenBack) {
        WriteFile("hotkeys.json", R"({"version":1,"bindings":{"scene.save":"Ctrl+S"}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlS);
        ASSERT_TRUE(settings.SaveHotkeys());
        {
            const JsonFile file = ReadJsonFile("hotkeys.json");
            ASSERT_TRUE(Under(file, {"bindings"}).IsObject());
            EXPECT_EQ(Under(file, {"bindings"}).Size(), 0u);
        }
    }

    TEST_F(EditorSettingsTest, ValuesAreClamped) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":5.0,"viewportGridStep":1})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_FLOAT_EQ(settings.GetPreferences().fontScale, kMaxFontScale);
        EXPECT_EQ(settings.GetPreferences().viewportGridStep, kMinViewportGridStep);

        WriteFile("preferences.json", R"({"fontScale":0.1,"viewportGridStep":100000})");
        settings.Load();
        EXPECT_FLOAT_EQ(settings.GetPreferences().fontScale, kMinFontScale);
        EXPECT_EQ(settings.GetPreferences().viewportGridStep, kMaxViewportGridStep);

        EditorPreferences wild;
        wild.fontScale = 9.0f;
        wild.viewportGridStep = -3;
        settings.SetPreferences(wild);
        EXPECT_FLOAT_EQ(settings.GetPreferences().fontScale, kMaxFontScale);
        EXPECT_EQ(settings.GetPreferences().viewportGridStep, kMinViewportGridStep);
    }

    TEST_F(EditorSettingsTest, ACorruptFileGivesTheDefaultsAndIsNotRewrittenByLoad) {
        const String garbage = "{ this is not json";
        WriteFile("preferences.json", garbage);
        WriteFile("hotkeys.json", "[1, 2, 3]");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences(), EditorPreferences{});
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlS);
        EXPECT_EQ(ReadFile("preferences.json"), garbage);
        EXPECT_EQ(ReadFile("hotkeys.json"), "[1, 2, 3]");
        EXPECT_FALSE(Exists("preferences.json.bad"));
    }

    TEST_F(EditorSettingsTest, TheFirstSaveAfterACorruptFileKeepsTheOldTextAside) {
        const String garbage = "{ this is not json";
        WriteFile("preferences.json", garbage);
        EditorSettings settings(_directory);
        settings.Load();
        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_EQ(ReadFile("preferences.json.bad"), garbage);
        EXPECT_FALSE(Under(ReadJsonFile("preferences.json"), {"theme"}).IsValid());

        WriteFile("preferences.json.bad", "kept");
        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_EQ(ReadFile("preferences.json.bad"), "kept");
    }

    TEST_F(EditorSettingsTest, AnUnreadableFileThatCannotBeMovedAsideIsNeverOverwritten) {
        const char* garbage = "{ not json";
        WriteFile("preferences.json", garbage);
        // With every `.bad` name taken there is nowhere to move it
        for (int number = 1; number <= kMaxBadCopies; ++number) {
            Tests::WriteFile(BadCopyPath(_directory / "preferences.json", number), "kept");
        }
        EditorSettings settings(_directory);
        settings.Load();

        for (int attempt = 0; attempt < 2; ++attempt) {
            EXPECT_FALSE(settings.SavePreferences());
            EXPECT_FALSE(settings.GetLastSaveError().empty());
            EXPECT_EQ(ReadFile("preferences.json"), garbage);
        }
    }

    TEST_F(EditorSettingsTest, SettingsRoundTripUnderANonAsciiFolder) {
        const Path folder = _directory / "caf\xC3\xA9";
        EditorSettings settings(folder);
        EditorPreferences preferences;
        preferences.fontScale = 1.25f;
        settings.SetPreferences(preferences);
        ASSERT_TRUE(settings.SavePreferences());
        ASSERT_TRUE(settings.SaveHotkeys());
        EXPECT_TRUE(PathExists(folder / "preferences.json"));

        EditorSettings loaded(folder);
        loaded.Load();
        EXPECT_FLOAT_EQ(loaded.GetPreferences().fontScale, 1.25f);
    }

    TEST_F(EditorSettingsTest, AnUnreadableFileUnderANonAsciiFolderIsMovedAsideOnTheFirstSave) {
        const Path folder = _directory / "caf\xC3\xA9";
        const String garbage = "{ this is not json";
        Tests::WriteFile(folder / "preferences.json", garbage);
        EditorSettings settings(folder);
        settings.Load();
        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_EQ(Tests::ReadFile(folder / "preferences.json.bad"), garbage);
    }

    TEST_F(EditorSettingsTest, AValueOfTheWrongTypeGivesTheDefaultOfThatFieldOnly) {
        WriteFile("preferences.json", R"({"fontScale":"big","viewportGrid":true,"viewportGridStep":1.5})");
        EditorSettings settings(_directory);
        settings.Load();
        EditorPreferences expected;
        expected.viewportGrid = true;
        EXPECT_EQ(settings.GetPreferences(), expected);

        WriteFile("preferences.json", R"({"fontScale":1.5,"viewportGrid":"yes"})");
        settings.Load();
        expected = EditorPreferences{};
        expected.fontScale = 1.5f;
        EXPECT_EQ(settings.GetPreferences(), expected);
    }

    TEST_F(EditorSettingsTest, UnknownKeysSurviveASave) {
        WriteFile("preferences.json", R"({"version":1,"theme":"Classic","futureOption":{"a":[1,2]},"zoom":7})");
        WriteFile("hotkeys.json", R"({"version":1,"extra":"x","bindings":{"future.command":"Ctrl+J","scene.save":"Ctrl+K"}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences(), EditorPreferences{});
        EXPECT_TRUE(settings.GetHotkeys().Find(KeyChord{ImGuiKey_J, kChordModCtrl}).Empty());

        settings.SetPreferences(EditorPreferences{});
        ASSERT_TRUE(settings.SavePreferences());
        ASSERT_TRUE(settings.SaveHotkeys());

        const JsonFile preferences = ReadJsonFile("preferences.json");
        EXPECT_EQ(ItemAt(Under(preferences, {"futureOption", "a"}), 1).AsInt64(), 2);
        EXPECT_EQ(Under(preferences, {"zoom"}).AsInt64(), 7);
        EXPECT_EQ(TextUnder(preferences, {"theme"}), "Classic");
        const JsonFile hotkeys = ReadJsonFile("hotkeys.json");
        EXPECT_EQ(TextUnder(hotkeys, {"extra"}), "x");
        EXPECT_EQ(TextUnder(hotkeys, {"bindings", "future.command"}), "Ctrl+J");
        EXPECT_EQ(TextUnder(hotkeys, {"bindings", "scene.save"}), "Ctrl+K");
    }

    // An old file with a `theme` key loads: the key is kept and written back as it was, never applied (one theme, ImGuiTheme.h)
    TEST_F(EditorSettingsTest, AnOldThemeKeyIsKeptAndNeverApplied) {
        WriteFile("preferences.json", R"({"version":1,"theme":"Classic","fontScale":1.5})");
        EditorSettings settings(_directory);
        settings.Load();
        EditorPreferences expected;
        expected.fontScale = 1.5f;
        EXPECT_EQ(settings.GetPreferences(), expected);

        ASSERT_TRUE(settings.SavePreferences());
        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(TextUnder(file, {"theme"}), "Classic");
        EXPECT_EQ(Under(file, {"fontScale"}).AsDouble(), 1.5);
    }

    // ---- The viewport's preview choice ("viewportPreview" in preferences.json)

    TEST_F(EditorSettingsTest, ThePreviewChoiceIsTheDefaultWhenTheKeyIsMissing) {
        WriteFile("preferences.json", R"({"version":1,"theme":"Light"})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().viewportPreview, PreviewSettings{});
    }

    TEST_F(EditorSettingsTest, ThePreviewChoiceRoundTripsWithTheDeviceStoredByName) {
        const auto devices = UIPreview::GetDevices();
        ASSERT_GE(devices.size(), 2u);
        EditorPreferences changed;
        changed.viewportPreview.shape.aspect = ViewportAspect::Wide16x9;
        changed.viewportPreview.shape.device = 1;
        changed.viewportPreview.shape.custom = true;
        changed.viewportPreview.shape.customWidth = 700;
        changed.viewportPreview.shape.customHeight = 1234;
        changed.viewportPreview.shape.rotated = true;
        changed.viewportPreview.safeArea = SafeAreaSimulation::SideInsets;
        changed.viewportPreview.overlays = {false, true, true, true, true, true, true, true, true};

        EditorSettings writer(_directory);
        writer.SetPreferences(changed);
        ASSERT_TRUE(writer.SavePreferences());

        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(TextUnder(file, {"viewportPreview", "device"}), String(devices[1].name.data(), devices[1].name.size()));
        EXPECT_EQ(TextUnder(file, {"viewportPreview", "aspect"}), "Wide16x9");
        EXPECT_EQ(TextUnder(file, {"viewportPreview", "safeArea"}), "SideInsets");

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_EQ(reader.GetPreferences(), changed);
    }

    // A round trip alone cannot see two keys that hold each other's flag
    TEST_F(EditorSettingsTest, EveryPreviewOverlayIsStoredUnderItsOwnKey) {
        constexpr Pair<const char*, bool PreviewOverlays::*> kOverlays[] = {
            {"overlaySafeArea", &PreviewOverlays::safeArea},         {"overlayViewBounds", &PreviewOverlays::viewBounds}, {"overlayCanvasBounds", &PreviewOverlays::canvasBounds},
            {"overlayTouchTargets", &PreviewOverlays::touchTargets}, {"overlayRegions", &PreviewOverlays::regions},       {"overlayElementRects", &PreviewOverlays::elementRects},
            {"overlayAnchors", &PreviewOverlays::anchors},           {"overlayDesignRect", &PreviewOverlays::designRect}, {"overlayFindings", &PreviewOverlays::findings},
        };
        for (const auto& [flippedKey, flipped] : kOverlays) {
            EditorPreferences changed;
            changed.viewportPreview.overlays.*flipped = !(PreviewOverlays{}.*flipped);
            EditorSettings writer(_directory);
            writer.SetPreferences(changed);
            ASSERT_TRUE(writer.SavePreferences());

            const JsonFile file = ReadJsonFile("preferences.json");
            for (const auto& [key, member] : kOverlays) {
                EXPECT_EQ(Under(file, {"viewportPreview", key}).AsBool(), changed.viewportPreview.overlays.*member) << key << " after flipping " << flippedKey;
            }
            EditorSettings reader(_directory);
            reader.Load();
            EXPECT_EQ(reader.GetPreferences(), changed) << flippedKey;
        }
    }

    TEST_F(EditorSettingsTest, ADeviceThisBuildLacksGivesTheFreeShape) {
        WriteFile("preferences.json", R"({"viewportPreview":{"aspect":"Standard4x3","device":"No Such Phone 9","safeArea":"Device","rotated":true,"overlayTouchTargets":true}})");
        EditorSettings settings(_directory);
        settings.Load();
        const PreviewSettings& preview = settings.GetPreferences().viewportPreview;
        EXPECT_EQ(preview.shape.device, -1);
        EXPECT_FALSE(preview.shape.custom);
        EXPECT_EQ(preview.shape.aspect, ViewportAspect::Free);
        EXPECT_EQ(preview.safeArea, SafeAreaSimulation::None);
        EXPECT_TRUE(preview.shape.rotated);
        EXPECT_TRUE(preview.overlays.touchTargets);
        // An old file has no regions key, nor the keys of the UI debug overlays
        EXPECT_FALSE(preview.overlays.regions);
        EXPECT_FALSE(preview.overlays.elementRects);
        EXPECT_FALSE(preview.overlays.anchors);
        EXPECT_FALSE(preview.overlays.designRect);
        EXPECT_FALSE(preview.overlays.findings);
    }

    TEST_F(EditorSettingsTest, PreviewMembersOfTheWrongTypeGiveTheirDefaultAndSizesAreClamped) {
        const String text = R"({"viewportPreview":{"aspect":3,"custom":"yes","customWidth":10,"customHeight":99999,"rotated":true,"safeArea":"Nope","overlayViewBounds":1,"overlayRegions":1}})";
        WriteFile("preferences.json", text);
        EditorSettings settings(_directory);
        settings.Load();
        const PreviewSettings& preview = settings.GetPreferences().viewportPreview;
        EXPECT_EQ(preview.shape.aspect, ViewportAspect::Free);
        EXPECT_FALSE(preview.shape.custom);
        EXPECT_EQ(preview.shape.customWidth, kMinPreviewSide);
        EXPECT_EQ(preview.shape.customHeight, kMaxPreviewSide);
        EXPECT_TRUE(preview.shape.rotated);
        EXPECT_EQ(preview.safeArea, SafeAreaSimulation::None);
        EXPECT_FALSE(preview.overlays.viewBounds);
        EXPECT_FALSE(preview.overlays.regions);
        EXPECT_EQ(ReadFile("preferences.json"), text);

        WriteFile("preferences.json", R"({"viewportPreview":[1,2]})");
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().viewportPreview, PreviewSettings{});

        EditorPreferences wild;
        wild.viewportPreview.shape.customWidth = 1;
        wild.viewportPreview.shape.customHeight = 100000;
        wild.viewportPreview.shape.device = 9999;
        settings.SetPreferences(wild);
        EXPECT_EQ(settings.GetPreferences().viewportPreview.shape.customWidth, kMinPreviewSide);
        EXPECT_EQ(settings.GetPreferences().viewportPreview.shape.customHeight, kMaxPreviewSide);
        EXPECT_EQ(settings.GetPreferences().viewportPreview.shape.device, -1);
    }

    TEST_F(EditorSettingsTest, UnknownMembersOfThePreviewObjectSurviveASave) {
        WriteFile("preferences.json", R"({"viewportPreview":{"future":{"a":1},"overlayViewBounds":true}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_TRUE(settings.GetPreferences().viewportPreview.overlays.viewBounds);
        ASSERT_TRUE(settings.SavePreferences());
        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(Under(file, {"viewportPreview", "future", "a"}).AsInt64(), 1);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayViewBounds"}).AsBool(), true);
    }

    TEST_F(EditorSettingsTest, TheUIDebugOverlayKeysAreKnownAndAreWrittenBack) {
        WriteFile("preferences.json", R"({"viewportPreview":{"overlayAnchors":true,"overlayFindings":true,"overlayTouchTargets":true}})");
        EditorSettings settings(_directory);
        settings.Load();
        PreviewOverlays expected;
        expected.touchTargets = true;
        expected.anchors = true;
        expected.findings = true;
        EXPECT_EQ(settings.GetPreferences().viewportPreview.overlays, expected);

        ASSERT_TRUE(settings.SavePreferences());
        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayElementRects"}).AsBool(), false);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayAnchors"}).AsBool(), true);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayDesignRect"}).AsBool(), false);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayFindings"}).AsBool(), true);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayTouchTargets"}).AsBool(), true);
        EXPECT_EQ(Under(file, {"viewportPreview", "overlayViewBounds"}).AsBool(), false);
    }

    TEST_F(EditorSettingsTest, AnOldFileGainsOnlyTheKeysOfLaterBuilds) {
        WriteFile("preferences.json", R"({"version":1,"theme":"Classic","fontScale":1.5,"viewportGrid":true,"viewportGridStep":16,"futureOption":7})");
        EditorSettings settings(_directory);
        settings.Load();
        EditorPreferences expected;
        expected.fontScale = 1.5f;
        expected.viewportGrid = true;
        expected.viewportGridStep = 16;
        EXPECT_EQ(settings.GetPreferences(), expected);

        ASSERT_TRUE(settings.SavePreferences());
        const JsonFile file = ReadJsonFile("preferences.json");
        // The keys the old file had keep their values, the eight of later builds are added, and nothing else is
        ASSERT_TRUE(file.Root().IsObject());
        EXPECT_EQ(file.Root().Size(), 14u);
        EXPECT_EQ(Under(file, {"version"}).AsInt64(), 1);
        EXPECT_EQ(TextUnder(file, {"theme"}), "Classic");
        EXPECT_EQ(Under(file, {"fontScale"}).AsDouble(), 1.5);
        EXPECT_EQ(Under(file, {"viewportGrid"}).AsBool(), true);
        EXPECT_EQ(Under(file, {"viewportGridStep"}).AsInt64(), 16);
        EXPECT_EQ(Under(file, {"futureOption"}).AsInt64(), 7);
        EXPECT_TRUE(Under(file, {"viewportPreview"}).IsObject());
        EXPECT_EQ(TextUnder(file, {"viewportInputMode"}), "play");
        EXPECT_EQ(TextUnder(file, {"externalEditor"}), "");
        EXPECT_TRUE(Under(file, {"externalEditor"}).IsString());
        EXPECT_TRUE(Under(file, {"consoleHistory"}).IsArray());
        EXPECT_EQ(Under(file, {"autostartMcp"}).AsBool(), false);
        EXPECT_EQ(Under(file, {"keepAgentChanges"}).AsBool(), false);
        EXPECT_EQ(TextUnder(file, {"layout"}), "auto");
        EXPECT_TRUE(Under(file, {"recentFiles"}).IsArray());
    }

    TEST_F(EditorSettingsTest, TheViewportInputModeIsPlayWhenTheKeyIsMissing) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().viewportInputMode, ViewportInputMode::Play);
    }

    TEST_F(EditorSettingsTest, TheViewportInputModeRoundTripsAsAWord) {
        EditorPreferences changed;
        changed.viewportInputMode = ViewportInputMode::Edit;
        EditorSettings writer(_directory);
        writer.SetPreferences(changed);
        ASSERT_TRUE(writer.SavePreferences());
        EXPECT_EQ(TextUnder(ReadJsonFile("preferences.json"), {"viewportInputMode"}), "edit");

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_EQ(reader.GetPreferences().viewportInputMode, ViewportInputMode::Edit);
        EXPECT_EQ(reader.GetPreferences(), changed);
        EXPECT_NE(reader.GetPreferences(), EditorPreferences{});
    }

    TEST_F(EditorSettingsTest, AnUnknownViewportInputModeGivesPlayAndTheOtherFieldsStay) {
        for (const char* text : {R"("fly")", R"("")", "3", "true", R"("Edit")"}) {
            WriteFile("preferences.json", Format(R"({{"version":1,"fontScale":1.5,"viewportInputMode":{}}})", text));
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_EQ(settings.GetPreferences().viewportInputMode, ViewportInputMode::Play) << text;
            EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f) << text;
        }
    }

    TEST_F(EditorSettingsTest, TheLayoutIsAutoWhenTheKeyIsMissing) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().layout, EditorLayoutChoice::Auto);
    }

    TEST_F(EditorSettingsTest, TheLayoutRoundTripsAsAWord) {
        struct Case {
            EditorLayoutChoice choice;
            const char* word;
        };
        for (const auto& [choice, word] : {Case{EditorLayoutChoice::Auto, "auto"}, Case{EditorLayoutChoice::Desktop, "desktop"}, Case{EditorLayoutChoice::Phone, "phone"}}) {
            EditorPreferences changed;
            changed.layout = choice;
            EditorSettings writer(_directory);
            writer.SetPreferences(changed);
            ASSERT_TRUE(writer.SavePreferences());
            EXPECT_EQ(TextUnder(ReadJsonFile("preferences.json"), {"layout"}), word);

            EditorSettings reader(_directory);
            reader.Load();
            EXPECT_EQ(reader.GetPreferences().layout, choice) << word;
            EXPECT_EQ(reader.GetPreferences(), changed) << word;
        }
        EditorPreferences phone;
        phone.layout = EditorLayoutChoice::Phone;
        EXPECT_NE(phone, EditorPreferences{});
    }

    TEST_F(EditorSettingsTest, AnUnknownLayoutGivesAutoAndTheOtherFieldsStay) {
        for (const char* text : {R"("tablet")", R"("")", "3", "true", R"("Phone")", R"("Chat")"}) {
            WriteFile("preferences.json", Format(R"({{"version":1,"fontScale":1.5,"layout":{}}})", text));
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_EQ(settings.GetPreferences().layout, EditorLayoutChoice::Auto) << text;
            EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f) << text;
        }
    }

    TEST_F(EditorSettingsTest, TheLayoutChatOfAnOlderBuildReadsAutoWithNoWarningAndIsTakenOnce) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5,"layout":"chat"})");
        const LogRecorder log;
        EditorSettings settings(_directory);
        settings.Load();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"Editor settings"}), 0u);
        EXPECT_EQ(settings.GetPreferences().layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f);
        EXPECT_TRUE(settings.TakeLegacyChatLayout());
        EXPECT_FALSE(settings.TakeLegacyChatLayout());

        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_EQ(TextUnder(ReadJsonFile("preferences.json"), {"layout"}), "auto") << "the removed name is not written back";
        EditorSettings again(_directory);
        again.Load();
        EXPECT_FALSE(again.TakeLegacyChatLayout());
    }

    TEST_F(EditorSettingsTest, OtherUnknownLayoutsStillWarnAndAreNoLegacyChat) {
        WriteFile("preferences.json", R"({"version":1,"layout":"tablet"})");
        const LogRecorder log;
        EditorSettings settings(_directory);
        settings.Load();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"Editor settings"}), 1u);
        EXPECT_FALSE(settings.TakeLegacyChatLayout());
    }

    TEST_F(EditorSettingsTest, AnUnknownKeyBesideTheLayoutSurvivesASave) {
        WriteFile("preferences.json", R"({"version":1,"layout":"phone","futureOption":7})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().layout, EditorLayoutChoice::Phone);
        ASSERT_TRUE(settings.SavePreferences());
        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(TextUnder(file, {"layout"}), "phone");
        EXPECT_EQ(Under(file, {"futureOption"}).AsInt64(), 7);
    }

    // ---- The Console: externalEditor and consoleHistory

    TEST_F(EditorSettingsTest, TheConsoleKeysAreEmptyWhenTheFileLacksThem) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_TRUE(settings.GetPreferences().externalEditor.empty());
        EXPECT_TRUE(settings.GetPreferences().consoleHistory.empty());
    }

    TEST_F(EditorSettingsTest, TheConsoleKeysRoundTrip) {
        EditorPreferences changed;
        changed.externalEditor = "cmd /c code -g {file}:{line}";
        changed.consoleHistory = {"ping", "step frames=3", "echo {\"a\":1}"};
        EditorSettings writer(_directory);
        writer.SetPreferences(changed);
        ASSERT_TRUE(writer.SavePreferences());

        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(TextUnder(file, {"externalEditor"}), "cmd /c code -g {file}:{line}");
        ASSERT_TRUE(Under(file, {"consoleHistory"}).IsArray());
        EXPECT_EQ(Under(file, {"consoleHistory"}).Size(), 3u);

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_EQ(reader.GetPreferences(), changed);
    }

    TEST_F(EditorSettingsTest, AConsoleValueOfTheWrongTypeGivesItsDefaultAndKeepsTheFile) {
        struct Case {
            const char* text;
            const char* editor;
            size_t historySize;
        };
        const Case cases[] = {
            {R"({"externalEditor":5,"consoleHistory":["ping"]})", "", 1},
            {R"({"externalEditor":"code","consoleHistory":"ping"})", "code", 0},
            {R"({"externalEditor":"code","consoleHistory":["ping",3]})", "code", 0},
            {R"({"externalEditor":["code"],"consoleHistory":{"a":1}})", "", 0},
        };
        for (const Case& item : cases) {
            WriteFile("preferences.json", item.text);
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_EQ(settings.GetPreferences().externalEditor, item.editor) << item.text;
            EXPECT_EQ(settings.GetPreferences().consoleHistory.size(), item.historySize) << item.text;
            EXPECT_EQ(ReadFile("preferences.json"), item.text);
            EXPECT_FALSE(Exists("preferences.json.bad"));
        }
    }

    TEST_F(EditorSettingsTest, TheRecentFilesRoundTripNewestFirstAndOnlyTheNewestAreKept) {
        EditorPreferences changed;
        for (size_t i = 0; i <= kStoredRecentFiles; ++i) {
            changed.recentFiles.push_back("assets/{}.png"_format(i));
        }
        EditorSettings writer(_directory);
        writer.SetPreferences(changed);
        ASSERT_TRUE(writer.SavePreferences());

        EditorSettings reader(_directory);
        reader.Load();
        const Vector<String>& kept = reader.GetPreferences().recentFiles;
        ASSERT_EQ(kept.size(), kStoredRecentFiles);
        EXPECT_EQ(kept.front(), "assets/0.png");
    }

    TEST_F(EditorSettingsTest, AutostartMcpIsOffByDefaultAndRoundTrips) {
        {
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_FALSE(settings.GetPreferences().autostartMcp);
            EditorPreferences changed = settings.GetPreferences();
            changed.autostartMcp = true;
            settings.SetPreferences(changed);
            ASSERT_TRUE(settings.SavePreferences());
        }
        EXPECT_EQ(Under(ReadJsonFile("preferences.json"), {"autostartMcp"}).AsBool(), true);
        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_TRUE(reader.GetPreferences().autostartMcp);
    }

    TEST_F(EditorSettingsTest, KeepAgentChangesIsOffByDefaultAndRoundTrips) {
        {
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_FALSE(settings.GetPreferences().keepAgentChanges);
            EditorPreferences changed = settings.GetPreferences();
            changed.keepAgentChanges = true;
            settings.SetPreferences(changed);
            ASSERT_TRUE(settings.SavePreferences());
        }
        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_TRUE(reader.GetPreferences().keepAgentChanges);
    }

    TEST_F(EditorSettingsTest, AnAutostartMcpOfTheWrongTypeIsOffAndKeepsTheFile) {
        for (const char* text : {R"({"autostartMcp":"yes","fontScale":1.5})", R"({"autostartMcp":1,"fontScale":1.5})"}) {
            WriteFile("preferences.json", text);
            EditorSettings settings(_directory);
            settings.Load();
            EXPECT_FALSE(settings.GetPreferences().autostartMcp) << text;
            EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f) << text;
            EXPECT_EQ(ReadFile("preferences.json"), text);
            EXPECT_FALSE(Exists("preferences.json.bad"));
        }
    }

    TEST_F(EditorSettingsTest, UnknownKeysBesideTheConsoleKeysSurviveASave) {
        WriteFile("preferences.json", R"({"version":1,"externalEditor":"code","consoleHistory":["ping"],"futureOption":{"a":1}})");
        EditorSettings settings(_directory);
        settings.Load();
        ASSERT_TRUE(settings.SavePreferences());

        const JsonFile file = ReadJsonFile("preferences.json");
        EXPECT_EQ(Under(file, {"futureOption", "a"}).AsInt64(), 1);
        EXPECT_EQ(TextUnder(file, {"externalEditor"}), "code");
        EXPECT_EQ(Under(file, {"consoleHistory"}).Size(), 1u);

        // Every key the file had is written once: the unknown keys that are carried over do not repeat a known one
        const String text = ReadFile("preferences.json");
        for (const StringView key : {"\"version\"", "\"externalEditor\"", "\"consoleHistory\"", "\"futureOption\""}) {
            const size_t first = text.find(key.data(), 0, key.size());
            ASSERT_NE(first, String::npos) << key.data();
            EXPECT_EQ(text.find(key.data(), first + 1, key.size()), String::npos) << key.data() << " is written twice";
        }
    }

    // Notepad writes a byte order mark; the tape refuses it, so the reader skips it, and a file the user edited is not moved to `.bad` by the next save
    TEST_F(EditorSettingsTest, AFileWithAByteOrderMarkLoadsAndIsNotMovedAside) {
        WriteFile("preferences.json", "\xEF\xBB\xBF{\"fontScale\":1.5,\"futureOption\":3}");
        WriteFile("hotkeys.json", "\xEF\xBB\xBF{\"bindings\":{\"scene.save\":\"Ctrl+K\"}}");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f);
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlK);

        ASSERT_TRUE(settings.SavePreferences());
        ASSERT_TRUE(settings.SaveHotkeys());
        EXPECT_FALSE(Exists("preferences.json.bad"));
        EXPECT_FALSE(Exists("hotkeys.json.bad"));
        EXPECT_EQ(Under(ReadJsonFile("preferences.json"), {"futureOption"}).AsInt64(), 3);
    }

    // The tape reads a number past a double as valid and an integer written as `5.0` as a number: a field takes neither
    TEST_F(EditorSettingsTest, ANumberPastADoubleOrAnIntegerWrittenWithAFractionIsTheWrongType) {
        WriteFile("preferences.json", R"({"fontScale":1e999,"viewportGridStep":5.0,"viewportPreview":{"customWidth":640.0}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences(), EditorPreferences{});
        EXPECT_EQ(ReadFile("preferences.json"), R"({"fontScale":1e999,"viewportGridStep":5.0,"viewportPreview":{"customWidth":640.0}})");
        EXPECT_FALSE(Exists("preferences.json.bad"));
    }

    TEST_F(EditorSettingsTest, OfTwoEqualKeysTheFirstIsRead) {
        WriteFile("preferences.json", R"({"fontScale":1.5,"fontScale":1.75,"viewportGridStep":16,"viewportGridStep":64})");
        WriteFile("hotkeys.json", R"({"bindings":{"scene.save":"Ctrl+K","scene.save":"Ctrl+P","future.command":"Ctrl+J","future.command":"Ctrl+L"}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().fontScale, 1.5f);
        EXPECT_EQ(settings.GetPreferences().viewportGridStep, 16);
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlK);

        ASSERT_TRUE(settings.SaveHotkeys());
        EXPECT_EQ(TextUnder(ReadJsonFile("hotkeys.json"), {"bindings", "future.command"}), "Ctrl+J");
    }

    // The bytes of the files are what the first writer made: keys sorted at every level, indent 2, a newline at the end, a float as the double of the float
    TEST_F(EditorSettingsTest, PreferencesAreWrittenWithTheBytesTheyAlwaysHad) {
        WriteFile("preferences.json", R"({"zeta":{"b":1,"a":[1,{"y":"\u00e9\n","x":null}]},"theme":"Classic","viewportPreview":{"future":[]}})");
        EditorSettings settings(_directory);
        settings.Load();
        EditorPreferences preferences = settings.GetPreferences();
        preferences.fontScale = 1.1f;
        preferences.viewportGridStep = 48;
        preferences.externalEditor = "code -g {file}:{line}";
        preferences.consoleHistory = {"ping", "say \"hi\""};
        settings.SetPreferences(preferences);
        ASSERT_TRUE(settings.SavePreferences());

        const String text = ReadFile("preferences.json");
        EXPECT_EQ(text, R"EXPECTED({
  "autostartMcp": false,
  "consoleHistory": [
    "ping",
    "say \"hi\""
  ],
  "externalEditor": "code -g {file}:{line}",
  "fontScale": 1.100000023841858,
  "keepAgentChanges": false,
  "layout": "auto",
  "recentFiles": [],
  "theme": "Classic",
  "version": 1,
  "viewportGrid": false,
  "viewportGridStep": 48,
  "viewportInputMode": "play",
  "viewportPreview": {
    "aspect": "Free",
    "custom": false,
    "customHeight": 844,
    "customWidth": 390,
    "device": "",
    "future": [],
    "overlayAnchors": false,
    "overlayCanvasBounds": false,
    "overlayDesignRect": false,
    "overlayElementRects": false,
    "overlayFindings": false,
    "overlayRegions": false,
    "overlaySafeArea": true,
    "overlayTouchTargets": false,
    "overlayViewBounds": false,
    "rotated": false,
    "safeArea": "None"
  },
  "zeta": {
    "a": [
      1,
      {
        "x": null,
        "y": "é\n"
      }
    ],
    "b": 1
  }
}
)EXPECTED");

        preferences.fontScale = 0.75f;
        settings.SetPreferences(preferences);
        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_NE(ReadFile("preferences.json").find("\"fontScale\": 0.75,"), String::npos);
    }

    TEST_F(EditorSettingsTest, HotkeysAreWrittenWithTheBytesTheyAlwaysHad) {
        WriteFile("hotkeys.json", R"({"extra":{"b":2,"a":1},"bindings":{"future.command":"Ctrl+J"}})");
        EditorSettings settings(_directory);
        settings.Load();
        ASSERT_EQ(settings.GetHotkeys().Assign(kSceneSave, kCtrlK).status, AssignStatus::Assigned);
        ASSERT_TRUE(settings.GetHotkeys().Unbind(kFileQuit));
        ASSERT_TRUE(settings.SaveHotkeys());

        const String text = ReadFile("hotkeys.json");
        EXPECT_EQ(text, R"EXPECTED({
  "bindings": {
    "future.command": "Ctrl+J",
    "scene.save": "Ctrl+K"
  },
  "extra": {
    "a": 1,
    "b": 2
  },
  "version": 1
}
)EXPECTED");
    }

    TEST_F(EditorSettingsTest, AnExternalEditorOverTheLimitIsCutAtACharacter) {
        const String longText(kMaxExternalEditorLength + 40, 'x');
        WriteFile("preferences.json", Format(R"({{"externalEditor":"{}"}})", longText));
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetPreferences().externalEditor.size(), kMaxExternalEditorLength);

        // A two-byte character that straddles the limit goes whole
        EditorPreferences wild;
        wild.externalEditor = Format("{}\xC3\xA9yyy", String(kMaxExternalEditorLength - 1, 'x'));
        settings.SetPreferences(wild);
        EXPECT_EQ(settings.GetPreferences().externalEditor, String(kMaxExternalEditorLength - 1, 'x'));
    }

    TEST_F(EditorSettingsTest, TheHistoryDropsEmptyAndTooLongEntriesAndKeepsTheNewest) {
        EditorPreferences wild;
        wild.consoleHistory.push_back("");
        wild.consoleHistory.push_back(String(kMaxConsoleCommandLength + 1, 'a'));
        wild.consoleHistory.push_back(String(kMaxConsoleCommandLength, 'b'));
        EditorSettings settings(_directory);
        settings.SetPreferences(wild);
        ASSERT_EQ(settings.GetPreferences().consoleHistory.size(), 1u);
        EXPECT_EQ(settings.GetPreferences().consoleHistory[0].size(), kMaxConsoleCommandLength);

        constexpr size_t kCommands = 100;
        static_assert(kCommands > kMaxConsoleHistory, "more commands than the history keeps");
        wild.consoleHistory.clear();
        for (size_t i = 0; i < kCommands; ++i) {
            wild.consoleHistory.push_back(Format("cmd{}", i));
        }
        settings.SetPreferences(wild);
        const Vector<String>& kept = settings.GetPreferences().consoleHistory;
        ASSERT_EQ(kept.size(), kMaxConsoleHistory);
        EXPECT_EQ(kept.front(), Format("cmd{}", kCommands - kMaxConsoleHistory));
        EXPECT_EQ(kept.back(), Format("cmd{}", kCommands - 1));
    }

    TEST_F(EditorSettingsTest, AddConsoleHistoryMovesAnEqualCommandToTheEndAndBoundsTheList) {
        EditorPreferences preferences;
        AddConsoleHistory(preferences, "a");
        AddConsoleHistory(preferences, "b");
        AddConsoleHistory(preferences, "a");
        ASSERT_EQ(preferences.consoleHistory.size(), 2u);
        EXPECT_EQ(preferences.consoleHistory[0], "b");
        EXPECT_EQ(preferences.consoleHistory[1], "a");

        AddConsoleHistory(preferences, "");
        AddConsoleHistory(preferences, String(kMaxConsoleCommandLength + 1, 'z'));
        EXPECT_EQ(preferences.consoleHistory.size(), 2u);

        for (size_t i = 0; i < 2 * kMaxConsoleHistory; ++i) {
            AddConsoleHistory(preferences, Format("c{}", i));
        }
        ASSERT_EQ(preferences.consoleHistory.size(), kMaxConsoleHistory);
        EXPECT_EQ(preferences.consoleHistory.back(), Format("c{}", 2 * kMaxConsoleHistory - 1));
        EXPECT_EQ(preferences.consoleHistory.front(), Format("c{}", kMaxConsoleHistory));
    }

    TEST_F(EditorSettingsTest, BadHotkeyEntriesAreDropped) {
        WriteFile("hotkeys.json", R"({"bindings":{
            "scene.save":"Ctrl+P",
            "config.save":"Banana",
            "texture.save":"K",
            "view.preferences":7,
            "mode.toggle":"Ctrl+Shift+K",
            "file.quit":"Ctrl+Shift+E",
            "view.saveLayout":"Ctrl+Q"}})");
        EditorSettings settings(_directory);
        settings.Load();
        const HotkeyMap& map = settings.GetHotkeys();
        // Conflict with the palette: dropped, so the default stays
        EXPECT_EQ(map.GetChord(kSceneSave), kCtrlS);
        EXPECT_EQ(map.GetChord(kViewCommandPalette), kCtrlP);
        EXPECT_TRUE(map.IsDefault(kConfigSave));
        EXPECT_FALSE(map.GetChord(kTextureSave).has_value());
        EXPECT_TRUE(map.IsDefault(kViewPreferences));
        EXPECT_EQ(map.GetChord(kModeToggle), (KeyChord{ImGuiKey_E, kChordModCtrl | kChordModShift}));
        EXPECT_FALSE(map.GetChord(kFileQuit).has_value());
        EXPECT_EQ(map.GetChord(kViewSaveLayout), (KeyChord{ImGuiKey_Q, kChordModCtrl}));
    }

    TEST_F(EditorSettingsTest, TwoEntriesForOneChordKeepOnlyOne) {
        WriteFile("hotkeys.json", R"({"bindings":{"scene.save":"Ctrl+K","texture.save":"Ctrl+K"}})");
        EditorSettings settings(_directory);
        settings.Load();
        // The entries are read in the order of their ids; the later one finds the chord taken and is dropped
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlK);
        EXPECT_FALSE(settings.GetHotkeys().GetChord(kTextureSave).has_value());
    }

    TEST_F(EditorSettingsTest, TwoCommandsCanSwapTheirChordsInTheFile) {
        WriteFile("hotkeys.json", R"({"bindings":{"scene.save":"Ctrl+P","view.commandPalette":"Ctrl+S"}})");
        EditorSettings settings(_directory);
        settings.Load();
        EXPECT_EQ(settings.GetHotkeys().GetChord(kSceneSave), kCtrlP);
        EXPECT_EQ(settings.GetHotkeys().GetChord(kViewCommandPalette), kCtrlS);
    }

    TEST_F(EditorSettingsTest, AFailedSaveKeepsTheOldFileAndLeavesNoTempFile) {
        // A folder where the file should go makes the rename fail
        MakeDirectory(_directory / "preferences.json");
        EditorSettings settings(_directory);
        EXPECT_FALSE(settings.SavePreferences());
        EXPECT_FALSE(settings.GetLastSaveError().empty());
        EXPECT_TRUE(IsFolder(_directory / "preferences.json"));
        EXPECT_FALSE(Exists("preferences.json.tmp"));
    }

    TEST_F(EditorSettingsTest, ASaveWithoutAFolderFailsAndLogsNothing) {
        LogRecorder log;
        EditorSettings settings{Path()};
        EXPECT_FALSE(settings.SavePreferences());
        EXPECT_FALSE(settings.GetLastSaveError().empty());
        EXPECT_FALSE(settings.SaveHotkeys());
        EXPECT_FALSE(settings.GetLastSaveError().empty());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Editor settings"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Editor settings"}), 0u);
    }

    TEST_F(EditorSettingsTest, AtomicWriteLeavesNoTempFileAndReplacesTheOldText) {
        EditorSettings settings(_directory);
        ASSERT_TRUE(settings.SavePreferences());
        ASSERT_TRUE(settings.SaveHotkeys());
        EXPECT_FALSE(Exists("preferences.json.tmp"));
        EXPECT_FALSE(Exists("hotkeys.json.tmp"));

        const Path path = _directory / "note.txt";
        ASSERT_TRUE(WriteFileAtomically(path, "first").has_value());
        ASSERT_TRUE(WriteFileAtomically(path, "second").has_value());
        const auto text = ReadTextFile(path);
        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text, "second");
        EXPECT_FALSE(Exists("note.txt.tmp"));
        EXPECT_FALSE(ReadTextFile(_directory / "missing.txt").has_value());
    }

    TEST_F(EditorSettingsTest, SaveMakesTheFolder) {
        EditorSettings settings(_directory / "a" / "b");
        ASSERT_TRUE(settings.SavePreferences());
        EXPECT_TRUE(PathExists(_directory / "a" / "b" / "preferences.json"));
    }

    TEST_F(EditorSettingsTest, TheEnvironmentVariableMovesTheFolder) {
        // The developer's own value comes back however the case ends
        const char* before = std::getenv(kEditorDirectoryEnvironmentVariable);
        const Optional<String> previous = before != nullptr ? Optional<String>(String(before)) : Optional<String>();
        const ScopeGuard restore([&previous] {
#if defined(_WIN32)
            _putenv_s(kEditorDirectoryEnvironmentVariable, previous ? previous->c_str() : "");
#else
            if (previous) {
                setenv(kEditorDirectoryEnvironmentVariable, previous->c_str(), 1);
            } else {
                unsetenv(kEditorDirectoryEnvironmentVariable);
            }
#endif
        });

        const String value = String(_directory.View());
#if defined(_WIN32)
        ASSERT_EQ(_putenv_s(kEditorDirectoryEnvironmentVariable, value.c_str()), 0);
#else
        ASSERT_EQ(setenv(kEditorDirectoryEnvironmentVariable, value.c_str(), 1), 0);
#endif
        EXPECT_EQ(EditorUserDirectory(), Path(_directory));
    }

#if defined(_WIN32)
    TEST_F(EditorSettingsTest, TheEnvironmentVariableNamesAFolderOfAnyLetters) {
        const Optional<String> previous = ReadEnvironmentVariable(kEditorDirectoryEnvironmentVariable);
        const WideText name(kEditorDirectoryEnvironmentVariable);
        const ScopeGuard restore([&previous, &name] {
            const WideText value(previous ? StringView(previous->c_str()) : StringView());
            SetEnvironmentVariableW(name.Get(), previous ? value.Get() : nullptr);
        });
        // Two alphabets, so that no single ANSI code page holds them all
        const Path folder = _directory / "проект-ü";

        // The wide call, as the system hands a variable over: the C runtime's narrow copy would be in the ANSI code page
        const WideText value(folder.View());
        ASSERT_NE(SetEnvironmentVariableW(name.Get(), value.Get()), 0);

        EXPECT_EQ(EditorUserDirectory(), folder);
        EXPECT_EQ(ViewportCaptureDirectory().Parent(), folder);
    }
#endif

    // ---- Two editors that run at once over one folder

    namespace {

        /// What an editor does when the person changes one thing: a copy of its preferences, the change, a save
        template <typename TChange>
        [[nodiscard]] bool ChangeAndSave(EditorSettings& settings, TChange&& change) {
            EditorPreferences preferences = settings.GetPreferences();
            change(preferences);
            settings.SetPreferences(preferences);
            return settings.SavePreferences();
        }

    }  // namespace

    TEST_F(EditorSettingsTest, TwoEditorsKeepEachOthersPreferences) {
        EditorSettings first(_directory);
        EditorSettings second(_directory);
        first.Load();
        second.Load();

        ASSERT_TRUE(ChangeAndSave(first, [](EditorPreferences& preferences) { preferences.fontScale = 1.25f; }));
        ASSERT_TRUE(ChangeAndSave(second, [](EditorPreferences& preferences) { preferences.viewportGrid = true; }));

        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_FLOAT_EQ(reader.GetPreferences().fontScale, 1.25f);
        EXPECT_TRUE(reader.GetPreferences().viewportGrid);
    }

    TEST_F(EditorSettingsTest, AConsentOneEditorTookBackStaysOffWhileTheOtherSaves) {
        WriteFile("preferences.json", R"({"version":1,"keepAgentChanges":true})");
        EditorSettings first(_directory);
        EditorSettings second(_directory);
        first.Load();
        second.Load();

        ASSERT_TRUE(ChangeAndSave(first, [](EditorPreferences& preferences) { preferences.keepAgentChanges = false; }));
        for (const int32_t step : {8, 16, 24}) {
            ASSERT_TRUE(ChangeAndSave(second, [step](EditorPreferences& preferences) { preferences.viewportGridStep = step; }));
            EXPECT_EQ(Under(ReadJsonFile("preferences.json"), {"keepAgentChanges"}).AsBool(), false) << "after the save of step " << step;
        }
        EXPECT_EQ(Under(ReadJsonFile("preferences.json"), {"viewportGridStep"}).AsInt64(), 24);
    }

    TEST_F(EditorSettingsTest, TwoEditorsKeepEachOthersMembersOfThePreviewAndItemsOfTheLists) {
        WriteFile("preferences.json", R"({"version":1,"consoleHistory":["old"],"recentFiles":["assets/old.png"]})");
        EditorSettings first(_directory);
        EditorSettings second(_directory);
        first.Load();
        second.Load();

        ASSERT_TRUE(ChangeAndSave(first, [](EditorPreferences& preferences) {
            preferences.viewportPreview.shape.rotated = true;
            AddConsoleHistory(preferences, "first");
            preferences.recentFiles.insert(preferences.recentFiles.begin(), "assets/first.png");
        }));
        ASSERT_TRUE(ChangeAndSave(second, [](EditorPreferences& preferences) {
            preferences.viewportPreview.overlays.viewBounds = true;
            AddConsoleHistory(preferences, "second");
            preferences.recentFiles.insert(preferences.recentFiles.begin(), "assets/second.png");
        }));
        ASSERT_TRUE(ChangeAndSave(first, [](EditorPreferences& preferences) { AddConsoleHistory(preferences, "old"); }));

        EditorSettings reader(_directory);
        reader.Load();
        const EditorPreferences& kept = reader.GetPreferences();
        EXPECT_TRUE(kept.viewportPreview.shape.rotated);
        EXPECT_TRUE(kept.viewportPreview.overlays.viewBounds);
        // The command the first editor ran again is the newest, and nothing is there twice
        EXPECT_EQ(kept.consoleHistory, (Vector<String>{"first", "second", "old"}));
        EXPECT_EQ(kept.recentFiles, (Vector<String>{"assets/second.png", "assets/first.png", "assets/old.png"}));
    }

    TEST_F(EditorSettingsTest, TheMergedListsStayWithinTheirLimits) {
        EditorSettings first(_directory);
        EditorSettings second(_directory);
        first.Load();
        second.Load();

        ASSERT_TRUE(ChangeAndSave(first, [](EditorPreferences& preferences) {
            for (size_t i = 0; i < kStoredRecentFiles; ++i) {
                preferences.recentFiles.push_back("assets/first{}.png"_format(i));
            }
            for (size_t i = 0; i < kMaxConsoleHistory; ++i) {
                AddConsoleHistory(preferences, Format("first{}", i));
            }
        }));
        ASSERT_TRUE(ChangeAndSave(second, [](EditorPreferences& preferences) {
            preferences.recentFiles.push_back("assets/second.png");
            AddConsoleHistory(preferences, "second");
        }));

        const JsonFile file = ReadJsonFile("preferences.json");
        ASSERT_EQ(Under(file, {"recentFiles"}).Size(), kStoredRecentFiles);
        ASSERT_EQ(Under(file, {"consoleHistory"}).Size(), kMaxConsoleHistory);
        EXPECT_EQ(ItemAt(Under(file, {"recentFiles"}), 0).Text(), Optional<StringView>("assets/second.png"));
        EXPECT_EQ(ItemAt(Under(file, {"consoleHistory"}), kMaxConsoleHistory - 1).Text(), Optional<StringView>("second"));
    }

    TEST_F(EditorSettingsTest, TwoEditorsKeepEachOthersHotkeysAndAResetErasesOnlyItsOwn) {
        EditorSettings first(_directory);
        EditorSettings second(_directory);
        first.Load();
        second.Load();

        ASSERT_EQ(first.GetHotkeys().Assign(kSceneSave, kCtrlK).status, AssignStatus::Assigned);
        ASSERT_TRUE(first.SaveHotkeys());
        ASSERT_TRUE(second.GetHotkeys().Unbind(kViewPreferences));
        ASSERT_TRUE(second.SaveHotkeys());
        {
            const JsonFile file = ReadJsonFile("hotkeys.json");
            EXPECT_EQ(TextUnder(file, {"bindings", "scene.save"}), "Ctrl+K");
            EXPECT_TRUE(Under(file, {"bindings", "view.preferences"}).IsString());
        }

        first.GetHotkeys().ResetOne(kSceneSave);
        ASSERT_TRUE(first.SaveHotkeys());
        const JsonFile file = ReadJsonFile("hotkeys.json");
        ASSERT_TRUE(Under(file, {"bindings"}).IsObject());
        EXPECT_EQ(Under(file, {"bindings"}).Size(), 1u);
        EXPECT_TRUE(Under(file, {"bindings", "view.preferences"}).IsString());
    }

    TEST_F(EditorSettingsTest, AnUnreadableTextAnotherWroteSinceTheLoadIsKeptAside) {
        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5})");
        EditorSettings settings(_directory);
        settings.Load();

        WriteFile("preferences.json", "{ half a fi");
        ASSERT_TRUE(ChangeAndSave(settings, [](EditorPreferences& preferences) { preferences.viewportGrid = true; }));

        EXPECT_EQ(ReadFile("preferences.json.bad"), "{ half a fi");
        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_FLOAT_EQ(reader.GetPreferences().fontScale, 1.5f);
        EXPECT_TRUE(reader.GetPreferences().viewportGrid);
    }

    TEST_F(EditorSettingsTest, AFileAnotherEditorRepairedIsMergedAndNotMovedOverTheEarlierCopy) {
        WriteFile("preferences.json", "{ not json");
        WriteFile("preferences.json.bad", "the person's earlier text");
        EditorSettings settings(_directory);
        settings.Load();

        WriteFile("preferences.json", R"({"version":1,"fontScale":1.5})");
        ASSERT_TRUE(ChangeAndSave(settings, [](EditorPreferences& preferences) { preferences.viewportGrid = true; }));

        EXPECT_EQ(ReadFile("preferences.json.bad"), "the person's earlier text");
        EditorSettings reader(_directory);
        reader.Load();
        EXPECT_FLOAT_EQ(reader.GetPreferences().fontScale, 1.5f);
        EXPECT_TRUE(reader.GetPreferences().viewportGrid);
    }

    TEST_F(EditorSettingsTest, ASaveWhileAnotherEditorHoldsTheLockFailsAndLeavesTheFile) {
        const String text = R"({"version":1,"fontScale":1.5})";
        WriteFile("preferences.json", text);
        EditorSettings settings(_directory);
        settings.Load();
        const auto held = EditorFileLock::Acquire(_directory / "preferences.json.lock");
        ASSERT_TRUE(held.has_value()) << held.error().c_str();

        EXPECT_FALSE(ChangeAndSave(settings, [](EditorPreferences& preferences) { preferences.viewportGrid = true; }));
        EXPECT_FALSE(settings.GetLastSaveError().empty());
        EXPECT_EQ(ReadFile("preferences.json"), text);
    }

}  // namespace BECore::Tests
