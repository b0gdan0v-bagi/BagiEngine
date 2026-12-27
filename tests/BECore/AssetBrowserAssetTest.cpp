#include <BECore/AssetBrowserTestModel.h>
#include <BECore/AssetInspectorProbe.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/AssetBrowserTestModel.gen.hpp>
#include <Widgets/AssetBrowser/AssetDetail.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kPanelHeight = 820.0f;
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kScrollSteps = 20;
        constexpr int kSteadyFrames = 8;
        /// Longer than ImGui waits before a tooltip: its window is made by then
        constexpr int kTooltipFrames = 60;
        /// Longer than two clicks may lie apart to count as a double click
        constexpr int kApartFrames = 40;
        /// More rows than the window shows at once
        constexpr int kManyFiles = 200;
        /// The files of a large project
        constexpr int kThousandsOfFiles = 3000;
        /// No window of the test's display is high enough for more rows
        constexpr int kMostRowsInView = 60;
        constexpr StringView kPanelConfigName = "AssetBrowserPanel";
        constexpr StringView kShippedModel = "model=\"AssetBrowserPanelModel\"";
        constexpr StringView kTestModel = "model=\"AssetBrowserTestModel\"";
        constexpr StringView kBoard = "assets/browser_probe_board.png";

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "AssetBrowserPanel.xml";
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// A picture that needs no renderer and has a texture id of its own, so a test finds it in the draw data
        class ThumbnailProbe : public RecordedTexture {
        public:
            static constexpr uint32_t kSide = 8;

            /// @p bytes: the memory it claims; 0: that of its pixels
            explicit ThumbnailProbe(uint64_t bytes = 0) : RecordedTexture(Vector<uint8_t>(static_cast<size_t>(kSide) * kSide * 4, 255), kSide, kSide), _bytes(bytes) {}

            uint64_t GetMemoryUsage() const override {
                return _bytes != 0 ? _bytes : RecordedTexture::GetMemoryUsage();
            }

            void* GetNativeHandle() const override {
                return const_cast<ThumbnailProbe*>(this);
            }

        private:
            uint64_t _bytes = 0;
        };

        bool IsDrawn(const ITexture& texture) {
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture.GetNativeHandle()));
            for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
                for (const ImDrawCmd& command : list->CmdBuffer) {
                    if (command.TexRef._TexData == nullptr && command.TexRef._TexID == id) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// A source of one content kind with choices, that keeps what it was asked and refuses it
        class NewKindProbe final : public ContentDocumentSource {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Material;
            }

            void AppendFiles(Vector<EditorDocumentState>& /*out*/) override {}

            [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView /*path*/) override {
                return nullptr;
            }

            [[nodiscard]] ContentDocument* Find(StringView /*id*/) override {
                return nullptr;
            }

            void AppendNewKinds(Vector<NewContentKind>& out) override {
                out.push_back({.create = "probe", .path = "assets/<name>.probe", .suggested = "assets/new.probe", .of = {"first"_intern}, .document = EditorDocumentKind::Material});
            }

            [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override {
                asked = Format("{} {} of '{}'", request.create, request.path, request.of);
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "the probe makes nothing"));
            }

            String asked;
        };

        /// Stands where the inspector of the chosen file is drawn: one button over the whole of its room, so a test sees where it is and what reaches it
        class FakeDetailView : public IAssetDetailView {
        public:
            FakeDetailView() : _handle(AssetDetailViewRegistry::GetInstance().Register(*this)) {}

            void DrawDetail(PoolString shownPath, AssetKind shownKind) override {
                path = shownPath;
                kind = shownKind;
                ++draws;
                presses += ImGui::Button("detailProbe", ImVec2(-FLT_MIN, -FLT_MIN)) ? 1 : 0;
            }

            void CloseDetail() override {
                ++closes;
            }

            PoolString path;
            AssetKind kind = AssetKind::None;
            int draws = 0;
            int closes = 0;
            int presses = 0;

        private:
            AssetDetailViewHandle _handle;
        };

    }  // namespace

    /// The shipped `AssetBrowserPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, over a content root of its own, driven
    /// by the labels of `ImGuiItemIndex`. Textures are probes put into the resource cache; a picture with none there fails to load
    class AssetBrowserAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("asset_browser_asset");
            MakeEmptyDirectory(_dir);
            String asset = ReadFile(ShippedAssetFile());
            const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
            WriteFile(_dir / "AssetBrowserPanel.xml", asset);
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _manager.Initialize();

            const Path content = _dir / "content";
            WriteFile(content / kBoard, "x");
            WriteFile(content / "assets/browser_probe_click.wav", "x");
            WriteFile(content / "assets/pieces/browser_probe_rook.wav", "x");
            MakeDirectory(content / "config");
            _content.AddContentRoot(content);
            _content.Initialize();
            AssetBrowserTestModel::fileSystem = &_content;

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            // The second flag lets a window's border be dragged
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasMouseCursors;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            AssetBrowserTestModel::fileSystem = nullptr;
            AssetBrowserTestModel::contentDocuments = nullptr;
            for (const PoolString path : _cached) {
                CoreManager::GetResourceManager().Evict(path.ToStringView());
            }
            RemoveDirectory(_dir);
        }

        /// A texture the resource cache holds under @p path, so a load of it succeeds
        IntrusivePtr<ThumbnailProbe> CacheProbe(StringView path, uint64_t bytes = 0) {
            IntrusivePtr<ThumbnailProbe> probe = New<ThumbnailProbe>(bytes);
            const PoolString key = PoolString::Intern(path);
            // The manager has no way to hand it a resource, and the object behind the const view is not const
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(key, probe);
            _cached.push_back(key);
            return probe;
        }

        /// Makes the widget and shows its window, which the asset keeps hidden
        void Open() {
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Toggle();
            ASSERT_NE(AssetBrowserTestModel::instance, nullptr);
            // As tall as the column it is docked in: with a file chosen the list takes a part of the height
            ImGui::SetWindowSize("Files###AssetBrowser", ImVec2(720.0f, kPanelHeight));
            Settle();
        }

        void Toggle() {
            EditorCommandEvent::Emit(EditorCommandIds::kViewAssetBrowser);
            Settle();
        }

        /// Whether something of the last frame is drawn in the colour of the unsaved mark; its alpha aside, which the panel's fade scales
        static bool IsUnsavedMarkDrawn() {
            const ImU32 colour = ImGui::GetColorU32(GetImGuiPalette().modified) & ~IM_COL32_A_MASK;
            for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
                for (const ImDrawVert& vertex : list->VtxBuffer) {
                    if ((vertex.col & ~IM_COL32_A_MASK) == colour && (vertex.col & IM_COL32_A_MASK) != 0) {
                        return true;
                    }
                }
            }
            return false;
        }

        static const AssetBrowserView& View() {
            return AssetBrowserTestModel::instance->GetView();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The first visible item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && Contains(item.label, part)) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// A combo gives ImGui no label: the unlabelled item of the window of @p input that is nearest above or below it. Null when there is none
        const ImGuiItemRecord* FindComboNextTo(const ImGuiItemRecord& input, bool above) {
            const ImGuiItemRecord* nearest = nullptr;
            for (const ImGuiItemRecord& item : _index.Items()) {
                const bool onSide = above ? item.maxY <= input.minY : item.minY >= input.maxY;
                if (item.visible && item.label.empty() && item.window == input.window && onSide && (nearest == nullptr || (above ? item.maxY > nearest->maxY : item.minY < nearest->minY))) {
                    nearest = &item;
                }
            }
            return nearest;
        }

        /// Turns the wheel over the list that shows the row @p over until the row holding @p part is in view
        void ScrollTo(StringView part, StringView over) {
            const ImGuiItemRecord* row = Find(over);
            ASSERT_NE(row, nullptr) << String(over).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(row->CenterX(), row->CenterY());
            Frame();
            for (int i = 0; i < kScrollSteps && Find(part) == nullptr; ++i) {
                io.AddMouseWheelEvent(0.0f, -1.0f);
                Settle();
            }
        }

        /// The visible items whose label holds @p part
        int CountOf(StringView part) const {
            const auto holds = [part](const ImGuiItemRecord& item) { return item.visible && Contains(item.label, part); };
            return static_cast<int>(eastl::count_if(_index.Items().begin(), _index.Items().end(), holds));
        }

        /// A click on the centre of the item, which must be there
        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ClickAt(ImVec2(item->CenterX(), item->CenterY()));
        }

        void ClickItem(const ImGuiItemRecord& record) {
            ClickAt(ImVec2(record.CenterX(), record.CenterY()));
        }

        /// Longer than ImGui's double click time, so the next click is one of its own and reaches what stands under the list
        void Wait() {
            for (int i = 0; i < kApartFrames; ++i) {
                Frame();
            }
        }

        /// The lowest row of a `browser_probe_` file that the tree shows whole
        const ImGuiItemRecord* LowestFileRow() {
            float bottom = 0.0f;
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                if (window->WasActive && Contains(StringView(window->Name), "##tree")) {
                    bottom = window->InnerClipRect.Max.y - ImGui::GetFrameHeight();
                }
            }
            const ImGuiItemRecord* lowest = nullptr;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.CenterY() < bottom && Contains(item.label, "##browser_probe_") && (lowest == nullptr || item.CenterY() > lowest->CenterY())) {
                    lowest = &item;
                }
            }
            return lowest;
        }

        /// The window of the list while a chosen file stands under it; null without one
        static const ImGuiWindow* ListAboveDetail() {
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                const StringView name = window->Name;
                if (window->WasActive && Contains(name, "##listAboveDetail") && !Contains(name, "##tree") && !Contains(name, "##grid")) {
                    return window;
                }
            }
            return nullptr;
        }

        void ClickAt(const ImVec2& point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        Path _dir;
        FileSystem _configFiles;
        ConfigManager _manager{_configFiles};
        FileSystem _content;
        Vector<PoolString> _cached;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(AssetBrowserAssetTest, TheCommandShowsTheHiddenWindowWithTheTreeOfFiles) {
        const IntrusivePtr<ThumbnailProbe> board = CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_NE(Find("##search"), nullptr);
        EXPECT_NE(Find("##pieces"), nullptr);
        EXPECT_NE(Find("##browser_probe_board.png"), nullptr);
        EXPECT_NE(Find("##browser_probe_click.wav"), nullptr);
        EXPECT_EQ(Find("##browser_probe_rook.wav"), nullptr);
        EXPECT_TRUE(IsDrawn(*board));

        Toggle();
        EXPECT_EQ(Find("##search"), nullptr);
    }

    TEST_F(AssetBrowserAssetTest, AClickOnAFolderOpensAndClosesItAndAClickOnAFileSelectsIt) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_NO_FATAL_FAILURE(Click("##pieces"));
        EXPECT_FALSE(View().hasSelection);
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_rook.wav"));
        EXPECT_EQ(View().selectedPath, "assets/pieces/browser_probe_rook.wav");
        EXPECT_EQ(View().selectedKind, AssetKind::Sound);

        for (int i = 0; i < kApartFrames; ++i) {
            Frame();
        }
        ASSERT_NO_FATAL_FAILURE(Click("##pieces"));
        EXPECT_EQ(CountOf("##browser_probe_rook.wav"), 1) << "only its row among the recent files";
        EXPECT_EQ(View().selectedPath, "assets/pieces/browser_probe_rook.wav") << "a closed folder keeps the selection";
    }

    TEST_F(AssetBrowserAssetTest, ADoubleClickOpensTheFileOfItsFirstClickThoughTheRowsMovedBetween) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const OpenRequestProbe requests;
        const ImGuiItemRecord* row = Find("##browser_probe_click.wav");
        ASSERT_NE(row, nullptr);
        const ImVec2 point(row->CenterX(), row->CenterY());

        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        // A row appears above, so another one is under the pointer now
        WriteFile(_dir / "content/assets/browser_probe_aaa.wav", "x");
        AssetBrowserTestModel::instance->RunCommand("assetBrowser.rescan", "");
        Frame();
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));

        ASSERT_EQ(requests.paths.size(), 1u);
        EXPECT_EQ(At(requests.paths, 0).ToStringView(), "assets/browser_probe_click.wav");
        EXPECT_EQ(View().selectedPath, "assets/browser_probe_click.wav");
    }

    TEST_F(AssetBrowserAssetTest, ADoubleClickOnAFileAsksForItsWindowAndASingleClickDoesNot) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const OpenRequestProbe requests;

        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));
        for (int i = 0; i < kApartFrames; ++i) {
            Frame();
        }
        const ImGuiItemRecord* row = Find("##browser_probe_board.png");
        ASSERT_NE(row, nullptr);
        const ImVec2 point(row->CenterX(), row->CenterY());
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        EXPECT_TRUE(requests.paths.empty());

        ASSERT_NO_FATAL_FAILURE(ClickAt(point));

        ASSERT_EQ(requests.paths.size(), 1u);
        EXPECT_EQ(At(requests.paths, 0).ToStringView(), kBoard);
        EXPECT_EQ(View().selectedPath, kBoard);
    }

    TEST_F(AssetBrowserAssetTest, EnterChoosesARowAgainAfterADoubleClickOpenedAFile) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));
        Wait();
        const ImGuiItemRecord* row = Find("##browser_probe_click.wav");
        ASSERT_NE(row, nullptr);
        const ImVec2 point(row->CenterX(), row->CenterY());
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        Wait();
        ASSERT_EQ(View().selectedPath, "assets/browser_probe_click.wav");

        // The click stood on the row among the recent files: three rows down is the board's in the tree
        for (const ImGuiKey key : {ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Enter}) {
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            Settle();
        }

        EXPECT_EQ(View().selectedPath, kBoard);
    }

    TEST_F(AssetBrowserAssetTest, ARowAndATileOfAFileWithUnsavedEditsCarryTheMarkUntilItIsSaved) {
        CacheProbe(kBoard);
        bool dirty = true;
        const EditorDocumentsHandle source = CoreManager::GetEditorDocuments().Add([&dirty](Vector<EditorDocumentState>& out) {
            EditorDocumentState document;
            document.id = "config:browser_probe";
            document.path = String(kBoard);
            document.dirty = dirty;
            out.push_back(std::move(document));
        });
        ASSERT_NO_FATAL_FAILURE(Open());
        Settle();
        ASSERT_TRUE(IsUnsavedMarkDrawn());
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });

        ASSERT_NO_FATAL_FAILURE(Click("##Texture"));
        ASSERT_NO_FATAL_FAILURE(Click("##toggleGrid"));
        Settle();
        ASSERT_NE(Find("##browser_probe_board.png"), nullptr);
        EXPECT_TRUE(IsUnsavedMarkDrawn());

        dirty = false;
        // A button let go anywhere may have been a Save
        ASSERT_NO_FATAL_FAILURE(ClickAt(ImVec2(kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f)));
        EXPECT_FALSE(IsUnsavedMarkDrawn());
    }

    TEST_F(AssetBrowserAssetTest, ASearchTypedIntoThePanelThatMatchesNothingLeavesNoRow) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_NO_FATAL_FAILURE(Click("##search"));
        ImGui::GetIO().AddInputCharactersUTF8("rook");
        Settle();
        EXPECT_NE(Find("##browser_probe_rook.wav"), nullptr);
        EXPECT_EQ(Find("##browser_probe_click.wav"), nullptr);

        ImGui::GetIO().AddInputCharactersUTF8("zzz");
        Settle();
        EXPECT_TRUE(View().showEmpty);
        EXPECT_EQ(Find("##browser_probe_"), nullptr);
    }

    TEST_F(AssetBrowserAssetTest, ATextureThatDidNotLoadIsTriedAgainAfterRescanOnly) {
        ASSERT_NO_FATAL_FAILURE(Open());

        const IntrusivePtr<ThumbnailProbe> board = CacheProbe(kBoard);
        Settle();
        EXPECT_FALSE(IsDrawn(*board)) << "a failed load is remembered";

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_REFRESH_CW "##rescan"));
        EXPECT_TRUE(IsDrawn(*board));
    }

    TEST_F(AssetBrowserAssetTest, OnlyTheRowsInViewLoadATextureAndClosingThePanelLetsThemGo) {
        Vector<IntrusivePtr<ThumbnailProbe>> probes;
        for (int i = 0; i < kManyFiles; ++i) {
            const String path = "assets/many/browser_probe_{}.png"_format(i);
            WriteFile(_dir / "content" / path, "x");
            probes.push_back(CacheProbe(path));
        }
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        // The cache and this case hold a probe; a thumbnail is the third holder
        const auto held = [&] {
            int count = 0;
            for (const IntrusivePtr<ThumbnailProbe>& probe : probes) {
                count += probe->GetRefCount() > 2 ? 1 : 0;
            }
            return count;
        };

        ASSERT_NO_FATAL_FAILURE(Click("##many"));
        EXPECT_GT(held(), 0);
        EXPECT_LT(held(), kManyFiles / 2);

        Toggle();
        EXPECT_EQ(held(), 0);
    }

    TEST_F(AssetBrowserAssetTest, ThumbnailsGoneFromViewAreBoundedAndThoseInViewStay) {
        constexpr int kFiles = 200;
        constexpr int kStride = 20;
        constexpr int kKeptProbes = 4;
        Vector<IntrusivePtr<ThumbnailProbe>> probes;
        for (int i = 0; i < kFiles; ++i) {
            const String path = "assets/many/browser_probe_{:04}.png"_format(i);
            WriteFile(_dir / "content" / path, "x");
            probes.push_back(CacheProbe(path, SpriteTextureCache::kKeptUnusedBytes / kKeptProbes));
        }
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());

        for (int i = 0; i < kFiles; i += kStride) {
            ASSERT_TRUE(AssetBrowserTestModel::instance->Reveal("assets/many/browser_probe_{:04}.png"_format(i)));
            Settle();
        }

        // The cache and this case hold a probe; a thumbnail is the third holder
        const auto isHeld = [](const IntrusivePtr<ThumbnailProbe>& probe) { return probe->GetRefCount() > 2; };
        Vector<size_t> drawn;
        for (size_t i = 0; i < probes.size(); ++i) {
            if (IsDrawn(*probes[i])) {
                drawn.push_back(i);
            }
        }
        ASSERT_FALSE(drawn.empty());
        EXPECT_LE(eastl::count_if(probes.begin(), probes.end(), isHeld), static_cast<ptrdiff_t>(drawn.size()) + kKeptProbes);

        const auto expectDrawnStay = [&] {
            for (const size_t i : drawn) {
                EXPECT_TRUE(isHeld(probes[i])) << i;
                EXPECT_TRUE(IsDrawn(*probes[i])) << i;
            }
        };
        Settle();
        expectDrawnStay();
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
        expectDrawnStay();
    }

    TEST_F(AssetBrowserAssetTest, ThousandsOfFilesAreScrolledToAndOnlyTheRowsInViewAreDrawn) {
        for (int i = 0; i < kThousandsOfFiles; ++i) {
            WriteFile(_dir / "content/assets/many/browser_probe_{:04}.wav"_format(i), "x");
        }
        ASSERT_NO_FATAL_FAILURE(Open());
        const auto rowsDrawn = [&] { return eastl::count_if(_index.Items().begin(), _index.Items().end(), [](const ImGuiItemRecord& item) { return Contains(item.label, "##browser_probe_"); }); };

        ASSERT_TRUE(AssetBrowserTestModel::instance->Reveal("assets/many/browser_probe_2000.wav"));
        Settle();
        ASSERT_NE(Find("##browser_probe_2000.wav"), nullptr);
        EXPECT_EQ(Find("##browser_probe_0000.wav"), nullptr);
        EXPECT_LT(rowsDrawn(), kMostRowsInView);

        // Rows appear above the ones in view, which stay where they are on screen
        const float before = Find("##browser_probe_2000.wav")->CenterY();
        WriteFile(_dir / "content/assets/many/browser_probe_0000a.wav", "x");
        WriteFile(_dir / "content/assets/many/browser_probe_0000b.wav", "x");
        AssetBrowserTestModel::instance->RunCommand("assetBrowser.rescan", "");
        Settle();
        ASSERT_NE(Find("##browser_probe_2000.wav"), nullptr);
        EXPECT_FLOAT_EQ(Find("##browser_probe_2000.wav")->CenterY(), before);

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(AssetBrowserAssetTest, TheGridShowsThePicturesOfFoldersThatAreClosed) {
        WriteFile(_dir / "content/assets/pieces/browser_probe_pawn.png", "x");
        CacheProbe(kBoard);
        const IntrusivePtr<ThumbnailProbe> pawn = CacheProbe("assets/pieces/browser_probe_pawn.png");
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_EQ(Find("##browser_probe_pawn.png"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("##Texture"));
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("##toggleGrid"));
        Settle();

        EXPECT_NE(Find("##browser_probe_pawn.png"), nullptr);
        EXPECT_NE(Find("##browser_probe_board.png"), nullptr);
        EXPECT_EQ(Find("##pieces"), nullptr);
        EXPECT_TRUE(IsDrawn(*pawn));
    }

    TEST_F(AssetBrowserAssetTest, AChipNarrowsTheTreeAndCollapseAllClosesEveryFolder) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        EXPECT_NE(Find("Sounds 2##Sound"), nullptr);
        EXPECT_EQ(Find("##Font"), nullptr) << "a kind outside the first five has a chip only with a file";
        EXPECT_EQ(Find("##toggleGrid"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("##Sound"));
        Settle();
        EXPECT_EQ(Find("##browser_probe_board.png"), nullptr);
        ASSERT_NE(Find("##browser_probe_click.wav"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("##collapseAll"));
        Settle();
        EXPECT_EQ(Find("##pieces"), nullptr);
        EXPECT_EQ(Find("##browser_probe_click.wav"), nullptr);
        EXPECT_NE(Find("##assets"), nullptr);
    }

    TEST_F(AssetBrowserAssetTest, AClickOnAPartOfThePathScrollsToThatFolder) {
        for (int i = 0; i < kManyFiles; ++i) {
            WriteFile(_dir / "content/assets/many/browser_probe_{:04}.wav"_format(i), "x");
        }
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_TRUE(AssetBrowserTestModel::instance->Reveal("assets/many/browser_probe_0150.wav"));
        Settle();
        ASSERT_EQ(Find("##many"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("many##path"));
        Settle();

        ASSERT_NE(Find("##many"), nullptr);
        EXPECT_NE(Find("##browser_probe_0000.wav"), nullptr);
        EXPECT_EQ(Find("##browser_probe_0150.wav"), nullptr);
    }

    TEST_F(AssetBrowserAssetTest, ADragOfARowCarriesItsFile) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const ImGuiItemRecord* row = Find("##browser_probe_click.wav");
        ASSERT_NE(row, nullptr);
        const ImVec2 from(row->CenterX(), row->CenterY());

        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(from.x, from.y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMousePosEvent(kDisplaySize.x * 0.5f, kDisplaySize.y * 0.5f);
        Settle();

        const ImGuiPayload* payload = ImGui::GetDragDropPayload();
        ASSERT_NE(payload, nullptr);
        ASSERT_TRUE(payload->IsDataType(kAssetDragPayload));
        const auto& dragged = *static_cast<const AssetDragPayload*>(payload->Data);
        EXPECT_EQ(dragged.kind, AssetKind::Sound);
        EXPECT_STREQ(dragged.path, "assets/browser_probe_click.wav");
        io.AddMouseButtonEvent(0, false);
        Settle();
        EXPECT_FALSE(View().hasSelection) << "a drag chooses nothing, so what stands under the list stays";
    }

    TEST_F(AssetBrowserAssetTest, TheDeleteButtonOpensTheQuestionAndEscClosesIt) {
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));
        ASSERT_TRUE(View().canChange) << View().deleteHint.c_str();

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_TRASH_2 "##delete"));
        EXPECT_TRUE(View().change.deleteOpen);
        EXPECT_NE(Find(" Cancel"), nullptr);
        EXPECT_EQ(Find(" Delete anyway"), nullptr);

        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_Escape, true);
        Frame();
        io.AddKeyEvent(ImGuiKey_Escape, false);
        Settle();

        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_EQ(Find(" Cancel"), nullptr);
        EXPECT_TRUE(IsFile(_dir / "content/assets/browser_probe_click.wav"));
    }

    TEST_F(AssetBrowserAssetTest, TheNewButtonOpensAPopupWhoseCreateMakesTheTypedFileAndSelectsIt) {
        CacheProbe(kBoard);
        CacheProbe("assets/textures/browser_probe_made.png");
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_PLUS "##make"));
        ASSERT_TRUE(View().make.open);
        EXPECT_NE(Find("Size"), nullptr);
        EXPECT_EQ(Find("Pitch"), nullptr);
        ImGui::GetIO().AddInputCharactersUTF8("browser_probe_made");
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(" Create"));

        EXPECT_FALSE(View().make.open) << View().make.problem.c_str();
        EXPECT_EQ(View().selectedPath, "assets/textures/browser_probe_made.png");
        EXPECT_NE(Find("##browser_probe_made.png"), nullptr) << "its folder is opened";
        EXPECT_TRUE(IsFile(_dir / "content/assets/textures/browser_probe_made.png"));
    }

    TEST_F(AssetBrowserAssetTest, TheNewPopupOfAContentKindShowsItsPathAndChoicesAndSendsThemToCreate) {
        CacheProbe(kBoard);
        NewKindProbe probe;
        ContentDocuments documents;
        const ContentDocumentsHandle handle = documents.Add(probe);
        AssetBrowserTestModel::contentDocuments = &documents;
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_PLUS "##make"));
        ASSERT_TRUE(View().make.open);
        const ImGuiItemRecord* input = Find("##makeName");
        ASSERT_NE(input, nullptr);
        const ImGuiItemRecord* combo = FindComboNextTo(*input, /*above=*/true);
        ASSERT_NE(combo, nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickItem(*combo));
        // The content rows come after the shapes and sounds, below what an open combo shows
        ASSERT_NO_FATAL_FAILURE(ScrollTo("probe: assets/<name>.probe", "Ring"));
        ASSERT_NO_FATAL_FAILURE(Click("probe: assets/<name>.probe"));

        EXPECT_EQ(Find("##makeName"), nullptr);
        input = Find("##makePath");
        ASSERT_NE(input, nullptr);
        combo = FindComboNextTo(*input, /*above=*/false);
        ASSERT_NE(combo, nullptr) << "the choices of the kind";
        ASSERT_NO_FATAL_FAILURE(ClickItem(*combo));
        ASSERT_NO_FATAL_FAILURE(Click("first"));
        ASSERT_NO_FATAL_FAILURE(Click(" Create"));

        EXPECT_EQ(probe.asked, "probe assets/new.probe of 'first'");
        EXPECT_TRUE(View().make.open) << "a refusal stays in the popup";
        EXPECT_EQ(View().make.problem, "the probe makes nothing");
    }

    TEST_F(AssetBrowserAssetTest, TheChosenFileStandsUnderTheTreeAndCloseDeselectsWithoutMovingIt) {
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const OpenRequestProbe requests;
        EXPECT_EQ(detail.draws, 0);
        const ImGuiItemRecord* row = Find("##browser_probe_click.wav");
        ASSERT_NE(row, nullptr);
        const float rowY = row->CenterY();

        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));

        EXPECT_EQ(detail.path.ToStringView(), "assets/browser_probe_click.wav");
        EXPECT_EQ(detail.kind, AssetKind::Sound);
        EXPECT_NE(Find("detailProbe"), nullptr);
        EXPECT_NE(Find("##closeFile"), nullptr);

        Wait();
        ASSERT_NO_FATAL_FAILURE(Click("Open in window"));
        ASSERT_EQ(requests.paths.size(), 1u);
        EXPECT_EQ(At(requests.paths, 0).ToStringView(), "assets/browser_probe_click.wav");

        ASSERT_NO_FATAL_FAILURE(Click("##closeFile"));

        EXPECT_FALSE(View().hasSelection);
        EXPECT_GT(detail.closes, 0);
        const int draws = detail.draws;
        Settle();
        EXPECT_EQ(detail.draws, draws);
        EXPECT_EQ(Find("Open in window"), nullptr);
        // The list stays where it was; the row of the recent files now stands above the one that was clicked
        float lowest = 0.0f;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible && Contains(item.label, "##browser_probe_click.wav")) {
                lowest = eastl::max(lowest, item.CenterY());
            }
        }
        EXPECT_GE(lowest, rowY);
    }

    TEST_F(AssetBrowserAssetTest, TheClickedRowStaysAboveTheBorderAndASecondPressUnderItOpensTheFileAlone) {
        for (int i = 0; i < kManyFiles; ++i) {
            WriteFile(_dir / "content/assets/browser_probe_{:04}.wav"_format(i), "x");
        }
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const OpenRequestProbe requests;
        const ImGuiItemRecord* row = LowestFileRow();
        ASSERT_NE(row, nullptr);
        const String label = row->label;
        const ImVec2 point(row->CenterX(), row->CenterY());

        ASSERT_NO_FATAL_FAILURE(ClickAt(point));

        const ImGuiWindow* const list = ListAboveDetail();
        ASSERT_NE(list, nullptr);
        ASSERT_GT(point.y, list->Pos.y + list->Size.y) << "the case needs a row that the border covers";
        const String chosen = View().selectedPath;
        bool shown = false;
        for (const ImGuiItemRecord& item : _index.Items()) {
            shown = shown || (item.visible && item.label == label && item.CenterY() < list->Pos.y + list->Size.y);
        }
        EXPECT_TRUE(shown);

        // The second press of the double click lands on what appeared under the pointer
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));

        ASSERT_EQ(requests.paths.size(), 1u);
        EXPECT_EQ(At(requests.paths, 0).ToStringView(), StringView(chosen));
        EXPECT_EQ(detail.presses, 0);

        Wait();
        ASSERT_NO_FATAL_FAILURE(ClickAt(point));
        EXPECT_EQ(detail.presses, 1) << "a click of its own reaches it";
    }

    TEST_F(AssetBrowserAssetTest, TheBorderBetweenTheTreeAndTheChosenFileIsDragged) {
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));
        Wait();
        const ImGuiWindow* const list = ListAboveDetail();
        ASSERT_NE(list, nullptr);
        const float height = list->Size.y;
        const ImVec2 border(list->Pos.x + list->Size.x * 0.5f, list->Pos.y + list->Size.y - 1.0f);

        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(border.x, border.y);
        Settle();
        io.AddMouseButtonEvent(0, true);
        Settle();
        io.AddMousePosEvent(border.x, border.y - 30.0f);
        Settle();
        io.AddMouseButtonEvent(0, false);
        Settle();

        EXPECT_NEAR(list->Size.y, height - 30.0f, 4.0f);
    }

    TEST_F(AssetBrowserAssetTest, ASceneFileOffersTheSceneEditorAndNoWindowButHasADetail) {
        WriteFile(_dir / "content/config/SceneConfig.xml", "<root/>");
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        const OpenRequestProbe requests;
        ASSERT_TRUE(AssetBrowserTestModel::instance->Reveal("config/SceneConfig.xml"));
        Wait();

        EXPECT_GT(detail.draws, 0);
        EXPECT_EQ(Find("Open in window"), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click("Show in the Scene Editor"));

        ASSERT_EQ(requests.paths.size(), 1u);
        EXPECT_EQ(At(requests.paths, 0).ToStringView(), "config/SceneConfig.xml");
    }

    TEST_F(AssetBrowserAssetTest, ClosingThePanelGivesTheDetailBack) {
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_click.wav"));
        const int closes = detail.closes;

        Toggle();

        EXPECT_GT(detail.closes, closes);
    }

    TEST_F(AssetBrowserAssetTest, ASteadyFrameAllocatesNothing) {
        const FakeDetailView detail;
        CacheProbe(kBoard);
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(Click("##browser_probe_board.png"));
        ASSERT_TRUE(View().hasSelection);
        // The pointer rests on the row, so the measured frames draw its tooltip too
        for (int i = 0; i < kTooltipFrames; ++i) {
            Frame();
        }

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
