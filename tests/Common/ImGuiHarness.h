#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    /// `Editor` is the editor's fonts with its theme, `Default` is ImGui's built-in font added by hand, `None` adds nothing
    CORE_ENUM(ImGuiHarnessFonts, uint8_t, Editor, Default, None)

    struct ImGuiHarnessOptions {
        static constexpr int kDefaultSettleFrames = 4;

        ImVec2 displaySize{1280.0f, 900.0f};
        /// Added to what ImGui sets
        ImGuiConfigFlags configFlags = 0;
        ImGuiHarnessFonts fonts = ImGuiHarnessFonts::Editor;
        /// Off for a suite that arms an index of its own: a context has one
        bool itemIndex = true;
        /// ImGuiIO::ConfigInputTrickleEventQueue
        bool trickle = true;
        float frameSeconds = 1.0f / 60.0f;
        /// The frames a click settles for; past ImGui's double click time, two clicks on one place are not a double click
        int clickSettleFrames = kDefaultSettleFrames;
        /// Null: nothing is read from or written to disk
        const char* iniFile = nullptr;
    };

    /**
     * @brief An ImGui context with no backend, found and driven by the labels of `ImGuiItemIndex` as a control client does.
     *
     * Not a `::testing::Test`, so that a fixture with any base can add it. `StartImGui()` makes the context and `StopImGui()` destroys it; what a
     * frame draws is the fixture's `OnDraw()`.
     */
    class ImGuiHarness {
    public:
        static constexpr int kDefaultSettleFrames = ImGuiHarnessOptions::kDefaultSettleFrames;
        /// How many frames past the asked ones `Settle` gives the input queue to empty
        static constexpr int kMaxQueueFrames = 30;

        ImGuiHarness() = default;
        ImGuiHarness(const ImGuiHarness&) = delete;
        ImGuiHarness& operator=(const ImGuiHarness&) = delete;
        virtual ~ImGuiHarness() = default;

    protected:
        /// `ImGuiHarnessFonts::Editor` reads the font files, so it needs the engine services
        void StartImGui(const ImGuiHarnessOptions& options = {}) {
            _frameSeconds = options.frameSeconds;
            _clickSettleFrames = options.clickSettleFrames;
            _context = ImGui::CreateContext();
            // CreateContext leaves a context that is current already in place
            ImGui::SetCurrentContext(_context);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = options.displaySize;
            io.IniFilename = options.iniFile;
            io.ConfigFlags |= options.configFlags;
            io.ConfigInputTrickleEventQueue = options.trickle;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            if (options.fonts == ImGuiHarnessFonts::Editor) {
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            } else if (options.fonts == ImGuiHarnessFonts::Default) {
                io.Fonts->AddFontDefault();
            }
            if (options.itemIndex) {
                _index.Arm(*_context);
            }
        }

        /// Safe to call without a context
        void StopImGui() {
            if (_context == nullptr) {
                return;
            }
            _index.Disarm();
            ImGui::DestroyContext(_context);
            _context = nullptr;
            SetActiveImGuiFonts({});
        }

        /// Runs before `ImGui::NewFrame`
        virtual void OnBeforeNewFrame() {}

        /// What a frame draws, between `ImGui::NewFrame` and `ImGui::Render`
        virtual void OnDraw() {}

        /// Runs after `ImGui::Render`
        virtual void OnAfterRender() {}

        /// One frame; with @p text what the frame wrote goes there
        void Frame(String* text = nullptr) {
            ImGui::GetIO().DeltaTime = _frameSeconds;
            OnBeforeNewFrame();
            ImGui::NewFrame();
            if (text != nullptr) {
                ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
            }
            OnDraw();
            if (text != nullptr) {
                *text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::Render();
            OnAfterRender();
        }

        /// At least @p frames frames, and more while input events are still queued; fails when the queue does not empty
        void Settle(int frames = kDefaultSettleFrames) {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            for (int ran = 0; ran < frames || (!context.InputEventsQueue.empty() && ran < frames + kMaxQueueFrames); ++ran) {
                Frame();
            }
            ASSERT_EQ(context.InputEventsQueue.Size, 0) << "the input queue does not empty";
        }

        static bool LabelHolds(const ImGuiItemRecord& item, StringView part) {
            return StringView(item.label).find(part) != StringView::npos;
        }

        /// The visible items @p matches takes, in the order of submission; records with one non-zero id and one rect are one item
        Vector<const ImGuiItemRecord*> Matching(FunctionRef<bool(const ImGuiItemRecord&)> matches) const {
            EXPECT_TRUE(_index.IsArmed()) << "the harness has no item index to look in";
            Vector<const ImGuiItemRecord*> found;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (!item.visible || !matches(item)) {
                    continue;
                }
                bool known = false;
                for (const ImGuiItemRecord* const other : found) {
                    known = known || (item.id != 0 && item.id == other->id && item.minX == other->minX && item.minY == other->minY && item.maxX == other->maxX && item.maxY == other->maxY);
                }
                if (!known) {
                    found.push_back(&item);
                }
            }
            return found;
        }

        /// The one visible item @p matches takes; null when there is none, and null with a failure when there are several. @p what names it there
        const ImGuiItemRecord* Only(FunctionRef<bool(const ImGuiItemRecord&)> matches, StringView what) const {
            const Vector<const ImGuiItemRecord*> found = Matching(matches);
            if (found.size() > 1) {
                String listed;
                for (const ImGuiItemRecord* const item : found) {
                    listed += "\n  '{}' in the window '{}'"_format(item->label, item->window);
                }
                ADD_FAILURE() << "several items are " << String(what).c_str() << ":" << listed.c_str();
                return nullptr;
            }
            return found.empty() ? nullptr : found.front();
        }

        /// `Only()` for the item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) const {
            return Only([part](const ImGuiItemRecord& item) { return LabelHolds(item, part); }, "labelled '{}'"_format(part));
        }

        /// The visible item number @p index (from 0) of those whose label holds @p part, for items nothing tells apart; null when there are fewer
        const ImGuiItemRecord* FindNth(StringView part, size_t index) const {
            const Vector<const ImGuiItemRecord*> found = Matching([part](const ImGuiItemRecord& item) { return LabelHolds(item, part); });
            return index < found.size() ? found[index] : nullptr;
        }

        /// Whether a visible item's label holds @p part, however many do
        bool Shows(StringView part) const {
            return FindNth(part, 0) != nullptr;
        }

        /// A press and a release at @p point, then `Settle()` over `ImGuiHarnessOptions::clickSettleFrames`
        void ClickAt(ImVec2 point, ImGuiMouseButton button = ImGuiMouseButton_Left) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(button, true);
            Frame();
            io.AddMouseButtonEvent(button, false);
            Settle(_clickSettleFrames);
        }

        /// A click on the middle of @p item
        void ClickItem(const ImGuiItemRecord& item) {
            ClickAt(ImVec2(item.CenterX(), item.CenterY()));
        }

        /// A click on the item `Find()` answers, which must be there
        void Click(StringView part) {
            const ImGuiItemRecord* const item = Find(part);
            ASSERT_NE(item, nullptr) << "no one item '" << String(part).c_str() << "'";
            ClickItem(*item);
        }

        void Type(const char* text) {
            ImGui::GetIO().AddInputCharactersUTF8(text);
            Settle();
        }

        void PressKey(ImGuiKey key) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            Settle();
        }

        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;

    private:
        ImGuiContext* _context = nullptr;
        float _frameSeconds = 0.0f;
        int _clickSettleFrames = kDefaultSettleFrames;
    };

}  // namespace BECore::Tests
