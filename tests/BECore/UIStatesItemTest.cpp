#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIStatesComponent.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITreeSource.h>
#include <BECore/UI/UITreeView.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kViewSize = 300.0f;
        constexpr float kItem = 50.0f;
        constexpr uint32_t kCount = 100;
        constexpr float kFar = 50.0f * kItem;  // every element of the pool takes another index
        constexpr Color kPlain{40, 80, 120, 255};
        constexpr Color kRed{200, 0, 0, 255};
        constexpr Color kGreen{0, 200, 0, 255};

        UILayoutContext Output() {
            UILayoutContext context;
            context.outputWidth = 800.0f;
            context.outputHeight = 600.0f;
            return context;
        }

        [[nodiscard]] bool Filled(const UIElement& element, const Color& color) {
            return ColorsEqual(element.GetBaseLook().fill, color);
        }

        /// While @p when holds, @p element is painted @p color
        UIVariant Paint(const char* when, const char* element, const Color& color) {
            const auto condition = UIVariantCondition::FromText(when);
            EXPECT_TRUE(condition.has_value()) << when;
            UIElementOverride override;
            override.element = PoolString::Intern(element);
            override.paint.color = color;
            UIVariant variant;
            variant.when = condition.value_or(UIVariantCondition{});
            variant.overrides.push_back(override);
            return variant;
        }

        UIVariant ShowWhenHinted(const char* element) {
            UIVariant variant = Paint("state:hinted", element, kRed);
            variant.overrides.front().visible = true;
            return variant;
        }

        /// Makes @p element a plate of an item with a hidden mark, both of which the state `hinted` changes
        void MakeTemplate(UIElement& element, const char* binding) {
            element.style.rect.height = UILength::Px(kItem);
            element.color = kPlain;
            element.AddComponent<UIStatesComponent>().bind = binding;
            auto mark = element.AddChild("Mark"_intern);
            mark->style.rect.width = UILength::Px(10.0f);
            mark->style.rect.height = UILength::Px(10.0f);
            mark->style.visible = false;
        }

        void Frame(UIElement& element) {
            element.style.rect.width = UILength::Px(kViewSize);
            element.style.rect.height = UILength::Px(kViewSize);
        }

        /// Turns `hinted` on for every third item, as a source that owns the data would
        class HintingSource : public UIListSource {
        public:
            uint32_t binds = 0;
            bool hints = false;

            [[nodiscard]] uint32_t GetCount() const override {
                return kCount;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t index, UIElement& item) override {
                ++binds;
                if (hints) {
                    item.SetState("hinted"_intern, index % 3 == 0);
                }
            }
        };

        class OneRootSource : public UITreeSource {
        public:
            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                return node.Empty() ? 2 : 0;
            }
            [[nodiscard]] PoolString GetChild(PoolString /*node*/, uint32_t index) const override {
                const PoolString roots[] = {"first"_intern, "second"_intern};
                return roots[index];
            }
            [[nodiscard]] bool HasChildren(PoolString /*node*/) const override {
                return false;
            }
            [[nodiscard]] PoolString GetParent(PoolString /*node*/) const override {
                return {};
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(PoolString /*node*/, UIElement& /*row*/) override {}
        };

        class UIStatesItemTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
                _canvas.variants.push_back(Paint("state:hinted", "Item", kRed));
                _canvas.variants.push_back(ShowWhenHinted("Mark"));
            }

            void TearDown() override {
                CoreManager::GetUIVars().Clear();
            }

            /// A list of `kCount` items of the variables `cells`, or of @p source
            void MakeList(const char* binding, IntrusivePtr<UIListSource> source = {}) {
                _list = New<UIListView>();
                _list->name = "Cells"_intern;
                Frame(*_list);
                _canvas.root->children.push_back(_list);
                _template = _list->AddChild("Item"_intern);
                MakeTemplate(*_template, binding);
                if (source) {
                    _list->SetSource(source);
                } else {
                    _list->bind = "cells"_intern;
                    CoreManager::GetUIVars().Set("cells"_intern, static_cast<int>(kCount));
                }
                _canvas.Update(Output());
            }

            /// The element that shows item @p index after the next look of the canvas, with no `Invalidate()`
            [[nodiscard]] UIElement& Item(uint32_t index) {
                _canvas.Update(Output());
                return *_list->GetShownChildren()[index - _list->GetFirstShown()];
            }

            /// Whether @p item shows both the paint and the mark of the state
            [[nodiscard]] static bool Hinted(const UIElement& item) {
                const bool painted = Filled(item, kRed);
                EXPECT_EQ(painted, !item.children.front()->rect.IsEmpty());
                return painted;
            }

            [[nodiscard]] size_t CountHinted() {
                _canvas.Update(Output());
                size_t count = 0;
                for (const auto& item : _list->GetShownChildren()) {
                    count += Hinted(*item) ? 1 : 0;
                }
                return count;
            }

            void Scroll(float offset) {
                _list->ScrollTo(offset);
                _canvas.Update(Output());
            }

            UICanvasLayout _canvas;
            IntrusivePtr<UIListView> _list;
            IntrusivePtr<UIElement> _template;
        };

    }  // namespace

    TEST_F(UIStatesItemTest, AFieldOfTheItemSwitchesTheStateOfThatItemAlone) {
        MakeList("hinted:.hinted");
        EXPECT_EQ(CountHinted(), 0u);
        const uint32_t variantRuns = _canvas.GetVariantRuns();
        const uint64_t drawn = _canvas.GetListRevision();

        CoreManager::GetUIVars().Set("cells.1.hinted"_intern, true);
        EXPECT_TRUE(Hinted(Item(1)));
        EXPECT_EQ(CountHinted(), 1u);
        EXPECT_NE(_canvas.GetListRevision(), drawn);  // the mark is new to the draw list

        CoreManager::GetUIVars().Set("cells.1.hinted"_intern, false);
        EXPECT_EQ(CountHinted(), 0u);
        EXPECT_EQ(_canvas.GetVariantRuns(), variantRuns);
    }

    TEST_F(UIStatesItemTest, ARecycledItemKeepsNothingOfThePreviousOne) {
        MakeList("hinted:.hinted");
        CoreManager::GetUIVars().Set("cells.1.hinted"_intern, true);
        Item(2).SetState("hinted"_intern, true);
        EXPECT_EQ(CountHinted(), 2u);

        Scroll(kFar);
        EXPECT_EQ(CountHinted(), 0u);

        Scroll(0.0f);
        EXPECT_TRUE(Hinted(Item(1)));
        EXPECT_FALSE(Item(2).IsStateOn("hinted"_intern));
        EXPECT_EQ(CountHinted(), 1u);
    }

    TEST_F(UIStatesItemTest, AStateTurnedOnBeforeAScrollIsNotTakenForSeen) {
        MakeList("hinted:.hinted");
        Item(3).SetState("hinted"_intern, true);
        _list->ScrollTo(kItem);  // binds the item that comes in before the canvas looked at the state

        EXPECT_TRUE(Hinted(Item(3)));
    }

    TEST_F(UIStatesItemTest, AStateOfTheListOrOfTheTemplateHoldsForEveryItem) {
        MakeList("hinted:.hinted");
        const size_t shown = _list->GetShownChildren().size();

        _list->SetState("hinted"_intern, true);
        EXPECT_EQ(CountHinted(), shown);
        _list->SetState("hinted"_intern, false);
        EXPECT_EQ(CountHinted(), 0u);

        _template->SetState("hinted"_intern, true);
        EXPECT_EQ(CountHinted(), shown);
    }

    TEST_F(UIStatesItemTest, ALaterSizeVariantWinsOverTheStateOfAnItem) {
        _canvas.variants.push_back(Paint("orientation:landscape", "Item", kGreen));
        MakeList("hinted:.hinted");

        CoreManager::GetUIVars().Set("cells.1.hinted"_intern, true);
        EXPECT_TRUE(Filled(Item(1), kGreen));
        EXPECT_TRUE(Filled(Item(0), kGreen));

        eastl::swap(_canvas.variants.front(), _canvas.variants.back());
        _canvas.Invalidate();
        EXPECT_TRUE(Filled(Item(1), kRed));
        EXPECT_TRUE(Filled(Item(0), kGreen));
    }

    TEST_F(UIStatesItemTest, ASourceListIsBoundAgainOnlyWhenAStateOfAnItemChanges) {
        auto source = New<HintingSource>();
        MakeList("hinted:puzzle.hinted", source);
        const uint32_t binds = source->binds;

        CoreManager::GetUIVars().Set("unrelated"_intern, true);
        EXPECT_EQ(CountHinted(), 0u);
        EXPECT_EQ(source->binds, binds);

        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, true);
        EXPECT_EQ(CountHinted(), _list->GetShownChildren().size());
    }

    TEST_F(UIStatesItemTest, ASourceTurnsTheStatesOfItsItemsOnAsItBindsThem) {
        auto source = New<HintingSource>();
        source->hints = true;
        MakeList("", source);

        EXPECT_TRUE(Hinted(Item(0)));
        EXPECT_FALSE(Hinted(Item(1)));
        EXPECT_TRUE(Hinted(Item(3)));
    }

    TEST_F(UIStatesItemTest, ARowOfATableAndARowOfATreeShowTheirStates) {
        auto table = New<UITable>();
        table->bind = "scores"_intern;
        Frame(*table);
        _canvas.root->children.push_back(table);
        table->AddChild("Header"_intern)->style.rect.height = UILength::Px(kItem);
        MakeTemplate(*table->AddChild("Item"_intern), "hinted:.hinted");

        auto tree = New<UITreeView>();
        Frame(*tree);
        _canvas.root->children.push_back(tree);
        MakeTemplate(*tree->AddChild("Item"_intern), "hinted:.hinted");
        tree->bind = "assets"_intern;
        tree->SetTreeSource(New<OneRootSource>());

        // A table has no cells here, so its mark is not laid out: the paint says the state
        CoreManager::GetUIVars().Set("scores"_intern, 3);
        _canvas.Update(Output());
        const auto rows = [&table] { return table->GetShownChildren()[1]->GetShownChildren(); };
        ASSERT_EQ(rows().size(), 3u);
        ASSERT_EQ(tree->GetShownChildren().size(), 2u);

        CoreManager::GetUIVars().Set("scores.2.hinted"_intern, true);
        CoreManager::GetUIVars().Set("assets.second.hinted"_intern, true);
        _canvas.Update(Output());

        EXPECT_TRUE(Filled(*rows()[2], kRed));
        EXPECT_TRUE(Filled(*rows()[1], kPlain));
        EXPECT_TRUE(Hinted(*tree->GetShownChildren()[1]));
        EXPECT_FALSE(Hinted(*tree->GetShownChildren()[0]));
    }

}  // namespace BECore::Tests
