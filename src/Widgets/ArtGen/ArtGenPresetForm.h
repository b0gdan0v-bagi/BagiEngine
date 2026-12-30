#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenImage.h>
#include <Widgets/ArtGen/ArtGenInputValue.h>
#include <Widgets/ArtGen/Provider/ArtGenPrice.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A workflow the game can use (tools/artgen/artgen_comfyui.py `Workflow.describe`); a broken one carries its error
    struct ArtGenWorkflow {
        String name;
        String source;  // "app" or "engine"
        String kind;    // what it makes: "image", "audio" or "model"
        String error;
        Vector<ArtGenWorkflowInput> inputs;

        [[nodiscard]] const ArtGenWorkflowInput* FindInput(StringView input) const;
        /// The workflow takes `size` (it names both `width` and `height`)
        [[nodiscard]] bool HasSize() const;
        /// The workflow runs a reference picture (it has the input `reference_image`): a variant the service reaches through a map of its base,
        /// so a preset names the base and the workflow combo can leave the variant out
        [[nodiscard]] bool IsReferenceVariant() const;
    };

    /// A style preset the service reported: the app's file, an engine starter (`source` "engine"), or a broken file with its error. `data`
    /// is the preset's JSON as written, compact with the keys in byte order (empty when the file is not JSON)
    struct ArtGenPreset {
        String name;
        String title;
        String source;
        String kind;  // "image", "audio" or "model": its workflow's, or without a workflow the one kind of its provider
        String error;
        String data;
        String provider = String(kArtGenDefaultProvider);  // what makes its files
        Optional<double> price;                            // USD one file of it may cost at most; none: free, or the service has not said
        ArtGenPriceFacts priceFacts;                       // what its content adds to the price of a request
    };

    /// The named inputs the service fills itself, never a param of a preset (tools/artgen/CLAUDE.md, "Presets")
    [[nodiscard]] bool IsArtGenServiceInput(StringView input);

    /// A preset as the text of its file: the keys in the order of the docs (preset, title, provider, workflow, prompt, negative, size, params,
    /// accept, atlas, then `reference`, then any other in byte order), each value compact with its keys in byte order, two-space indented, a newline at the end.
    /// By hand: a file with the keys of the docs in their order, which no writer of the keys in byte order gives
    [[nodiscard]] String FormatArtGenPresetFile(JsonView preset);

    /// Checks the shape the C++ side owns before a save: an object with `preset` 1, `prompt` text, `provider` non-empty text when present,
    /// `workflow` text for the default provider (named or not; another takes none), `size` [w, h] of positive integers, `params` an object,
    /// `accept` image settings in range, `reference` the shape of `ReadArtGenReference`. Everything else (does the provider or the workflow
    /// have the input) is the service's to say
    [[nodiscard]] std::expected<void, String> CheckArtGenPresetShape(JsonView preset);
    /// CheckArtGenPresetShape() of a document's text; text that is not JSON is "a preset is a JSON object" too, as any other value that is not an object
    [[nodiscard]] std::expected<void, String> CheckArtGenPresetText(StringView text);

    /**
     * @brief The preset form of the Generate panel without ImGui: the fields of one preset, its params as overrides of the defaults of its
     * workflow or provider, and the file it came from, so the panel knows what is unsaved and can revert.
     *
     * The fields are edited in place; after an edit the panel calls Touch(). The texts but the name have no length limit, as the file has none.
     * Keys of the file the form does not show are kept and written back, so loading and saving an unchanged file changes nothing (also `accept`
     * and `reference`, which the form edits but writes as the file had them while they are as loaded).
     */
    class ArtGenPresetForm {
    public:
        /// The largest width or height a preset may set
        static constexpr int32_t kMaxImageSide = 8192;
        static constexpr size_t kNameSize = 65;
        [[deprecated("the title is a String of any length")]] static constexpr size_t kTitleSize = 128;
        [[deprecated("the prompt is a String of any length")]] static constexpr size_t kPromptSize = 2048;
        [[deprecated("the negative is a String of any length")]] static constexpr size_t kNegativeSize = 1024;
        static constexpr int64_t kFormat = 1;

        /// One override of a workflow input
        struct Param {
            String name;
            ArtGenInputValue value;
        };

        /// Takes @p preset as the saved state: its name, source and content
        void Load(const ArtGenPreset& preset);
        /// An empty preset of the default provider on @p workflow, not saved anywhere yet
        void New(StringView workflow);
        /// The same content under the name `<name>_copy` (a long name is cut so that it fits), not saved anywhere yet
        void Duplicate();
        /// Back to the content it was loaded with (nothing for a new one)
        void Revert();
        /// The content now written to `<app>/artgen/presets/<name>.json`: it is the saved state, of the app
        void MarkSaved();
        /// Called once New() or Duplicate() has its name: what the form holds now is no edit of the person, unless a duplicate was made from unsaved edits
        void MarkUntouched();

        /// Whether leaving would lose work of the person. IsDirty() is also true for a form no file holds, which the panel makes by itself
        [[nodiscard]] bool HasUnsavedEdits() const;

        /// The preset file's document as compact text with the keys in byte order: the keys of the form on top of `_extra`, the keys of the file that
        /// the form does not know and keeps as they were
        [[nodiscard]] String ToJsonText() const;
        /// The content differs from what it was loaded with, or it was never saved
        [[nodiscard]] bool IsDirty() const;
        [[nodiscard]] bool HasBase() const {
            return !_baseName.empty();
        }
        /// The name it was loaded with (empty for New / Duplicate) and its source ("app", "engine")
        [[nodiscard]] const String& GetBaseName() const {
            return _baseName;
        }
        [[nodiscard]] const String& GetBaseSource() const {
            return _baseSource;
        }
        /// Nothing was loaded or made: not the same as a preset without a workflow, which a provider without workflows has
        [[nodiscard]] bool IsEmpty() const {
            return !_holdsPreset;
        }

        /// What makes the preset's files; the default provider for a preset that names none
        [[nodiscard]] const String& GetProvider() const {
            return _provider;
        }
        /// Another provider, described by the service. One with workflows takes the first of @p workflows a person picks (no broken one, no
        /// reference variant); one without drops the workflow. What the target cannot take is dropped, as the service would refuse it: the
        /// params it has no input for, a size it does not list, a negative, a reference weight, and the further pictures past what it holds
        void SetProvider(const ArtGenProvider& described, const Vector<ArtGenWorkflow>& workflows);

        [[nodiscard]] const String& GetWorkflow() const {
            return _workflow;
        }
        /// Another workflow drops the params it does not have (and the size when it has none)
        void SetWorkflow(StringView workflow, const ArtGenWorkflow* described);

        /// The override of @p input, or null (the workflow's default applies)
        [[nodiscard]] const ArtGenInputValue* FindParam(StringView input) const;
        void SetParam(StringView input, ArtGenInputValue value);
        void ClearParam(StringView input);
        [[nodiscard]] const Vector<Param>& GetParams() const {
            return _params;
        }

        /// What Accept does to an image of this preset (trim, padding, max size); the defaults when the preset has no `accept`
        [[nodiscard]] const ArtGenImageSettings& GetImageAccept() const {
            return _accept;
        }
        void SetImageAccept(const ArtGenImageSettings& settings);
        /// Drops the key: the defaults apply again
        void ClearImageAccept();
        /// The file gets an `accept` key: it had one, or the settings differ from the defaults
        [[nodiscard]] bool HasImageAccept() const {
            return _acceptInFile || _accept != ArtGenImageSettings{};
        }

        /// The preset's own `reference`; none when the file has none or its `reference` is not readable
        [[nodiscard]] const Optional<ArtGenReference>& GetReference() const {
            return _reference;
        }
        void SetReference(const ArtGenReference& reference);
        /// Drops the key, an unreadable one too
        void ClearReference();
        /// The file has a `reference` that does not read as one: kept as it is until it is replaced or removed
        [[nodiscard]] bool HasUnreadableReference() const {
            return _extra.Contains("reference");
        }

        /// What the content adds to the price of a request, its own reference as the form holds it now
        [[nodiscard]] ArtGenPriceFacts GetPriceFacts() const {
            return {_regenerateExtra, _reference ? ArtGenPicturesOf(*_reference) : 0};
        }

        /// Call after an edit of a field: the dirty check is made again only then
        void Touch() {
            ++_revision;
        }

        /// Moves at every edit, load and save: a view of the form is made again only when it moved
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

        char name[kNameSize] = {};
        String title;
        String prompt;
        String negative;
        int32_t width = 0;  // 0: no size, the workflow's own
        int32_t height = 0;

    private:
        /// Takes the preset object @p data (the text of a JSON object; anything else is an empty form)
        void FromText(StringView data);
        void FromView(JsonView data);
        /// Takes a valid `accept` object; false (nothing changed) for one that is not, which the caller keeps among the extra keys
        bool ReadAccept(JsonView value);
        /// The same for `reference`
        bool ReadReference(JsonView value);
        /// Drops the params that have none of @p inputs
        void KeepParams(const Vector<ArtGenWorkflowInput>& inputs);
        /// A model preset refuses these and its Settings show none of them, so they could not be removed by hand
        void DropPictureKeys();

        bool _holdsPreset = false;
        String _provider = String(kArtGenDefaultProvider);
        bool _providerInFile = false;  // the file names its provider, so it stays written when it is the default one
        String _workflow;
        int32_t _regenerateExtra = 0;  // of the loaded content, which the form keeps and does not edit
        Vector<Param> _params;
        JsonMemberMap _extra;  // keys of the file the form does not show, a malformed `accept` or `reference` among them
        ArtGenImageSettings _accept;
        bool _acceptInFile = false;         // the loaded file had a valid `accept`, or the person set one
        String _acceptAsLoaded;             // its text, written back while the settings are as loaded, so an untouched file stays as it was
        ArtGenImageSettings _acceptLoaded;  // the settings _acceptAsLoaded reads as
        Optional<ArtGenReference> _reference;
        String _referenceAsLoaded;                   // the file's own text of `reference` (a null weight, other keys), written back while _reference is as loaded
        Optional<ArtGenReference> _referenceLoaded;  // what _referenceAsLoaded reads as
        String _base;                                // the saved content as ToJsonText() wrote it; empty for a new one
        String _baseName;
        String _baseSource;
        String _untouched;  // what MarkUntouched() saw, as ToJsonText() wrote it; empty: no such state
        String _untouchedName;
        bool _copyOfEdits = false;
        uint64_t _revision = 0;
        mutable uint64_t _dirtyRevision = UINT64_MAX;
        mutable bool _dirty = false;
    };

}  // namespace BECore
