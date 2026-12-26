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
        constexpr const char* kKeepFileTooltip = "Take this file off the list: no undo holds it, so it can only be kept";

        /// What was pressed, carried out once every card is drawn: what it points at lives until the cards are read again
        struct Press {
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
                    StackText<kLineTextSize> text;
                    text.Add("{}  ({})", StringView(file.path), StringView(file.author));
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    if (ImGui::Selectable("##file", false, ImGuiSelectableFlags_None, ImVec2(0.0f, ImGui::GetFrameHeight()))) {
                        press.file = file.path;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                        ImGui::SetTooltip("%.*s", static_cast<int>(text.size), text.Begin());
                    }
                    DrawText(ImVec2(at.x, at.y + ImGui::GetStyle().FramePadding.y), ImGui::GetStyleColorVec4(ImGuiCol_Text), text.Begin(), text.End());
                    ImGui::PopID();
                }
                DrawNote(palette.textDisabled, kOwnToolsNote);
            }
            ImGui::EndChild();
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

    void AgentChangesView::Register(PanelSlots& slots) {
        _slot = slots.Register(kSlotName, [this] { Draw(kSlotHeightShare); });
    }

    void AgentChangesView::Draw(float heightShare) {
        const AgentChanges& changes = AgentChanges::GetInstance();
        if (!changes.HasPending()) {
            return;
        }
        const float least = ImGui::GetTextLineHeightWithSpacing() * kLeastCardsHeightInLines;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, eastl::max(least, ImGui::GetContentRegionAvail().y * heightShare)));
        Press press;
        if (ImGui::BeginChild("##agentChanges", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY)) {
            for (const AgentChangeGroup& group : changes.GetGroups()) {
                DrawCard(group, press);
            }
            if (!changes.GetFiles().empty()) {
                DrawFiles(changes.GetFiles(), press);
            }
        }
        ImGui::EndChild();
        CarryOut(press);
    }

}  // namespace BECore
