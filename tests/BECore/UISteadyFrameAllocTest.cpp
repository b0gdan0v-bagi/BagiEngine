#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITableColumnComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITooltip.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

// The allocations are counted only in a build with ENGINE_PROFILER_ALLOC (the profile presets); elsewhere the cases end skipped.

namespace BECore::Tests {

    namespace {

        constexpr int kWarmUpFrames = 3;
        constexpr int kMeasuredFrames = 16;

        /// Runs @p frame a few times to fill the caches, then counts the allocations of the next frames on this thread
        template <typename TFrame>
        uint64_t CountSteadyFrameAllocations(TFrame&& frame) {
            for (int warmUp = 0; warmUp < kWarmUpFrames; ++warmUp) {
                frame(warmUp);
            }
            const uint64_t before = AllocTracker::GetThreadCounters().count;
            for (int measured = 0; measured < kMeasuredFrames; ++measured) {
                frame(kWarmUpFrames + measured);
            }
            return AllocTracker::GetThreadCounters().count - before;
        }

        constexpr const char* kDropdownSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIDropdown" name="Pick" x="20" y="20" width="240" height="56" optionHeight="56" color="40,40,70,255">
            <components><component type="UITextComponent" text="Pick one" verticalAlign="Center" wrap="false"/></components>
            <children>
              <element type="UIElement" name="First" color="70,70,100,255">
                <components>
                  <component type="UITextComponent" text="First" align="Center" verticalAlign="Center" wrap="false"/>
                  <component type="UIInputClicker" value="first"/>
                </components>
              </element>
              <element type="UIElement" name="Second" color="70,70,100,255">
                <components>
                  <component type="UITextComponent" text="Second" align="Center" verticalAlign="Center" wrap="false"/>
                  <component type="UIInputClicker" value="second"/>
                </components>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr float kMovingStep = 7.0f;

        constexpr const char* kTooltipSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Icon" x="100" y="100" width="48" height="48" color="30,30,30,255">
            <components>
              <component type="UIInputClicker" action="OpenIcon"/>
              <component type="UITooltipComponent" text="Settings of the game: the sound, the language and the size of everything"/>
            </components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // Every part of the draw list in one screen: nested opacity, an owner of the pointer state with children, a dropdown (opened by the test) and an element with a tooltip
        constexpr const char* kWholeScreenXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Fade" x="300" y="20" width="200" height="120" color="40,40,70,255" opacity="0.5">
            <children>
              <element type="UIElement" name="Inner" x="10" y="10" width="100" height="60" color="70,70,100,255" opacity="0.5"/>
            </children>
          </element>
          <element type="UIElement" name="Owner" x="300" y="200" width="200" height="60" color="40,40,40,255" hoverColor="60,70,80,255">
            <components><component type="UIInputClicker" action="WholeScreenOwner"/></components>
            <children>
              <element type="UIElement" name="Caption" x="0" y="0" width="120" height="60" fontSize="24">
                <components><component type="UITextComponent" text="Owner" align="Center" verticalAlign="Center" wrap="false"/></components>
              </element>
            </children>
          </element>
          <element type="UIDropdown" name="Pick" x="20" y="20" width="240" height="56" optionHeight="56" color="40,40,70,255">
            <components><component type="UITextComponent" text="Pick one" verticalAlign="Center" wrap="false"/></components>
            <children>
              <element type="UIElement" name="First" color="70,70,100,255">
                <components>
                  <component type="UITextComponent" text="First" align="Center" verticalAlign="Center" wrap="false"/>
                  <component type="UIInputClicker" value="first"/>
                </components>
              </element>
            </children>
          </element>
          <element type="UIElement" name="Icon" x="20" y="400" width="48" height="48" color="30,30,30,255">
            <components>
              <component type="UIInputClicker" action="OpenIcon"/>
              <component type="UITooltipComponent" text="Settings of the game: the sound, the language and the size of everything"/>
            </components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // A field with a value of its variable, with a selection when edited, and a field that shows a placeholder with a variable in it
        constexpr const char* kTextFieldXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Name" x="20" y="20" width="240" height="48" color="30,30,30,255" cornerRadius="8">
            <components><component type="UITextFieldComponent" bind="steadyName"/></components>
          </element>
          <element type="UIElement" name="Hint" x="20" y="100" width="240" height="48" color="30,30,30,255">
            <components><component type="UITextFieldComponent" placeholder="Room of {steadyName}"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // A page longer than its box with a list in it that is wider than the page
        constexpr const char* kWindowsXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIWindowLayer" name="Windows" anchor="Stretch">
            <children>
              <element type="UIPanel" name="steadyShop" anchor="Center" width="400" height="300" color="40,40,70,255">
                <components><component type="UITransitionComponent" duration="0.2"/></components>
              </element>
              <element type="UIPanel" name="steadyReward" anchor="Center" width="300" height="200" color="70,40,40,255">
                <children>
                  <element type="UIElement" name="Name" x="20" y="20" width="200" height="48">
                    <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="steadyName"/></components>
                  </element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kScrollXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIScrollView" name="Page" x="20" y="20" width="240" height="200" layout="Stack" direction="Vertical" color="20,20,20,255">
            <children>
              <element type="UIScrollView" name="List" width="240" height="80" scrollAxis="Horizontal" layout="Stack" direction="Horizontal">
                <children>
                  <element type="UIElement" name="CardA" width="200" height="80" color="70,70,100,255">
                    <components><component type="UITextComponent" text="A card" align="Center" verticalAlign="Center" wrap="false"/></components>
                  </element>
                  <element type="UIElement" name="CardB" width="200" height="80" color="100,70,70,255">
                    <components><component type="UIInputClicker" action="ScrollCard"/></components>
                  </element>
                </children>
              </element>
              <element type="UIElement" name="Tail" width="240" height="400" color="70,100,70,255"/>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // A tab bar with its pages, a badge of each kind and a counter on the shown page
        constexpr const char* kMetaXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UISegmented" name="Bar" bind="steadyTab" x="20" y="20" width="300" height="56" direction="Horizontal">
            <children>
              <element type="UIElement" name="TabHeroes" flex="1" height="56" color="70,70,100,255">
                <components><component type="UIInputClicker" action="SteadyTab" value="heroes"/><component type="UIBadgeComponent" bind="steadyBadge"/></components>
              </element>
              <element type="UIElement" name="TabShop" flex="1" height="56" color="70,70,100,255">
                <components><component type="UIInputClicker" action="SteadyTab" value="shop"/><component type="UIBadgeComponent" bind="steadyBadge.shop" kind="Count"/></components>
              </element>
            </children>
          </element>
          <element type="UIPages" name="Pages" bind="steadyTab" x="20" y="100" width="400" height="200">
            <children>
              <element type="UIElement" name="heroes" x="0" y="0" width="400" height="200"/>
              <element type="UIElement" name="shop" x="0" y="0" width="400" height="200">
                <children>
                  <element type="UIElement" name="Gold" x="10" y="10" width="300" height="40">
                    <components><component type="UITextComponent" text="0"/><component type="UICounterComponent" bind="steadyGold" duration="60"/></components>
                  </element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr double kScrollFrame = 1.0 / 64.0;  // a binary fraction
        constexpr int kScrollSteps = 4;
        constexpr double kFrameStep = 0.125;  // a binary fraction; kHoverDelay passes in a few frames

    }  // namespace

    namespace {

        constexpr const char* kListSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIListView" name="Items" x="10" y="10" width="200" height="300" spacing="4" padding="4" scrollBar="Auto">
            <children>
              <element type="UIElement" height="40" color="40,40,70,255" hoverColor="60,60,90,255" stateDuration="0.1">
                <components><component type="UIInputClicker" action="SteadyItem"/></components>
                <children>
                  <element type="UIElement" x="0" y="0" width="120" height="40"><components><component type="UITextComponent" text="0" wrap="false"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kVariableListSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIListView" name="Items" bind="crowd" x="10" y="10" width="200" height="300">
            <children>
              <element type="UIElement" height="40" color="40,40,70,255">
                <components>
                  <component type="UIInputClicker" action="SteadyRow-$index" value="$index"/>
                  <component type="UIBadgeComponent" bind=".news" kind="Count"/>
                </components>
                <children>
                  <element type="UIElement" x="0" y="0" width="120" height="30"><components><component type="UITextComponent" text="{.name} {$index}" wrap="false"/></components></element>
                  <element type="UIProgressBar" bind=".health" maxValue="100" x="0" y="30" width="100" height="10"/>
                  <element type="UIElement" x="120" y="0" width="60" height="30">
                    <components><component type="UITextComponent" text="0"/><component type="UICounterComponent" bind=".gold"/></components>
                  </element>
                  <element type="UIElement" x="180" y="0" width="20" height="20"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kStatesListSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <variants><variant when="state:hinted"><overrides><set element="Cell" color="200,0,0,255"/></overrides></variant></variants>
        <elements>
          <element type="UIListView" name="Items" bind="flock" x="10" y="10" width="200" height="300">
            <children>
              <element type="UIElement" name="Cell" height="40" color="40,40,70,255">
                <components><component type="UIStatesComponent" bind="hinted:.hinted"/></components>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kTreeSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITreeView" name="Items" bind="woods" x="10" y="10" width="200" height="300" scrollBar="Auto">
            <children>
              <element type="UIElement" height="40" color="40,40,70,255">
                <components><component type="UIInputClicker" action="SteadyNode-$index"/></components>
                <children>
                  <element type="UIElement" x="0" y="0" width="120" height="40"><components><component type="UITextComponent" text="{.name}" wrap="false"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // Columns wider than the table over rows of variables' count: both views of it have somewhere to go
        constexpr const char* kTableSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITable" name="Items" sortBind="steadySort" selectionBind="steadyRow" x="10" y="10" width="200" height="300" spacing="4">
            <children>
              <element type="UIElement" height="30" spacing="2">
                <children>
                  <element type="UIElement" name="first" width="150"><components><component type="UITextComponent" text="First" wrap="false"/><component type="UITableColumnComponent" sortKey="first"/></components></element>
                  <element type="UIElement" name="second" width="150"/>
                </children>
              </element>
              <element type="UIElement" height="40" color="40,40,70,255" hoverColor="60,60,90,255" selectedColor="80,110,180,255">
                <components><component type="UIInputClicker" action="SteadyRow"/></components>
                <children>
                  <element type="UIElement"><components><component type="UITextComponent" text="0" wrap="false"/></components></element>
                  <element type="UIElement" color="20,20,20,255"/>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// Writes the index, at a fixed width, into the string the element already has
        class NumberSource : public UIListSource {
        public:
            [[nodiscard]] uint32_t GetCount() const override {
                return 1000;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t index, UIElement& item) override {
                String& text = item.children.front()->GetComponent<UITextComponent>()->text;
                text.clear();
                FormatTo(eastl::back_inserter(text), "{:04}", index);
            }
        };

        /// 100 groups of 99 leaves; writes the key into the string the element already has
        class ForestSource : public UITreeSource {
        public:
            static constexpr uint32_t kGroups = 100;
            static constexpr uint32_t kLeaves = 99;

            ForestSource() {
                for (uint32_t group = 0; group < kGroups; ++group) {
                    const String key = Format("{:03}", group);
                    _groups.push_back(PoolString::Intern(StringView(key)));
                    Vector<PoolString>& leaves = _leaves[_groups.back()];
                    for (uint32_t leaf = 0; leaf < kLeaves; ++leaf) {
                        const String name = Format("{:03}.{:02}", group, leaf);
                        leaves.push_back(PoolString::Intern(StringView(name)));
                    }
                }
            }
            [[nodiscard]] PoolString GetGroup(uint32_t index) const {
                return _groups[index];
            }

            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                return node.Empty() ? kGroups : (HasChildren(node) ? kLeaves : 0);
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override {
                return node.Empty() ? _groups[index] : _leaves.find(node)->second[index];
            }
            [[nodiscard]] bool HasChildren(PoolString node) const override {
                return _leaves.find(node) != _leaves.end();
            }
            [[nodiscard]] PoolString GetParent(PoolString /*node*/) const override {
                return {};
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(PoolString node, UIElement& row) override {
                String& text = row.children.front()->GetComponent<UITextComponent>()->text;
                text.clear();
                FormatTo(eastl::back_inserter(text), "{:>8}", node.ToStringView());
            }

        private:
            Vector<PoolString> _groups;
            HashMap<PoolString, Vector<PoolString>> _leaves;
        };

    }  // namespace

    namespace {

        constexpr const char* kStatesSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Card" x="10" y="10" width="300" height="100" color="40,40,70,255" stateDuration="0.1">
            <components><component type="UIStatesComponent" bind="low:timer.low"/></components>
            <children>
              <element type="UIElement" name="Title" x="0" y="0" width="200" height="60" fontSize="24">
                <components><component type="UITextComponent" text="Card" wrap="false"/></components>
              </element>
              <element type="UIElement" name="Entry" x="0" y="60" width="200" height="40" fontSize="20">
                <components><component type="UITextFieldComponent" placeholder="Name"/></components>
              </element>
            </children>
          </element>
          <element type="UIDropdown" name="Pick" x="20" y="200" width="240" height="56" color="40,40,70,255" stateDuration="0.1">
            <components><component type="UITextComponent" text="Pick one" verticalAlign="Center" wrap="false"/></components>
          </element>
        </elements>
        <variants>
          <variant when="state:hinted"><overrides>
            <set element="Card" color="90,90,120,255" opacity="0.5"/>
            <set element="Title" textColor="200,200,0,255"/>
            <set element="Entry" textColor="200,200,0,255"/>
            <set element="Pick" textColor="200,200,0,255"/>
          </overrides></variant>
          <variant when="state:low"><overrides><set element="Card" borderColor="200,0,0,255" borderWidth="2"/></overrides></variant>
        </variants>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UISteadyFrameAllocTest : public UISceneFixture {};

    TEST_F(UISteadyFrameAllocTest, AScreenWithStatesAllocatesNothingInASteadyFrame) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kStatesSceneXml));
        Draw();
        CoreManager::GetUIVars().Set("timer.low"_intern, true);
        CoreManager::GetUIVars().Set("unrelated"_intern, "0");
        El("Card").SetState("hinted"_intern, true);
        El("Pick").SetState("hinted"_intern, true);
        for (double passed = 0.0; passed <= 0.2; passed += kFrameStep) {
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        }
        const size_t shown = _renderer->calls.size();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int frame) {
            // The canvas looks at the states again, finds them as they were and lays nothing out
            CoreManager::GetUIVars().Set("unrelated"_intern, frame % 2 == 0 ? "1" : "2");
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        });

        EXPECT_EQ(_renderer->calls.size(), shown);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, AnOpenDropdownAllocatesNothingInASteadyFrame) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kDropdownSceneXml));
        ASSERT_TRUE(_canvas);
        Draw();
        UIDropdown& dropdown = Get<UIDropdown>("Pick");
        const float headerX = dropdown.rect.x + dropdown.rect.w * 0.5f;
        const float headerY = dropdown.rect.y + dropdown.rect.h * 0.5f;
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(headerX, headerY, true)));
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonUp(Button(headerX, headerY, false)));
        Draw();
        ASSERT_TRUE(dropdown.IsPopupOpen());

        const uint64_t allocations = CountSteadyFrameAllocations([&](int frame) {
            _renderer->ClearCalls();
            _manager->DrawAll();
            UIElement* hit = _canvas->GetLayout().HitTest(headerX + kMovingStep * static_cast<float>(frame % 8), headerY + 2.0f * dropdown.rect.h);
            EXPECT_NE(hit, nullptr);
            _manager->UpdateAll();
        });

        EXPECT_TRUE(dropdown.IsPopupOpen());
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, AVisibleTooltipAllocatesNothingInASteadyFrame) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTooltipSceneXml));
        ASSERT_TRUE(_canvas);
        Draw();
        const UIElement& icon = El("Icon");
        const float x = icon.rect.x + icon.rect.w * 0.5f;
        const float y = icon.rect.y + icon.rect.h * 0.5f;
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseMotion(Motion(x, y)));
        for (double passed = 0.0; passed <= UITooltip::kHoverDelay + kFrameStep; passed += kFrameStep) {
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        }
        const size_t shown = _renderer->calls.size();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        });

        EXPECT_GT(shown, 2u) << "the plate and its glyphs are drawn over the icon";
        EXPECT_EQ(_renderer->calls.size(), shown);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, EveryPartOfTheDrawListAllocatesNothingInASteadyFrame) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kWholeScreenXml));
        ASSERT_TRUE(_canvas);
        Draw();
        UIDropdown& dropdown = Get<UIDropdown>("Pick");
        const float headerX = dropdown.rect.x + dropdown.rect.w * 0.5f;
        const float headerY = dropdown.rect.y + dropdown.rect.h * 0.5f;
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(headerX, headerY, true)));
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonUp(Button(headerX, headerY, false)));
        Draw();
        ASSERT_TRUE(dropdown.IsPopupOpen());
        const size_t withoutTooltip = _renderer->calls.size();
        const UIElement& icon = El("Icon");
        ASSERT_TRUE(CoreManager::GetUIInput().DispatchMouseMotion(Motion(icon.rect.x + icon.rect.w * 0.5f, icon.rect.y + icon.rect.h * 0.5f)));
        for (double passed = 0.0; passed <= UITooltip::kHoverDelay + kFrameStep; passed += kFrameStep) {
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        }
        const size_t shown = _renderer->calls.size();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            CoreManager::GetTime().Advance(kFrameStep);
            Draw();
        });

        EXPECT_GT(shown, withoutTooltip) << "the tooltip plate is drawn over the open list";
        EXPECT_TRUE(dropdown.IsPopupOpen());
        EXPECT_EQ(_renderer->calls.size(), shown);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, TwoOpenWindowsAndAFieldInTheTopOneAllocateNothingInASteadyFrame) {
        CoreManager::GetTime().Reset();
        UIWindows& windows = CoreManager::GetUIWindows();
        windows.Clear();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kWindowsXml));
        ASSERT_TRUE(_canvas);
        windows.Open("steadyShop"_intern);
        windows.Open("steadyReward"_intern);
        UITextInput& text = CoreManager::GetUIInput().GetTextInput();
        const auto frame = [&](int) {
            CoreManager::GetTime().Advance(kFrameStep);
            text.Update();
            Draw();
            FrameArena::Advance();
        };
        frame(0);
        const UIElement& name = El("Name");
        const float x = name.rect.x + name.rect.w * 0.5f;
        const float y = name.rect.y + name.rect.h * 0.5f;
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));

        const uint64_t allocations = CountSteadyFrameAllocations(frame);

        EXPECT_TRUE(text.HasFocus());
        EXPECT_FALSE(El("steadyShop").rect.IsEmpty());
        EXPECT_FALSE(El("steadyReward").rect.IsEmpty());
        text.Blur();
        windows.Clear();
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ATextFieldAllocatesNothingInASteadyFrameRestingOrEdited) {
        CoreManager::GetTime().Reset();
        CoreManager::GetUIVars().Set("steadyName"_intern, "A name that is longer than its field is wide");
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTextFieldXml));
        ASSERT_TRUE(_canvas);
        UITextInput& text = CoreManager::GetUIInput().GetTextInput();
        const auto frame = [&](int) {
            CoreManager::GetTime().Advance(kFrameStep);  // the caret goes on and off within the measured frames
            text.Update();
            Draw();
            FrameArena::Advance();
        };

        const uint64_t resting = CountSteadyFrameAllocations(frame);
        const size_t drawnResting = _renderer->calls.size();
        const UIElement& name = El("Name");
        const float x = name.rect.x + name.rect.w * 0.5f;
        const float y = name.rect.y + name.rect.h * 0.5f;
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        ASSERT_TRUE(text.DispatchKeyDown(SDLK_END, SDL_KMOD_LSHIFT, false));
        const uint64_t edited = CountSteadyFrameAllocations(frame);

        EXPECT_TRUE(text.HasFocus());
        EXPECT_GT(_renderer->calls.size(), drawnResting) << "the frame and the selection are drawn";
        text.Blur();
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(resting, 0u);
            EXPECT_EQ(edited, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ScrollViewsAllocateNothingInASteadyFrameAlsoWhileTheirOffsetsChange) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kScrollXml));
        ASSERT_TRUE(_canvas);
        Draw();
        UIScrollView& page = Get<UIScrollView>("Page");
        UIScrollView& list = Get<UIScrollView>("List");
        const UIElement& card = El("CardB");

        const uint64_t allocations = CountSteadyFrameAllocations([&](int frame) {
            const float offset = kMovingStep * static_cast<float>(frame % 8);
            page.ScrollTo(offset);
            list.ScrollTo(offset);
            Draw();
            (void)_canvas->GetLayout().HitTest(page.rect.x + 1.0f, page.rect.y + 1.0f);
            (void)_canvas->GetLayout().VisibleRect(card);
        });

        EXPECT_GT(page.GetOffset(), 0.0f);
        EXPECT_GT(list.GetOffset(), 0.0f);
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, DragFlingAndWheelFramesOfAScrollViewAllocateNothing) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kScrollXml));
        ASSERT_TRUE(_canvas);
        Draw();
        UIScrollView& page = Get<UIScrollView>("Page");
        UIScrollView& list = Get<UIScrollView>("List");
        UIInput& input = CoreManager::GetUIInput();

        const auto frames = [this](int count) {
            for (int i = 0; i < count; ++i) {
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();  // the thumb of a bar is a box mesh on the frame arena, which a real frame resets after the present
            }
        };
        const auto swipe = [&](Vec2 from, Vec2 step) {
            input.DispatchMouseButtonDown(Button(from.x, from.y, true));
            Vec2 at = from;
            for (int i = 0; i < kScrollSteps; ++i) {
                at = {at.x + step.x, at.y + step.y};
                input.DispatchMouseMotion(Motion(at.x, at.y, SDL_BUTTON_LMASK));
                frames(1);
            }
            input.DispatchMouseButtonUp(Button(at.x, at.y, false));
            frames(kScrollSteps);
        };
        float flung = 0.0f;
        float wheeled = 0.0f;
        float dragged = 0.0f;
        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            page.ScrollTo(0.0f);
            list.ScrollTo(0.0f);
            swipe({120.0f, 180.0f}, {0.0f, -20.0f});  // the page
            flung = page.GetOffset();
            page.ScrollTo(0.0f);
            swipe({180.0f, 60.0f}, {-20.0f, 0.0f});  // the list in it, pressed on a button
            SDL_MouseWheelEvent wheel{};
            wheel.type = SDL_EVENT_MOUSE_WHEEL;
            wheel.mouse_x = 120.0f;
            wheel.mouse_y = 180.0f;
            wheel.y = -1.0f;
            input.DispatchMouseWheel(wheel);
            frames(kScrollSteps);
            wheeled = page.GetOffset();
            swipe({250.0f, 40.0f}, {0.0f, 10.0f});  // the thumb of the page, shown after the wheel
            dragged = page.GetOffset();
        });

        EXPECT_GT(flung, 0.0f);
        EXPECT_GT(wheeled, 0.0f);
        EXPECT_GT(dragged, wheeled);
        EXPECT_GT(list.GetOffset(), 0.0f);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, DragFlingAndWheelFramesOfAListOfAThousandItemsAllocateNothing) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kListSceneXml));
        ASSERT_TRUE(_canvas);
        UIListView& list = Get<UIListView>("Items");
        list.SetSource(New<NumberSource>());
        Draw();
        UIInput& input = CoreManager::GetUIInput();

        const auto frames = [this](int count) {
            for (int i = 0; i < count; ++i) {
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();
            }
        };
        float flung = 0.0f;
        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            list.ScrollTo(0.0f);
            input.DispatchMouseButtonDown(Button(100.0f, 250.0f, true));
            for (int i = 1; i <= kScrollSteps; ++i) {
                input.DispatchMouseMotion(Motion(100.0f, 250.0f - 30.0f * static_cast<float>(i), SDL_BUTTON_LMASK));
                frames(1);
            }
            input.DispatchMouseButtonUp(Button(100.0f, 250.0f - 30.0f * static_cast<float>(kScrollSteps), false));
            frames(kScrollSteps);
            flung = list.GetOffset();
            SDL_MouseWheelEvent wheel{};
            wheel.type = SDL_EVENT_MOUSE_WHEEL;
            wheel.mouse_x = 100.0f;
            wheel.mouse_y = 100.0f;
            wheel.y = -3.0f;
            input.DispatchMouseWheel(wheel);
            frames(kScrollSteps);
            list.ScrollTo(20000.0f);
            frames(2);
        });

        EXPECT_GT(flung, 0.0f);
        EXPECT_GT(list.GetFirstShown(), 100u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, DragAndWheelFramesOfATableAllocateNothingOnEitherAxis) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTableSceneXml));
        ASSERT_TRUE(_canvas);
        UITable& table = Get<UITable>("Items");
        table.SetSource(New<NumberSource>());
        CoreManager::GetUIVars().Set("steadySort"_intern, "first");
        CoreManager::GetUIVars().Set("steadyRow"_intern, 1);
        Draw();
        UIListView& rows = Require(table.GetShownChildren()[1]->AsListView());
        UIInput& input = CoreManager::GetUIInput();
        const UIElement& sorted = *table.GetShownChildren()[0]->GetShownChildren()[0];
        EXPECT_TRUE(sorted.selected);
        EXPECT_TRUE(rows.GetShownChildren()[1]->selected);
        const float authored = table.GetColumnWidth("first"_intern);

        const auto frames = [this](int count) {
            for (int i = 0; i < count; ++i) {
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();
            }
        };
        const auto drag = [&](Vec2 from, Vec2 step) {
            input.DispatchMouseButtonDown(Button(from.x, from.y, true));
            Vec2 at = from;
            for (int i = 1; i <= kScrollSteps; ++i) {
                at = {from.x + step.x * static_cast<float>(i), from.y + step.y * static_cast<float>(i)};
                input.DispatchMouseMotion(Motion(at.x, at.y, SDL_BUTTON_LMASK));
                frames(1);
            }
            input.DispatchMouseButtonUp(Button(at.x, at.y, false));
            frames(kScrollSteps);
        };
        constexpr Vec2 onTheRows{150.0f, 200.0f};
        float across = 0.0f;
        float down = 0.0f;
        float resized = 0.0f;
        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            table.ResetColumnWidth("first"_intern);
            table.ScrollTo(0.0f);
            rows.ScrollTo(0.0f);
            frames(1);
            drag({sorted.rect.x + sorted.rect.w - UITableColumnComponent::kResizeStripWidth * 0.5f, sorted.rect.y + sorted.rect.h * 0.5f}, {-5.0f, 0.0f});
            resized = table.GetColumnWidth("first"_intern);
            drag(onTheRows, {-10.0f, 0.0f});
            across = table.GetOffset();
            drag(onTheRows, {0.0f, -30.0f});
            down = rows.GetOffset();
            input.DispatchMouseWheel(WheelTurn(100.0f, 200.0f, -1.0f, -3.0f));
            frames(kScrollSteps);
            table.ScrollToItem(500);
            frames(2);
        });

        EXPECT_GT(resized, 0.0f);
        EXPECT_LT(resized, authored);
        EXPECT_GT(across, 0.0f);
        EXPECT_GT(down, 0.0f);
        EXPECT_EQ(rows.GetFirstShown(), 500u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ScrollingAListOfAThousandItemsOfVariablesAllocatesNothing) {
        CoreManager::GetTime().Reset();
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("crowd"_intern, 1000);
        for (int i = 0; i < 1000; ++i) {
            const auto set = [&](StringView field, int value) {
                const String name = Format("crowd.{}.{}", i, field);
                variables.Set(PoolString::Intern(StringView(name)), value);
            };
            set("name", i);
            set("health", i % 100);
            set("gold", i);
            set("news", 1 + i % 3);
        }
        ASSERT_NO_FATAL_FAILURE(LoadScene(kVariableListSceneXml));
        ASSERT_TRUE(_canvas);
        UIListView& list = Get<UIListView>("Items");
        Draw();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            // Short steps turn the pool, long ones recycle every element of it
            for (const float offset : {0.0f, 40.0f, 120.0f, 80.0f, 20000.0f, 39700.0f, 500.0f}) {
                list.ScrollTo(offset);
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();
            }
        });

        EXPECT_EQ(list.GetFirstShown(), 12u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ScrollingAListWithStatesOfItsItemsAllocatesNothing) {
        CoreManager::GetTime().Reset();
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("flock"_intern, 1000);
        variables.Set("unrelated"_intern, "0");
        for (int i = 0; i < 1000; i += 3) {
            const String name = Format("flock.{}.hinted", i);
            variables.Set(PoolString::Intern(StringView(name)), true);
        }
        ASSERT_NO_FATAL_FAILURE(LoadScene(kStatesListSceneXml));
        UIListView& list = Get<UIListView>("Items");
        Draw();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int frame) {
            // The list looks at the states of its items again, then turns and recycles its pool
            variables.Set("unrelated"_intern, frame % 2 == 0 ? "1" : "2");
            Draw();
            for (const float offset : {0.0f, 40.0f, 120.0f, 20000.0f, 500.0f}) {
                list.ScrollTo(offset);
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();
            }
        });

        EXPECT_EQ(list.GetFirstShown(), 12u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ScrollingATreeOfTenThousandNodesAndExpandingANodeAgainAllocateNothing) {
        CoreManager::GetTime().Reset();
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTreeSceneXml));
        ASSERT_TRUE(_canvas);
        UITreeView& tree = Get<UITreeView>("Items");
        const auto source = New<ForestSource>();
        tree.SetTreeSource(source);
        for (uint32_t group = 0; group < ForestSource::kGroups; ++group) {
            tree.SetExpanded(source->GetGroup(group), true);
        }
        Draw();
        ASSERT_EQ(tree.GetRows().size(), 10000u);

        const auto frame = [this] {
            CoreManager::GetTime().Advance(kScrollFrame);
            Draw();
            FrameArena::Advance();
        };
        const PoolString near = source->GetGroup(1);
        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            for (const float offset : {0.0f, 40.0f, 120.0f, 80.0f, 200000.0f, 390000.0f, 4000.0f}) {
                tree.ScrollTo(offset);
                frame();
            }
            tree.SetExpanded(near, false);
            frame();
            tree.SetExpanded(near, true);
            frame();
        });

        EXPECT_EQ(tree.GetFirstShown(), 100u);
        EXPECT_EQ(tree.GetRows().size(), 10000u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, ScrollingATreeOfVariablesAllocatesNothing) {
        CoreManager::GetTime().Reset();
        UIVars& variables = CoreManager::GetUIVars();
        constexpr int kRoots = 200;
        variables.Set("woods"_intern, kRoots);
        for (int i = 0; i < kRoots; ++i) {
            const String name = Format("woods.{}.name", i);
            variables.Set(PoolString::Intern(StringView(name)), i);
        }
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTreeSceneXml));
        ASSERT_TRUE(_canvas);
        UITreeView& tree = Get<UITreeView>("Items");
        Draw();

        const uint64_t allocations = CountSteadyFrameAllocations([&](int) {
            for (const float offset : {0.0f, 40.0f, 120.0f, 80.0f, 7700.0f, 500.0f}) {
                tree.ScrollTo(offset);
                CoreManager::GetTime().Advance(kScrollFrame);
                Draw();
                FrameArena::Advance();
            }
        });

        EXPECT_EQ(tree.GetFirstShown(), 12u);
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(allocations, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(UISteadyFrameAllocTest, TabPagesBadgesAndACounterAllocateNothingInASteadyFrameAtRestOrRolling) {
        CoreManager::GetTime().Reset();
        UIVars& vars = CoreManager::GetUIVars();
        vars.Set("steadyTab"_intern, "shop");
        vars.Set("steadyBadge.shop.sword"_intern, 7);
        vars.Set("steadyGold"_intern, 1000000);
        ASSERT_NO_FATAL_FAILURE(LoadScene(kMetaXml));
        ASSERT_TRUE(_canvas);
        const auto frame = [&](int) {
            CoreManager::GetTime().Advance(kScrollFrame);
            _manager->UpdateAll();
            Draw();
            FrameArena::Advance();  // a badge is a box mesh on the frame arena
        };

        const uint64_t resting = CountSteadyFrameAllocations(frame);
        vars.Set("steadyGold"_intern, 2000000);  // as many digits all the way, so no text buffer grows
        const uint64_t rolling = CountSteadyFrameAllocations(frame);

        EXPECT_TRUE(El("heroes").rect.IsEmpty()) << "the shown page is the shop";
        EXPECT_TRUE(ComponentOf<UICounterComponent>("Gold").IsRolling());
        CoreManager::GetTime().Reset();
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(resting, 0u);
            EXPECT_EQ(rolling, 0u);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

}  // namespace BECore::Tests
