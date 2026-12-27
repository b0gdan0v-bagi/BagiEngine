#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingTextWindow.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTextInput.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kQuestion = "###quitUnsaved";
        constexpr const char* kPanelModal = "Panel question###panelQuestion";

        /// What the application is asked to do
        class LeaveRecorder : public SubscriptionHolder {
        public:
            LeaveRecorder() {
                Subscribe<ApplicationEvents::EndEditorRequestEvent, &LeaveRecorder::OnEndRequest>(this);
                Subscribe<ApplicationEvents::QuitEvent, &LeaveRecorder::OnQuit>(this);
            }

            Vector<bool> ends;  ///< `relaunch` of each EndEditorRequestEvent
            int quits = 0;

        private:
            void OnEndRequest(const ApplicationEvents::EndEditorRequestEvent& event) {
                ends.push_back(event.relaunch);
            }

            void OnQuit() {
                ++quits;
            }
        };

        class UnattendedWindow : public RecordingTextWindow {
        public:
            bool IsUnattended() const override {
                return true;
            }
        };

    }  // namespace

    /// The real layout widget in an ImGui context with no backend, over one document of its own that is unsaved as the case says
    class EditorLeaveTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("EditorLeave");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            EngineEnvironment::UseSceneManager(New<SceneManager>());

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 720.0f);
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _document = CoreManager::GetEditorDocuments().Add(
                [this](Vector<EditorDocumentState>& documents) {
                    EditorDocumentState& row = documents.emplace_back();
                    row.id = "config:Test";
                    row.kind = EditorDocumentKind::Config;
                    row.dirty = _dirty;
                },
                [this](StringView id) {
                    ++_saves;
                    _dirty = !_saveWorks;
                    if (_saveLoses) {
                        CoreManager::GetEditorDocuments().ReportLost(id);
                    }
                });
            _window = CoreManager::GetMainWindow();
        }

        void TearDown() override {
            _widget.Reset();
            if (_modeBefore) {
                WidgetManager& manager = CoreManager::GetWidgetManager();
                manager.DestroyAll();
                manager.SetWidgetLoader([](RunMode) { return Vector<IntrusivePtr<IWidget>>(); });
                manager.CreateWidgets(*_modeBefore);
                manager.SetWidgetLoader({});
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetLifecycle().Reset();
                EXPECT_FALSE(TakeHeldQuit()) << "a held quit that no editor took would be asked about by the next case";
            }
            _document.Reset();
            CoreManager::GetMainWindowManager().SetMainWindow(_window);
            WidgetManager& widgets = CoreManager::GetWidgetManager();
            widgets.RequestMode(widgets.GetMode());
            SetPageLeaveAllowed(false);
            _index.Disarm();
            EngineEnvironment::UseSceneManager({});
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            _variable.reset();
            RemoveDirectory(_directory);
        }

        /// Made by the case, so that it may set the host first
        void Start() {
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            Settle();
        }

        /// The widget made by the widget manager, as in the application, so that a mode switch destroys it and makes it again
        void StartWithModeSwitches() {
            WidgetManager& manager = CoreManager::GetWidgetManager();
            _modeBefore = manager.GetMode();
            manager.SetWidgetLoader([this](RunMode mode) {
                Vector<IntrusivePtr<IWidget>> made;
                if (mode == RunMode::Editor) {
                    _widget = New<EditorLayoutWidget>();
                    XmlDeserializer deserializer;
                    EXPECT_TRUE(_widget->Initialize(deserializer));
                    made.push_back(_widget);
                }
                return made;
            });
            manager.CreateWidgets(RunMode::Editor);
            ASSERT_TRUE(_widget);
            Settle();
        }

        /// What the application does at the end of a frame. The manager keeps the only reference, so the switch destroys the widget
        void ApplyPendingMode() {
            _widget.Reset();
            ASSERT_TRUE(CoreManager::GetWidgetManager().ApplyPendingMode());
        }

        /// The widget, then what a panel that comes after it draws: a modal that opens when its owner starts to want it and is closed by it
        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Begin("Owner");
            if (std::exchange(_focusField, false)) {
                ImGui::SetKeyboardFocusHere();
            }
            if (const Optional<StringView> typed = InputCommittedText("##name", &_name, StringView(_name.c_str(), _name.size()))) {
                _name.assign(typed->data(), typed->size());
                _dirty = _dirty || _fieldIsOfTheDocument;
            }
            _typing = ImGui::IsItemActive();
            if (_panelWants && !_panelWanted) {
                ImGui::OpenPopup(kPanelModal);
            }
            _panelWanted = _panelWants;
            if (ImGui::BeginPopupModal(kPanelModal)) {
                if (TakeBackDismiss()) {
                    _panelWants = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::End();
            ImGui::Render();
        }

        /// Enough frames for popups to close, the question to open and take its size
        void Settle() {
            for (int frame = 0; frame < 6; ++frame) {
                Frame();
            }
        }

        /// Puts the caret into the field of the panel after the widget and types @p text, which the field has not committed yet
        void TypeIntoField(const char* text) {
            _focusField = true;
            Settle();
            ASSERT_TRUE(_typing);
            ImGui::GetIO().AddInputCharactersUTF8(text);
            Settle();
        }

        void Command(PoolString id) {
            EditorCommandEvent::Emit(id);
            Settle();
        }

        static bool IsAsking() {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            if (context.OpenPopupStack.Size != 1) {
                return false;
            }
            const ImGuiWindow* const popup = context.OpenPopupStack.back().Window;
            return popup != nullptr && popup->Active && StringView(popup->Name).ends_with(kQuestion);
        }

        const ImGuiItemRecord* FindButton(StringView label) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.MatchesLabel(label) && StringView(item.window).ends_with(kQuestion)) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView label) {
            const ImGuiItemRecord* const item = FindButton(label);
            ASSERT_NE(item, nullptr) << String(label).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Settle();
        }

        [[nodiscard]] bool NothingLeft() const {
            return _recorder.ends.empty() && _recorder.quits == 0 && !CoreManager::GetWidgetManager().HasPendingMode();
        }

        Path _directory;
        Optional<RunMode> _modeBefore;  ///< set by a case that switches the run mode
        Optional<ScopedEditorVariable> _variable;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<EditorLayoutWidget> _widget;
        IntrusivePtr<IMainWindow> _window;
        EditorDocumentsHandle _document;
        LeaveRecorder _recorder;
        int _saves = 0;
        bool _dirty = true;
        bool _saveWorks = true;
        bool _saveLoses = false;  ///< a save finds the file changed and drops the edits
        bool _panelWants = false;
        bool _panelWanted = false;
        String _name = "old";
        bool _focusField = false;
        bool _typing = false;
        bool _fieldIsOfTheDocument = true;  ///< false: what the field commits makes nothing unsaved, as a search box
    };

    TEST_F(EditorLeaveTest, FileQuitAsksWhileSomethingIsUnsavedAndQuitsAtOnceWhenNothingIs) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kFileQuit);
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        Command(EditorCommandIds::kFileQuit);
        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    TEST_F(EditorLeaveTest, FileRestartAsksWhileSomethingIsUnsavedAndRestartsAtOnceWhenNothingIs) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kFileRestart);
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        Command(EditorCommandIds::kFileRestart);
        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{true}));
    }

    TEST_F(EditorLeaveTest, ModeToggleAsksWhileSomethingIsUnsavedAndSwitchesAtOnceWhenNothingIs) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kModeToggle);
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        Command(EditorCommandIds::kModeToggle);
        EXPECT_FALSE(IsAsking());
        EXPECT_TRUE(CoreManager::GetWidgetManager().HasPendingMode());
    }

    // What Application does with Ctrl+Shift+E: the switch is its own unless the offer is taken
    TEST_F(EditorLeaveTest, TheChordsModeSwitchIsTakenOnlyWhileSomethingIsUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_TRUE(CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch));
        Settle();
        EXPECT_TRUE(IsAsking());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        EXPECT_FALSE(CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch));
    }

    TEST_F(EditorLeaveTest, TheCloseButtonsAndTheSystemsQuitAsksWhileSomethingIsUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());

        CoreManager::GetLifecycle().RequestQuit();
        Settle();
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        CoreManager::GetLifecycle().RequestQuit();
        EXPECT_EQ(_recorder.quits, 1);
    }

    // Such text is in no document until the field is left, and these ways out do not take the focus from the field
    TEST_F(EditorLeaveTest, TextStillBeingTypedIsAskedAboutAndNotLost) {
        _dirty = false;
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_NO_FATAL_FAILURE(TypeIntoField("new"));
        ASSERT_EQ(_name, "old");
        CoreManager::GetLifecycle().RequestQuit();
        Settle();
        EXPECT_EQ(_name, "new");
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        _dirty = false;
        // The field taken again keeps its caret at the end
        ASSERT_NO_FATAL_FAILURE(TypeIntoField("er"));
        EXPECT_TRUE(CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch));
        Settle();
        EXPECT_EQ(_name, "newer");
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());
    }

    TEST_F(EditorLeaveTest, AHeldRequestGoesOnWhenTheTypedTextChangesNothingUnsaved) {
        _dirty = false;
        _fieldIsOfTheDocument = false;
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(TypeIntoField("new"));

        CoreManager::GetLifecycle().RequestQuit();
        Settle();

        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    TEST_F(EditorLeaveTest, AFieldWithNothingTypedDoesNotHoldARequest) {
        _dirty = false;
        ASSERT_NO_FATAL_FAILURE(Start());
        _focusField = true;
        Settle();
        ASSERT_TRUE(_typing);

        EXPECT_FALSE(CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch));
        CoreManager::GetLifecycle().RequestQuit();

        EXPECT_EQ(_recorder.quits, 1);
    }

    TEST_F(EditorLeaveTest, CancelKeepsEverything) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Command(EditorCommandIds::kFileQuit);

        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));

        EXPECT_FALSE(IsAsking());
        EXPECT_TRUE(NothingLeft());
        EXPECT_EQ(_saves, 0);
        EXPECT_TRUE(_dirty);
    }

    TEST_F(EditorLeaveTest, DiscardRunsTheActionThatWasAskedForWithoutSaving) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kFileQuit);
        ASSERT_NO_FATAL_FAILURE(Click("Discard"));
        Command(EditorCommandIds::kFileRestart);
        ASSERT_NO_FATAL_FAILURE(Click("Discard"));
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false, true}));
        EXPECT_TRUE(ShouldAskBeforeLeaving()) << "only a browser's page lets a discarded quit go";

        Command(EditorCommandIds::kModeToggle);
        EXPECT_EQ(FindButton("Discard"), nullptr) << "the scene's edits are not lost at a switch";
        ASSERT_NO_FATAL_FAILURE(Click("Don't Save"));
        EXPECT_TRUE(CoreManager::GetWidgetManager().HasPendingMode());
        EXPECT_EQ(_saves, 0);
    }

    TEST_F(EditorLeaveTest, SaveWritesWhatIsUnsavedAndThenRunsTheAction) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Command(EditorCommandIds::kFileQuit);

        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_EQ(_saves, 1);
        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    TEST_F(EditorLeaveTest, TheSaveAllCommandWritesWhatIsUnsavedAndAsksNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kFileSaveAll);

        EXPECT_EQ(_saves, 1);
        EXPECT_FALSE(IsAsking());
    }

    TEST_F(EditorLeaveTest, ASaveThatLeavesSomethingUnsavedKeepsTheQuestion) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _saveWorks = false;
        Command(EditorCommandIds::kFileQuit);

        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        _saveWorks = true;
        ASSERT_NO_FATAL_FAILURE(Click("Save"));
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    TEST_F(EditorLeaveTest, ASaveThatDroppedEditsKeepsTheQuestionThoughNothingStaysUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _saveLoses = true;
        Command(EditorCommandIds::kFileQuit);

        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_FALSE(_dirty);
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Discard"));
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    // `editor_command` refused over unsaved edits or was told to discard them; a dialog here would hang its client
    TEST_F(EditorLeaveTest, ACommandOfAControlCallAsksNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ControlService& service = CoreManager::GetControlService();

        ControlReply reply;
        service.Post(MakeRequestText(1, "editor_command", R"({"id":"file.quit","discard":true})"), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        service.EndFrame();
        Settle();

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    // A signal that ends a headless or hidden run becomes a quit request, and nobody can answer a question there
    TEST_F(EditorLeaveTest, AQuitOfAWindowNobodySeesIsNotHeld) {
        ASSERT_NO_FATAL_FAILURE(Start());
        CoreManager::GetMainWindowManager().SetMainWindow(New<UnattendedWindow>());

        CoreManager::GetLifecycle().RequestQuit();

        EXPECT_EQ(_recorder.quits, 1);
    }

    // The Play run mode has no widget of the editor that could ask, and the scene's edits go on into it
    TEST_F(EditorLeaveTest, AQuitInThePlayRunModeOverUnsavedSceneEditsIsAskedInTheEditor) {
        _dirty = false;
        ASSERT_NO_FATAL_FAILURE(StartWithModeSwitches());
        CoreManager::GetSceneEditHistory().MarkChangedOutside();
        WidgetManager& manager = CoreManager::GetWidgetManager();
        manager.RequestMode(RunMode::Play);
        ASSERT_NO_FATAL_FAILURE(ApplyPendingMode());

        EXPECT_FALSE(CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch)) << "the chord still switches back";
        CoreManager::GetLifecycle().RequestQuit();
        CoreManager::GetLifecycle().RequestQuit();
        EXPECT_EQ(_recorder.quits, 0);
        ASSERT_TRUE(manager.HasPendingMode());

        ASSERT_NO_FATAL_FAILURE(ApplyPendingMode());
        ASSERT_EQ(manager.GetMode(), RunMode::Editor);
        ASSERT_TRUE(_widget);
        Settle();
        EXPECT_TRUE(IsAsking());
        EXPECT_TRUE(NothingLeft());

        ASSERT_NO_FATAL_FAILURE(Click("Discard"));
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    // The switch to the Play mode begins a Play, and the editor that shows it takes no Save of the scene
    TEST_F(EditorLeaveTest, SaveAfterAQuitInThePlayRunModeWritesTheScene) {
        _dirty = false;
        PlaySession& session = CoreManager::GetPlaySession();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        int sceneSaves = 0;
        // As the Scene Editor's row: the history's unsaved mark, and a save that is refused while the session blocks it
        const EditorDocumentsHandle scene = CoreManager::GetEditorDocuments().Add(
            [&](Vector<EditorDocumentState>& documents) {
                EditorDocumentState& row = documents.emplace_back();
                row.id = "scene:Test";
                row.dirty = history.IsDirty();
                row.blocked = session.IsSaveBlocked();
            },
            [&](StringView) {
                if (!session.IsSaveBlocked()) {
                    ++sceneSaves;
                    history.MarkSaved();
                }
            });
        ASSERT_NO_FATAL_FAILURE(StartWithModeSwitches());
        session.BeginEditing();
        history.MarkChangedOutside();
        WidgetManager& manager = CoreManager::GetWidgetManager();
        manager.RequestMode(RunMode::Play);
        ASSERT_NO_FATAL_FAILURE(ApplyPendingMode());
        // What the application does once a frame, ahead of the widgets
        session.ApplyRequests(manager.GetMode());

        CoreManager::GetLifecycle().RequestQuit();
        ASSERT_NO_FATAL_FAILURE(ApplyPendingMode());
        session.ApplyRequests(manager.GetMode());
        Settle();
        ASSERT_TRUE(IsAsking());
        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_EQ(sceneSaves, 1);
        EXPECT_FALSE(IsAsking());
        EXPECT_EQ(_recorder.ends, (Vector<bool>{false}));
    }

    TEST_F(EditorLeaveTest, AQuitInThePlayRunModeWithNothingUnsavedIsNotHeld) {
        _dirty = false;
        ASSERT_NO_FATAL_FAILURE(StartWithModeSwitches());
        CoreManager::GetWidgetManager().RequestMode(RunMode::Play);
        ASSERT_NO_FATAL_FAILURE(ApplyPendingMode());

        CoreManager::GetLifecycle().RequestQuit();

        EXPECT_EQ(_recorder.quits, 1);
        EXPECT_FALSE(CoreManager::GetWidgetManager().HasPendingMode());
    }

    TEST_F(EditorLeaveTest, ASecondRequestLeavesTheQuestionAsItIs) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Command(EditorCommandIds::kModeToggle);

        CoreManager::GetLifecycle().RequestQuit();
        CoreManager::GetLifecycle().RequestQuit();
        Settle();

        EXPECT_EQ(_recorder.quits, 0);
        ASSERT_NO_FATAL_FAILURE(Click("Don't Save"));
        EXPECT_TRUE(CoreManager::GetWidgetManager().HasPendingMode());
        EXPECT_TRUE(_recorder.ends.empty());
    }

    TEST_F(EditorLeaveTest, AQuitRequestedUnderThePaletteStillShowsTheQuestion) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Command(EditorCommandIds::kViewCommandPalette);
        ASSERT_EQ(ImGui::GetCurrentContext()->OpenPopupStack.Size, 1);

        CoreManager::GetLifecycle().RequestQuit();
        Settle();

        EXPECT_TRUE(IsAsking());
    }

    // Opening over a modal would drop it and leave its owner saying it is open, so it is closed by its owner first
    TEST_F(EditorLeaveTest, AModalThatIsUpIsClosedByItsOwnerBeforeTheQuestion) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _panelWants = true;
        Settle();
        ASSERT_EQ(ImGui::GetCurrentContext()->OpenPopupStack.Size, 1);

        CoreManager::GetLifecycle().RequestQuit();
        Settle();

        EXPECT_FALSE(_panelWants);
        EXPECT_TRUE(IsAsking());
    }

    TEST_F(EditorLeaveTest, AModalThatOpensOverTheQuestionGivesWayToIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Command(EditorCommandIds::kFileQuit);

        _panelWants = true;
        Settle();

        EXPECT_FALSE(_panelWants);
        EXPECT_TRUE(IsAsking());
    }

    // The quit leaves the page stopped until a reload, which would ask about the same edits again
    TEST_F(EditorLeaveTest, ADiscardedQuitLetsABrowsersPageGo) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        ASSERT_NO_FATAL_FAILURE(Start());

        Command(EditorCommandIds::kFileQuit);
        ASSERT_NO_FATAL_FAILURE(Click("Discard"));

        EXPECT_FALSE(ShouldAskBeforeLeaving());
    }

}  // namespace BECore::Tests
