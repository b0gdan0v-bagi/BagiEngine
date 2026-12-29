#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <cstdint>

namespace BECore {

    class JsonWriter;

    // The answers of the `artgen_*` control methods, written by the generated `WriteJson` (`ControlCall::ReplyObject`). What is written by hand and why:
    // src/Widgets/ArtGen/CLAUDE.md, "The contract". An empty `Optional` writes no member, so a member that is absent never means anything else.

    /// `artgen_progress`, `artgen_image`, `artgen_done` and `artgen_setup_report`: `stale` is true when the report is not for the run or the setup in work
    struct ArtGenStaleAnswer {
        BE_CLASS(ArtGenStaleAnswer)

        BE_REFLECT_FIELD bool stale = false;
    };

    /// `artgen_generate`: the id of the request that was queued
    struct ArtGenQueuedAnswer {
        BE_CLASS(ArtGenQueuedAnswer)

        BE_REFLECT_FIELD uint32_t id = 0;
        BE_REFLECT_FIELD bool serviceConnected = false;
    };

    /// `artgen_setup`: `{}` for the cancel of the action in work, else the id of the action that was queued
    struct ArtGenSetupQueuedAnswer {
        BE_CLASS(ArtGenSetupQueuedAnswer)

        BE_REFLECT_FIELD Optional<uint32_t> id;
        BE_REFLECT_FIELD Optional<bool> serviceConnected;
    };

    /// `artgen_save_preset`
    struct ArtGenSavedAnswer {
        BE_CLASS(ArtGenSavedAnswer)

        BE_REFLECT_FIELD String path;
    };

    /// `artgen_cancel`: `{}` for the run, `{job, set, state}` for a job of a set and `{set, state}` for a whole set
    struct ArtGenCancelAnswer {
        BE_CLASS(ArtGenCancelAnswer)

        BE_REFLECT_FIELD Optional<String> job;
        BE_REFLECT_FIELD Optional<String> set;
        BE_REFLECT_FIELD Optional<String> state;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// The reference picture of a run or a set: the same keys and values as `WriteArtGenReference` writes into a preset or a manifest file (a test holds them equal);
    /// the file keeps its own writer, which `ReadArtGenReference` reads back. `weight` is absent when unset and `moreImages` when empty, in both
    struct ArtGenReferenceAnswer {
        BE_CLASS(ArtGenReferenceAnswer)

        BE_REFLECT_FIELD String image;
        BE_REFLECT_FIELD String mode;
        BE_REFLECT_FIELD Optional<Vector<String>> moreImages;
        BE_REFLECT_FIELD Optional<double> weight;
    };

    [[nodiscard]] ArtGenReferenceAnswer MakeArtGenReferenceAnswer(const ArtGenReference& reference);

    /// The atlas an accept packed: the `atlas` of `artgen_accept` and of `artgen_accept_set`, and the whole answer of the `AtlasPacker` seam
    struct ArtGenAtlasAnswer {
        BE_CLASS(ArtGenAtlasAnswer)

        BE_REFLECT_FIELD uint32_t height = 0;
        BE_REFLECT_FIELD uint64_t members = 0;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String texturePath;
        BE_REFLECT_FIELD uint32_t width = 0;
    };

    /// The part of the source picture an accept kept
    struct ArtGenCropAnswer {
        BE_CLASS(ArtGenCropAnswer)

        BE_REFLECT_FIELD int32_t h = 0;
        BE_REFLECT_FIELD int32_t w = 0;
        BE_REFLECT_FIELD int32_t x = 0;
        BE_REFLECT_FIELD int32_t y = 0;
    };

    /// The `processing` of an image accept: the settings it was made with (`WriteArtGenImageSettings`'s keys) and the placement of the written
    /// picture (`crop`, `scale`, `size` as `[width, height]`, `frame`: `set` when the crop came from the frame of a set, else `sprite`). The files
    /// keep their writers (they read back what they wrote): a test holds the two equal
    struct ArtGenProcessingAnswer {
        BE_CLASS(ArtGenProcessingAnswer)

        BE_REFLECT_FIELD ArtGenCropAnswer crop;
        BE_REFLECT_FIELD String frame;
        BE_REFLECT_FIELD int32_t maxSize = 0;
        BE_REFLECT_FIELD int32_t padding = 0;
        BE_REFLECT_FIELD double scale = 1.0;
        BE_REFLECT_FIELD Vector<uint32_t> size;
        BE_REFLECT_FIELD bool trim = false;
    };

    /**
     * @brief What an accept of an image, a sound or a model answered: `artgen_accept`, the `switched` of `artgen_pick` and, as the parent of a row,
     * `artgen_accept_set`. One flat struct, every member `Optional`, because the kinds share nothing but `usedOn`: exactly one group is set.
     * An image has `sprite, texturePath, png, width, height, processing, reloadedSprites, atlasGroup, atlas`; a sound has `clip, wav, sampleRate,
     * channels, seconds, peakDb, reloadedSources`; a model has `model, file, reloadedModels` and the counts of `ModelCounts` (the artgen CLI prints
     * `file` and `triangles`). `usedOn` (the node's name) is present only when the accept put it on a node.
     * `atlasGroup` is the group the sprite joined and `atlas` the file that was packed; `atlas` stays absent while a pack is deferred.
     */
    struct ArtGenAcceptAnswer {
        BE_CLASS(ArtGenAcceptAnswer)

        BE_REFLECT_FIELD Optional<ArtGenAtlasAnswer> atlas;
        BE_REFLECT_FIELD Optional<String> atlasGroup;
        BE_REFLECT_FIELD Optional<uint32_t> channels;
        BE_REFLECT_FIELD Optional<String> clip;
        BE_REFLECT_FIELD Optional<uint32_t> clips;
        BE_REFLECT_FIELD Optional<uint32_t> collisionParts;
        BE_REFLECT_FIELD Optional<String> file;
        BE_REFLECT_FIELD Optional<uint32_t> height;
        BE_REFLECT_FIELD Optional<uint32_t> images;
        BE_REFLECT_FIELD Optional<uint32_t> joints;
        BE_REFLECT_FIELD Optional<String> madeFor;  // an inbox accept of another project's order: the app its record names
        BE_REFLECT_FIELD Optional<uint32_t> materials;
        BE_REFLECT_FIELD Optional<uint32_t> meshes;
        BE_REFLECT_FIELD Optional<String> model;
        BE_REFLECT_FIELD Optional<double> peakDb;
        BE_REFLECT_FIELD Optional<String> png;
        BE_REFLECT_FIELD Optional<ArtGenProcessingAnswer> processing;
        BE_REFLECT_FIELD Optional<uint32_t> reloadedModels;
        BE_REFLECT_FIELD Optional<uint32_t> reloadedSources;
        BE_REFLECT_FIELD Optional<uint32_t> reloadedSprites;
        BE_REFLECT_FIELD Optional<uint32_t> sampleRate;
        BE_REFLECT_FIELD Optional<double> seconds;
        BE_REFLECT_FIELD Optional<uint32_t> skins;
        BE_REFLECT_FIELD Optional<String> sprite;
        BE_REFLECT_FIELD Optional<String> texturePath;
        BE_REFLECT_FIELD Optional<uint32_t> triangles;
        BE_REFLECT_FIELD Optional<String> usedOn;
        BE_REFLECT_FIELD Optional<uint32_t> vertices;
        BE_REFLECT_FIELD Optional<String> wav;
        BE_REFLECT_FIELD Optional<uint32_t> width;
    };

    /// A row of `artgen_accept_set`: `job` always. A row written has the acceptor's members, `as` (the name it was accepted as), `seed` and
    /// `alternatives`; a row that was left as it is has `kept` or `replacedBy` and none of those
    struct ArtGenAcceptedRow : ArtGenAcceptAnswer {
        BE_CLASS(ArtGenAcceptedRow)

        BE_REFLECT_FIELD Optional<int32_t> alternatives;
        BE_REFLECT_FIELD Optional<String> as;
        BE_REFLECT_FIELD String job;
        BE_REFLECT_FIELD Optional<bool> kept;
        BE_REFLECT_FIELD Optional<String> replacedBy;
        BE_REFLECT_FIELD Optional<int64_t> seed;
    };

    /// `artgen_accept_set`: `atlas` is the pack after the rows, absent when none was made
    struct ArtGenAcceptSetAnswer {
        BE_CLASS(ArtGenAcceptSetAnswer)

        BE_REFLECT_FIELD Vector<ArtGenAcceptedRow> accepted;
        BE_REFLECT_FIELD Optional<ArtGenAtlasAnswer> atlas;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// `artgen_pick`: `switched` is the acceptor's answer when the pick switched a live row in the game
    struct ArtGenPickAnswer {
        BE_CLASS(ArtGenPickAnswer)

        BE_REFLECT_FIELD String job;
        BE_REFLECT_FIELD int64_t pick = 0;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD Optional<ArtGenAcceptAnswer> switched;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// `artgen_enqueue`: the set that was queued, its jobs in order and the first seed they share
    struct ArtGenEnqueueAnswer {
        BE_CLASS(ArtGenEnqueueAnswer)

        BE_REFLECT_FIELD Vector<String> jobs;
        BE_REFLECT_FIELD int64_t seed = 0;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD bool serviceConnected = false;
    };

    /// A row `artgen_more` left out and why: `failed`, `cancelled`, `kept` or `full`
    struct ArtGenMoreSkippedAnswer {
        BE_CLASS(ArtGenMoreSkippedAnswer)

        BE_REFLECT_FIELD String job;
        BE_REFLECT_FIELD String reason;
    };

    /// `artgen_more`: the rows that were queued for `count` more variants on the fresh `seed`, and the rows left out
    struct ArtGenMoreAnswer {
        BE_CLASS(ArtGenMoreAnswer)

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD Vector<String> jobs;
        BE_REFLECT_FIELD int64_t seed = 0;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD Vector<ArtGenMoreSkippedAnswer> skipped;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// `artgen_retry`: how many jobs went back to pending
    struct ArtGenRetryAnswer {
        BE_CLASS(ArtGenRetryAnswer)

        BE_REFLECT_FIELD int32_t retried = 0;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// A row `artgen_keep` of a whole set left alone because another set accepted its name later
    struct ArtGenKeepReplacedAnswer {
        BE_CLASS(ArtGenKeepReplacedAnswer)

        BE_REFLECT_FIELD String by;
        BE_REFLECT_FIELD String job;
    };

    /// `artgen_keep`: the rows kept; `replaced` is there only when a row was left alone
    struct ArtGenKeepAnswer {
        BE_CLASS(ArtGenKeepAnswer)

        BE_REFLECT_FIELD Vector<String> kept;
        BE_REFLECT_FIELD Optional<Vector<ArtGenKeepReplacedAnswer>> replaced;
        BE_REFLECT_FIELD String set;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// What one file of a paid provider or preset is expected to cost at most, USD
    struct ArtGenPriceAnswer {
        BE_CLASS(ArtGenPriceAnswer)

        BE_REFLECT_FIELD double perImage = 0.0;
    };

    /// A preset of the catalog the service sent; a broken one has its `error`, a paid one its `price`
    struct ArtGenPresetRowAnswer {
        BE_CLASS(ArtGenPresetRowAnswer)

        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD Optional<ArtGenPriceAnswer> price;
        BE_REFLECT_FIELD String provider;
        BE_REFLECT_FIELD String source;
        BE_REFLECT_FIELD String title;
    };

    /// A workflow of the catalog; a broken one has its `error`
    struct ArtGenWorkflowRowAnswer {
        BE_CLASS(ArtGenWorkflowRowAnswer)

        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String source;
    };

    /// `[[width, height], ...]`, the shape of the service's poll, written by hand: the generated writer has no list of lists. Like a
    /// `JsonPayload` it is only ever written
    struct ArtGenSizesAnswer {
        Vector<ArtGenPictureSize> sizes;

        void WriteJson(JsonWriter& writer) const;

        template <typename TSerializer>
        void Serialize(TSerializer& /*serializer*/) const {}

        template <typename TDeserializer>
        void Deserialize(TDeserializer& /*deserializer*/) {}

        template <typename TVisitor>
        bool VisitProperties(TVisitor& /*visitor*/) {
            return false;
        }
    };

    /// What a provider can do: no `sizes` when it makes any size
    struct ArtGenCapabilitiesAnswer {
        BE_CLASS(ArtGenCapabilitiesAnswer)

        BE_REFLECT_FIELD bool alphaOutput = false;
        BE_REFLECT_FIELD Vector<String> kinds;
        BE_REFLECT_FIELD bool localSetup = false;
        BE_REFLECT_FIELD int32_t maxReferences = 0;
        BE_REFLECT_FIELD bool negative = false;
        BE_REFLECT_FIELD Vector<String> referenceModes;
        BE_REFLECT_FIELD bool referenceWeight = false;
        BE_REFLECT_FIELD bool seedReproduces = false;
        BE_REFLECT_FIELD Optional<ArtGenSizesAnswer> sizes;
    };

    /// What a paid provider spent today and may spend, USD; only `error` when the service cannot tell
    struct ArtGenSpendAnswer {
        BE_CLASS(ArtGenSpendAnswer)

        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD Optional<double> perDay;
        BE_REFLECT_FIELD Optional<double> perRun;
        BE_REFLECT_FIELD Optional<double> today;
    };

    /// A provider of the list the service sent; a free one has no `price` and no `spend`
    struct ArtGenProviderAnswer {
        BE_CLASS(ArtGenProviderAnswer)

        BE_REFLECT_FIELD ArtGenCapabilitiesAnswer capabilities;
        BE_REFLECT_FIELD Optional<String> model;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD Optional<ArtGenPriceAnswer> price;
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD Optional<ArtGenSpendAnswer> spend;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD String title;
    };

    [[nodiscard]] ArtGenProviderAnswer MakeArtGenProviderAnswer(const ArtGenProvider& provider);

    /// The `service` of `artgen_state`: what the generation service last said in a poll
    struct ArtGenServiceAnswer {
        BE_CLASS(ArtGenServiceAnswer)

        BE_REFLECT_FIELD bool connected = false;
        BE_REFLECT_FIELD String generator;
        BE_REFLECT_FIELD uint64_t polls = 0;
        BE_REFLECT_FIELD Vector<ArtGenPresetRowAnswer> presets;
        BE_REFLECT_FIELD Vector<ArtGenProviderAnswer> providers;
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD bool startedHere = false;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD Vector<ArtGenWorkflowRowAnswer> workflows;
    };

    /// An image or a sound of the run in work
    struct ArtGenVariantAnswer {
        BE_CLASS(ArtGenVariantAnswer)

        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD String provenance;
        BE_REFLECT_FIELD int64_t seed = 0;
    };

    /// The `cost` of a run: what the service reported of a paid one, a key per thing said
    struct ArtGenCostAnswer {
        BE_CLASS(ArtGenCostAnswer)

        BE_REFLECT_FIELD Optional<String> budgetNote;
        BE_REFLECT_FIELD Optional<int32_t> count;
        BE_REFLECT_FIELD Optional<int32_t> maxExtra;
        BE_REFLECT_FIELD Optional<double> perImage;
        BE_REFLECT_FIELD Optional<double> spent;
        BE_REFLECT_FIELD Optional<double> total;
    };

    /// The order of the project on "My GPU machine": the one on its way, else the last one that ended
    struct ArtGenGpuOrderAnswer {
        BE_CLASS(ArtGenGpuOrderAnswer)

        BE_REFLECT_FIELD Optional<int32_t> ahead;
        BE_REFLECT_FIELD bool cancelRequested = false;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String note;
        BE_REFLECT_FIELD Optional<int32_t> percent;
        BE_REFLECT_FIELD String phase;
        BE_REFLECT_FIELD uint32_t skippedFiles = 0;
    };

    /// The `gpu` of `artgen_state`. No token: `url` is the address signed in to, absent while signed out
    struct ArtGenGpuStateAnswer {
        BE_CLASS(ArtGenGpuStateAnswer)

        BE_REFLECT_FIELD String machine;
        BE_REFLECT_FIELD String machineNote;
        BE_REFLECT_FIELD String notice;
        BE_REFLECT_FIELD Optional<ArtGenGpuOrderAnswer> order;
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD Optional<String> url;
    };

    /// The `run` of `artgen_state`: no `seed` when the request drew none, no `reference` without one, no `maxCost` and no `cost` without them;
    /// `target`, `ahead`, `percent` and `note` only of a run on "My GPU machine"
    struct ArtGenRunAnswer {
        BE_CLASS(ArtGenRunAnswer)

        BE_REFLECT_FIELD Optional<int32_t> ahead;
        BE_REFLECT_FIELD bool cancelRequested = false;
        BE_REFLECT_FIELD Optional<ArtGenCostAnswer> cost;
        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD bool draft = false;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD uint32_t id = 0;
        BE_REFLECT_FIELD int32_t image = 0;
        BE_REFLECT_FIELD Optional<double> maxCost;
        BE_REFLECT_FIELD Optional<String> note;
        BE_REFLECT_FIELD Optional<int32_t> percent;
        BE_REFLECT_FIELD String preset;
        BE_REFLECT_FIELD Optional<ArtGenReferenceAnswer> reference;
        BE_REFLECT_FIELD Optional<int64_t> seed;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD int32_t step = 0;
        BE_REFLECT_FIELD int32_t steps = 0;
        BE_REFLECT_FIELD String subject;
        BE_REFLECT_FIELD Optional<String> target;
        BE_REFLECT_FIELD Vector<ArtGenVariantAnswer> variants;
    };

    /// A step of the plan of a setup action
    struct ArtGenSetupStepAnswer {
        BE_CLASS(ArtGenSetupStepAnswer)

        BE_REFLECT_FIELD String licence;
        BE_REFLECT_FIELD int64_t size = 0;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD String what;
    };

    /// The `setup` of `artgen_state`: the last setup action of the generator and what the service reported for it
    struct ArtGenSetupAnswer {
        BE_CLASS(ArtGenSetupAnswer)

        BE_REFLECT_FIELD String action;
        BE_REFLECT_FIELD bool cancelRequested = false;
        BE_REFLECT_FIELD String current;
        BE_REFLECT_FIELD int64_t done = 0;
        BE_REFLECT_FIELD int64_t downloadBytes = 0;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD uint32_t id = 0;
        BE_REFLECT_FIELD String log;
        BE_REFLECT_FIELD Vector<ArtGenSetupStepAnswer> plan;
        BE_REFLECT_FIELD String platform;
        BE_REFLECT_FIELD String root;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD int64_t total = 0;
    };

    /// The jobs of a set by state
    struct ArtGenJobCountsAnswer {
        BE_CLASS(ArtGenJobCountsAnswer)

        BE_REFLECT_FIELD int32_t cancelled = 0;
        BE_REFLECT_FIELD int32_t done = 0;
        BE_REFLECT_FIELD int32_t failed = 0;
        BE_REFLECT_FIELD int32_t pending = 0;
        BE_REFLECT_FIELD int32_t running = 0;
    };

    /// A set of `artgen_state`: no `reference` without one, no `atlas` for loose PNGs
    struct ArtGenSetSummaryAnswer {
        BE_CLASS(ArtGenSetSummaryAnswer)

        BE_REFLECT_FIELD int32_t accepted = 0;
        BE_REFLECT_FIELD Optional<String> atlas;
        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD ArtGenJobCountsAnswer jobs;
        BE_REFLECT_FIELD int32_t kept = 0;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD int32_t live = 0;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD int32_t picked = 0;
        BE_REFLECT_FIELD String preset;
        BE_REFLECT_FIELD Optional<ArtGenReferenceAnswer> reference;
        BE_REFLECT_FIELD int64_t seed = 0;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD Optional<String> target;
        BE_REFLECT_FIELD Optional<String> unsaved;
    };

    /// `artgen_state`: the art generation service as the editor sees it, the run in work, the setup action and a summary of each set
    struct ArtGenStateAnswer {
        BE_CLASS(ArtGenStateAnswer)

        BE_REFLECT_FIELD String appRoot;
        BE_REFLECT_FIELD Optional<ArtGenGpuStateAnswer> gpu;
        BE_REFLECT_FIELD ArtGenRunAnswer run;
        BE_REFLECT_FIELD ArtGenServiceAnswer service;
        BE_REFLECT_FIELD Vector<ArtGenSetSummaryAnswer> sets;
        BE_REFLECT_FIELD ArtGenSetupAnswer setup;
        BE_REFLECT_FIELD Optional<String> target;
    };

    /// One row of `artgen_sources`: an absent `queue` or `answers` means "not known", never 0 or false
    struct ArtGenSourceAnswer {
        BE_CLASS(ArtGenSourceAnswer)

        BE_REFLECT_FIELD Optional<bool> answers;
        BE_REFLECT_FIELD bool canBeDefault = false;
        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD Vector<String> kinds;
        BE_REFLECT_FIELD Optional<int32_t> queue;
        BE_REFLECT_FIELD Optional<String> reason;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD String title;
    };

    /// `artgen_sources`
    struct ArtGenSourcesAnswer {
        BE_CLASS(ArtGenSourcesAnswer)

        BE_REFLECT_FIELD Vector<ArtGenSourceAnswer> sources;
        BE_REFLECT_FIELD String target;
    };

}  // namespace BECore
