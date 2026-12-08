#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/PoolString/PoolString.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{800.0f, 400.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kPauseFrames = 30;  // longer than ImGui's double click time
        constexpr float kDragPixels = 40.0f;
        constexpr size_t kLongText = 1000;
        /// A number whose neighbours a `double` cannot tell apart
        constexpr uint64_t kWideNumber = (uint64_t{1} << 60) + 1;

    }  // namespace

    /// The generic inspector's fields over a few values, in an ImGui context with no backend, driven by the mouse and the keyboard
    class InspectorValueFieldTest : public ::testing::Test {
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
            Settle();
        }

        void TearDown() override {
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        template <typename T>
        static void DrawField(ImGuiPropertyVisitor& visitor, StringView name, T& value) {
            visitor.BeginField(FieldAttributes{});
            visitor.Visit(name, value);
            visitor.EndField();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            ImGui::Begin("Inspector");
            ImGuiPropertyVisitor visitor;
            DrawField(visitor, "text", _text);
            DrawField(visitor, "key", _key);
            DrawField(visitor, "hash", _hash);
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The first visible item whose label starts with @p start
        const ImGuiItemRecord* Find(StringView start) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).starts_with(start)) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// Clicks into the field, types @p text at the end of what it holds and leaves it active
        void TypeInto(StringView field, const char* text) {
            // Not a double click, which would select a word
            for (int i = 0; i < kPauseFrames; ++i) {
                Frame();
            }
            const ImGuiItemRecord* item = Find(field);
            ASSERT_NE(item, nullptr);
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
            io.AddKeyEvent(ImGuiKey_End, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_End, false);
            Settle();
            io.AddInputCharactersUTF8(text);
            Settle();
        }

        void DragRight(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            const ImVec2 start(item->CenterX(), item->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(start.x, start.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMousePosEvent(start.x + kDragPixels, start.y);
            Settle();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        String _text;
        PoolString _key;
        uint64_t _hash = kWideNumber;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
    };

    TEST_F(InspectorValueFieldTest, AnEditCutsNeitherALongTextNorALongPoolString) {
        const String longText(kLongText, 'a');
        const String longKey(kLongText, 'k');
        _text = longText;
        _key = PoolString::Intern(StringView(longKey));
        Settle();

        ASSERT_NO_FATAL_FAILURE(TypeInto("text##", "z"));
        EXPECT_EQ(_text, longText + "z");

        // From one field straight into another, down and back up. A `PoolString` takes its text when the field is left
        ASSERT_NO_FATAL_FAILURE(TypeInto("key##", "z"));
        EXPECT_EQ(_key.ToStringView(), StringView(longKey));
        EXPECT_EQ(_text, longText + "z");
        ASSERT_NO_FATAL_FAILURE(TypeInto("text##", "y"));
        EXPECT_EQ(_text, longText + "zy");
        EXPECT_EQ(_key.ToStringView(), StringView(longKey + "z"));
    }

    TEST_F(InspectorValueFieldTest, ADragOfTheNameOfAWideNumberKeepsItsLowDigits) {
        ASSERT_NO_FATAL_FAILURE(DragRight(Find("hash##label_")));

        // An integer drag moves by one per pixel
        EXPECT_EQ(_hash, kWideNumber + static_cast<uint64_t>(kDragPixels));
    }

    TEST_F(InspectorValueFieldTest, ADragOfAWideNumbersFieldKeepsItsLowDigits) {
        const ImGuiItemRecord* name = Find("hash##label_");
        ASSERT_NE(name, nullptr);
        ASSERT_NE(name, _index.Items().data());

        // The field is drawn right before the name that drags it
        ASSERT_NO_FATAL_FAILURE(DragRight(name - 1));

        EXPECT_GT(_hash, kWideNumber);
        EXPECT_LE(_hash, kWideNumber + static_cast<uint64_t>(kDragPixels));
    }

}  // namespace BECore::Tests
