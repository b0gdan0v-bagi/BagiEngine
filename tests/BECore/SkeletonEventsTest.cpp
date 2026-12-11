#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/Printers.h>
#include <Events/EventsByName.h>
#include <Events/SkeletonEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using SkeletonEvents::SkeletonClipEventFired;

    TEST(SkeletonEventsTest, TheEventIsFoundByNameAndItsFieldsAreTheReflectedOnes) {
        const TypeInfo* info = TypeRegistry::GetInstance().Find("SkeletonClipEventFired");
        ASSERT_NE(info, nullptr);
        EXPECT_NE(info->events, nullptr) << "an event type, not the SkeletonClipEvent of the file format";

        Vector<String> names;
        for (const FieldDesc& field : info->fields) {
            names.push_back(String(field.name));
        }
        const Vector<String> expected = {"event", "clip", "track", "intValue", "floatValue", "stringValue"};
        EXPECT_EQ(names, expected);
        EXPECT_EQ(TypeRegistry::GetInstance().RefusedCount(), 0u) << "the name must not clash with another reflected type";
    }

    TEST(SkeletonEventsTest, AByNameSubscriberReceivesWhatWasEmitted) {
        const IntrusivePtr<SceneNode> node = New<SceneNode>();
        EventSubscriptions subscriptions;
        size_t calls = 0;
        PoolString event;
        PoolString track;
        int32_t intValue = 0;
        float floatValue = 0.0f;
        String stringValue;
        SceneNode* seenNode = nullptr;
        ASSERT_TRUE(subscriptions
                        .Subscribe("SkeletonClipEventFired",
                                   [&](const EventView& view) {
                                       const auto* fired = view.As<SkeletonClipEventFired>();
                                       if (fired == nullptr) {
                                           return;  // counted below: the case fails on the count
                                       }
                                       ++calls;
                                       event = fired->event;
                                       track = fired->track;
                                       intValue = fired->intValue;
                                       floatValue = fired->floatValue;
                                       stringValue = fired->stringValue;
                                       seenNode = fired->node;
                                   })
                        .has_value());

        SkeletonClipEventFired::Emit(*node, "step"_intern, "walk"_intern, "legs"_intern, 7, 0.5f, String("left"));

        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(event, "step"_intern);
        EXPECT_EQ(track, "legs"_intern);
        EXPECT_EQ(intValue, 7);
        EXPECT_FLOAT_EQ(floatValue, 0.5f);
        EXPECT_EQ(stringValue, "left");
        EXPECT_EQ(seenNode, node.Get());
    }

    TEST(SkeletonEventsTest, AClientCannotMakeTheEventFromFields) {
        EventSubscriptions subscriptions;
        size_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe("SkeletonClipEventFired", [&](const EventView&) { ++calls; }).has_value());

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(R"(<root event="step"/>)"));
        const auto refused = EmitByName("SkeletonClipEventFired", reader);

        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error().status, EventByNameStatus::not_emittable);
        EXPECT_EQ(calls, 0u);
    }

}  // namespace BECore::Tests
