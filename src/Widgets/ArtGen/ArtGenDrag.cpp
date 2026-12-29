#include <BECore/File/File.h>
#include <BECore/Renderer/ITexture.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kFallbackName = "sprite";
        // "_" and the digits of a suffix: a name cut to kMaxSpriteNameLength - kSuffixRoom still has `_<n>` to spare
        constexpr size_t kSuffixRoom = 6;
        constexpr float kDragPreviewSize = 64.0f;

        template <size_t N>
        void CopyCut(char (&buffer)[N], StringView text) {
            const size_t length = std::min(text.size(), N - 1);
            std::copy_n(text.data(), length, buffer);
            buffer[length] = '\0';
        }

        ArtGenDropPlan Refuse(String reason) {
            ArtGenDropPlan plan;
            plan.reason = std::move(reason);
            return plan;
        }

        String InvalidNameReason(StringView name) {
            return Format("'{}' is not a sprite name: 1 to {} of A-Z a-z 0-9 _ -", name, kMaxSpriteNameLength);
        }

        /// Whether a new sprite named @p name would replace something: a sprite of the library, a picture a sprite draws, or a file of @p pictureFolder
        bool IsNameTaken(const TextureLibrary& library, StringView name, const Path& pictureFolder) {
            // Find, not Intern: a name typed live in a popup must not fill the pool with every half-typed text
            const Optional<PoolString> id = PoolString::Find(name);
            if ((id && library.GetSprite(*id) != nullptr) || library.FindOtherCase(name) != nullptr) {
                return true;
            }
            const String picture = ArtGenGameFile(name, kKindImage);
            const Vector<SpriteEntry>& all = library.GetAll();
            if (std::any_of(all.begin(), all.end(), [&picture](const SpriteEntry& entry) { return SpriteDrawsFile(entry, StringView(picture)); })) {
                return true;
            }
            if (pictureFolder.Empty()) {
                return false;
            }
            const Path file = pictureFolder / PathFilename(StringView(picture));
            return GetFileInfo(file).has_value() || FindFileOfOtherCase(file).has_value();
        }

        /// @p base when it takes nothing, else `base_2`, `base_3`, ..., with the base cut first so the suffix does not make a valid name too long
        /// (the cut may itself be free: then it is the result)
        String FreeNameIn(const TextureLibrary& library, StringView base, const Path& pictureFolder) {
            if (!IsNameTaken(library, base, pictureFolder)) {
                return String(base);
            }
            const StringView cut = base.substr(0, std::min(base.size(), kMaxSpriteNameLength - kSuffixRoom));
            String name(cut);
            for (uint32_t suffix = 2; IsNameTaken(library, StringView(name), pictureFolder); ++suffix) {
                name = Format("{}_{}", cut, suffix);
            }
            return name;
        }

    }  // namespace

    ArtGenDragPayload MakeArtGenDragPayload(ArtGenDragKind kind, int64_t seed, StringView set, StringView job, StringView suggestedName) {
        ArtGenDragPayload payload;
        payload.kind = kind;
        payload.seed = seed;
        CopyCut(payload.set, set);
        CopyCut(payload.job, job);
        CopyCut(payload.suggestedName, suggestedName);
        return payload;
    }

    String SuggestedArtGenSpriteName(StringView job, StringView subject) {
        if (!job.empty()) {
            return String(job);
        }
        String name = ArtGenNameFromSubject(subject);
        return name.empty() ? String(kFallbackName) : name;
    }

    void DrawArtGenVariantDragSource(FunctionRef<ArtGenDragPayload()> makePayload, const ITexture* thumbnail) {
        if (!ImGui::BeginDragDropSource()) {
            return;
        }
        // Made only while a drag runs: the name of a run variant is a String, and a steady frame allocates nothing
        const ArtGenDragPayload payload = makePayload();
        ImGui::SetDragDropPayload(kArtGenVariantPayload, &payload, sizeof(payload));
        const auto& palette = GetImGuiPalette();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(kDragPreviewSize, kDragPreviewSize));
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        DrawArtGenChecker(drawList, origin, kDragPreviewSize, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg));
        if (thumbnail != nullptr && thumbnail->GetState() == ResourceState::Loaded) {
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(thumbnail->GetNativeHandle()));
            drawList->AddImage(id, origin, ImVec2(origin.x + kDragPreviewSize, origin.y + kDragPreviewSize));
        }
        ImGui::TextUnformatted(payload.suggestedName);
        ImGui::EndDragDropSource();
    }

    ArtGenDropPlan PlanArtGenDrop(const ArtGenDragPayload& payload, StringView targetSprite, const TextureLibrary& library, const Path& pictureFolder) {
        if (payload.kind == ArtGenDragKind::Audio) {
            return Refuse(String(kArtGenSoundIsNotASprite));
        }
        ArtGenDropPlan plan;
        if (!targetSprite.empty()) {
            if (!IsValidSpriteName(targetSprite)) {
                return Refuse(InvalidNameReason(targetSprite));
            }
            plan.mode = ArtGenDropMode::Replace;
            plan.sprite = String(targetSprite);
            return plan;
        }
        const StringView suggested(payload.suggestedName);
        if (!IsValidSpriteName(suggested)) {
            return Refuse(InvalidNameReason(suggested));
        }
        plan.mode = ArtGenDropMode::New;
        plan.sprite = FreeNameIn(library, suggested, pictureFolder);
        return plan;
    }

}  // namespace BECore
