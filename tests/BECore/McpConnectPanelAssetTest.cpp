// The shipped McpConnectPanel.xml drawn over McpConnectPanelModel and fake server answers: every binding reads, a click reaches the model, nothing shows a token.

#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Events/ApplicationEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/McpConnect/McpConnectPanelModel.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{900.0f, 700.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr uint16_t kPort = 8321;
        constexpr StringView kSecret = "tok-secret-0123456789abcdef";
        constexpr StringView kSourceName = "mcp";

        Path McpConnectPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "McpConnectPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// What the panel's buttons send: toasts and the server requests
        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<EditorToastEvent, &Recorder::OnToast>(this);
                Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &Recorder::OnStart>(this);
                Subscribe<ApplicationEvents::StopMcpServerRequestEvent, &Recorder::OnStop>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                toasts.push_back(event.text);
            }

            void OnStart(const ApplicationEvents::StartMcpServerRequestEvent&) {
                ++starts;
            }

            void OnStop(const ApplicationEvents::StopMcpServerRequestEvent&) {
                ++stops;
            }

            Vector<String> toasts;
            int starts = 0;
            int stops = 0;
        };

    }  // namespace

    /// The shipped asset in an ImGui context with no backend, over a model whose server, clipboard and clock are the test's
    class McpConnectPanelAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
            const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
            PanelValidationContext context;
            context.isKnownCommand = knownCommand;
            context.isKnownModel = knownModel;
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(McpConnectPanelFile()), context);
            ASSERT_TRUE(loaded.asset);
            ASSERT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            _windowName = Format("{}###{}", _asset->title, _asset->id);
            _interpreter.Prepare(_asset);
        }

        void TearDown() override {
            _handle.Reset();
            _model = {};
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// Opens the panel the way the widget does: the model is initialized, its source is registered, and it is told it is open
        void Open() {
            McpConnectPanelServices services;
            services.status = [this] { return status; };
            services.clientNames = [this] { return names; };
            services.clientStats = [this] { return stats; };
            services.issue = [this](StringView prefix) -> Optional<McpConnectIssued> {
                if (!status.listening) {
                    return std::nullopt;
                }
                ++issued;
                return McpConnectIssued{Format("{}-{}", prefix, issued), String(kSecret), status.port};
            };
            services.revoke = [this](StringView name) {
                revoked.push_back(String(name));
                return true;
            };
            services.copyText = [this](StringView text) {
                copied.push_back(String(text));
                return true;
            };
            services.clock = [this] { return now; };
            _model = New<McpConnectPanelModel>();
            _model->SetServices(std::move(services));
            _model->Initialize();
            McpConnectPanelModel* model = _model.Get();
            _handle = _sources.Register(kSourceName, [model] { return model->GetObject(); });
            _model->OnOpenChanged(true);
            Settle();
        }

        void Listen() {
            status = {true, kPort};
            Settle();
        }

        const McpConnectPanelView& View() const {
            return _model->GetView();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _model->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin(_windowName.c_str())) {
                _interpreter.Draw(_sources, _result, nullptr);
            }
            ImGui::End();
            ImGui::Render();
            if (_result.clicked) {
                EXPECT_TRUE(_model->RunCommand(_result.command, _result.argument)) << _result.command.c_str();
            }
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The drawn items of the panel's window whose label holds @p part, in drawing order
        Vector<const ImGuiItemRecord*> FindAll(StringView part) {
            Vector<const ImGuiItemRecord*> found;
            for (const ImGuiItemRecord& item : _index.Items()) {
                // A popup is a window whose name holds its title too: only what is drawn inside a window is meant
                if (item.visible && item.label != item.window && Contains(item.label, part)) {
                    found.push_back(&item);
                }
            }
            return found;
        }

        void Click(const ImGuiItemRecord& item) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        void ClickFirst(StringView part) {
            const Vector<const ImGuiItemRecord*> found = FindAll(part);
            ASSERT_FALSE(found.empty()) << String(part).c_str();
            Click(*found.front());
        }

        /// The setup text sits in a section closed by default, so a person opens it first
        void OpenExternalAgent() {
            EXPECT_TRUE(FindAll("Copy setup").empty()) << "the External agent section starts closed";
            ClickFirst("External agent");
        }

        /// A binding of the asset that no longer reads shows `?`: the model's field was renamed and the asset was not
        void ExpectBindingsRead(const Vector<IntrusivePtr<PanelElement>>& elements) {
            PanelBindingReader reader;
            const auto readCondition = [&](StringView text, const String& where) {
                if (text.empty()) {
                    return;
                }
                const auto binding = ParseCondition(text);
                ASSERT_TRUE(binding.has_value()) << where.c_str();
                bool value = false;
                EXPECT_EQ(reader.ReadTruth(_sources, *binding, value), PanelReadStatus::Ok) << where.c_str() << ": " << String(text).c_str();
            };
            const auto readText = [&](StringView text, const String& where) {
                const auto binding = ParseBinding(text);
                ASSERT_TRUE(binding.has_value()) << where.c_str();
                String scratch;
                StringView out;
                EXPECT_EQ(reader.ReadText(_sources, *binding, scratch, out), PanelReadStatus::Ok) << where.c_str() << ": " << String(text).c_str();
            };
            for (const IntrusivePtr<PanelElement>& element : elements) {
                const String where = element->id;
                readCondition(element->visible, where);
                if (const auto* text = element->Cast<PanelText>(); text != nullptr && !text->bind.empty()) {
                    readText(text->bind, where);
                }
                if (const auto* checkbox = element->Cast<PanelCheckbox>()) {
                    readCondition(checkbox->enableWhen, where);
                    const auto binding = ParseBinding(checkbox->bind);
                    ASSERT_TRUE(binding.has_value()) << where.c_str();
                    bool value = false;
                    EXPECT_EQ(reader.ReadBool(_sources, *binding, value), PanelReadStatus::Ok) << where.c_str();
                }
                if (const auto* combo = element->Cast<PanelCombo>()) {
                    const auto binding = ParseBinding(combo->bind);
                    const auto items = ParseBinding(combo->items);
                    ASSERT_TRUE(binding.has_value() && items.has_value()) << where.c_str();
                    double index = 0.0;
                    EXPECT_EQ(reader.ReadNumber(_sources, *binding, index), PanelReadStatus::Ok) << where.c_str();
                    size_t count = 0;
                    EXPECT_EQ(reader.ListCount(_sources, *items, count), PanelReadStatus::Ok) << where.c_str();
                    EXPECT_EQ(count, EnumUtils<McpConnectAgent>::Count());
                }
                if (const auto* button = element->Cast<PanelButton>()) {
                    readCondition(button->enableWhen, where);
                }
                if (const auto* table = element->Cast<PanelTable>()) {
                    ExpectColumnsRead(reader, *table);
                }
                ExpectBindingsRead(element->elements);
            }
        }

        void ExpectColumnsRead(PanelBindingReader& reader, const PanelTable& table) {
            const auto list = ParseBinding(table.source);
            ASSERT_TRUE(list.has_value());
            size_t count = 0;
            EXPECT_EQ(reader.ListCount(_sources, *list, count), PanelReadStatus::Ok);
            ASSERT_GT(count, 0u) << "the table is read over rows";
            for (const PanelColumn& column : table.columns) {
                String scratch;
                StringView out;
                for (const String* path : {&column.field, &column.styleField, &column.tooltipField, &column.argument}) {
                    // A button's argument is a field of the row, a literal of a plain button is none
                    if (!path->empty()) {
                        EXPECT_EQ(reader.ReadRowText(_sources, *list, 0, *path, scratch, out), PanelReadStatus::Ok) << column.id.c_str() << ": " << path->c_str();
                    }
                }
                if (!column.enableField.empty()) {
                    bool value = false;
                    EXPECT_EQ(reader.ReadRowBool(_sources, *list, 0, column.enableField, value), PanelReadStatus::Ok) << column.id.c_str();
                }
            }
        }

        IntrusivePtr<McpConnectPanelModel> _model;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<PanelAsset> _asset;
        String _windowName;
        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        Recorder recorder;

        McpConnectStatus status;
        Vector<String> names;
        Vector<McpConnectClientStat> stats;
        Vector<String> revoked;
        Vector<String> copied;
        int issued = 0;
        double now = 0.0;
    };

    TEST_F(McpConnectPanelAssetTest, TheAssetIsTheHiddenMcpWindowThatTheViewMcpConnectCommandOpens) {
        EXPECT_EQ(_asset->id, "McpConnect");
        EXPECT_EQ(_asset->command, "view.mcpConnect");
        EXPECT_FALSE(_asset->open);
        EXPECT_EQ(_windowName, "MCP###McpConnect");
    }

    TEST_F(McpConnectPanelAssetTest, EveryBindingOfTheAssetReadsOverTheModelWhileItListens) {
        names = {"agent-1"};
        stats = {{"agent-1", 3, 1, "scene_set", "no such node", 5}};
        Open();
        Listen();
        ASSERT_EQ(View().rows.size(), 2u);

        ExpectBindingsRead(_asset->elements);
    }

    TEST_F(McpConnectPanelAssetTest, WhileOffOnlyStartIsEnabledAndThereIsNoCopyAndNoTable) {
        Open();

        EXPECT_TRUE(View().rows.empty());
        EXPECT_TRUE(FindAll("Revoke").empty());
        ClickFirst("Start MCP");
        EXPECT_EQ(recorder.starts, 1);
        ClickFirst("Stop MCP");
        OpenExternalAgent();
        ClickFirst("Copy setup");
        EXPECT_EQ(recorder.stops, 0) << "Stop is disabled while nothing listens";
        EXPECT_EQ(issued, 0) << "Copy setup is disabled while nothing listens";
        EXPECT_TRUE(copied.empty());
    }

    TEST_F(McpConnectPanelAssetTest, WhileListeningStopWorksAndEveryRowHasItsButtons) {
        names = {"agent-1", "terminal-2"};
        Open();
        Listen();

        EXPECT_EQ(FindAll("showCalls").size(), 3u) << "the lasting client and the two issued ones";
        EXPECT_EQ(FindAll("revoke").size(), 3u);
        ClickFirst("Stop MCP");
        EXPECT_EQ(recorder.stops, 1);
        ClickFirst("Start MCP");
        EXPECT_EQ(recorder.starts, 0) << "Start is disabled while the server listens";
    }

    TEST_F(McpConnectPanelAssetTest, RevokeOfAnIssuedRowReachesTheServerAndTheLastingRowHasNoWorkingRevoke) {
        names = {"agent-1", "terminal-2"};
        Open();
        Listen();
        const Vector<const ImGuiItemRecord*> buttons = FindAll("revoke");
        ASSERT_EQ(buttons.size(), 3u);

        Click(*buttons[0]);
        EXPECT_TRUE(revoked.empty()) << "the lasting client's token is a file";
        const Vector<const ImGuiItemRecord*> again = FindAll("revoke");
        ASSERT_EQ(again.size(), 3u);
        Click(*again[2]);
        ASSERT_EQ(revoked.size(), 1u);
        EXPECT_EQ(revoked[0], "terminal-2");
    }

    TEST_F(McpConnectPanelAssetTest, CopySetupMakesAClientAndTheTokenIsOnTheClipboardAndNowhereElse) {
        Open();
        Listen();
        EXPECT_EQ(issued, 0) << "the preview issues nothing";
        EXPECT_FALSE(Contains(View().setupPreview, kSecret));

        OpenExternalAgent();
        ClickFirst("Copy setup");

        EXPECT_EQ(issued, 1);
        ASSERT_EQ(copied.size(), 1u);
        EXPECT_TRUE(Contains(copied[0], kSecret));
        EXPECT_TRUE(Contains(copied[0], "8321"));
        EXPECT_FALSE(Contains(View().setupPreview, kSecret));
        ASSERT_FALSE(recorder.toasts.empty());
        for (const String& toast : recorder.toasts) {
            EXPECT_FALSE(Contains(toast, kSecret)) << toast.c_str();
        }
    }

    TEST_F(McpConnectPanelAssetTest, TheAutostartCheckboxShowsOnlyWhereTheEditorCanServe) {
        Open();
        EXPECT_FALSE(FindAll("Autostart").empty());

        _handle.Reset();
        _model = {};
        const ScopedEditorHost browser(EditorHostKind::Browser);
        Open();

        EXPECT_FALSE(View().supported);
        EXPECT_TRUE(FindAll("Autostart").empty());
        EXPECT_TRUE(FindAll("Start MCP").empty());
        EXPECT_TRUE(FindAll("Copy setup").empty());
    }

}  // namespace BECore::Tests
