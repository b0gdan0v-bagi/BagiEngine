#pragma once

#include <BECore/UI/UIElement.h>
#include <Common/Printers.h>
#include <Common/UICanvasRoundTrip.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace UITreeCompareDetail {

        inline constexpr StringView kStackType = "type=\"UIStack\"";
        inline constexpr StringView kElementType = "type=\"UIElement\"";

        /// The fields and element types one by one, so that a failure names what differs
        inline void ExpectSameFields(const UIElement& expected, const UIElement& actual, bool stackIsElement) {
            const bool sameSpelling = stackIsElement && expected.GetTypeMeta().typeName == "UIStack" && actual.GetTypeMeta().typeName == "UIElement";
            if (!sameSpelling) {
                EXPECT_EQ(expected.GetTypeMeta().typeName, actual.GetTypeMeta().typeName) << "type of " << expected.name.CStr();
            }
            EXPECT_EQ(expected.name, actual.name);
            EXPECT_EQ(expected.layout, actual.layout);
            EXPECT_TRUE(expected.style == actual.style) << "style of " << expected.name.CStr();
            EXPECT_TRUE(expected.box == actual.box) << "box of " << expected.name.CStr();
            EXPECT_EQ(expected.color.r, actual.color.r);
            EXPECT_EQ(expected.color.g, actual.color.g);
            EXPECT_EQ(expected.color.b, actual.color.b);
            EXPECT_EQ(expected.color.a, actual.color.a);
            EXPECT_EQ(expected.blocksInput, actual.blocksInput);
            EXPECT_EQ(expected.interactive, actual.interactive);
            EXPECT_EQ(expected.ignoreSafeArea, actual.ignoreSafeArea);
            ASSERT_EQ(expected.children.size(), actual.children.size()) << "children of " << expected.name.CStr();
            for (size_t i = 0; i < expected.children.size(); ++i) {
                ExpectSameFields(*expected.children[i], *actual.children[i], stackIsElement);
            }
        }

        inline void ExpectSameTree(const UIElement& expected, const UIElement& actual, bool stackIsElement) {
            ExpectSameFields(expected, actual, stackIsElement);
            String expectedXml = ElementToXml(expected);
            if (stackIsElement) {
                for (size_t at = expectedXml.find(kStackType.data()); at != String::npos; at = expectedXml.find(kStackType.data(), at)) {
                    expectedXml.replace(at, kStackType.size(), kElementType.data());
                }
            }
            EXPECT_STREQ(expectedXml.c_str(), ElementToXml(actual).c_str()) << "element " << expected.name.CStr();
        }

        inline void ExpectSameElements(const Vector<IntrusivePtr<UIElement>>& expected, const Vector<IntrusivePtr<UIElement>>& actual, bool stackIsElement) {
            ASSERT_EQ(expected.size(), actual.size());
            for (size_t i = 0; i < expected.size(); ++i) {
                ExpectSameTree(*expected[i], *actual[i], stackIsElement);
            }
        }

    }  // namespace UITreeCompareDetail

    /// Expects two element trees to hold the same authored state: the element types, every reflected field, components and children included (their ElementToXml).
    /// Layout results (`rect`, `active`) are not compared.
    inline void ExpectSameTree(const UIElement& expected, const UIElement& actual) {
        UITreeCompareDetail::ExpectSameTree(expected, actual, false);
    }

    /// The same for the lists of elements under a canvas root
    inline void ExpectSameElements(const Vector<IntrusivePtr<UIElement>>& expected, const Vector<IntrusivePtr<UIElement>>& actual) {
        UITreeCompareDetail::ExpectSameElements(expected, actual, false);
    }

    /// ExpectSameElements of a hand-written screen and a compiled HTML one: HTML has no element type for a stack, so a `UIStack` of @p expected is a `UIElement`
    /// of @p actual with the same layout
    inline void ExpectSameElementsAsCompiled(const Vector<IntrusivePtr<UIElement>>& expected, const Vector<IntrusivePtr<UIElement>>& actual) {
        UITreeCompareDetail::ExpectSameElements(expected, actual, true);
    }

}  // namespace BECore::Tests
