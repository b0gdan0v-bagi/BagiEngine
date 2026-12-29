#include "ArtGenReference.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr StringView kModeKey = "mode";
        constexpr StringView kImageKey = "image";
        constexpr StringView kWeightKey = "weight";
        constexpr StringView kMoreImagesKey = "moreImages";
        constexpr StringView kBadMoreImages = "'reference.moreImages' must be a list of non-empty strings";

        String Slashed(StringView path) {
            String result(path);
            for (char& letter : result) {
                if (letter == '\\') {
                    letter = '/';
                }
            }
            return result;
        }

        /// @p root with '/' steps and no trailing '/', so that a file inside it is `root + '/' + name`
        String SlashedRoot(StringView root) {
            String result = Slashed(root);
            while (!result.empty() && result.back() == '/') {
                result.pop_back();
            }
            return result;
        }

        /// A `/` first or a drive letter (`C:`); @p path has `/` steps only
        bool IsAbsolute(StringView path) {
            return !path.empty() && (path[0] == '/' || (path.size() > 1 && path[1] == ':'));
        }

        bool IsSpace(char letter) {
            return letter == ' ' || letter == '\t' || letter == '\r' || letter == '\n';
        }

        bool IsQuote(char letter) {
            return letter == '"' || letter == '\'';
        }

        /// @p text without the spaces around it, then without the quotes around that, then without the spaces inside them
        StringView Unwrapped(StringView text) {
            const auto trim = [](StringView view, auto drops) {
                while (!view.empty() && drops(view.front())) {
                    view.remove_prefix(1);
                }
                while (!view.empty() && drops(view.back())) {
                    view.remove_suffix(1);
                }
                return view;
            };
            return trim(trim(trim(text, IsSpace), IsQuote), IsSpace);
        }

        /// True when a `..` step is in @p path: it would leave the folder the path was made relative to
        bool HasParentStep(StringView path) {
            size_t start = 0;
            while (start <= path.size()) {
                size_t end = path.find('/', start);
                if (end == StringView::npos) {
                    end = path.size();
                }
                if (path.substr(start, end - start) == "..") {
                    return true;
                }
                start = end + 1;
            }
            return false;
        }

        /// True when a preset may name @p image: the rule of `artgen_reference.py`, which the run is held to
        bool IsInsideApp(StringView appRoot, StringView image) {
            // Before the disk is asked: a network path would make Windows connect to the host it names
            if (appRoot.empty() || PathIsNetwork(image) || image.find('\0') != StringView::npos) {
                return false;
            }
            const Path named(image);
            if (!named.IsAbsolute() && (IsAbsolute(image) || image.find('\\') != StringView::npos || HasParentStep(image))) {
                return false;
            }
            const auto real = WeaklyCanonicalPath(named.IsAbsolute() ? named.View() : (Path(appRoot) / image).View());
            const auto root = WeaklyCanonicalPath(appRoot);
            return real && root && Path(*real).IsUnder(Path(*root));
        }

    }  // namespace

    void WriteArtGenReference(JsonWriter& writer, const ArtGenReference& reference) {
        writer.BeginObject();
        writer.Member(kImageKey, StringView(reference.image.data(), reference.image.size()));
        writer.Member(kModeKey, StringView(reference.mode.data(), reference.mode.size()));
        if (!reference.moreImages.empty()) {
            writer.Key(kMoreImagesKey);
            writer.BeginArray();
            for (const String& image : reference.moreImages) {
                writer.Value(StringView(image.data(), image.size()));
            }
            writer.EndArray();
        }
        if (reference.weight) {
            writer.Member(kWeightKey, *reference.weight);
        }
        writer.EndObject();
    }

    std::expected<ArtGenReference, String> ReadArtGenReference(JsonView value) {
        if (!value.IsObject()) {
            return std::unexpected(String("'reference' must be an object"));
        }
        ArtGenReference reference;
        if (const auto mode = GetParamString(value, kModeKey); mode && !mode->empty()) {
            reference.mode = *mode;
        } else {
            return std::unexpected(String("'reference.mode' must be a non-empty string"));
        }
        if (const auto image = GetParamString(value, kImageKey); image && !image->empty()) {
            reference.image = *image;
        } else {
            return std::unexpected(String("'reference.image' must be a non-empty string"));
        }
        if (const Optional<JsonView> weight = FindParam(value, kWeightKey); weight && !weight->IsNull()) {
            reference.weight = GetParamNumber(value, kWeightKey);
            if (!reference.weight) {
                return std::unexpected(String("'reference.weight' must be a number"));
            }
        }
        if (const Optional<JsonView> more = FindParam(value, kMoreImagesKey); more && !more->IsNull()) {
            if (!more->IsArray()) {
                return std::unexpected(String(kBadMoreImages));
            }
            for (const JsonView item : more->Items()) {
                String path;
                if (!item.ReadText(path) || path.empty()) {
                    return std::unexpected(String(kBadMoreImages));
                }
                reference.moreImages.push_back(std::move(path));
            }
        }
        return reference;
    }

    ArtGenReference ArtGenReferenceWithMode(ArtGenReference reference, StringView mode) {
        reference.mode = String(mode);
        reference.weight.reset();
        if (mode != kArtGenReferenceStyleMode) {
            reference.moreImages.clear();
        }
        return reference;
    }

    Optional<ArtGenReference> ArtGenSlotToSend(const Optional<ArtGenReference>& slot, StringView kind, bool takesWeight) {
        if (kind == kKindAudio || !slot) {
            return {};
        }
        if (kind == kKindModel) {
            return ArtGenReference{String(kArtGenReferenceSourceMode), slot->image};
        }
        ArtGenReference sent = *slot;
        if (!takesWeight) {
            sent.weight.reset();
        }
        return sent;
    }

    void FormatArtGenReferenceMore(const ArtGenReference& reference, char* out, size_t size) {
        if (reference.moreImages.empty()) {
            std::snprintf(out, size, "%s", "");
        } else {
            std::snprintf(out, size, " +%zu more", reference.moreImages.size());
        }
    }

    ArtGenReference ArtGenReferenceOfFile(StringView appRoot, StringView realPath, StringView mode) {
        ArtGenReference reference;
        reference.mode = String(mode);
        const String file = Slashed(realPath);
        const String root = SlashedRoot(appRoot);
        const StringView fileView(file.data(), file.size());
        if (!root.empty() && fileView.size() > root.size() + 1 && fileView.substr(0, root.size()) == StringView(root.data(), root.size()) && fileView[root.size()] == '/') {
            const StringView inside = fileView.substr(root.size() + 1);
            if (!HasParentStep(inside)) {
                reference.image = String(inside);
                return reference;
            }
        }
        reference.image = file;
        return reference;
    }

    Optional<ArtGenReference> ArtGenReferenceOfVariant(StringView appRoot, StringView kind, StringView realPath) {
        if (kind != kKindImage || realPath.empty()) {
            return std::nullopt;
        }
        return ArtGenReferenceOfFile(appRoot, realPath);
    }

    ArtGenReference ArtGenReferenceOfSprite(StringView name, StringView mode) {
        ArtGenReference reference;
        reference.mode = String(mode);
        reference.image = ArtGenGameFile(name, kKindImage);
        return reference;
    }

    Optional<ArtGenReference> ArtGenReferenceOfTypedPath(StringView appRoot, StringView text, StringView mode) {
        const StringView path = Unwrapped(text);
        if (path.empty()) {
            return std::nullopt;
        }
        const String slashed = Slashed(path);
        if (IsAbsolute(StringView(slashed.data(), slashed.size()))) {
            return ArtGenReferenceOfFile(appRoot, slashed, mode);
        }
        ArtGenReference reference;
        reference.mode = String(mode);
        reference.image = slashed;
        return reference;
    }

    Optional<StringView> ArtGenReferenceOutside(StringView appRoot, const ArtGenReference& reference) {
        if (!IsInsideApp(appRoot, StringView(reference.image))) {
            return StringView(reference.image);
        }
        for (const String& image : reference.moreImages) {
            if (!IsInsideApp(appRoot, StringView(image))) {
                return StringView(image);
            }
        }
        return std::nullopt;
    }

    const ArtGenReferenceModeRow& ArtGenReferenceModeOf(StringView mode) {
        for (const ArtGenReferenceModeRow& row : kArtGenReferenceModes) {
            if (row.mode == mode) {
                return row;
            }
        }
        return kArtGenReferenceModes[0];
    }

    int32_t ArtGenReferenceModeIndexOf(StringView mode) {
        for (size_t i = 0; i < kArtGenReferenceModes.size(); ++i) {
            if (kArtGenReferenceModes[i].mode == mode) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    Optional<ArtGenReference> ArtGenReferenceWithEdit(const ArtGenReference& reference, ArtGenReferenceControls now, ArtGenReferenceControls shown) {
        if (now.modeIndex != shown.modeIndex && now.modeIndex >= 0 && static_cast<size_t>(now.modeIndex) < kArtGenReferenceModes.size()) {
            return ArtGenReferenceWithMode(reference, kArtGenReferenceModes[now.modeIndex].mode);
        }
        if (now.weight == shown.weight) {
            return std::nullopt;
        }
        const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(reference.mode));
        ArtGenReference changed = reference;
        changed.weight = static_cast<double>(std::clamp(now.weight, row.minWeight, row.maxWeight));
        return changed;
    }

    double ArtGenReferenceDefaultWeight(StringView mode) {
        return ArtGenReferenceModeOf(mode).defaultWeight;
    }

    String ArtGenReferenceFilePath(StringView appRoot, StringView image) {
        const String file = Slashed(image);
        if (IsAbsolute(StringView(file.data(), file.size())) || appRoot.empty()) {
            return file;
        }
        const String root = SlashedRoot(appRoot);
        return Format("{}/{}", root, file);
    }

    StringView ArtGenReferenceFileName(StringView image) {
        const size_t slash = image.find_last_of("/\\");
        return slash == StringView::npos ? image : image.substr(slash + 1);
    }

}  // namespace BECore
