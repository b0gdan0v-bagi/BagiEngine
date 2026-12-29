#pragma once

#include <BECore/AssetBrowserTestModel.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SpriteLibraryTestModel.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace sprite_detail {

        constexpr ImVec2 kDisplaySize{1280.0f, 3600.0f};
        /// Tall enough that the whole form under the tree is on screen
        constexpr ImVec2 kFilesSize{420.0f, 3600.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr uint32_t kPictureSide = 128;
        constexpr const char* kFilesWindow = "Files###AssetBrowser";
        constexpr const char* kBoard = "assets/sprite_detail_board.png";
        constexpr const char* kClick = "assets/sprite_detail_click.wav";
        constexpr const char* kLibraryFile = "config/TextureLibrary.xml";

        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Marker"/>
    <node name="Bystander"/>
  </nodes></scene>
</scenes></SceneManager>)";

        /// What the scene editor is asked to select
        class SelectRequests : public SubscriptionHolder {
        public:
            SelectRequests() {
                Subscribe<SelectSceneNodeRequestEvent, &SelectRequests::OnRequest>(this);
            }

            int count = 0;
            const SceneNode* node = nullptr;
            bool showEditor = true;

        private:
            void OnRequest(const SelectSceneNodeRequestEvent& event) {
                ++count;
                node = event.node;
                showEditor = event.showEditor;
            }
        };

        /// A picture that needs no renderer and has a texture id of its own
        class DetailPicture : public RecordedTexture {
        public:
            DetailPicture() : RecordedTexture(Vector<uint8_t>(static_cast<size_t>(kPictureSide) * kPictureSide * 4, 255), kPictureSide, kPictureSide) {}

            void* GetNativeHandle() const override {
                return const_cast<DetailPicture*>(this);
            }
        };

        /// The shipped panel asset @p name in @p folder, its model @p shipped replaced by @p test
        inline void CopyAsset(const Path& folder, StringView name, StringView shipped, StringView test) {
            const String file = "{}.xml"_format(name);
            String asset = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / file.c_str());
            const size_t at = asset.find(shipped.data(), 0, shipped.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, shipped.size(), test.data(), test.size());
            WriteFile(folder / file.c_str(), asset);
        }

    }  // namespace sprite_detail

    /// The Files panel, the sprite library's asset and the asset inspectors as the editor hosts them, over a content root and a library of their own
    class SpriteDetailHarness : public ::testing::Test {
    protected:
        static constexpr ImVec2 kDisplaySize = sprite_detail::kDisplaySize;
        static constexpr ImVec2 kFilesSize = sprite_detail::kFilesSize;
        static constexpr const char* kFilesWindow = sprite_detail::kFilesWindow;
        static constexpr const char* kBoard = sprite_detail::kBoard;
        static constexpr const char* kClick = sprite_detail::kClick;
        static constexpr const char* kLibraryFile = sprite_detail::kLibraryFile;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("sprite_detail");
            MakeEmptyDirectory(_dir);
            const Path content = _dir / "content";
            WriteFile(content / kBoard, "x");
            WriteFile(content / kClick, "x");
            // The library's file as the config manager finds it and as the Files panel lists it
            WriteFile(content / kLibraryFile, "<root/>");
            ASSERT_NO_FATAL_FAILURE(sprite_detail::CopyAsset(content / "config", "AssetBrowserPanel", "model=\"AssetBrowserPanelModel\"", "model=\"AssetBrowserTestModel\""));
            ASSERT_NO_FATAL_FAILURE(sprite_detail::CopyAsset(content / "config", "SpriteLibraryPanel", "model=\"SpriteLibraryPanelModel\"", "model=\"SpriteLibraryTestModel\""));
            _content.AddContentRoot(content);
            _content.Initialize();
            _manager.Initialize();

            CoreManager::GetResourceManager().Replace(PoolString::Intern(kBoard), New<sprite_detail::DetailPicture>());

            SpriteEntry entry;
            entry.name = "detail_sprite"_intern;
            entry.texturePath = PoolString::Intern(kBoard);
            entry.srcRect = Rect(0.0f, 0.0f, 16.0f, 16.0f);
            _library.AddOrUpdate(entry);
            entry.name = "detail_elsewhere"_intern;
            entry.texturePath = "assets/sprite_detail_elsewhere.png"_intern;
            _library.AddOrUpdate(std::move(entry));
            SpriteLibraryTestModel::library = &_library;
            AssetBrowserTestModel::fileSystem = &_content;

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
            EditorUndoRegistry::GetInstance().FocusScene();

            _configs = New<ConfigEditorPanelModel>();
            _configs->Initialize();
            _configs->UseConfigManager(&_manager);
            ASSERT_NO_FATAL_FAILURE(MakePanel(_sprites, "SpriteLibraryPanel"));
            ASSERT_NO_FATAL_FAILURE(MakePanel(_files, "AssetBrowserPanel"));
            _inspectors = New<AssetInspectorWidget>();
            _inspectors->GetHost().SetFileSystem(_content);
            _inspectors->GetHost().SetEviction([](StringView /*path*/) {});
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer("SpriteLibraryPanel"_intern);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_inspectors->Initialize(*deserializer));

            EditorCommandEvent::Emit(EditorCommandIds::kViewAssetBrowser);
            Settle();
        }

        void TearDown() override {
            _inspectors.Reset();
            if (_scenes) {
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
            }
            _files.Reset();
            _sprites.Reset();
            _configs.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            SpriteLibraryTestModel::library = nullptr;
            AssetBrowserTestModel::fileSystem = nullptr;
            CoreManager::GetResourceManager().Evict(kBoard);
            EditorUndoRegistry::GetInstance().FocusScene();
            RemoveDirectory(_dir);
        }

        /// An active scene whose node `Marker` draws the board's picture
        void LoadScene() {
            XmlDeserializer scenes;
            ASSERT_TRUE(scenes.LoadFromString(sprite_detail::kSceneXml));
            _scenes = LoadTestScenes(scenes);
            ASSERT_FALSE(scenes.HasErrors());
            _scenes->Initialize();
            _scenes->SetActiveScene("Main"_intern);
            EngineEnvironment::UseSceneManager(_scenes);
            SceneNode& marker = Require(FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Marker"));
            const IntrusivePtr<SpriteRendererComponent> renderer = New<SpriteRendererComponent>();
            marker.AddComponent(renderer);
            renderer->_texturePath = PoolString::Intern(kBoard);
        }

        void MakePanel(IntrusivePtr<AssetPanelWidget>& panel, StringView asset) {
            panel = New<AssetPanelWidget>();
            panel->SetConfigManager(_manager);
            panel->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(asset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(panel->Initialize(*deserializer));
        }

        /// The widgets in the order `WidgetsConfig.xml` lists them
        /// Puts the Files window where the cases expect it, and draws what else a case wants on screen
        virtual void PlaceWindows() {
            ImGui::SetWindowPos(kFilesWindow, ImVec2(0.0f, 0.0f));
            ImGui::SetWindowSize(kFilesWindow, kFilesSize);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = sprite_detail::kFrameSeconds;
            ImGui::NewFrame();
            PlaceWindows();
            _sprites->Update();
            _files->Update();
            _inspectors->Update();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < sprite_detail::kSettleFrames; ++i) {
                Frame();
            }
        }

        void Choose(StringView path) {
            ASSERT_TRUE(AssetBrowserTestModel::instance->Reveal(path));
            Settle();
        }

        /// The visible rows of the sprite list
        size_t CountRows() const {
            size_t count = 0;
            for (const ImGuiItemRecord& item : _index.Items()) {
                count += item.visible && item.label == "##row" ? 1u : 0u;
            }
            return count;
        }

        /// The first visible item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void MouseButton(bool down) {
            ImGui::GetIO().AddMouseButtonEvent(0, down);
            Frame();
        }

        void MouseTo(ImVec2 point) {
            ImGui::GetIO().AddMousePosEvent(point.x, point.y);
            Frame();
        }

        void ClickItem(StringView part) {
            const ImGuiItemRecord* const item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            MouseTo(ImVec2(item->CenterX(), item->CenterY()));
            MouseButton(true);
            MouseButton(false);
            Settle();
        }

        /// A drag over the preview from @p from to @p to, in pixels of the picture
        void DragOnThePreview(ImVec2 from, ImVec2 to) {
            const ImGuiItemRecord* const preview = Find("##tex_preview_drag");
            ASSERT_NE(preview, nullptr);
            const ImVec2 origin(preview->minX, preview->minY);
            MouseTo(ImVec2(origin.x + from.x, origin.y + from.y));
            MouseButton(true);
            MouseTo(ImVec2(origin.x + to.x, origin.y + to.y));
            MouseButton(false);
            Settle();
        }

        const Rect& SpriteRect() const {
            return _library.GetSprite("detail_sprite"_intern)->srcRect;
        }

        IntrusivePtr<SceneManager> _scenes;
        Path _dir;
        FileSystem _content;
        ConfigManager _manager{_content};
        TextureLibrary _library;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<ConfigEditorPanelModel> _configs;
        IntrusivePtr<AssetPanelWidget> _sprites;
        IntrusivePtr<AssetPanelWidget> _files;
        IntrusivePtr<AssetInspectorWidget> _inspectors;
    };

}  // namespace BECore::Tests
