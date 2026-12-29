#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenImage.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <cstdint>

namespace BECore {

    inline constexpr StringView kArtInboxNoOrderCode = "artgen_no_order";
    /// Rows one answer of `artgen_inbox` lists at most, newest first
    inline constexpr size_t kArtInboxMaxRows = 100;

    /// What an accept of an inbox variant writes it as; what is left out comes from the variant's record
    struct ArtInboxAcceptRequest {
        String name;                          // a sprite, a model, or the clip `assets/artgen/<name>.wav`
        String clip;                          // a sound: instead of name, the app's clip to replace
        Optional<ArtGenImageSettings> image;  // an image that is no set's row
        Optional<String> atlas;               // the same; "" for none
        Optional<ArtGenSoundSettings> sound;  // none: the defaults
        bool useOnSelected = false;
    };

    /// A variant of an inbox order as the acceptors take it
    struct ArtInboxFound {
        ArtGenVariant variant;
        String presetData;  // of its record; empty: none
        bool ofSet = false;
    };

    /// A row of `artgen_inbox`
    struct ArtInboxRowAnswer {
        BE_CLASS(ArtInboxRowAnswer)

        BE_REFLECT_FIELD Optional<String> accepted;
        BE_REFLECT_FIELD Optional<int64_t> chosen;
        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD String date;
        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD Optional<String> job;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD Optional<String> madeFor;
        BE_REFLECT_FIELD String preset;
        BE_REFLECT_FIELD bool seen = false;
        BE_REFLECT_FIELD Optional<String> set;
        BE_REFLECT_FIELD String source;
        BE_REFLECT_FIELD String subject;
    };

    struct ArtInboxVariantAnswer {
        BE_CLASS(ArtInboxVariantAnswer)

        BE_REFLECT_FIELD bool chosen = false;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD Optional<String> provenance;
        BE_REFLECT_FIELD bool rejected = false;
        BE_REFLECT_FIELD int64_t seed = 0;
    };

    /// A done order of the server of "My GPU machine" whose files are not here
    struct ArtInboxRemoteAnswer {
        BE_CLASS(ArtInboxRemoteAnswer)

        BE_REFLECT_FIELD bool fetching = false;  // on the way, or taken by itself soon
        BE_REFLECT_FIELD String id;              // what `get` takes
        BE_REFLECT_FIELD Optional<String> madeFor;
    };

    /// `artgen_inbox`: `orders`, `total` and `remote` without `order`, else `order` and its `variants`
    struct ArtInboxAnswer {
        BE_CLASS(ArtInboxAnswer)

        BE_REFLECT_FIELD Optional<String> notice;  // of the server's reader
        BE_REFLECT_FIELD Optional<ArtInboxRowAnswer> order;
        BE_REFLECT_FIELD Optional<Vector<ArtInboxRowAnswer>> orders;
        BE_REFLECT_FIELD Optional<Vector<ArtInboxRemoteAnswer>> remote;
        BE_REFLECT_FIELD Optional<uint64_t> total;
        BE_REFLECT_FIELD Optional<String> unsaved;  // a choice of a set's row whose manifest is not written
        BE_REFLECT_FIELD Optional<Vector<ArtInboxVariantAnswer>> variants;
    };

}  // namespace BECore
