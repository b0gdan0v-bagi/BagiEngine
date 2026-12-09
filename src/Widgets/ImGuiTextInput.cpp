#include "ImGuiTextInput.h"

#include <BECore/Memory/ArenaAllocator.h>

namespace BECore {

    namespace {

        struct TextDraft {
            ImGuiID field = 0;  ///< 0: free
            const void* owner = nullptr;
            String original;
            String typed;
            int frame = 0;  ///< the last one the field was drawn in
        };

        /// A press may take up one field ahead of the draw of the one it leaves
        constexpr size_t kDraftCount = 2;

        struct TextDrafts {
            Array<TextDraft, kDraftCount> drafts;
            uint64_t commits = 0;
        };

        TextDrafts& GetTextDrafts() {
            static TextDrafts drafts;
            return drafts;
        }

        TextDraft* FindDraft(ImGuiID field) {
            for (TextDraft& draft : GetTextDrafts().drafts) {
                if (draft.field == field) {
                    return &draft;
                }
            }
            return nullptr;
        }

        /// A free draft, else the one whose field was drawn longest ago
        TextDraft& TakeDraft() {
            Array<TextDraft, kDraftCount>& drafts = GetTextDrafts().drafts;
            TextDraft* taken = &drafts.front();
            for (TextDraft& draft : drafts) {
                if (draft.field == 0) {
                    return draft;
                }
                if (draft.frame < taken->frame) {
                    taken = &draft;
                }
            }
            return *taken;
        }

        /// ImGui goes on with the text of a held field whatever its buffer says, so a field that is another value now has to be let go of
        void DropTypedText(ImGuiID field) {
            ImGuiContext& context = *ImGui::GetCurrentContext();
            if (context.ActiveId == field) {
                ImGui::ClearActiveID();
            }
            if (context.InputTextDeactivatedState.ID == field) {
                context.InputTextDeactivatedState.ID = 0;
            }
        }

    }  // namespace

    Optional<StringView> InputCommittedText(const char* label, const void* owner, StringView current) {
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        const ImGuiID field = ImGui::GetID(label);
        const int frame = context.FrameCount;
        TextDraft* draft = FindDraft(field);
        if (draft != nullptr && (draft->owner != owner || StringView(draft->original) != current || draft->frame < frame - 1 || draft->frame > frame)) {
            draft->field = 0;
            draft = nullptr;
        }
        if (draft == nullptr) {
            DropTypedText(field);
        }

        const ScratchScope scratch;
        const StringView shown = draft != nullptr ? StringView(draft->typed) : current;
        ArenaString text(shown.data(), shown.size());
        InputGrowingText(label, text);

        const bool held = ImGui::IsItemActive();
        if (draft == nullptr) {
            if (!held) {
                return {};
            }
            draft = &TakeDraft();
            draft->field = field;
            draft->owner = owner;
            draft->original.assign(current.data(), current.size());
        }
        draft->typed.assign(text.data(), text.size());
        draft->frame = frame;
        if (held) {
            return {};
        }

        draft->field = 0;
        // Not IsItemDeactivatedAfterEdit: a press that takes and lets go of an item in one frame leaves no record of the field it ended
        const bool left = context.ActiveIdPreviousFrame == field || context.DeactivatedItemData.ID == field;
        if (!left || StringView(draft->typed) == current) {
            return {};
        }
        ++GetTextDrafts().commits;
        return StringView(draft->typed);
    }

    uint64_t GetTextCommitCount() {
        return GetTextDrafts().commits;
    }

}  // namespace BECore
