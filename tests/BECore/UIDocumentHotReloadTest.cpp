#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/UIInputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScreen = "assets/ui_hot_reload_test/screen.ui.xml";
        constexpr StringView kWebScreen = "assets/ui_hot_reload_test/screen.ui.html";

        /// A panel of the file with a name and a square place of its own
        String Panel(const char* name, int x, int width = 40) {
            return Format(R"(<element type="UIElement" name="{}" x="{}" y="10" width="{}" height="40" blocksInput="true" color="10,20,30,255"/>)", name, x, width);
        }

        String Screen(StringView elements, StringView variants = {}) {
            return Format("<ui><elements>{}</elements><variants>{}</variants></ui>", elements, variants);
        }

        String LandscapeWidth(const char* element, int width) {
            return Format(R"(<variant when="orientation:landscape"><overrides><set element="{}" width="{}"/></overrides></variant>)", element, width);
        }

    }  // namespace

    /// One canvas over a content root of the test's own, watched over a fake backend and mounted as a layer of the engine's `assets`
    class UIDocumentHotReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->width = 800.0f;
            _renderer->height = 600.0f;
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineUIDocumentHotReloadTest"));
            MakeEmptyDirectory(_base);
            MakeDirectory(FileOf("screen.ui.xml").Parent());

            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "root" / "assets"));
            _mounted = true;

            _fileSystem.AddContentRoot(_base / "root");
            _fileSystem.Initialize();
            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            CoreManager::GetUIDocumentHotReload().StartWatching(_watcher);
        }

        void TearDown() override {
            CoreManager::GetUIInput().GetTextInput().Blur();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetUIVars().Clear();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetUIDocumentHotReload().StopWatching();
            _watcher.Stop();
            if (_mounted) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
                RemoveDirectory(_base);
            }
        }

        Path FileOf(const char* name) const {
            return _base / "root" / "assets" / "ui_hot_reload_test" / name;
        }

        void Write(const char* name, StringView text) {
            WriteFile(FileOf(name), text);
        }

        void DeliverPath(const Path& path) {
            _backend->Emit(path);
            _now += 1.0;
            _watcher.Update(_now);
            _now += 1.0;
            _watcher.Update(_now);
        }

        /// A `doc_set` of the name of the first element of the screen and its `doc_save`; the notes of the save
        Vector<String> SaveScreenWithName(const char* name) {
            UIFileDocumentSource screens(_fileSystem, CoreManager::GetResourceManager(), [this] { return &MainScene(); });
            const std::expected<ContentDocument*, ControlError> opened = screens.Open(kScreen);
            if (!opened || *opened == nullptr) {
                ADD_FAILURE() << "the screen does not open";
                return {};
            }
            ContentDocument& document = **opened;
            EXPECT_TRUE(document.Set(ContentAddress{.path = "elements[0].name"}, PropertyValue(String(name))).has_value());
            std::expected<Vector<String>, ControlError> notes = document.Save();
            EXPECT_TRUE(notes.has_value());
            return notes ? std::move(*notes) : Vector<String>{};
        }

        /// What the platform reports for the file, taken and delivered past the settle window, and a frame after it
        void Deliver(const char* name = "screen.ui.xml") {
            DeliverPath(FileOf(name));
            Draw();
        }

        /// A scene with one canvas that shows @p source and has the inline element `Inline`, drawn once
        void LoadCanvas(StringView source = kScreen, StringView variants = {}) {
            const String xml = Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
<component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" source="{}">
<elements>{}</elements><variants>{}</variants>
</component></components></node></nodes></scene></scenes></SceneManager>)",
                                      source, Panel("Inline", 500), variants);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Main"_intern);
            _canvas = Require(Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front()).GetComponent<UICanvasComponent>();
            ASSERT_TRUE(_canvas);
            Draw();
        }

        void Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        Scene& MainScene() const {
            return *_manager->GetSceneByName("Main"_intern);
        }

        /// One step of the history that changes a field of the canvas element @p name
        void EditElement(const char* name) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            const Array<IComponent*, 1> components{_canvas.Get()};
            SceneEditCapture capture;
            history.BeginEdit(MainScene(), capture, components);
            El(name).style.fontSize += 5.0f;
            ASSERT_TRUE(history.CommitEdit(MainScene(), capture, "Move"));
        }

        /// A write of `source` as one step of the history, the way `scene_set` makes it
        void WriteSource(StringView source) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            const Array<IComponent*, 1> components{_canvas.Get()};
            SceneEditCapture capture;
            history.BeginEdit(MainScene(), capture, components);
            ASSERT_TRUE(SetProperty(TypedRef::Of(*_canvas), "source", PropertyValue(String(source)), {.allowInterning = true}).has_value());
            _canvas->OnPropertyWritten("source");
            ASSERT_TRUE(history.CommitEdit(MainScene(), capture, "Source"));
            Draw();
        }

        /// The names of the root's children, in order, separated by spaces
        String Roots() const {
            String names;
            for (const auto& element : _canvas->GetRoot().children) {
                if (!names.empty()) {
                    names.append(" ");
                }
                names.append(element->name.CStr());
            }
            return names;
        }

        UIElement& El(const char* name) const {
            return Require(_canvas->GetRoot().FindByName(PoolString::Intern(name)));
        }

        /// The middle of @p element, in output pixels
        static Pair<float, float> Middle(const UIElement& element) {
            return {element.rect.x + element.rect.w * 0.5f, element.rect.y + element.rect.h * 0.5f};
        }

        static bool Press(const UIElement& element) {
            const auto [x, y] = Middle(element);
            return CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
        }

        static bool Release(float x, float y) {
            return CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        }

        Path _base;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<UICanvasComponent> _canvas;
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folder is one of them
        double _now = 0.0;
        bool _mounted = false;
    };

    TEST_F(UIDocumentHotReloadTest, TheNewElementsStandAheadOfTheInlineOnesAndWhatTheAppSetStays) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        CoreManager::GetUIVars().Set("score"_intern, 42);
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        const IntrusivePtr<UIElement> added = _canvas->GetRoot().AddChild("Added"_intern);
        _canvas->SetRegion("side"_intern, Rect{600.0f, 0.0f, 100.0f, 100.0f});
        _canvas->Invalidate();

        Write("screen.ui.xml", Screen(Panel("First", 10) + R"(<element type="UIElement" name="Label" x="100" y="100" width="200" height="40">
<components><component type="UITextComponent" text="Score: {score}"/></components></element>)"));
        Deliver();

        EXPECT_EQ(Roots(), "First Label Inline Added");
        EXPECT_EQ(String(Require(El("Label").GetComponent<UITextComponent>()).GetDisplayText(El("Label"))), "Score: 42");
        EXPECT_EQ(_canvas->GetRegions().Size(), 1u);
        EXPECT_EQ(_canvas->GetRoot().children.back(), added);
        EXPECT_FALSE(El("First").rect.IsEmpty()) << "laid out by the frame after the change";
    }

    TEST_F(UIDocumentHotReloadTest, AVariantOfTheFileAppliesOnceAndAnInlineOneStillWins) {
        Write("screen.ui.xml", Screen(Panel("Wide", 10) + Panel("Both", 100), LandscapeWidth("Wide", 100) + LandscapeWidth("Both", 100)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas(kScreen, LandscapeWidth("Both", 30)));
        const size_t variants = _canvas->GetLayout().variants.size();

        Write("screen.ui.xml", Screen(Panel("Wide", 10) + Panel("Both", 100), LandscapeWidth("Wide", 200) + LandscapeWidth("Both", 200)));
        Deliver();
        Write("screen.ui.xml", Screen(Panel("Wide", 10) + Panel("Both", 100), LandscapeWidth("Wide", 300) + LandscapeWidth("Both", 300)));
        Deliver();

        EXPECT_EQ(_canvas->GetLayout().variants.size(), variants);
        EXPECT_FLOAT_EQ(El("Wide").rect.w, 300.0f);
        EXPECT_FLOAT_EQ(El("Both").rect.w, 30.0f);
    }

    TEST_F(UIDocumentHotReloadTest, AChangedStyleSheetRebuildsTheScreenThatLinksIt) {
        Write("screen.css", "#Box { width: 40px; height: 40px }");
        Write("screen.ui.html", R"(<link rel="stylesheet" href="screen.css"><div id="Box"></div>)");
        ASSERT_NO_FATAL_FAILURE(LoadCanvas(kWebScreen));
        ASSERT_FLOAT_EQ(El("Box").rect.w, 40.0f);

        Write("screen.css", "#Box { width: 90px; height: 40px }");
        Deliver("screen.css");

        EXPECT_FLOAT_EQ(El("Box").rect.w, 90.0f);
    }

    TEST_F(UIDocumentHotReloadTest, ASheetLinkedBeforeItExistedCountsWhenItAppears) {
        Write("screen.ui.html", R"(<link rel="stylesheet" href="later.css"><div id="Box" style="height: 40px"></div>)");
        ASSERT_NO_FATAL_FAILURE(LoadCanvas(kWebScreen));
        ASSERT_NE(El("Box").rect.w, 70.0f);

        Write("later.css", "#Box { width: 70px }");
        Deliver("later.css");

        EXPECT_FLOAT_EQ(El("Box").rect.w, 70.0f);
    }

    TEST_F(UIDocumentHotReloadTest, ABrokenFileIsReportedAndTheOldScreenStaysDrawn) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        const UIElement* const old = &El("Old");
        const size_t calls = _renderer->calls.size();

        for (const StringView broken : {StringView("<ui><elements>"), StringView("<ui><elements><element type=\"NoSuchElement\"/></elements></ui>")}) {
            Write("screen.ui.xml", broken);
            const Vector<AppliedFileChange> applied = _watcher.Apply();
            Draw();

            ASSERT_EQ(applied.size(), 1u);
            EXPECT_FALSE(applied.front().ok);
            EXPECT_FALSE(applied.front().error.empty());
            EXPECT_EQ(&El("Old"), old);
            EXPECT_EQ(_renderer->calls.size(), calls);
        }
    }

    TEST_F(UIDocumentHotReloadTest, ABrokenWebScreenIsReportedAndTheOldOneStays) {
        Write("screen.ui.html", R"(<div id="Box" style="width: 40px; height: 40px"></div>)");
        ASSERT_NO_FATAL_FAILURE(LoadCanvas(kWebScreen));
        const UIElement* const old = &El("Box");

        for (const StringView broken : {StringView(""), StringView(R"(<div id="Bo)"), StringView(R"(<div id="Box"><div id="Inner"></div>)")}) {
            Write("screen.ui.html", broken);
            const Vector<AppliedFileChange> applied = _watcher.Apply();
            Draw();

            ASSERT_EQ(applied.size(), 1u);
            EXPECT_FALSE(applied.front().ok);
            EXPECT_FALSE(applied.front().error.empty());
            EXPECT_EQ(&El("Box"), old);
        }
    }

    TEST_F(UIDocumentHotReloadTest, AScreenThatFailedAtTheFirstLoadAppearsWhenTheFileIsFixed) {
        Write("screen.ui.xml", "<ui><elements>");
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        ASSERT_EQ(Roots(), "Inline");

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();

        EXPECT_EQ(Roots(), "New Inline");
    }

    TEST_F(UIDocumentHotReloadTest, ARemovedFileAndANoticeWithTheSameContentRebuildNothing) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        const UIElement* const old = &El("Old");
        const uint32_t builds = _canvas->GetDrawListBuilds();

        Deliver();
        RemoveFileIfPresent(FileOf("screen.ui.xml"));
        Deliver();

        EXPECT_EQ(&El("Old"), old);
        EXPECT_EQ(_canvas->GetDrawListBuilds(), builds);
    }

    TEST_F(UIDocumentHotReloadTest, APressHeldOverAReloadMakesNoClickAndItsReleaseIsStillTaken) {
        const auto button = [](int width) {
            return Screen(Format(R"(<element type="UIElement" name="Go" x="10" y="10" width="{}" height="40" blocksInput="true">
<components><component type="UIInputClicker" action="Go"/></components></element>)",
                                 width));
        };
        Write("screen.ui.xml", button(60));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        ActionLog actions;
        ASSERT_TRUE(Press(El("Go")));
        const auto [x, y] = Middle(El("Go"));

        Write("screen.ui.xml", button(80));
        Deliver();

        EXPECT_TRUE(Release(x, y));
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_FALSE(El("Go").pressed);
    }

    TEST_F(UIDocumentHotReloadTest, AnOpenListAndAFocusedFieldOfTheFileAreLetGo) {
        const auto screen = [](int x) {
            return Screen(Format(R"(<element type="UIElement" name="Name" x="{}" y="100" width="216" height="48" fontSize="20">
<components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="name"/></components></element>
<element type="UIDropdown" name="Level" x="300" y="10" width="100" height="40"/>)",
                                 x));
        };
        Write("screen.ui.xml", screen(20));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        Press(El("Name"));
        const auto [x, y] = Middle(El("Name"));
        Release(x, y);
        ASSERT_NE(_canvas->GetTextFocus(), nullptr);
        const IntrusivePtr<UIElement> list(&El("Level"));
        Require(dynamic_cast<UIDropdown*>(list.Get())).Open();

        Write("screen.ui.xml", screen(40));
        DeliverPath(FileOf("screen.ui.xml"));

        EXPECT_EQ(_canvas->GetTextFocus(), nullptr);
        EXPECT_FALSE(CoreManager::GetUIInput().GetTextInput().HasFocus());
        EXPECT_FALSE(list->IsPopupOpen());
    }

    TEST_F(UIDocumentHotReloadTest, AFolderReportedAsItselfReachesTheScreensBelowIt) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        DeliverPath(FileOf("screen.ui.xml").Parent());

        EXPECT_EQ(Roots(), "New Inline");
    }

    TEST_F(UIDocumentHotReloadTest, ARebuiltScreenDropsTheStepsOfTheHistoryOfItsScene) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.AddNode(MainScene(), "Placed"_intern));
        ASSERT_EQ(history.GetSteps().GetStepCount(), 1u);

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(history.IsDirty()) << "what was not saved stays so";
    }

    TEST_F(UIDocumentHotReloadTest, AScreenRebuiltDuringAPlayDropsTheStepsFromBeforeItAtTheStop) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        PlaySession& play = CoreManager::GetPlaySession();
        play.BeginEditing();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.AddNode(MainScene(), "Placed"_intern));

        play.Play(true);
        Write("screen.ui.xml", Screen(Panel("Old", 10) + Panel("More", 100)));
        Deliver();
        play.Stop();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(history.IsDirty()) << "what was not saved stays so";
    }

    TEST_F(UIDocumentHotReloadTest, AChangedScreenDropsTheElementStepsOfACanvasThatIsOutOfTheScene) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));
        ASSERT_TRUE(history.RemoveNode(MainScene(), _canvas->GetNode()));

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(history.IsDirty()) << "what was not saved stays so";
    }

    TEST_F(UIDocumentHotReloadTest, AScreenThatLeftTheCacheStillDropsTheElementStepsOfTheGoneCanvas) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));
        ASSERT_TRUE(history.RemoveNode(MainScene(), _canvas->GetNode()));
        _canvas.Reset();
        CoreManager::GetResourceManager().TrimCache();
        ASSERT_FALSE(CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(kScreen)));

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        DeliverPath(FileOf("screen.ui.xml"));

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(UIDocumentHotReloadTest, ACanvasAddedInPlaceOfTheEditedOneCountsAsGone) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));
        ASSERT_TRUE(history.AddComponent(MainScene(), _canvas->GetNode(), New<UICanvasComponent>()));

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(UIDocumentHotReloadTest, AScreenRebuiltDuringAPlayDropsTheElementStepsOfACanvasRemovedBeforeIt) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        PlaySession& play = CoreManager::GetPlaySession();
        play.BeginEditing();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));
        ASSERT_TRUE(history.RemoveNode(MainScene(), _canvas->GetNode()));

        play.Play(true);
        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();
        play.Stop();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(UIDocumentHotReloadTest, AnUnrelatedScreenAndTheSameContentKeepTheElementSteps) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        Write("other.ui.xml", Screen(Panel("Other", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const auto other = CoreManager::GetResourceManager().Load<UIDocument>("assets/ui_hot_reload_test/other.ui.xml");
        ASSERT_TRUE(other);
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));

        Write("other.ui.xml", Screen(Panel("Changed", 10)));
        Deliver("other.ui.xml");
        EXPECT_EQ(history.GetSteps().GetStepCount(), 1u) << "the edited canvas is there and shows another screen";

        ASSERT_TRUE(history.RemoveNode(MainScene(), _canvas->GetNode()));
        Deliver();
        EXPECT_EQ(history.GetSteps().GetStepCount(), 2u) << "the screen of the gone canvas holds what it held";
    }

    TEST_F(UIDocumentHotReloadTest, AnUndoOfAWrittenSourceShowsTheOldScreenAgainAndLeavesTheSceneSaved) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        Write("other.ui.xml", Screen(Panel("Other", 10) + Panel("More", 100)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();

        ASSERT_NO_FATAL_FAILURE(WriteSource("assets/ui_hot_reload_test/other.ui.xml"));
        EXPECT_EQ(Roots(), "Other More Inline");

        ASSERT_EQ(history.Undo(MainScene()), EditResult::Applied);
        EXPECT_EQ(Roots(), "Old Inline");
        EXPECT_FALSE(history.IsDirty());

        ASSERT_EQ(history.Redo(MainScene()), EditResult::Applied);
        EXPECT_EQ(Roots(), "Other More Inline");
    }

    TEST_F(UIDocumentHotReloadTest, AChangedScreenDropsTheElementStepsBehindAWriteOfTheSource) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        Write("other.ui.xml", Screen(Panel("Other", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_NO_FATAL_FAILURE(EditElement("Old"));
        ASSERT_NO_FATAL_FAILURE(WriteSource("assets/ui_hot_reload_test/other.ui.xml"));

        Write("screen.ui.xml", Screen(Panel("New", 10)));
        Deliver();

        EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(UIDocumentHotReloadTest, ASaveOfTheScreenDocumentRebuildsTheCanvasAtTheCall) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());

        const Vector<String> notes = SaveScreenWithName("Saved");

        EXPECT_TRUE(notes.empty());
        EXPECT_EQ(Roots(), "Saved Inline");
    }

    TEST_F(UIDocumentHotReloadTest, ASaveWithNoWatchNotesTheCanvasesThatKeepTheOldElements) {
        Write("screen.ui.xml", Screen(Panel("Old", 10)));
        ASSERT_NO_FATAL_FAILURE(LoadCanvas());
        CoreManager::GetUIDocumentHotReload().StopWatching();

        const Vector<String> notes = SaveScreenWithName("Saved");

        EXPECT_EQ(notes.size(), 1u);
        EXPECT_EQ(Roots(), "Old Inline");
    }

}  // namespace BECore::Tests
