#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    /**
     * @brief The asset inspector widget with the editor's own inspector types over a content root of its own, in an ImGui context with no backend
     *
     * What an inspector loads comes from the engine's resource cache: a case puts it there (`Cache`). A change of a file is played by `ChangeFile`,
     * after whose eviction `_replacement`, when set, is what the file holds.
     */
    class AssetViewTest : public ::testing::Test {
    protected:
        static constexpr float kViewWidth = 800.0f;
        static constexpr float kViewHeight = 880.0f;
        static constexpr float kFrameSeconds = 1.0f / 60.0f;
        static constexpr int kSettleFrames = 4;
        static constexpr int kSteadyFrames = 8;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        /// What the content root holds before the file system reads it
        virtual void PopulateContent() {}

        void SetUp() override {
            _dir = TestTempDirectory("assetview");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "assets");
            PopulateContent();
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 900.0f);
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            _widget->GetHost().SetEviction([this](StringView path) {
                CoreManager::GetResourceManager().Evict(path);
                CacheReplacement(path);
            });
            // A model is not evicted when its file changes: the reload replaces it
            _widget->GetHost().SetModelReload([this](PoolString path) { CacheReplacement(path.ToStringView()); });
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            _replacement.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            for (const PoolString path : _cached) {
                CoreManager::GetResourceManager().Evict(path.ToStringView());
            }
            RemoveDirectory(_dir);
        }

        /// Makes the resource cache hold @p resource under @p path, so a load of the path answers it
        void Cache(StringView path, IntrusivePtr<IResource> resource) {
            const PoolString key = PoolString::Intern(path);
            CoreManager::GetResourceManager().Replace(key, std::move(resource));
            _cached.push_back(key);
        }

        /// What a changed file reads as, when the case has set `_replacement`
        void CacheReplacement(StringView path) {
            if (_replacement) {
                Cache(path, std::move(_replacement));
            }
        }

        /// A frame of the editor as far as the widget sees it; with @p text what the frame wrote goes there
        void Frame(String* text = nullptr) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            if (text != nullptr) {
                ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
            }
            _widget->Update();
            if (text != nullptr) {
                *text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// Opens the asset in a window tall enough to show all of it
        AssetInspectorWindow& Open(StringView path) {
            const AssetOpenResult result = _widget->Open(path);
            EXPECT_NE(result.window, nullptr) << result.refusal.c_str();
            Frame();
            AssetInspectorWindow& window = Require(_widget->GetHost().Find(path));
            ImGui::SetWindowPos(window.title.c_str(), ImVec2(0.0f, 0.0f));
            ImGui::SetWindowSize(window.title.c_str(), ImVec2(kViewWidth, kViewHeight));
            Settle();
            return window;
        }

        void Close(StringView path) {
            AssetInspectorHost::Close(Require(_widget->GetHost().Find(path)));
            Settle();
        }

        /// What a notice of the disk does to every open window
        void ChangeFiles() {
            _widget->GetHost().CheckFiles();
            Settle();
        }

        /// Everything the next frame writes
        String Shown() {
            String text;
            Frame(&text);
            return text;
        }

        bool Shows(StringView part) {
            return Shown().find(part.data(), 0, part.size()) != String::npos;
        }

        /// Clicks the first visible item of the window of @p path whose label holds @p part
        void Click(StringView path, StringView part) {
            const String title = Require(_widget->GetHost().Find(path)).title;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.MatchesWindow(title) && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    ImGuiIO& io = ImGui::GetIO();
                    io.AddMousePosEvent(item.CenterX(), item.CenterY());
                    Frame();
                    io.AddMouseButtonEvent(0, true);
                    Frame();
                    io.AddMouseButtonEvent(0, false);
                    Settle();
                    return;
                }
            }
            ADD_FAILURE() << "no item '" << String(part).c_str() << "' in the window of " << String(path).c_str();
        }

        Path _dir;
        FileSystem _fileSystem;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        ControlService _service;
        AssetInspectorRegistry _registry;
        IntrusivePtr<AssetInspectorWidget> _widget;
        IntrusivePtr<IResource> _replacement;  ///< what the cache holds after the next eviction of the host
        Vector<PoolString> _cached;
    };

}  // namespace BECore::Tests
