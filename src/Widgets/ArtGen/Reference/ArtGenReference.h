#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// What the panel knows of one reference mode: the key of `MODES` in tools/artgen/artgen_reference.py, its `default_weight`, the range of
    /// its slider (inside the open interval `weight_range` of the service, which owns what the mode does) and what it does, for a tooltip.
    /// A Python test holds the modes and defaults to `MODES`, so a mode is added there and here together
    struct ArtGenReferenceModeRow {
        StringView mode;
        double defaultWeight;
        float minWeight;
        float maxWeight;
        const char* tip;
    };

    /// The mode a builder gives a reference when asked for none
    inline constexpr StringView kArtGenReferenceInitMode = "init";

    /// The modes the panel offers, in the combo's order; the first is the fallback for a mode the table does not know.
    /// One row per line, each as `{"mode", default, min, max, tip}`: a Python test reads the rows by a pattern, not by the compiler
    inline constexpr Array<ArtGenReferenceModeRow, 3> kArtGenReferenceModes = {{
        {"init", 0.4, 0.05f, 0.95f, "Redraw this picture: the weight is how much of it is kept"},
        {"style", 0.8, 0.1f, 1.5f, "Draw something new in the style of this picture: the weight is how strongly the style is applied"},
        {"structure", 0.8, 0.1f, 1.5f, "Keep the shape of this picture or sketch: the weight is how strictly it is followed"},
    }};

    /// The one mode that takes `moreImages`: the pictures that give a style together
    inline constexpr StringView kArtGenReferenceStyleMode = "style";

    /// A model preset's one mode, the picture its model is made from. It has no weight, so it is no row of kArtGenReferenceModes, the
    /// combo of the modes that have one
    inline constexpr StringView kArtGenReferenceSourceMode = "source";

    /// The reference picture of a run: `{"mode", "image", "weight", "moreImages"}` of tools/artgen/CLAUDE.md, "Presets". Only the shape is
    /// held here; whether the mode exists, takes that many pictures and that weight, and each file is a picture is the service's to check,
    /// which fails the run
    struct ArtGenReference {
        String mode;
        String image;               // a `/`-separated path: relative to the game root, or absolute
        Optional<double> weight;    // none: the mode's default
        Vector<String> moreImages;  // further pictures beside `image`, paths like it

        bool operator==(const ArtGenReference& other) const = default;
    };

    /// `{image, mode}`, `moreImages` when there are any and `weight` when there is one: the writer of a preset or a manifest file. The answers of `artgen_state` write the same keys through
    /// `ArtGenReferenceAnswer` (ArtGenAnswers.h); a test holds the two texts equal
    void WriteArtGenReference(JsonWriter& writer, const ArtGenReference& reference);

    /// The reference of a JSON value, or the error that names the key (`reference.mode`, ...). A null `weight` or `moreImages` counts as absent
    [[nodiscard]] std::expected<ArtGenReference, String> ReadArtGenReference(JsonView value);

    /// @p reference switched to another @p mode: the weight is dropped (it means something else there, so the new mode's default applies)
    /// and so are the further pictures unless the mode takes them
    [[nodiscard]] ArtGenReference ArtGenReferenceWithMode(ArtGenReference reference, StringView mode);

    /// What the two controls of a reference hold, or were filled with: the row of the mode combo and the weight slider
    struct ArtGenReferenceControls {
        int32_t modeIndex;
        float weight;
    };

    /// @p reference with the edit the controls hold against what they were shown with: a mode moved to a row of the table, as
    /// ArtGenReferenceWithMode, or else a moved weight, clamped to the slider range of the reference's mode. None when neither moved,
    /// and then nothing is copied: a panel asks this every frame
    [[nodiscard]] Optional<ArtGenReference> ArtGenReferenceWithEdit(const ArtGenReference& reference, ArtGenReferenceControls now, ArtGenReferenceControls shown);

    /// The reference a Generate or a Queue sends from the panel's @p slot to a preset that makes @p kind (`kKindImage` and the like): none
    /// for sounds; for models the slot's picture alone as `source`, whatever mode the slot holds; for images the slot, without its weight
    /// to a provider that has none (@p takesWeight), which refuses one. The slot itself stays as it is
    [[nodiscard]] Optional<ArtGenReference> ArtGenSlotToSend(const Optional<ArtGenReference>& slot, StringView kind, bool takesWeight);

    /// ` +2 more` for the further pictures of @p reference, empty without any; written into @p out, so a frame builds no string
    void FormatArtGenReferenceMore(const ArtGenReference& reference, char* out, size_t size);

    /// The reference to the file @p realPath (@p mode, the default weight): its path relative to @p appRoot with `/` when it lies inside it
    /// (a game folder moves, a relative path stays right), else the absolute path with `/`. Backslashes of a Windows path are turned
    [[nodiscard]] ArtGenReference ArtGenReferenceOfFile(StringView appRoot, StringView realPath, StringView mode = kArtGenReferenceInitMode);

    /// The reference to a variant's file @p realPath (as `ArtGenReferenceOfFile`), or none for a sound or a variant with no file: only a picture can be one
    [[nodiscard]] Optional<ArtGenReference> ArtGenReferenceOfVariant(StringView appRoot, StringView kind, StringView realPath);

    /// The reference to the accepted sprite @p name (`assets/artgen/<name>.png`, @p mode, the default weight); the name is not checked here
    [[nodiscard]] ArtGenReference ArtGenReferenceOfSprite(StringView name, StringView mode = kArtGenReferenceInitMode);

    /// The reference to a path typed or pasted into the panel (@p mode, the default weight), or none for a text with nothing in it. The spaces and
    /// the quotes a paste from a file manager adds are dropped and backslashes turned; an absolute path is made as `ArtGenReferenceOfFile` does,
    /// a relative one stays as typed (the service reads it under the game root). Whether the file exists is the caller's to ask
    [[nodiscard]] Optional<ArtGenReference> ArtGenReferenceOfTypedPath(StringView appRoot, StringView text, StringView mode);

    /// The first picture of @p reference (`image`, then `moreImages`) that a run refuses when a preset names it, none when it takes them all:
    /// a network or device path (refused before the disk is asked), a relative path that is not plain `/` steps down from @p appRoot, or a
    /// file that ends up outside @p appRoot once links are followed. The view is of @p reference
    [[nodiscard]] Optional<StringView> ArtGenReferenceOutside(StringView appRoot, const ArtGenReference& reference);

    /// The row of @p mode in kArtGenReferenceModes; the first row for a mode the table does not know
    [[nodiscard]] const ArtGenReferenceModeRow& ArtGenReferenceModeOf(StringView mode);

    /// The row of @p mode in kArtGenReferenceModes; -1 for a mode the table does not know
    [[nodiscard]] int32_t ArtGenReferenceModeIndexOf(StringView mode);

    /// Fills `mode`, `modeIndex`, `modeTip` and `weight` of a view of @p reference (`ArtGenRefView`, `ArtGenPresetRefView`)
    template <typename TView>
    void ShowArtGenReference(const ArtGenReference& reference, TView& view) {
        const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(reference.mode));
        view.mode = reference.mode;
        view.modeIndex = ArtGenReferenceModeIndexOf(StringView(reference.mode));
        view.modeTip = String(row.tip);
        view.weight = static_cast<float>(reference.weight.value_or(row.defaultWeight));
    }

    /// The weight of a mode when the reference names none (its row's `defaultWeight`)
    [[nodiscard]] double ArtGenReferenceDefaultWeight(StringView mode);

    /// The real path of a reference's picture: @p image as it is when absolute (a `/` or a drive letter first), else under @p appRoot
    [[nodiscard]] String ArtGenReferenceFilePath(StringView appRoot, StringView image);

    /// The file name at the end of a reference's path, what the slot shows
    [[nodiscard]] StringView ArtGenReferenceFileName(StringView image);

}  // namespace BECore
