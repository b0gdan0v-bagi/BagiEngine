#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>

namespace BECore::Tests {

    inline SkeletonAttachment MakeRegionAttachment(const char* name, const char* sprite, float y, float width, float height) {
        SkeletonAttachment box;
        box.name = PoolString::Intern(name);
        box.sprite = PoolString::Intern(sprite);
        box.y = y;
        box.width = width;
        box.height = height;
        return box;
    }

    /**
     * @brief `root` with a 10 x 20 body standing on it (x -5 to 5, y -20 to 0) and `tip` 20 along +X of it with a 10 x 10 hand.
     *
     * `slide` moves the root 40 along +X in a second; `ping` moves nothing and has the events `hit` at 0.5 and `late` at 0.75. Skin `gold` shows
     * the body with a sprite of another picture.
     */
    inline SkeletonData MakeHeroSkeleton(const char* bodySprite, const char* handSprite, const char* goldSprite) {
        SkeletonData data;
        data.name = "hero"_intern;
        data.bones.resize(2);
        data.bones[0].name = "root"_intern;
        data.bones[1].name = "tip"_intern;
        data.bones[1].parent = 0;
        data.bones[1].x = 20.0f;
        data.slots.resize(2);
        data.slots[0].name = "body"_intern;
        data.slots[0].bone = 0;
        data.slots[0].attachment = "body"_intern;
        data.slots[1].name = "hand"_intern;
        data.slots[1].bone = 1;
        data.slots[1].attachment = "hand"_intern;

        data.skins.resize(2);
        data.skins[0].name = "default"_intern;
        data.skins[0].entries.resize(2);
        data.skins[0].entries[0].slot = 0;
        data.skins[0].entries[0].attachment = MakeRegionAttachment("body", bodySprite, -10.0f, 10.0f, 20.0f);
        data.skins[0].entries[1].slot = 1;
        data.skins[0].entries[1].attachment = MakeRegionAttachment("hand", handSprite, 0.0f, 10.0f, 10.0f);
        data.skins[1].name = "gold"_intern;
        data.skins[1].entries.resize(1);
        data.skins[1].entries[0].slot = 0;
        data.skins[1].entries[0].attachment = MakeRegionAttachment("body", goldSprite, -10.0f, 10.0f, 20.0f);

        SkeletonBoneTimeline slide;
        slide.bone = 0;
        slide.translate = {MakeKey(0.0f, 0.0f), MakeKey(1.0f, 40.0f)};
        data.clips.resize(2);
        data.clips[0].name = "slide"_intern;
        data.clips[0].duration = 1.0f;
        data.clips[0].boneTimelines = {slide};
        data.clips[1].name = "ping"_intern;
        data.clips[1].duration = 1.0f;
        data.clips[1].events.resize(2);
        data.clips[1].events[0].name = "hit"_intern;
        data.clips[1].events[0].time = 0.5f;
        data.clips[1].events[1].name = "late"_intern;
        data.clips[1].events[1].time = 0.75f;
        return data;
    }

}  // namespace BECore::Tests
