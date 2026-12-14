#include "AgentChatSlots.h"

#include <EASTL/algorithm.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kTranscriptSlotName = "agentChatTranscript";
        constexpr const char* kTranscriptChildId = "##agentChatTranscript";
        /// The input line and the two button rows below the transcript; the usage line and the citation row, which wrap, add their height while the view has them
        constexpr float kFooterLines = 3.0f;
        /// Closer than this to the end of the list counts as at the bottom
        constexpr float kBottomSlack = 1.0f;

        constexpr const char* kThinkingText = " Waiting for the agent";

        void TextColored(const ImVec4& color, const char* begin, const char* end = nullptr) {
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(begin, end);
            ImGui::PopStyleColor();
        }

        void WrappedText(const String& text) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
            ImGui::PopTextWrapPos();
        }

        const char* StateWord(AgentChatToolState state) {
            switch (state) {
                case AgentChatToolState::Running:
                    return "running";
                case AgentChatToolState::Done:
                    return "done";
                case AgentChatToolState::Failed:
                    break;
            }
            return "failed";
        }

        const char* StateIcon(AgentChatToolState state) {
            switch (state) {
                case AgentChatToolState::Running:
                    return ICON_LC_LOADER;
                case AgentChatToolState::Done:
                    return ICON_LC_CIRCLE_CHECK;
                case AgentChatToolState::Failed:
                    break;
            }
            return ICON_LC_CIRCLE_X;
        }

        ImVec4 StateColor(const ImGuiPalette& palette, AgentChatToolState state) {
            switch (state) {
                case AgentChatToolState::Running:
                    return palette.warning;
                case AgentChatToolState::Done:
                    return palette.success;
                case AgentChatToolState::Failed:
                    break;
            }
            return palette.error;
        }

        void DrawTool(const ImGuiPalette& palette, const AgentChatToolCall& tool) {
            ImGui::PushStyleColor(ImGuiCol_Text, StateColor(palette, tool.state));
            ImGui::TextUnformatted(StateIcon(tool.state));
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::TextUnformatted(tool.name.c_str(), tool.name.c_str() + tool.name.size());
            ImGui::SameLine();
            TextColored(palette.textDisabled, StateWord(tool.state));
            if (!tool.summary.empty()) {
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, palette.textDisabled);
                WrappedText(tool.summary);
                ImGui::PopStyleColor();
            }
        }

        void DrawMessage(const ImGuiPalette& palette, const AgentChatMessage& message) {
            const bool user = message.role == AgentChatRole::User;
            if (user || !message.text.empty()) {
                TextColored(user ? palette.accent : palette.textDisabled, user ? ICON_LC_USER : ICON_LC_BOT);
                ImGui::SameLine();
                WrappedText(message.text);
            }
            for (const AgentChatToolCall& tool : message.tools) {
                DrawTool(palette, tool);
            }
            ImGui::Spacing();
        }

    }  // namespace

    void AgentChatSlots::Register() {
        _transcriptSlot = PanelSlots::GetInstance().Register(kTranscriptSlotName, [this] { DrawTranscript(); });
    }

    void AgentChatSlots::DrawTranscript() {
        const AgentChatSession& session = _model.GetSession();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiPalette& palette = GetImGuiPalette();
        float footerHeight = kFooterLines * (ImGui::GetFrameHeight() + style.ItemSpacing.y);
        const AgentChatPanelView& view = _model.GetView();
        const float width = ImGui::GetContentRegionAvail().x;
        if (view.hasUsage) {
            const char* const usage = view.usageText.c_str();
            footerHeight += ImGui::CalcTextSize(usage, usage + view.usageText.size(), false, width).y + style.ItemSpacing.y;
        }
        if (view.hasCitation) {
            // The text wraps beside the square button that drops it
            const char* const citation = view.citationText.c_str();
            const float textWidth = width - ImGui::GetFrameHeight() - style.ItemSpacing.x;
            const float textHeight = ImGui::CalcTextSize(citation, citation + view.citationText.size(), false, textWidth).y + style.FramePadding.y;
            footerHeight += eastl::max(ImGui::GetFrameHeight(), textHeight) + style.ItemSpacing.y;
        }
        ImGui::BeginChild(kTranscriptChildId, ImVec2(0.0f, -footerHeight), ImGuiChildFlags_Borders);

        // The state of the last frame: the list grows below the view, so this frame's text is not in the scroll range yet
        bool follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - kBottomSlack;
        const Vector<AgentChatMessage>& messages = session.GetMessages();
        for (const AgentChatMessage& message : messages) {
            DrawMessage(palette, message);
        }

        const AgentChatTurn& turn = session.GetTurn();
        if (session.IsTurnInWork() && (messages.empty() || messages.back().role == AgentChatRole::User)) {
            ImGui::PushStyleColor(ImGuiCol_Text, palette.textDisabled);
            ImGui::TextUnformatted(ICON_LC_LOADER);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextUnformatted(kThinkingText);
            ImGui::PopStyleColor();
        } else if (turn.state == AgentChatTurnState::Failed && !turn.error.empty()) {
            TextColored(palette.error, turn.error.c_str(), turn.error.c_str() + turn.error.size());
        }

        // A message the user has just sent is shown even when the view was scrolled up
        if (!messages.empty() && messages.back().role == AgentChatRole::User && messages.back().turn != _followedUserTurn) {
            _followedUserTurn = messages.back().turn;
            follow = true;
        }
        if (follow) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

}  // namespace BECore
