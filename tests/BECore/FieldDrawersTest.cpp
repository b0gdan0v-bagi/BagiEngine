// The registry of field drawers (Widgets/FieldDrawers) and what the inspector does around one, in an ImGui context with no backend.

#include <BECore/Control/ControlService.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Math/Color.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{600.0f, 880.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        /// Longer than the delay of a tooltip at kFrameSeconds a frame
        constexpr int kTooltipFrames = 60;
        constexpr size_t kLabelSize = 64;

        /// A compound of the tests: the inspector draws it as a tree node over `level` unless a drawer takes it
        struct Gauge {
            int32_t level = 0;

            bool VisitProperties(IPropertyVisitor& visitor) {
                return visitor.Visit("level", level);
            }
        };

        /// The names the drawers of the tests are registered under
        struct DrawerNames {
            static constexpr StringView kDial = "dial";
            static constexpr StringView kPick = "pick";
        };

        /// A button `<tag> <name>##<id>`; true when it was clicked
        bool TaggedButton(const char* tag, const FieldDrawerContext& context) {
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%s %.*s##%d", tag, static_cast<int>(context.name.size()), context.name.data(), context.id);
            return ImGui::Button(label);
        }

        FieldDrawerFunc<Gauge> GaugeButton(const char* tag) {
            return [tag](const FieldDrawerContext& context, Gauge& gauge) {
                const bool clicked = TaggedButton(tag, context);
                gauge.level += clicked ? 1 : 0;
                return clicked;
            };
        }

        /// The drawer `pick` of a type whose click writes @p written
        template <typename T>
        void RegisterWriter(T written) {
            RegisterFieldDrawer<T>(DrawerNames::kPick, [written](const FieldDrawerContext& context, T& value) {
                const bool clicked = TaggedButton("pick", context);
                if (clicked) {
                    value = written;
                }
                return clicked;
            });
        }

        size_t CountOf(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part); at != StringView::npos; at = text.find(part, at + part.size())) {
                ++count;
            }
            return count;
        }

        class FieldDrawersTest : public ::testing::Test {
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
                // The registry is the process's and a shard runs other cases in it
                UnregisterFieldDrawer<Gauge>();
                UnregisterFieldDrawer<Gauge>(DrawerNames::kDial);
                UnregisterFieldDrawer<Color>();
                UnregisterFieldDrawer<bool>(DrawerNames::kPick);
                UnregisterFieldDrawer<float>(DrawerNames::kPick);
                UnregisterFieldDrawer<uint8_t>(DrawerNames::kPick);
                UnregisterFieldDrawer<PoolString>(DrawerNames::kPick);
                UnregisterFieldDrawer<String>(DrawerNames::kPick);
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            /// One frame with what `_draw` draws; with @p log the text of the frame goes into `_text`
            void Frame(bool log = false) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                ImGui::Begin("Inspector");
                if (log) {
                    ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
                }
                _draw();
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
            void Field(ImGuiPropertyVisitor& visitor, const FieldAttributes& attributes, T& value, StringView name) {
                _changed |= PropVisit::VisitField(visitor, attributes, [&] { return PropVisit::Visit(visitor, value, name); });
            }

            [[nodiscard]] const ImGuiItemRecord* Find(StringView part) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void Click(StringView part) {
                Settle();
                const ImGuiItemRecord* item = Find(part);
                ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Settle();
            }

            /// The text of a frame after the pointer rested on the item long enough for a tooltip
            String TextOver(StringView part) {
                Settle();
                const ImGuiItemRecord& item = Require(Find(part));
                ImGui::GetIO().AddMousePosEvent(item.CenterX(), item.CenterY());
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
            bool _changed = false;
        };

    }  // namespace

    TEST_F(FieldDrawersTest, ATypeDrawerStandsInPlaceOfTheDefaultEditorOfAFieldAndOfAnElement) {
        RegisterFieldDrawer<Gauge>(GaugeButton("type"));
        Gauge gauge;
        Vector<Gauge> gauges(2);
        _draw = [this, &gauge, &gauges] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, gauge, "gauge");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, gauges, "gauges");
        };

        Click("type [1]##");

        EXPECT_TRUE(_changed);
        EXPECT_EQ(At(gauges, 1).level, 1);
        EXPECT_EQ(At(gauges, 0).level, 0);
        EXPECT_EQ(gauge.level, 0);
        EXPECT_NE(Find("type gauge##"), nullptr);
        EXPECT_EQ(Find("level"), nullptr);
    }

    TEST_F(FieldDrawersTest, TheNamedDrawerComesBeforeTheTypesAndTheTypesBeforeTheDefault) {
        RegisterFieldDrawer<Gauge>(GaugeButton("type"));
        RegisterFieldDrawer<Gauge>(DrawerNames::kDial, GaugeButton("named"));
        Gauge dial;
        Gauge other;
        _draw = [this, &dial, &other] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.drawer = DrawerNames::kDial}, dial, "dial");
            Field(visitor, {.drawer = "nobody"}, other, "other");
        };

        Settle();
        EXPECT_NE(Find("named dial##"), nullptr);
        EXPECT_NE(Find("type other##"), nullptr);

        RegisterFieldDrawer<Gauge>(GaugeButton("later"));
        Settle();
        EXPECT_NE(Find("later other##"), nullptr);
        EXPECT_EQ(Find("type other##"), nullptr);

        UnregisterFieldDrawer<Gauge>();
        Settle();
        EXPECT_NE(Find("named dial##"), nullptr);
        // The default editor of a compound: its tree node
        EXPECT_NE(Find("other##"), nullptr);
        EXPECT_EQ(Find("later other##"), nullptr);
    }

    TEST_F(FieldDrawersTest, ARegisteredDrawerStandsInPlaceOfABuiltInOneUntilItIsRemoved) {
        Color color{1, 2, 3, 4};
        _draw = [this, &color] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, color, "color");
        };
        Settle();
        ASSERT_EQ(Find("mine color##"), nullptr);

        RegisterFieldDrawer<Color>([](const FieldDrawerContext& context, Color&) { return TaggedButton("mine", context); });
        Settle();
        EXPECT_NE(Find("mine color##"), nullptr);
        EXPECT_EQ(Find("##X"), nullptr);

        UnregisterFieldDrawer<Color>();
        Settle();
        EXPECT_EQ(Find("mine color##"), nullptr);
        EXPECT_NE(Find("##X"), nullptr);
    }

    TEST_F(FieldDrawersTest, ANamedDrawerServesANumberABoolAndAStringOnlyInAFieldThatNamesIt) {
        const PoolString picked = "picked"_intern;
        RegisterWriter<bool>(true);
        RegisterWriter<float>(2.0f);
        RegisterWriter<uint8_t>(uint8_t{3});
        RegisterWriter<PoolString>(picked);
        RegisterWriter<String>(String("text"));
        bool flag = false;
        float gain = 0.0f;
        uint8_t level = 0;
        PoolString id;
        String title;
        float plain = 0.0f;
        _draw = [&, this] {
            ImGuiPropertyVisitor visitor;
            const FieldAttributes named{.drawer = DrawerNames::kPick};
            Field(visitor, named, flag, "flag");
            Field(visitor, named, gain, "gain");
            Field(visitor, named, level, "level");
            Field(visitor, named, id, "id");
            Field(visitor, named, title, "title");
            Field(visitor, {}, plain, "plain");
        };

        for (const StringView item : {"pick flag##", "pick gain##", "pick level##", "pick id##", "pick title##"}) {
            Click(item);
        }

        EXPECT_TRUE(flag);
        EXPECT_EQ(gain, 2.0f);
        EXPECT_EQ(level, 3);
        EXPECT_EQ(id, picked);
        EXPECT_EQ(title, "text");
        EXPECT_EQ(Find("pick plain##"), nullptr);
        EXPECT_NE(Find("plain##label_"), nullptr) << "the field with no name keeps the number editor";
    }

    TEST_F(FieldDrawersTest, AReadOnlyFieldDisablesItsDrawerAndTheTooltipShowsOverAllOfIt) {
        bool disabled = false;
        String told;
        RegisterFieldDrawer<Gauge>([&disabled, &told](const FieldDrawerContext& context, Gauge& gauge) {
            const bool clicked = TaggedButton("first", context);
            disabled = (ImGui::GetCurrentContext()->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
            told = context.tooltip != nullptr ? context.tooltip : "";
            TaggedButton("second", context);
            gauge.level += clicked ? 1 : 0;
            return clicked;
        });
        Gauge gauge;
        _draw = [this, &gauge] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.tooltip = "how full it is", .readOnly = true}, gauge, "gauge");
        };

        Click("first gauge##");

        EXPECT_TRUE(disabled);
        EXPECT_EQ(gauge.level, 0);
        EXPECT_FALSE(_changed);
        EXPECT_EQ(told, "how full it is");
        // The item that is not the last of the drawer
        EXPECT_EQ(CountOf(TextOver("first gauge##"), "how full it is"), 1u) << _text.c_str();
    }

    TEST_F(FieldDrawersTest, TheInspectorTreatsAnEditOfADrawerAsOneOfItsOwn) {
        RegisterFieldDrawer<Color>([](const FieldDrawerContext& context, Color& color) {
            const bool clicked = TaggedButton("paint", context);
            if (clicked) {
                color.a = 0;
            }
            return clicked;
        });
        const IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
        const StringView type = quad->GetTypeMeta().typeName;
        constexpr uint64_t node = 7;
        ControlService service;
        const IntrusivePtr<ControlClient> agent = service.OpenLocalClient("agent");
        TouchHighlights highlights;
        highlights.Connect(service.Touches());
        service.ReportTouch(agent.Get(), node, type, "color");
        highlights.Update(0.0f);
        _draw = [this, &quad, &highlights, type] {
            const ComponentTouches touches{highlights, node, type};
            _changed |= RenderComponentInspector(quad.Get(), &touches);
        };
        Settle();
        ASSERT_EQ(highlights.FindMark(node, type, "color"), agent.Get());

        Click("paint color##");

        EXPECT_TRUE(_changed);
        EXPECT_EQ(quad->_color.a, 0);
        EXPECT_EQ(highlights.FindMark(node, type, "color"), nullptr);
    }

    TEST_F(FieldDrawersTest, APanelFieldUsesTheSameRegistration) {
        RegisterFieldDrawer<Color>([](const FieldDrawerContext& context, Color& color) {
            const bool clicked = TaggedButton("paint", context);
            if (clicked) {
                color.a = 0;
            }
            return clicked;
        });
        const IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
        PanelDataSources sources;
        const auto handle = sources.Register("probe", [&quad] { return TypedRef::Of(*quad); });
        const PanelLoadResult loaded = LoadPanelAsset(R"(
<PanelAsset id="Paint" title="Paint">
  <elements><element type="PanelField" id="color" bind="probe.color"/></elements>
</PanelAsset>)");
        ASSERT_TRUE(loaded.asset);
        PanelInterpreter interpreter;
        interpreter.Prepare(loaded.asset);
        PanelDrawResult result;
        _draw = [&] { interpreter.Draw(sources, result, nullptr); };

        Click("paint color##");

        EXPECT_EQ(quad->_color.a, 0);
    }

    TEST_F(FieldDrawersTest, ASettledFrameWithDrawersAllocatesNothing) {
        RegisterFieldDrawer<Gauge>(GaugeButton("type"));
        RegisterWriter<float>(2.0f);
        Gauge gauge;
        Vector<Gauge> gauges(2);
        float gain = 0.0f;
        _draw = [&, this] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.tooltip = "how full it is"}, gauge, "gauge");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, gauges, "gauges");
            Field(visitor, {.drawer = DrawerNames::kPick}, gain, "gain");
        };
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
