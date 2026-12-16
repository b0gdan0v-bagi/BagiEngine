#include "TerminalTabsSlot.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "terminalTabs";
        constexpr const char* kBarId = "##terminalTabs";
        constexpr const char* kListId = "##terminalLaunchers";
        constexpr const char* kAddLabel = "+";
        constexpr const char* kListLabel = "v";
        constexpr const char* kConsoleWindow = "Console###Console";
        constexpr StringView kEndedMark = " (ended)";
        constexpr StringView kFailedMark = " (failed)";

        String MakeLabel(const TerminalTabView& view) {
            StringView mark;
            if (view.phase == TerminalSessionPhase::Exited) {
                mark = kEndedMark;
            } else if (view.phase == TerminalSessionPhase::Failed) {
                mark = kFailedMark;
            }
            return Format("{}{}###tab{}", view.title, mark, view.id);
        }

    }  // namespace

    void TerminalTabsSlot::Register() {
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] { DrawStrip(); });
    }

    void TerminalTabsSlot::DrawStrip() {
        if (_focusConsole) {
            _focusConsole = false;
            ImGui::SetWindowFocus(kConsoleWindow);
        }
        if (!ImGui::BeginTabBar(kBarId, ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTabListScrollingButtons)) {
            return;
        }
        const Optional<TerminalTabId> active = _tabs.GetActive();
        const bool activeChanged = active != _shownActive;
        _shownActive = active;
        for (size_t i = 0; i < _tabs.GetCount(); ++i) {
            DrawTab(i, activeChanged, active);
        }
        DrawNewTabButtons();
        ImGui::EndTabBar();
    }

    void TerminalTabsSlot::DrawTab(size_t index, bool activeChanged, Optional<TerminalTabId> active) {
        const TerminalTabId id = _tabs.GetView(index).id;
        // A close of a running tab is only a request: without this ImGui drops the tab from the bar at once and selects another
        ImGuiTabItemFlags flags = ImGuiTabItemFlags_NoAssumedClosure;
        if (activeChanged && active == id) {
            flags |= ImGuiTabItemFlags_SetSelected;
        }
        bool open = true;
        const bool selected = ImGui::BeginTabItem(LabelOf(index).c_str(), &open, flags);
        if (!open) {
            _tabs.RequestClose(id);
        } else if (selected && !activeChanged && active != id) {
            // The bar moves its selection by itself (a click, a right click, a close it was asked for); the list follows it
            _tabs.Select(id);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            _tabs.BeginRename(id);
        }
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::MenuItem("Rename")) {
                _tabs.BeginRename(id);
            }
            if (ImGui::MenuItem("Restart")) {
                _tabs.Restart(id);
            }
            const TerminalTabView& view = _tabs.GetView(index);
            ImGui::Separator();
            // A right click selected the tab, so the commands act on it
            if (ImGui::MenuItem("Show calls", nullptr, false, !view.clientName.empty())) {
                EditorCommandEvent::Emit(EditorCommandIds::kTerminalShowCalls);
            }
            if (ImGui::MenuItem("Revert", nullptr, false, !view.clientName.empty())) {
                EditorCommandEvent::Emit(EditorCommandIds::kTerminalRevertTab);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Close")) {
                _tabs.RequestClose(id);
            }
            ImGui::EndPopup();
        }
        if (selected) {
            ImGui::EndTabItem();
        }
    }

    void TerminalTabsSlot::DrawNewTabButtons() {
        constexpr ImGuiTabItemFlags buttonFlags = ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip;
        const bool full = _tabs.IsFull();
        ImGui::BeginDisabled(full);
        const bool add = ImGui::TabItemButton(kAddLabel, buttonFlags);
        if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("At most %zu terminal tabs", kMaxTerminalTabs);
        } else if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("New tab: %s", GetTerminalLauncherLabel(_tabs.GetLauncherChoice()).data());
        }
        const bool list = ImGui::TabItemButton(kListLabel, buttonFlags);
        if (list) {
            _listPosition = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y);
            // Described once per opening: a lookup touches the file system and makes a list
            _launchers = _tabs.DescribeLaunchers();
            ImGui::OpenPopup(kListId);
        }
        ImGui::EndDisabled();
        if (add && !full) {
            AddTab(_tabs.GetLauncherChoice(), false);
        }
        DrawLauncherList();
    }

    void TerminalTabsSlot::DrawLauncherList() {
        ImGui::SetNextWindowPos(_listPosition, ImGuiCond_Appearing);
        if (!ImGui::BeginPopup(kListId)) {
            return;
        }
        for (const TerminalLauncherInfo& info : _launchers) {
            const bool last = info.kind == _tabs.GetLauncherChoice();
            const bool chosen = ImGui::MenuItem(GetTerminalLauncherLabel(info.kind).data(), nullptr, last, info.available);
            if (!info.available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", info.whyNot.c_str());
            }
            if (chosen) {
                AddTab(info.kind, true);
            }
        }
        ImGui::EndPopup();
    }

    void TerminalTabsSlot::AddTab(TerminalLauncherKind kind, bool remember) {
        const std::expected<TerminalTabId, String> added = _tabs.Add(kind);
        if (!added) {
            EditorToastEvent::Emit(ToastLevel::Warning, added.error());
            return;
        }
        if (remember) {
            _tabs.SetLauncherChoice(kind);
        }
    }

    const String& TerminalTabsSlot::LabelOf(size_t index) {
        const TerminalTabView& view = _tabs.GetView(index);
        if (_labels.size() <= index) {
            _labels.resize(index + 1);
        }
        TabLabel& label = _labels[index];
        if (label.text.empty() || label.id != view.id || label.phase != view.phase || label.title != view.title) {
            label.id = view.id;
            label.phase = view.phase;
            label.title = view.title;
            label.text = MakeLabel(view);
        }
        return label.text;
    }

}  // namespace BECore
