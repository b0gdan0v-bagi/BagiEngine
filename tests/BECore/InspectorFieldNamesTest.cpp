// The form of the Scene Editor's inspector: inside ScopedNamesOnLeft a field's name stands in a column on the left of its value, in an ImGui context
// with no backend.

#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        /// A docked column, where a name after its value would be cut off
        constexpr ImVec2 kWindowSize{315.0f, 880.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        /// Longer than the delay of a tooltip at kFrameSeconds a frame
        constexpr int kTooltipFrames = 60;
        constexpr float kDragPixels = 40.0f;
        constexpr StringView kLongName = "secondsBeforeTheNextWaveOfEnemiesArrives";
        constexpr StringView kHelp = "How long the calm lasts";

        size_t CountOf(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part); at != StringView::npos; at = text.find(part, at + part.size())) {
                ++count;
            }
            return count;
        }

        class InspectorFieldNamesTest : public ::testing::Test {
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
            }

            void TearDown() override {
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            /// One frame with what `_draw` draws with the names on the left; with @p log the text of the frame goes into `_text`
            void Frame(bool log = false) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                ImGui::Begin("Inspector");
                _right = ImGui::GetCurrentWindow()->WorkRect.Max.x;
                if (log) {
                    ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
                }
                {
                    const ScopedNamesOnLeft namesOnLeft;
                    _draw();
                }
                if (log) {
                    _text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                    ImGui::LogFinish();
                }
                ImGui::End();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// One field of the inspector, as the generated walk visits it
            template <typename T>
            void Field(ImGuiPropertyVisitor& visitor, T& value, StringView name, const FieldAttributes& attributes = {}) {
                PropVisit::VisitField(visitor, attributes, [&] { return PropVisit::Visit(visitor, value, name); });
            }

            [[nodiscard]] const ImGuiItemRecord& Find(StringView part) const {
                const ImGuiItemRecord* found = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (found == nullptr && StringView(item.label).find(part) != StringView::npos) {
                        found = &item;
                    }
                }
                EXPECT_NE(found, nullptr) << "no item " << String(part).c_str();
                return Require(found);
            }

            /// The text of a frame after the pointer rested at @p at long enough for a tooltip
            String TextAt(ImVec2 at) {
                ImGui::GetIO().AddMousePosEvent(at.x, at.y);
                for (int i = 0; i < kTooltipFrames; ++i) {
                    Frame();
                }
                Frame(true);
                return _text;
            }

            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            MoveOnlyFunction<void()> _draw;
            String _text;
            float _right = 0.0f;
        };

    }  // namespace

    TEST_F(InspectorFieldNamesTest, ANameStandsLeftOfItsValueAndEveryValueEndsInsideTheWindow) {
        float speed = 2.0f;
        bool active = false;
        PoolString title = "hello"_intern;
        Vec2 size{1.0f, 2.0f};
        Optional<float> limit = 3.0f;
        _draw = [&] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, speed, "speed");
            Field(visitor, active, "active");
            Field(visitor, title, "title");
            Field(visitor, size, "size");
            Field(visitor, limit, "limit");
        };
        Settle();

        const ImGuiItemRecord& name = Find("speed##label_");
        const ImGuiItemRecord& number = Find("##0");
        EXPECT_LE(name.maxX, number.minX);
        EXPECT_NEAR(name.CenterY(), number.CenterY(), 1.0f);

        const ImGuiItemRecord& box = Find("##active##");
        const ImGuiItemRecord& text = Find("##title##");
        EXPECT_GT(number.minX, kWindowSize.x * 0.25f);
        EXPECT_FLOAT_EQ(box.minX, number.minX);
        EXPECT_FLOAT_EQ(text.minX, number.minX);
        EXPECT_LE(number.maxX, _right);
        EXPECT_LE(box.maxX, _right);
        EXPECT_LE(text.maxX, _right);

        // The parts of a vector share the value column
        const ImGuiItemRecord& x = Find("_x");
        const ImGuiItemRecord& y = Find("_y");
        EXPECT_GE(x.minX, number.minX);
        EXPECT_LE(x.maxX, y.minX);
        EXPECT_LE(y.maxX, _right);

        const ImGuiItemRecord& presence = Find("##present");
        const ImGuiItemRecord& held = Find("limit##label_");
        EXPECT_LE(held.maxX, presence.minX);
        EXPECT_FLOAT_EQ(presence.minX, number.minX);

        const String drawn = TextAt(ImVec2(0.0f, 0.0f));
        for (const StringView field : {"speed", "active", "title", "size", "limit"}) {
            EXPECT_EQ(CountOf(drawn, field), 1u) << String(field).c_str() << " in:\n" << drawn.c_str();
        }
    }

    TEST_F(InspectorFieldNamesTest, ADragOfTheNameStillChangesTheNumber) {
        float speed = 2.0f;
        _draw = [&] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, speed, "speed");
        };
        Settle();

        const ImGuiItemRecord& name = Find("speed##label_");
        const ImVec2 grip(name.CenterX(), name.CenterY());
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(grip.x, grip.y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMousePosEvent(grip.x + kDragPixels, grip.y);
        Frame();
        io.AddMouseButtonEvent(0, false);
        Settle();

        EXPECT_GT(speed, 2.0f);
    }

    TEST_F(InspectorFieldNamesTest, ANameTooLongForItsColumnIsWholeInTheTooltipWithTheFieldsOwnText) {
        float wait = 1.0f;
        bool flag = false;
        const FieldAttributes attributes{.tooltip = kHelp};
        _draw = [&] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, wait, kLongName, attributes);
            Field(visitor, flag, kLongName, attributes);
        };
        Settle();

        const ImGuiItemRecord& number = Find("##0");
        const ImVec2 numberName(number.minX * 0.5f, number.CenterY());
        const ImGuiItemRecord& box = Find("##1");
        const ImVec2 boxName(box.minX * 0.5f, box.CenterY());
        for (const ImVec2 at : {numberName, boxName}) {
            const String drawn = TextAt(at);
            // Both rows draw it, and the tooltip once more
            EXPECT_EQ(CountOf(drawn, kLongName), 3u) << drawn.c_str();
            EXPECT_EQ(CountOf(drawn, kHelp), 1u) << drawn.c_str();
        }
    }

    TEST_F(InspectorFieldNamesTest, TheCustomInspectorsDrawTheirRowsInTheSameColumns) {
        const IntrusivePtr<SpriteRendererComponent> sprite = New<SpriteRendererComponent>();
        const IntrusivePtr<ClickableComponent> clickable = New<ClickableComponent>();
        _draw = [&] {
            ImGui::PushID(0);
            RenderComponentInspector(sprite.Get(), nullptr, nullptr, nullptr, nullptr);
            ImGui::PopID();
            ImGui::PushID(1);
            RenderComponentInspector(clickable.Get(), nullptr, nullptr, nullptr, nullptr);
            ImGui::PopID();
        };
        Settle();

        for (const StringView value : {"##Sprite##sprite_id", "##Texture##sprite_texture", "##srcRect_x", "##srcRect_y", "##srcRect_w", "##srcRect_h", "##new_action"}) {
            SCOPED_TRACE(String(value).c_str());
            const ImGuiItemRecord& item = Find(value);
            EXPECT_GT(item.minX, kWindowSize.x * 0.25f);
            EXPECT_LE(item.maxX, _right);
        }
    }

}  // namespace BECore::Tests
