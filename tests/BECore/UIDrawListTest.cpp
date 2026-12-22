#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIDrawList.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITransitionComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A popup element: its children are not part of the flow, and the list says whether it is open
        class TestPopup : public UIElement {
        public:
            [[nodiscard]] bool HasPopupChildren() const override {
                return true;
            }
            [[nodiscard]] bool IsPopupOpen() const override {
                return open;
            }
            [[nodiscard]] bool OwnsState() const override {
                return true;
            }
            bool open = false;
        };

        IntrusivePtr<UIElement> Add(UIElement& parent, const char* name) {
            auto child = parent.AddChild(PoolString::Intern(name));
            return child;
        }

        IntrusivePtr<TestPopup> AddPopup(UIElement& parent, const char* name) {
            auto popup = New<TestPopup>();
            popup->name = PoolString::Intern(name);
            parent.children.push_back(popup);
            return popup;
        }

        void MakeClicker(UIElement& element) {
            element.AddComponent<UIInputClicker>();
        }

        /// Gives its owner the state look without owning a state, and notes the accent the owner was drawn with
        class AccentProbe : public UIComponent {
        public:
            [[nodiscard]] bool GivesStateLook() const override {
                return true;
            }
            void DrawSelf(IRenderer&, UIElement& owner) override {
                accent = owner.GetStateAccent();
            }
            Color accent;
        };

        /// Fills the rect of its owner with `colour` once the subtree is drawn, and says what was in effect then
        class CoverProbe : public UIComponent {
        public:
            [[nodiscard]] bool DrawsOverSubtree() const override {
                return true;
            }
            void DrawOverSubtree(IRenderer& renderer, UIElement& owner) override {
                renderer.DrawFilledRect(owner.rect.x, owner.rect.y, owner.rect.w, owner.rect.h, colour);
            }
            Color colour;
        };

        void Cover(UIElement& element, const Color& colour) {
            auto probe = New<CoverProbe>();
            probe->colour = colour;
            element.components.push_back(probe);
        }

        /// A box of @p colour at @p rect, as a layout would leave it
        template <typename TElement = UIElement>
        IntrusivePtr<TElement> Box(UIElement& parent, const Rect& rect, const Color& colour) {
            auto box = New<TElement>();
            box->rect = rect;
            box->color = colour;
            parent.children.push_back(box);
            return box;
        }

        constexpr Color kViewColour{1, 0, 0, 255};
        constexpr Color kContentColour{2, 0, 0, 255};
        constexpr Color kAfterColour{3, 0, 0, 255};
        constexpr Color kCoverColour{4, 0, 0, 255};
        constexpr Color kOuterCoverColour{5, 0, 0, 255};

        /// The draw of the box of @p colour, told apart by its red alone: opacity changes the alpha
        const DrawCall& CallOf(const RecordingRenderer& renderer, const Color& colour) {
            for (const DrawCall& call : renderer.calls) {
                if (call.color.r == colour.r) {
                    return call;
                }
            }
            ADD_FAILURE() << "nothing was drawn in that colour";
            static const DrawCall none;
            return none;
        }

        /// The names of the entries in list order
        Vector<String> Names(const UIDrawList& list) {
            Vector<String> names;
            for (const auto& entry : list.Entries()) {
                names.push_back(String(entry.element->name.ToStringView()));
            }
            return names;
        }

        int32_t IndexOf(const UIDrawList& list, const char* name) {
            for (size_t index = 0; index < list.Entries().size(); ++index) {
                if (list.Entries()[index].element->name.ToStringView() == name) {
                    return static_cast<int32_t>(index);
                }
            }
            return -1;
        }

        const UIDrawList::Entry& EntryOf(const UIDrawList& list, const char* name) {
            const int32_t index = IndexOf(list, name);
            EXPECT_GE(index, 0) << name;
            return list.Entries()[static_cast<size_t>(index < 0 ? 0 : index)];
        }

    }  // namespace

    class UIDrawListTest : public ::testing::Test {
    protected:
        IntrusivePtr<UIElement> _root = New<UIElement>();
        UIDrawList _list;
    };

    TEST_F(UIDrawListTest, AnEmptyTreeIsTheRootAlone) {
        _list.Rebuild(*_root);

        ASSERT_EQ(_list.Entries().size(), 1u);
        EXPECT_EQ(_list.Entries()[0].element.Get(), _root.Get());
        EXPECT_EQ(_list.Entries()[0].subtreeEnd, 1u);
        EXPECT_EQ(_list.MainEnd(), 1u);
        EXPECT_EQ(_list.MaxDepth(), 1u);
        EXPECT_TRUE(_list.Sections().empty());
        EXPECT_EQ(_list.OwnerCount(), 0u);
    }

    TEST_F(UIDrawListTest, ElementsComeInPreOrderWithTheEndOfEachSubtree) {
        auto a = Add(*_root, "a");
        Add(*a, "a1");
        auto a2 = Add(*a, "a2");
        Add(*a2, "a2x");
        Add(*_root, "b");
        _list.Rebuild(*_root);

        EXPECT_EQ(Names(_list), (Vector<String>{"", "a", "a1", "a2", "a2x", "b"}));
        EXPECT_EQ(EntryOf(_list, "a").subtreeEnd, 5u);
        EXPECT_EQ(EntryOf(_list, "a1").subtreeEnd, 3u);
        EXPECT_EQ(EntryOf(_list, "a2").subtreeEnd, 5u);
        EXPECT_EQ(EntryOf(_list, "b").subtreeEnd, 6u);
        EXPECT_EQ(_list.Entries()[0].subtreeEnd, 6u);
        EXPECT_EQ(_list.MaxDepth(), 4u);
    }

    TEST_F(UIDrawListTest, AHiddenElementAndItsSubtreeHaveNoEntries) {
        auto hidden = Add(*_root, "hidden");
        hidden->active.visible = false;
        Add(*hidden, "inner");
        auto shown = Add(*_root, "shown");
        auto hiddenChild = Add(*shown, "hiddenChild");
        hiddenChild->active.visible = false;
        Add(*shown, "shownChild");
        _list.Rebuild(*_root);

        EXPECT_EQ(Names(_list), (Vector<String>{"", "shown", "shownChild"}));
        EXPECT_EQ(EntryOf(_list, "shown").subtreeEnd, 3u);
    }

    TEST_F(UIDrawListTest, ATransitionComponentIsCachedAndItsAbsenceIsNull) {
        auto fading = Add(*_root, "fading");
        auto& transition = fading->AddComponent<UITransitionComponent>();
        Add(*_root, "plain");
        _list.Rebuild(*_root);

        EXPECT_EQ(EntryOf(_list, "fading").transition.Get(), &transition);
        EXPECT_EQ(EntryOf(_list, "plain").transition.Get(), nullptr);
    }

    TEST_F(UIDrawListTest, ADescendantIsDrawnInTheStateOfItsNearestOwner) {
        auto outer = Add(*_root, "outer");
        MakeClicker(*outer);
        auto caption = Add(*outer, "caption");
        auto inner = Add(*outer, "inner");
        MakeClicker(*inner);
        Add(*inner, "innerCaption");
        Add(*_root, "free");
        _list.Rebuild(*_root);

        const auto& outerEntry = EntryOf(_list, "outer");
        const auto& innerEntry = EntryOf(_list, "inner");
        EXPECT_EQ(_list.OwnerCount(), 2u);
        EXPECT_EQ(outerEntry.ownSlot, 0);
        EXPECT_EQ(outerEntry.inheritSlot, -1);
        EXPECT_EQ(EntryOf(_list, "caption").ownSlot, -1);
        EXPECT_EQ(EntryOf(_list, "caption").inheritSlot, outerEntry.ownSlot);
        EXPECT_EQ(innerEntry.ownSlot, 1);
        EXPECT_EQ(innerEntry.inheritSlot, outerEntry.ownSlot) << "an owner is itself drawn in the state it was handed, which it ignores";
        EXPECT_EQ(EntryOf(_list, "innerCaption").inheritSlot, innerEntry.ownSlot);
        EXPECT_EQ(EntryOf(_list, "free").inheritSlot, -1);
        EXPECT_EQ(caption->GetComponent<UIInputClicker>(), nullptr);
    }

    TEST_F(UIDrawListTest, ABoxUnderASelectedOwnerHasTheAccentOfItsCaptionOnTheFirstDraw) {
        EngineEnvironment::EnsureCoreServices();
        constexpr Color kAccent{10, 20, 30, 255};
        UIThemes themes;
        themes.SetDefaultTheme("light"_intern);
        themes.Set("light"_intern, "line", kAccent);
        auto owner = Add(*_root, "owner");
        MakeClicker(*owner);
        owner->selected = true;
        auto box = Add(*owner, "box");
        AccentProbe& probe = box->AddComponent<AccentProbe>();
        Add(*box, "caption")->AddComponent<UITextComponent>().textColor = UIColor::FromToken("line"_intern);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;

        _list.Draw(renderer, 0.0, themes);

        EXPECT_PRED2(ColorsEqual, probe.accent, kAccent) << "the caption is drawn after the box that reads its colour";
    }

    TEST_F(UIDrawListTest, TheChildrenOfAPopupAreASectionAfterTheTreeAndStartTheStateAgain) {
        auto owner = Add(*_root, "owner");
        MakeClicker(*owner);
        auto popup = AddPopup(*owner, "popup");
        auto option = Add(*popup, "option");
        Add(*option, "optionText");
        Add(*owner, "after");
        Add(*_root, "later");
        _list.Rebuild(*_root);

        EXPECT_EQ(Names(_list), (Vector<String>{"", "owner", "popup", "after", "later", "option", "optionText"}));
        EXPECT_EQ(_list.MainEnd(), 5u);
        EXPECT_EQ(EntryOf(_list, "popup").subtreeEnd, 3u) << "a popup element is one entry of the main section";
        ASSERT_EQ(_list.Sections().size(), 1u);
        const UIDrawList::PopupSection& section = _list.Sections()[0];
        EXPECT_EQ(section.owner, 2u);
        EXPECT_EQ(section.begin, 5u);
        EXPECT_EQ(section.end, 7u);
        EXPECT_EQ(EntryOf(_list, "option").inheritSlot, -1);
        EXPECT_EQ(EntryOf(_list, "optionText").inheritSlot, -1);
        EXPECT_EQ(EntryOf(_list, "popup").inheritSlot, EntryOf(_list, "owner").ownSlot);
    }

    TEST_F(UIDrawListTest, ADropdownOwnsItsStateAndItsOptionsAreASection) {
        auto dropdown = New<UIDropdown>();
        dropdown->name = "dropdown"_intern;
        _root->children.push_back(dropdown);
        Add(*dropdown, "optionA");
        Add(*dropdown, "optionB");
        _list.Rebuild(*_root);

        EXPECT_EQ(EntryOf(_list, "dropdown").ownSlot, 0);
        ASSERT_EQ(_list.Sections().size(), 1u);
        EXPECT_EQ(_list.Sections()[0].end - _list.Sections()[0].begin, 2u);
        EXPECT_EQ(EntryOf(_list, "optionA").inheritSlot, -1);
    }

    TEST_F(UIDrawListTest, PopupSectionsFollowTheTreeOrderWhetherOpenOrNot) {
        auto first = AddPopup(*_root, "first");
        Add(*first, "firstOption");
        auto group = Add(*_root, "group");
        auto second = AddPopup(*group, "second");
        second->open = true;
        Add(*second, "secondOption");
        _list.Rebuild(*_root);

        ASSERT_EQ(_list.Sections().size(), 2u);
        EXPECT_EQ(_list.Entries()[_list.Sections()[0].owner].element.Get(), first.Get());
        EXPECT_EQ(_list.Entries()[_list.Sections()[1].owner].element.Get(), second.Get());
        EXPECT_EQ(_list.Sections()[0].end, _list.Sections()[1].begin);
        EXPECT_EQ(Names(_list).back(), "secondOption");
    }

    TEST_F(UIDrawListTest, APopupInsideAPopupIsDrawnButHasNoSectionOfItsOwn) {
        auto outer = AddPopup(*_root, "outer");
        auto inner = AddPopup(*outer, "inner");
        Add(*inner, "innerOption");
        _list.Rebuild(*_root);

        EXPECT_EQ(Names(_list), (Vector<String>{"", "outer", "inner"}));
        EXPECT_EQ(_list.Sections().size(), 1u);
    }

    TEST_F(UIDrawListTest, AHiddenPopupHasNoSectionAndHiddenOptionsHaveNoEntry) {
        auto hiddenPopup = AddPopup(*_root, "hiddenPopup");
        hiddenPopup->active.visible = false;
        Add(*hiddenPopup, "lost");
        auto popup = AddPopup(*_root, "popup");
        Add(*popup, "shown");
        auto hiddenOption = Add(*popup, "hiddenOption");
        hiddenOption->active.visible = false;
        _list.Rebuild(*_root);

        ASSERT_EQ(_list.Sections().size(), 1u);
        EXPECT_EQ(Names(_list), (Vector<String>{"", "popup", "shown"}));
        EXPECT_EQ(_list.Sections()[0].end - _list.Sections()[0].begin, 1u);
    }

    TEST_F(UIDrawListTest, ASecondRebuildAfterAnEditGivesTheNewList) {
        auto a = Add(*_root, "a");
        _list.Rebuild(*_root);
        ASSERT_EQ(_list.Entries().size(), 2u);

        Add(*a, "a1");
        Add(*_root, "b");
        a->active.visible = false;
        _list.Rebuild(*_root);

        EXPECT_EQ(Names(_list), (Vector<String>{"", "b"}));
        EXPECT_EQ(_list.MaxDepth(), 2u);
    }

    TEST_F(UIDrawListTest, ARebuildClearsTheInheritedStateOfWhatNothingHandsDownTo) {
        auto owner = Add(*_root, "owner");
        MakeClicker(*owner);
        auto child = Add(*owner, "child");
        _list.Rebuild(*_root);
        const UIStateLook::State hovered{true, false, false, false, false};
        child->SetInheritedState(&hovered, 0.0f);
        ASSERT_TRUE(child->GetVisualState().hovered);

        // The child leaves its owner and the list is made again: it is drawn in no one's state
        _root->children.push_back(child);
        owner->children.clear();
        _list.Rebuild(*_root);

        EXPECT_FALSE(child->GetVisualState().hovered);
    }

    TEST_F(UIDrawListTest, ARebuildOfAnUnchangedTreeAllocatesNothing) {
        for (int group = 0; group < 4; ++group) {
            auto container = Add(*_root, "group");
            MakeClicker(*container);
            for (int item = 0; item < 3; ++item) {
                auto leaf = Add(*container, "leaf");
                leaf->AddComponent<UITransitionComponent>();
            }
            AddPopup(*container, "popup")->AddChild("option"_intern);
        }
        _list.Rebuild(*_root);

        ExpectNoAllocations([&] {
            for (int round = 0; round < 8; ++round) {
                _list.Rebuild(*_root);
            }
        });
    }

    TEST_F(UIDrawListTest, TheContentOfAScrollViewIsCutToItAndWhatFollowsIsNot) {
        EngineEnvironment::EnsureCoreServices();
        auto view = Box<UIScrollView>(*_root, Rect{100.0f, 50.0f, 200.0f, 300.0f}, kViewColour);
        Box(*view, Rect{90.0f, 40.0f, 400.0f, 500.0f}, kContentColour);
        Box(*_root, Rect{0.0f, 0.0f, 10.0f, 10.0f}, kAfterColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        renderer.SetViewTransform({2.0f, 5.0f, 7.0f});
        UIThemes themes;

        _list.Draw(renderer, 0.0, themes);

        EXPECT_FALSE(CallOf(renderer, kViewColour).clip) << "the box of the view is its own";
        const DrawCall& content = CallOf(renderer, kContentColour);
        ASSERT_TRUE(content.clip);
        EXPECT_EQ(*content.clip, (Rect{205.0f, 107.0f, 400.0f, 600.0f})) << "the view in output pixels";
        EXPECT_FALSE(CallOf(renderer, kAfterColour).clip);
        EXPECT_EQ(renderer.GetClipDepth(), 0u);
    }

    TEST_F(UIDrawListTest, NestedScrollViewsIntersectTheirClips) {
        EngineEnvironment::EnsureCoreServices();
        auto outer = Box<UIScrollView>(*_root, Rect{0.0f, 0.0f, 200.0f, 200.0f}, kViewColour);
        auto inner = Box<UIScrollView>(*outer, Rect{100.0f, 150.0f, 300.0f, 100.0f}, Color{4, 0, 0, 255});
        Box(*inner, Rect{100.0f, 150.0f, 300.0f, 100.0f}, kContentColour);
        Box(*outer, Rect{0.0f, 0.0f, 10.0f, 10.0f}, kAfterColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        UIThemes themes;

        _list.Draw(renderer, 0.0, themes);

        ASSERT_TRUE(CallOf(renderer, kContentColour).clip);
        EXPECT_EQ(*CallOf(renderer, kContentColour).clip, (Rect{100.0f, 150.0f, 100.0f, 50.0f}));
        ASSERT_TRUE(CallOf(renderer, kAfterColour).clip);
        EXPECT_EQ(*CallOf(renderer, kAfterColour).clip, outer->rect) << "the clip of the inner view is gone after it";
        EXPECT_EQ(renderer.GetClipDepth(), 0u);
    }

    TEST_F(UIDrawListTest, TheClipOfAViewMovesWithItsTransitionAndItsOpacityScopeOutlivesIt) {
        EngineEnvironment::EnsureCoreServices();
        auto view = Box<UIScrollView>(*_root, Rect{100.0f, 50.0f, 200.0f, 300.0f}, kViewColour);
        view->opacity = 0.5f;
        auto& transition = view->AddComponent<UITransitionComponent>();
        transition.slideX = 100.0f;
        transition.duration = 1.0f;
        transition.fade = false;
        transition.run.Sync(false, 0.0, transition.MakeSpec());
        transition.run.Sync(true, 0.0, transition.MakeSpec());
        Box(*view, view->rect, kContentColour);
        Box(*_root, Rect{0.0f, 0.0f, 10.0f, 10.0f}, kAfterColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        UIThemes themes;

        _list.Draw(renderer, 0.25, themes);

        const DrawCall& own = CallOf(renderer, kViewColour);
        ASSERT_GT(own.rect.x, view->rect.x) << "the view is on its way in";
        ASSERT_TRUE(CallOf(renderer, kContentColour).clip);
        EXPECT_EQ(*CallOf(renderer, kContentColour).clip, own.rect);
        EXPECT_LT(CallOf(renderer, kContentColour).color.a, 255) << "the opacity of the view reaches its content";
        EXPECT_EQ(CallOf(renderer, kAfterColour).color.a, 255);
        EXPECT_FALSE(CallOf(renderer, kAfterColour).clip);
        EXPECT_EQ(renderer.GetClipDepth(), 0u);
        EXPECT_FLOAT_EQ(renderer.GetOpacity(), 1.0f);
        EXPECT_FLOAT_EQ(renderer.GetViewTransform().offsetX, 0.0f);
    }

    TEST_F(UIDrawListTest, ThePopupOfAnElementInAScrollViewIsNotCut) {
        EngineEnvironment::EnsureCoreServices();
        auto view = Box<UIScrollView>(*_root, Rect{0.0f, 0.0f, 100.0f, 100.0f}, kViewColour);
        auto popup = AddPopup(*view, "popup");
        popup->open = true;
        Box(*popup, Rect{0.0f, 80.0f, 100.0f, 100.0f}, kContentColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        UIThemes themes;

        _list.Draw(renderer, 0.0, themes);

        EXPECT_FALSE(CallOf(renderer, kContentColour).clip);
        EXPECT_EQ(renderer.GetClipDepth(), 0u);
    }

    // A badge is over its button and whatever the button holds, outside the button's own clip, and part of what fades
    TEST_F(UIDrawListTest, WhatDrawsOverASubtreeComesAfterItOutsideItsClipAndInsideItsOpacity) {
        EngineEnvironment::EnsureCoreServices();
        auto view = Box<UIScrollView>(*_root, Rect{100.0f, 50.0f, 200.0f, 300.0f}, kViewColour);
        view->opacity = 0.5f;
        Cover(*view, kCoverColour);
        auto content = Box(*view, view->rect, kContentColour);
        Cover(*content, kOuterCoverColour);
        Box(*content, view->rect, kViewColour);
        Box(*_root, Rect{0.0f, 0.0f, 10.0f, 10.0f}, kAfterColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        UIThemes themes;

        _list.Draw(renderer, 0.0, themes);

        Vector<uint8_t> order;
        for (const DrawCall& call : renderer.calls) {
            order.push_back(call.color.r);
        }
        EXPECT_EQ(order, (Vector<uint8_t>{kViewColour.r, kContentColour.r, kViewColour.r, kOuterCoverColour.r, kCoverColour.r, kAfterColour.r}));
        const DrawCall& cover = CallOf(renderer, kCoverColour);
        EXPECT_FALSE(cover.clip) << "the clip of the view is for its descendants";
        EXPECT_LT(cover.color.a, 255);
        EXPECT_TRUE(CallOf(renderer, kOuterCoverColour).clip) << "a clip above the element cuts it";
        EXPECT_EQ(CallOf(renderer, kAfterColour).color.a, 255);
        EXPECT_FLOAT_EQ(renderer.GetOpacity(), 1.0f);
    }

    TEST_F(UIDrawListTest, APopupOwnerIsCoveredBeforeItsOpenListIsDrawn) {
        EngineEnvironment::EnsureCoreServices();
        auto popup = AddPopup(*_root, "popup");
        popup->rect = {0.0f, 0.0f, 100.0f, 40.0f};
        popup->color = kViewColour;
        popup->open = true;
        Cover(*popup, kCoverColour);
        Box(*popup, Rect{0.0f, 40.0f, 100.0f, 40.0f}, kContentColour);
        _list.Rebuild(*_root);
        RecordingRenderer renderer;
        UIThemes themes;

        _list.Draw(renderer, 0.0, themes);

        ASSERT_EQ(renderer.calls.size(), 3u);
        EXPECT_EQ(renderer.calls[1].color.r, kCoverColour.r);
        EXPECT_EQ(renderer.calls[2].color.r, kContentColour.r);
    }

}  // namespace BECore::Tests
