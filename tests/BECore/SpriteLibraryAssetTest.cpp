#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/SpriteLibraryTestModel.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/SpriteLibraryTestModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/TextureEditor/SpriteAtlasPacker.h>
#include <Widgets/TextureEditor/SpriteAtlasPanel.h>
#include <Widgets/TextureEditor/SpriteAtlasPreview.h>
#include <Widgets/TextureEditor/SpriteDetail.h>
#include <Widgets/TextureEditor/SpriteSheetGrid.h>
#include <Widgets/TextureEditor/SpriteSheetIslands.h>
#include <Widgets/TextureEditor/SpriteSheetSlicePanel.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        // The click and Ctrl-click steps of the number fields, as the panel asset writes them: counts, pixels, alpha, the atlas padding
        constexpr int kCountStep = 1;
        constexpr int kCountStepFast = 4;
        constexpr int kPixelStep = 1;
        constexpr int kPixelStepFast = 8;
        constexpr int kAlphaStep = 1;
        constexpr int kAlphaStepFast = 16;
        constexpr int kPaddingStep = 1;
        constexpr int kPaddingStepFast = 4;

        /// Tall enough that no control of the form with its sections open is scrolled away
        constexpr ImVec2 kDisplaySize{1280.0f, 2400.0f};
        /// The default left column of the editor in a window 1280 wide
        constexpr float kColumnWidth = 280.0f;
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kSteadyFrames = 8;
        /// The window of the test, which draws the sprites as the detail of a file does
        constexpr const char* kWindowName = "files";
        constexpr StringView kPanelConfigName = "SpriteLibraryPanel";
        constexpr StringView kShippedModel = "model=\"SpriteLibraryPanelModel\"";
        constexpr StringView kTestModel = "model=\"SpriteLibraryTestModel\"";
        constexpr int kSheetWidth = 60;
        constexpr int kSheetHeight = 20;

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "SpriteLibraryPanel.xml";
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        SpriteEntry EntryOf(StringView name, StringView path) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(path);
            entry.srcRect = Rect(0, 0, kSheetWidth, kSheetHeight);
            return entry;
        }

        /// The number element @p id of the tree, or null
        const PanelNumber* FindNumber(const Vector<IntrusivePtr<PanelElement>>& elements, StringView id) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                if (element->id == id) {
                    return element->Cast<PanelNumber>();
                }
                if (const PanelNumber* inner = FindNumber(element->elements, id)) {
                    return inner;
                }
            }
            return nullptr;
        }

        /// Loads every picture as a sheet, only while a case enables it: a loader cannot be taken back from CoreManager's resource manager
        class SheetTextureLoader final : public IResourceLoader {
        public:
            static inline bool enabled = false;
            /// Every load answers with one object, so a reload has the address of the picture before
            static inline bool oneObject = false;
            static inline IntrusivePtr<IResource> object;

            [[nodiscard]] bool CanLoad(StringView extension) const override {
                return enabled && extension == ".png";
            }

            Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
                co_return LoadSync(path);
            }

            IntrusivePtr<IResource> LoadSync(PoolString) override {
                if (oneObject && object) {
                    return object;
                }
                Vector<uint8_t> pixels(size_t{kSheetWidth} * kSheetHeight * 4);
                IntrusivePtr<IResource> loaded = New<RecordedTexture>(std::move(pixels), kSheetWidth, kSheetHeight);
                if (oneObject) {
                    object = loaded;
                }
                return loaded;
            }
        };

        /// The commands the panel's buttons emitted
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            [[nodiscard]] size_t Count(PoolString id) const {
                size_t count = 0;
                for (const PoolString seen : _seen) {
                    count += seen == id ? 1 : 0;
                }
                return count;
            }

        private:
            void OnCommand(const EditorCommandEvent& event) {
                _seen.push_back(event.commandId);
            }

            Vector<PoolString> _seen;
        };

    }  // namespace

    /// The shipped `SpriteLibraryPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, drawn into a window of the test's own
    /// through the sprite detail, over a library of its own, driven by the labels of `ImGuiItemIndex`. No texture loads here, so the slice section is given the sheet the preview would have noted
    /// (`UseSheet`)
    class SpriteLibraryAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
            static const bool registered = [] {
                CoreManager::GetResourceManager().RegisterLoader(New<SheetTextureLoader>());
                return true;
            }();
            static_cast<void>(registered);
        }

        void SetUp() override {
            _dir = TestTempDirectory("sprite_library_asset");
            MakeEmptyDirectory(_dir);
            String asset = ReadFile(ShippedAssetFile());
            const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
            WriteFile(_dir / "SpriteLibraryPanel.xml", asset);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _library.AddOrUpdate(EntryOf("queen", "assets/queen.png"));
            _library.AddOrUpdate(EntryOf("rook", "assets/rook.png"));
            SpriteLibraryTestModel::library = &_library;

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Settle();
            ASSERT_NE(SpriteLibraryTestModel::instance, nullptr);
        }

        void TearDown() override {
            _widget.Reset();
            if (SheetTextureLoader::enabled) {
                SheetTextureLoader::enabled = false;
                CoreManager::GetResourceManager().ClearCache();
            }
            SheetTextureLoader::oneObject = false;
            SheetTextureLoader::object.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            SpriteLibraryTestModel::library = nullptr;
            RemoveDirectory(_dir);
        }

        static SpriteLibraryTestModel& Model() {
            return *SpriteLibraryTestModel::instance;
        }

        static const SpriteLibraryPanelView& View() {
            return Model().GetView();
        }

        /// The window fills the display, so no control of the form is clipped away
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            if (!_sheet.Empty()) {
                Model().NoteSheet(_sheet, kSheetWidth, kSheetHeight);
            }
            _widget->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(_windowSize);
            if (ImGui::Begin(kWindowName)) {
                EXPECT_TRUE(DrawSpriteDetail(_picture));
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        void Select(StringView name) {
            Model().SelectByName(PoolString::Intern(name));
            Settle();
        }

        /// Selects @p name and has its texture noted as loaded at the start of every frame, as the preview does with a real texture
        void UseSheet(StringView name) {
            Select(name);
            _sheet = Model().GetSelected() != nullptr ? Model().GetSelected()->texturePath : PoolString{};
            Settle();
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

        /// The first visible item labelled exactly @p label after the item whose label holds @p after: a button inside a control
        const ImGuiItemRecord* FindAfter(StringView after, StringView label) {
            bool seen = false;
            for (const ImGuiItemRecord& item : _index.Items()) {
                seen = seen || (item.visible && Contains(item.label, after));
                if (seen && item.visible && StringView(item.label) == label) {
                    return &item;
                }
            }
            return nullptr;
        }

        size_t Count(StringView part) const {
            size_t count = 0;
            for (const ImGuiItemRecord& item : _index.Items()) {
                count += item.visible && Contains(item.label, part) ? 1u : 0u;
            }
            return count;
        }

        void ClickAt(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        void ClickItem(const ImGuiItemRecord* item, StringView what) {
            ASSERT_NE(item, nullptr) << String(what).c_str();
            ClickAt(ImVec2(item->CenterX(), item->CenterY()));
        }

        /// A click on the centre of the item, which must be there
        void Click(StringView part) {
            ClickItem(Find(part), part);
        }

        void Press(ImGuiKey key) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            Settle();
        }

        /// Clicks into the input, types @p text after what it holds and confirms with Enter
        void EditInput(StringView part, const char* text) {
            ASSERT_NO_FATAL_FAILURE(Click(part));
            ImGui::GetIO().AddInputCharactersUTF8(text);
            Settle();
            Press(ImGuiKey_Enter);
        }

        void SetPacked(StringView name, bool packed) {
            const SpriteEntry* found = _library.GetSprite(PoolString::Intern(name));
            ASSERT_NE(found, nullptr);
            SpriteEntry entry = *found;
            SpriteAtlasLink link;
            link.name = "pieces"_intern;
            if (packed) {
                link.source = SpriteSource{};
                link.source->texturePath = entry.texturePath;
            }
            entry.atlas = link;
            _library.AddOrUpdate(std::move(entry));
            Settle();
        }

        /// Selects rook over a loaded texture and drags a rect on its preview; @p reloadMidway evicts the picture while the button is down
        void DragOverRooksPreview(bool reloadMidway) {
            SheetTextureLoader::enabled = true;
            SheetTextureLoader::oneObject = true;
            Select("rook");
            const ImGuiItemRecord* const preview = Find("##tex_preview_drag");
            ASSERT_NE(preview, nullptr);
            const ImVec2 from(preview->minX + (preview->maxX - preview->minX) * 0.25f, preview->minY + (preview->maxY - preview->minY) * 0.25f);
            const ImVec2 to(preview->minX + (preview->maxX - preview->minX) * 0.75f, preview->minY + (preview->maxY - preview->minY) * 0.75f);

            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(from.x, from.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMousePosEvent(to.x, to.y);
            Frame();
            if (reloadMidway) {
                CoreManager::GetResourceManager().Evict("assets/rook.png");
                Frame();
            }
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        /// Queen and rook in one group, rook selected with the preview of the Pack plan open; @p queen gets the point of queen's rect on the picture
        void ShowPlanOfTwo(ImVec2& queen) {
            SheetTextureLoader::enabled = true;
            ASSERT_NO_FATAL_FAILURE(SetPacked("queen", false));
            ASSERT_NO_FATAL_FAILURE(SetPacked("rook", false));
            Select("rook");
            ASSERT_NO_FATAL_FAILURE(Click("###atlas"));
            ASSERT_NO_FATAL_FAILURE(Click("###atlasPreview"));

            const ImGuiItemRecord* const picture = Find("##atlas_preview_picture");
            ASSERT_NE(picture, nullptr);
            auto sizeOf = [](PoolString) -> std::expected<ImageSize, String> { return ImageSize{kSheetWidth, kSheetHeight}; };
            const auto plan = PreviewAtlasPlan(_library, "pieces", Model().GetAtlasSettings(), sizeOf);
            ASSERT_TRUE(plan);
            const float scale = (picture->maxX - picture->minX) / static_cast<float>(plan->width);
            bool found = false;
            for (const AtlasPreviewRect& item : plan->rects) {
                if (item.name == "queen"_intern) {
                    queen = ImVec2(picture->minX + (item.rect.x + item.rect.w * 0.5f) * scale, picture->minY + (item.rect.y + item.rect.h * 0.5f) * scale);
                    found = true;
                }
            }
            ASSERT_TRUE(found);
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        TextureLibrary _library;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
        PoolString _sheet;
        PoolString _picture;  // empty: the whole library
        ImVec2 _windowSize = kDisplaySize;
    };

    TEST_F(SpriteLibraryAssetTest, WithNoSelectionTheWindowHoldsTheListAndAddOnly) {
        EXPECT_NE(ImGui::FindWindowByName(kWindowName), nullptr);
        EXPECT_NE(Find(ICON_LC_CIRCLE_PLUS " Add"), nullptr);
        EXPECT_NE(Find(ICON_LC_SAVE " Save"), nullptr);
        EXPECT_EQ(Find("##name"), nullptr);
        EXPECT_EQ(Find("##rescan"), nullptr);
        EXPECT_EQ(Find(ICON_LC_TRASH_2 " Delete Entry"), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, InAColumnOfTheDefaultWidthNoControlOfTheFormReachesPastIt) {
        _windowSize.x = kColumnWidth;
        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", false));
        UseSheet("rook");
        ASSERT_NO_FATAL_FAILURE(Click("###slice"));
        ASSERT_NO_FATAL_FAILURE(Click("###atlas"));
        ASSERT_NO_FATAL_FAILURE(Click("###atlasPreview"));

        for (const StringView mode : {"###grid", "###islands"}) {
            ASSERT_NO_FATAL_FAILURE(Click(mode));
            const ImGuiWindow* const window = ImGui::FindWindowByName(kWindowName);
            ASSERT_NE(window, nullptr);
            EXPECT_LE(window->ContentSize.x, window->InnerRect.GetWidth() - window->WindowPadding.x * 2.0f) << String(mode).c_str();
        }
    }

    TEST_F(SpriteLibraryAssetTest, InAPictureTheListHoldsItsSpritesAloneWithNoAtlasFilterAboveThem) {
        const ImGuiItemRecord* first = Find("##row");
        ASSERT_NE(first, nullptr);
        const float underTheFilter = first->minY;
        ASSERT_EQ(Count("##row"), 2u);

        _picture = "assets/rook.png"_intern;
        Settle();

        EXPECT_EQ(Count("##row"), 1u);
        first = Find("##row");
        ASSERT_NE(first, nullptr);
        EXPECT_LT(first->minY, underTheFilter);
    }

    TEST_F(SpriteLibraryAssetTest, AddAddsASpriteSelectsItAndShowsItsForm) {
        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CIRCLE_PLUS " Add"));

        EXPECT_NE(_library.GetSprite("new_sprite"_intern), nullptr);
        EXPECT_EQ(View().name, "new_sprite");
        EXPECT_TRUE(View().dirty);
        EXPECT_NE(Find("##name"), nullptr);
        EXPECT_NE(Find(ICON_LC_TRASH_2 " Delete Entry"), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, TheNameFieldRenamesTheSpriteWhenTheEditIsConfirmed) {
        Select("rook");

        ASSERT_NO_FATAL_FAILURE(EditInput("##name", "x"));

        EXPECT_NE(_library.GetSprite("rookx"_intern), nullptr);
        EXPECT_EQ(_library.GetSprite("rook"_intern), nullptr);
        EXPECT_EQ(View().name, "rookx");
    }

    TEST_F(SpriteLibraryAssetTest, ATexturePickedForTheEntryIsWrittenAndMarksTheLibraryUnsaved) {
        WriteFile(_dir / "content" / "assets" / "library_probe.png", "x");
        ASSERT_TRUE(_fileSystem.Mount(MountPoints::assets, _dir / "content" / "assets"));
        SetAssetPickerFileSystem(&_fileSystem);
        Select("rook");

        ASSERT_NO_FATAL_FAILURE(Click("##sprite_library_texture_pick"));
        ASSERT_NO_FATAL_FAILURE(Click("##assets/library_probe.png"));

        EXPECT_EQ(_library.GetSprite("rook"_intern)->texturePath, "assets/library_probe.png"_intern);
        EXPECT_EQ(View().texture, "assets/library_probe.png");
        EXPECT_TRUE(View().dirty);

        ASSERT_NO_FATAL_FAILURE(Click("##sprite_library_texture_pick"));
        ASSERT_NO_FATAL_FAILURE(Click("##picker_none"));
        EXPECT_TRUE(_library.GetSprite("rook"_intern)->texturePath.Empty());
    }

    TEST_F(SpriteLibraryAssetTest, ThePickerOfAPackedEntryOpensNoList) {
        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", true));
        Select("rook");
        ASSERT_NO_FATAL_FAILURE(Click("##sprite_library_texture_pick"));
        EXPECT_EQ(Find("##picker_none"), nullptr) << "a packed entry's texture waits for Unpack";

        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", false));
        ASSERT_NO_FATAL_FAILURE(Click("##sprite_library_texture_pick"));
        EXPECT_NE(Find("##picker_none"), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, TheSliceSectionReportsItsStateAndItsControlsDriveTheSummary) {
        UseSheet("rook");
        EXPECT_FALSE(View().slice.open);
        EXPECT_EQ(Find("##columns"), nullptr) << "the section starts closed";

        ASSERT_NO_FATAL_FAILURE(Click("###slice"));
        EXPECT_TRUE(View().slice.open);
        ASSERT_NE(Find("##columns"), nullptr);
        EXPECT_EQ(Find("##alphaThreshold"), nullptr);
        const String gridSummary = View().slice.summary;

        ASSERT_NO_FATAL_FAILURE(ClickItem(FindAfter("##columns", "+"), "the + of Columns"));
        EXPECT_EQ(View().slice.columns, 7);
        EXPECT_NE(View().slice.summary, gridSummary);

        ASSERT_NO_FATAL_FAILURE(Click("###islands"));
        EXPECT_EQ(View().slice.mode, SheetSliceMode::Islands);
        EXPECT_EQ(Find("##columns"), nullptr);
        EXPECT_NE(Find("##alphaThreshold"), nullptr);
        EXPECT_NE(Find(ICON_LC_SCAN_SEARCH " Find islands"), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, APictureThatWasMissingShowsInThePreviewAfterARescan) {
        Select("rook");
        ASSERT_FALSE(View().slice.canSlice);

        SheetTextureLoader::enabled = true;
        ASSERT_TRUE(Model().RunCommand(PoolString(EditorCommandIds::kSpriteLibraryRescan).ToStringView(), {}));
        Settle();

        EXPECT_TRUE(View().slice.canSlice);
    }

    TEST_F(SpriteLibraryAssetTest, ADragOverThePreviewWritesTheRect) {
        ASSERT_NO_FATAL_FAILURE(DragOverRooksPreview(false));

        EXPECT_LT(Model().GetSelected()->srcRect.w, static_cast<float>(kSheetWidth));
    }

    TEST_F(SpriteLibraryAssetTest, ADragEndsWhenItsPictureIsLoadedAgainAtTheSameAddress) {
        ASSERT_NO_FATAL_FAILURE(DragOverRooksPreview(true));

        // The rect the fixture gave: the whole sheet
        EXPECT_EQ(Model().GetSelected()->srcRect.w, static_cast<float>(kSheetWidth));
        EXPECT_EQ(Model().GetSelected()->srcRect.h, static_cast<float>(kSheetHeight));
    }

    /// The asset repeats the ranges and steps of the old form, which `Sync` clamps to: a field the asset lets go past them would jump back
    TEST_F(SpriteLibraryAssetTest, TheNumberFieldsHaveTheRangesAndStepsOfTheCode) {
        struct Expected {
            StringView id;
            int min;
            int max;
            int step;
            int stepFast;
        };
        using Slice = SpriteSheetSlicePanel;
        const Expected expected[] = {
            {"columns", 1, kMaxSheetGridAxis, kCountStep, kCountStepFast},
            {"rows", 1, kMaxSheetGridAxis, kCountStep, kCountStepFast},
            {"margin", 0, Slice::kMaxInsetPixels, kPixelStep, kPixelStepFast},
            {"spacing", 0, Slice::kMaxInsetPixels, kPixelStep, kPixelStepFast},
            {"alphaThreshold", 0, kMaxIslandAlphaThreshold, kAlphaStep, kAlphaStepFast},
            {"minSize", 1, Slice::kMaxIslandMinSize, kPixelStep, kPixelStepFast},
            {"padding", 0, kMaxIslandPadding, kPixelStep, kPixelStepFast},
            {"mergeGap", 0, kMaxIslandMergeGap, kPixelStep, kPixelStepFast},
            {"startIndex", 0, Slice::kMaxStartIndex, kCountStep, kCountStepFast},
            {"atlasPadding", 0, kMaxAtlasPadding, kPaddingStep, kPaddingStepFast},
        };
        const PanelLoadResult loaded = LoadPanelAsset(ReadFile(ShippedAssetFile()), PanelValidationContext{});
        ASSERT_TRUE(loaded.asset);
        for (const Expected& field : expected) {
            const PanelNumber* number = FindNumber(loaded.asset->elements, field.id);
            ASSERT_NE(number, nullptr) << String(field.id).c_str();
            EXPECT_TRUE(number->stepper) << String(field.id).c_str();
            EXPECT_EQ(number->min, static_cast<float>(field.min)) << String(field.id).c_str();
            EXPECT_EQ(number->max, static_cast<float>(field.max)) << String(field.id).c_str();
            EXPECT_EQ(number->step, static_cast<float>(field.step)) << String(field.id).c_str();
            EXPECT_EQ(number->stepFast, static_cast<float>(field.stepFast)) << String(field.id).c_str();
        }
    }

    TEST_F(SpriteLibraryAssetTest, TheAtlasRadiosWriteTheSizeMode) {
        Select("rook");
        ASSERT_NO_FATAL_FAILURE(Click("###atlas"));
        EXPECT_EQ(View().atlas.sizeMode, AtlasSizeMode::PowerOfTwo);

        ASSERT_NO_FATAL_FAILURE(Click("###tight"));
        EXPECT_EQ(View().atlas.sizeMode, AtlasSizeMode::Tight);
        ASSERT_NO_FATAL_FAILURE(Click("###powerOfTwo"));
        EXPECT_EQ(View().atlas.sizeMode, AtlasSizeMode::PowerOfTwo);
    }

    /// The model shows `Plan` while nothing is packed whatever the click, so the choice is seen once a member is packed again
    TEST_F(SpriteLibraryAssetTest, ThePreviewsCurrentIsOffWhileNothingIsPacked) {
        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", true));
        Select("rook");
        ASSERT_NO_FATAL_FAILURE(Click("###atlasPreview"));
        ASSERT_NO_FATAL_FAILURE(Click("###plan"));
        EXPECT_EQ(View().preview.mode, AtlasPreviewMode::Plan);

        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", false));
        ASSERT_NO_FATAL_FAILURE(Click("###current"));
        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", true));
        EXPECT_EQ(View().preview.mode, AtlasPreviewMode::Plan) << "the click on the disabled Current changed the choice";

        ASSERT_NO_FATAL_FAILURE(Click("###current"));
        EXPECT_EQ(View().preview.mode, AtlasPreviewMode::Current);
    }

    TEST_F(SpriteLibraryAssetTest, AGroupTypedForASpriteStaysWithItWhenARectOfThePreviewIsClicked) {
        ImVec2 queen;
        ASSERT_NO_FATAL_FAILURE(ShowPlanOfTwo(queen));
        ASSERT_NO_FATAL_FAILURE(Click("##group"));
        ImGui::GetIO().AddInputCharactersUTF8("x");
        Settle();
        const String typed = View().atlas.name;
        ASSERT_NE(typed, "pieces");

        ClickAt(queen);

        EXPECT_EQ(View().name, "queen");
        EXPECT_EQ(_library.GetSprite("rook"_intern)->atlas->name.ToStringView(), StringView(typed));
        EXPECT_EQ(_library.GetSprite("queen"_intern)->atlas->name, "pieces"_intern);
    }

    /// The commit takes the picture away before the button is up
    TEST_F(SpriteLibraryAssetTest, ARectIsSelectedAlsoWhenThePressClearsTheGroupThatShowedIt) {
        ImVec2 queen;
        ASSERT_NO_FATAL_FAILURE(ShowPlanOfTwo(queen));
        ASSERT_NO_FATAL_FAILURE(Click("##group"));
        Press(ImGuiKey_Home);
        for (size_t i = 0; i < StringView("pieces").size(); ++i) {
            Press(ImGuiKey_Delete);
        }
        ASSERT_EQ(View().atlas.name, "");

        ClickAt(queen);

        EXPECT_EQ(View().name, "queen");
        EXPECT_FALSE(_library.GetSprite("rook"_intern)->atlas.has_value());
    }

    TEST_F(SpriteLibraryAssetTest, ANameTypedForASpriteStaysWithItWhenARectOfThePreviewIsClicked) {
        ImVec2 queen;
        ASSERT_NO_FATAL_FAILURE(ShowPlanOfTwo(queen));
        ASSERT_NO_FATAL_FAILURE(Click("##name"));
        ImGui::GetIO().AddInputCharactersUTF8("x");
        Settle();
        const String typed = View().name;
        ASSERT_NE(typed, "rook");

        ClickAt(queen);

        EXPECT_EQ(View().name, "queen");
        EXPECT_NE(_library.GetSprite(PoolString::Intern(StringView(typed))), nullptr);
        EXPECT_NE(_library.GetSprite("queen"_intern), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, TheDropDialogOpensFromTheModelAndAcceptIsOffForARefusedName) {
        const CommandRecorder commands;
        SpriteLibraryDrop drop;
        drop.row = -1;
        drop.payload = MakeArtGenDragPayload(ArtGenDragKind::Image, 1, {}, {}, "knight");
        Model().NoteDrop(drop);
        Settle();
        ASSERT_TRUE(View().dropOpen);
        ASSERT_NE(Find("##dropName"), nullptr);

        // The focused field holds the suggested name selected, so typing replaces it
        ImGui::GetIO().AddInputCharactersUTF8("bad name");
        Settle();
        ASSERT_EQ(View().dropName, "bad name");
        ASSERT_TRUE(View().dropRefused);
        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK " Accept"));
        EXPECT_EQ(commands.Count(EditorCommandIds::kSpriteLibraryDropAccept), 0u);
        EXPECT_TRUE(View().dropOpen);

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_X " Cancel"));
        EXPECT_FALSE(View().dropOpen);
        EXPECT_EQ(Find("##dropName"), nullptr);
    }

    TEST_F(SpriteLibraryAssetTest, ASteadyFrameWithTheSectionsOpenAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(SetPacked("rook", false));
        UseSheet("rook");
        ASSERT_NO_FATAL_FAILURE(Click("###slice"));
        ASSERT_NO_FATAL_FAILURE(Click("###atlas"));
        ASSERT_NO_FATAL_FAILURE(Click("###atlasPreview"));
        ASSERT_NE(Find("##columns"), nullptr);
        ASSERT_NE(Find("##atlasPadding"), nullptr);

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
