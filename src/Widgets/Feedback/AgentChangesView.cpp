#include "AgentChangesView.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "agentChanges";
        constexpr float kSlotHeightShare = 0.5f;
        /// The cards keep this much to scroll in however little room is left
        constexpr float kLeastCardsHeightInLines = 4.0f;
        /// Room for one line of a card or its tooltip; a longer one is cut
        constexpr size_t kLineTextSize = 256;
        constexpr size_t kTooltipTextSize = 640;
        constexpr StringView kOwnToolsNote = "Files an agent wrote with its own tools are not listed.";
        constexpr const char* kKeepTooltip = "Keep this change: it leaves the list and no Revert takes it back";
        constexpr const char* kRevertTooltip = "Take this change back; Redo brings it again";
        constexpr const char* kKeepAllTooltip = "Keep every change and file of this list: no Revert takes them back";
        constexpr StringView kCutMark = "...";
        constexpr const char* kKeepFileTooltip = "Take this file off the list: no undo holds it, so it can only be kept";
        constexpr const char* kAutoKeepTooltip =
            "Changes of agents are kept as they appear: no card waits and no Revert takes them back. Undo still does, and restore points (History > Project files) "
            "for a project folder only";
        constexpr const char* kClearKeptTooltip = "Empty the list of what was kept; the content stays as it is";

        /// What was pressed, carried out once every card is drawn: what it points at lives until the cards are read again
        struct Press {
            bool keepAll = false;
            bool clearKept = false;
            Optional<bool> autoKeep;
            const AgentChangeGroup* keep = nullptr;
            const AgentChangeGroup* revert = nullptr;
            const AgentFileChange* keepFile = nullptr;
            const AgentChangeRow* node = nullptr;
            StringView file;
        };

        /// Text composed on the stack, cut where it does not fit
        template <size_t Capacity>
        struct StackText {
            Array<char, Capacity> buffer;
            size_t size = 0;

            template <typename... Args>
            void Add(FormatString<Args...> format, Args&&... args) {
                const FormatResult added = FormatToN(buffer.data() + size, Capacity - size, format, std::forward<Args>(args)...);
                size = added.truncated ? Capacity : size + added.size;
            }

            [[nodiscard]] const char* Begin() const {
                return buffer.data();
            }

            [[nodiscard]] const char* End() const {
                return buffer.data() + size;
            }
        };

        /// The last segment of a node path, escapes and all
        StringView NameOfPath(StringView path) {
            for (size_t i = path.size(); i > 0; --i) {
                if (path[i - 1] != '/') {
                    continue;
                }
                size_t escapes = 0;
                while (escapes + 1 < i && path[i - 2 - escapes] == '\\') {
                    ++escapes;
                }
                if (escapes % 2 == 0) {
                    return path.substr(i);
                }
            }
            return path;
        }

        /// What came of the thing a row names; empty for a value that was written
        StringView WordOfAction(EditAction action) {
            switch (action) {
                case EditAction::Write:
                    return {};
                case EditAction::Add:
                    return "added";
                case EditAction::Remove:
                    return "removed";
                case EditAction::Move:
                    return "moved";
            }
            return {};
        }

        /// `Component.field added`, whatever of it the row has
        template <size_t Capacity>
        void AddSubject(StackText<Capacity>& text, const AgentChangeRow& row) {
            text.Add("{}{}{}", row.component, row.component.empty() || row.field.empty() ? "" : ".", StringView(row.field));
            const StringView word = WordOfAction(row.action);
            if (!word.empty()) {
                text.Add("{}{}", row.component.empty() && row.field.empty() ? "" : " ", word);
            }
        }

        /// A value up to its first line break: a line of a card is one line
        StringView FirstLine(const String& value) {
            const StringView text(value);
            return text.substr(0, text.find('\n'));
        }

        template <size_t Capacity>
        void AddValues(StackText<Capacity>& text, const AgentChangeRow& row) {
            text.Add("{} -> {}{}", FirstLine(row.before), FirstLine(row.after), row.cut ? " ..." : "");
        }

        void ComposeLine(StackText<kLineTextSize>& text, const AgentChangeGroup& group, const AgentChangeLine& line) {
            const AgentChangeRow& row = group.rows[line.row];
            const StringView name = NameOfPath(row.nodePath);
            switch (line.kind) {
                case AgentChangeLineKind::Row:
                    text.Add("{}{}", name, name.empty() ? "" : ", ");
                    AddSubject(text, row);
                    break;
                case AgentChangeLineKind::Field:
                    AddSubject(text, row);
                    if (line.nodes > 1) {
                        text.Add(", {} nodes", line.nodes);
                    } else {
                        text.Add(", {} changes", line.rows);
                    }
                    break;
                case AgentChangeLineKind::Node:
                    text.Add("{}, {} changes", name, line.rows);
                    break;
                case AgentChangeLineKind::More:
                    text.Add("and {} more", line.rows);
                    break;
            }
        }

        void DrawText(const ImVec2& at, const ImVec4& colour, const char* begin, const char* end) {
            ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(colour), begin, end);
        }

        /// A line that takes a press over its whole width. Its text is client data, so it is drawn over an item of a fixed id rather than being its label
        void DrawLine(const AgentChangeGroup& group, const AgentChangeLine& line, Press& press) {
            const AgentChangeRow& row = group.rows[line.row];
            StackText<kLineTextSize> text;
            ComposeLine(text, group, line);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0.0f, ImGui::GetTextLineHeight()));
            const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
            DrawText(at, ImGui::GetStyleColorVec4(ImGuiCol_Text), text.Begin(), text.End());
            const bool values = line.kind == AgentChangeLineKind::Row && row.hasValues;
            if (values) {
                StackText<kLineTextSize> change;
                AddValues(change, row);
                const float width = ImGui::CalcTextSize(text.Begin(), text.End()).x + ImGui::GetStyle().ItemSpacing.x;
                DrawText(ImVec2(at.x + width, at.y), GetImGuiPalette().textDisabled, change.Begin(), change.End());
            }
            if (line.kind == AgentChangeLineKind::More) {
                return;
            }
            if (hovered) {
                StackText<kTooltipTextSize> tooltip;
                tooltip.Add("{}{}", StringView(row.nodePath), row.nodePath.empty() ? "" : "\n");
                AddSubject(tooltip, row);
                if (values) {
                    tooltip.Add("\n");
                    AddValues(tooltip, row);
                }
                ImGui::SetTooltip("%.*s", static_cast<int>(tooltip.size), tooltip.Begin());
            }
            if (clicked) {
                if (row.node != 0) {
                    press.node = &row;
                } else {
                    press.file = group.path;
                }
            }
        }

        /// A child with a teal edge, as tall as what it holds
        bool BeginAgentBox(const char* id) {
            ImGui::PushStyleColor(ImGuiCol_Border, GetImGuiPalette().agent);
            ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
            const bool shown = ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            return shown;
        }

        void DrawNote(const ImVec4& colour, const char* begin, const char* end) {
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(begin, end);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }

        void DrawNote(const ImVec4& colour, StringView text) {
            DrawNote(colour, text.data(), text.data() + text.size());
        }

        void DrawCard(const AgentChangeGroup& group, Press& press) {
            const ImGuiPalette& palette = GetImGuiPalette();
            // Serials never repeat over the histories, so the first one tells the cards apart
            ImGui::PushID(static_cast<int>(group.id.first));
            if (BeginAgentBox("##card")) {
                StackText<kLineTextSize> header;
                header.Add("{} {}", group.rows.size(), group.rows.size() == 1 ? "change" : "changes");
                ImGui::TextUnformatted(header.Begin(), header.End());
                ImGui::SameLine();
                DrawNote(palette.agent, group.author);
                if (!group.path.empty()) {
                    DrawNote(palette.textDisabled, group.path);
                }
                for (size_t i = 0; i < group.lines.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    DrawLine(group, group.lines[i], press);
                    ImGui::PopID();
                }
                if (group.mixed) {
                    DrawNote(palette.warning, "Your edit joined this agent's group: Revert takes it back too.");
                }
                if (group.saved) {
                    DrawNote(palette.warning, "Already saved: Revert changes the editor's content, and a Save writes it back.");
                }
                DrawNote(palette.textDisabled, kOwnToolsNote);
                if (IconTextButton(ICON_LC_CHECK, "Keep", kKeepTooltip)) {
                    press.keep = &group;
                }
                ImGui::SameLine();
                const bool blocked = group.block != AgentRevertBlock::None;
                ImGui::BeginDisabled(blocked);
                // The sentences of the blocks are literals, so their text ends where the view does
                if (IconTextButton(ICON_LC_UNDO_2, "Revert", blocked ? AgentRevertBlockText(group.block).data() : kRevertTooltip)) {
                    press.revert = &group;
                }
                ImGui::EndDisabled();
            }
            ImGui::EndChild();
            ImGui::PopID();
        }

        /// The path and the author of a file row, which a press reveals in Files
        void DrawFileLine(const AgentFileChange& file, Press& press) {
            StackText<kLineTextSize> author;
            author.Add("  ({})", StringView(file.author));
            const auto width = [](StringView measured) { return ImGui::CalcTextSize(measured.data(), measured.data() + measured.size()).x; };
            Array<char, kLineTextSize> shortened;
            const StringView path = ShortenPathMiddle(file.path, ImGui::GetContentRegionAvail().x - width({author.Begin(), author.size}), {shortened.data(), shortened.size()}, width);
            StackText<kLineTextSize> text;
            text.Add("{}{}", path, StringView(author.Begin(), author.size));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##file", false, ImGuiSelectableFlags_None, ImVec2(0.0f, ImGui::GetFrameHeight()))) {
                press.file = file.path;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                StackText<kTooltipTextSize> tooltip;
                tooltip.Add("{}\n{}", StringView(file.path), StringView(file.author));
                ImGui::SetTooltip("%.*s", static_cast<int>(tooltip.size), tooltip.Begin());
            }
            DrawText(ImVec2(at.x, at.y + ImGui::GetStyle().FramePadding.y), ImGui::GetStyleColorVec4(ImGuiCol_Text), text.Begin(), text.End());
        }

        void DrawFiles(Span<const AgentFileChange> files, Press& press) {
            const ImGuiPalette& palette = GetImGuiPalette();
            if (BeginAgentBox("##files")) {
                ImGui::TextUnformatted("Files made or deleted by an agent");
                for (const AgentFileChange& file : files) {
                    ImGui::PushID(static_cast<int>(file.id));
                    if (IconTextButton(ICON_LC_CHECK, "Keep", kKeepFileTooltip)) {
                        press.keepFile = &file;
                    }
                    ImGui::SameLine();
                    DrawFileLine(file, press);
                    ImGui::PopID();
                }
                DrawNote(palette.textDisabled, kOwnToolsNote);
            }
            ImGui::EndChild();
        }

        /// What was kept without asking, with no button but the one that empties the list
        void DrawKept(Span<const AgentChangeGroup> groups, Span<const AgentFileChange> files, Press& press) {
            const ImGuiPalette& palette = GetImGuiPalette();
            ImGui::PushID("kept");
            if (BeginAgentBox("##kept")) {
                ImGui::TextUnformatted("Kept without asking");
                for (const AgentChangeGroup& group : groups) {
                    ImGui::PushID(static_cast<int>(group.id.first));
                    DrawNote(palette.agent, group.author);
                    if (!group.path.empty()) {
                        DrawNote(palette.textDisabled, group.path);
                    }
                    for (size_t i = 0; i < group.lines.size(); ++i) {
                        ImGui::PushID(static_cast<int>(i));
                        DrawLine(group, group.lines[i], press);
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
                for (const AgentFileChange& file : files) {
                    ImGui::PushID(static_cast<int>(file.id));
                    DrawFileLine(file, press);
                    ImGui::PopID();
                }
                if (IconTextButton(ICON_LC_X, "Clear list", kClearKeptTooltip)) {
                    press.clearKept = true;
                }
            }
            ImGui::EndChild();
            ImGui::PopID();
        }

        void ShowNode(uint64_t id) {
            Scene* const scene = AgentChanges::GetInstance().GetActiveScene();
            if (scene == nullptr) {
                return;
            }
            if (const SceneNode* const node = FindNodeByRuntimeId(scene->GetRootNode(), id)) {
                SelectSceneNodeRequestEvent::Emit(scene, node);
            }
        }

        void CarryOut(const Press& press) {
            // Each of these is the last use of what the press points at
            if (press.node != nullptr) {
                ShowNode(press.node->node);
            } else if (!press.file.empty()) {
                AssetRevealRequestEvent::Emit(PoolString::Intern(press.file));
            } else if (press.autoKeep) {
                AgentChanges::GetInstance().SetAutoKeep(*press.autoKeep);
            } else if (press.clearKept) {
                AgentChanges::GetInstance().ClearKept();
            } else if (press.keepAll) {
                static_cast<void>(AgentChanges::GetInstance().KeepAll());
            } else if (press.keep != nullptr) {
                static_cast<void>(AgentChanges::GetInstance().Keep(press.keep->id));
            } else if (press.keepFile != nullptr) {
                static_cast<void>(AgentChanges::GetInstance().KeepFile(press.keepFile->id));
            } else if (press.revert != nullptr) {
                if (AgentChanges::GetInstance().Revert(press.revert->id) == AgentSettleResult::Failed) {
                    EditorToastEvent::Emit(ToastLevel::Warning, "The history did not take the change back");
                }
            }
        }

    }  // namespace

    StringView ShortenPathMiddle(StringView path, float width, Span<char> buffer, FunctionRef<float(StringView text)> measure) {
        if (measure(path) <= width) {
            return path;
        }
        const auto isBoundary = [path](size_t at) { return at >= path.size() || (static_cast<uint8_t>(path[at]) & 0xC0) != 0x80; };
        const auto compose = [path, buffer](size_t head, size_t tail) {
            const FormatResult made = FormatToN(buffer.data(), buffer.size(), "{}{}{}", path.substr(0, head), kCutMark, path.substr(tail));
            return made.truncated ? StringView() : StringView(buffer.data(), made.size);
        };
        const auto fits = [&](size_t head, size_t tail) {
            const StringView text = compose(head, tail);
            return !text.empty() && measure(text) <= width;
        };

        const size_t slash = path.rfind('/');
        size_t tail = slash == StringView::npos ? path.size() / 2 : slash;
        while (!isBoundary(tail)) {
            ++tail;
        }
        // Not even the name fits: its end is what tells the files apart, the extension last of all
        while (tail < path.size() && !fits(0, tail)) {
            do {
                ++tail;
            } while (!isBoundary(tail));
        }
        size_t head = 0;
        for (size_t next = 1; next <= tail; ++next) {
            if (!isBoundary(next)) {
                continue;
            }
            if (!fits(next, tail)) {
                break;
            }
            head = next;
        }
        return compose(head, tail);
    }

    void AgentChangesView::Register(PanelSlots& slots) {
        _slot = slots.Register(kSlotName, [this] { Draw(kSlotHeightShare); });
    }

    void AgentChangesView::Draw(float heightShare) {
        const AgentChanges& changes = AgentChanges::GetInstance();
        bool autoKeep = changes.IsAutoKeep();
        if (!changes.HasRows() && !autoKeep) {
            return;
        }
        Press press;
        if (ImGui::Checkbox("Keep agent changes without asking", &autoKeep)) {
            press.autoKeep = autoKeep;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", kAutoKeepTooltip);
        }
        // Outside the scrolling child, so it is in reach however many cards there are
        if (changes.GetGroups().size() + changes.GetFiles().size() > 1 && IconTextButton(ICON_LC_CHECK, "Keep all", kKeepAllTooltip)) {
            press.keepAll = true;
        }
        const float least = ImGui::GetTextLineHeightWithSpacing() * kLeastCardsHeightInLines;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, eastl::max(least, ImGui::GetContentRegionAvail().y * heightShare)));
        if (ImGui::BeginChild("##agentChanges", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY)) {
            for (const AgentChangeGroup& group : changes.GetGroups()) {
                DrawCard(group, press);
            }
            if (!changes.GetFiles().empty()) {
                DrawFiles(changes.GetFiles(), press);
            }
            if (!changes.GetKeptGroups().empty() || !changes.GetKeptFiles().empty()) {
                DrawKept(changes.GetKeptGroups(), changes.GetKeptFiles(), press);
            }
        }
        ImGui::EndChild();
        CarryOut(press);
    }

}  // namespace BECore
