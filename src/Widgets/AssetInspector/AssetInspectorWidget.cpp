#include "AssetInspectorWidget.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Generated/AssetInspectorWidget.gen.hpp>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetKindIcon.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        // Sizes in em, so a window follows the font scale
        constexpr float kWindowWidthEm = 30.0f;
        constexpr float kWindowHeightEm = 34.0f;
        constexpr float kFirstWindowEm = 6.0f;
        constexpr float kCascadeEm = 2.0f;
        constexpr float kValueColumnEm = 4.0f;
        /// A new window beyond this many starts the cascade again, so none starts off the screen
        constexpr uint32_t kCascadeLength = 8;
        /// The list of users scrolls beyond this height, so a file many name keeps its view on screen; the cut line shows that the list goes on
        constexpr float kUsesHeightLines = 5.5f;
        /// The same for the pending fields of a file
        constexpr float kPendingHeightLines = 6.5f;

        void DrawProperty(const char* name, StringView value) {
            ImGui::TextDisabled("%s", name);
            ImGui::SameLine(ImGui::GetFontSize() * kValueColumnEm);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(value.data(), value.data() + value.size());
            ImGui::PopTextWrapPos();
        }

        void DrawUses(const Vector<AssetUse>& uses) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * kUsesHeightLines));
            if (ImGui::BeginChild("##uses", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY)) {
                for (const AssetUse& use : uses) {
                    ImGui::TextWrapped("%s, line %u", use.file.c_str(), use.line);
                }
            }
            ImGui::EndChild();
        }

        /// The fields of the file @p path that an agent changed and the person has not decided on, with what stood there; nothing when there are none
        void DrawPendingFields(StringView path) {
            const AgentChanges& changes = AgentChanges::GetInstance();
            bool any = false;
            changes.ForEachFileChange(path, [&any](const AgentChangeRow&) { any = true; });
            if (!any) {
                return;
            }
            SectionTitle("Changed by agent");
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * kPendingHeightLines));
            if (ImGui::BeginChild("##pending", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY)) {
                changes.ForEachFileChange(path, [](const AgentChangeRow& row) { DrawPendingMark(row, row.field); });
            }
            ImGui::EndChild();
        }

    }  // namespace

    AssetInspectorWidget::~AssetInspectorWidget() {
        if (_registered) {
            UnregisterAssetInspectorControl(*_control);
        }
    }

    bool AssetInspectorWidget::Initialize(IDeserializer& /*deserializer*/) {
        Subscribe<AssetOpenRequestEvent, &AssetInspectorWidget::OnOpenRequest>(this);
        Subscribe<AssetMovedEvent, &AssetInspectorWidget::OnAssetMoved>(this);
        Subscribe<EditorCommandEvent, &AssetInspectorWidget::OnCommand>(this);
        _host.Watch();
        if (_control == nullptr) {
            _control = &CoreManager::GetControlService();
        }
        RegisterAssetInspectorControl(*_control, *this);
        _registered = true;
        _detailView = AssetDetailViewRegistry::GetInstance().Register(*this);
        return true;
    }

    TextureLibrary& AssetInspectorWidget::GetTextureLibrary() const {
        return _library != nullptr ? *_library : CoreManager::GetTextureLibrary();
    }

    bool AssetInspectorWidget::SaveTextureLibrary() {
        return _saveLibrary ? _saveLibrary() : GetTextureLibrary().Save();
    }

    AssetOpenResult AssetInspectorWidget::Open(StringView path) {
        AssetOpenResult result = _host.Open(path);
        _sceneEditorAsked = _sceneEditorAsked || result.outcome == AssetOpenOutcome::Scene;
        return result;
    }

    void AssetInspectorWidget::OnOpenRequest(const AssetOpenRequestEvent& event) {
        const AssetOpenResult result = Open(event.path.ToStringView());
        if (result.outcome == AssetOpenOutcome::Refused) {
            LOG_WARNING("Asset inspector: {}", result.refusal);
        }
    }

    void AssetInspectorWidget::OnAssetMoved(const AssetMovedEvent& event) {
        _host.Move(event.oldPath.ToStringView(), event.newPath.ToStringView());
    }

    void AssetInspectorWidget::OnCommand(const EditorCommandEvent& event) {
        // The way to see a change where nothing watches the files, and to find one the watch lost
        if (event.commandId == EditorCommandIds::kAssetBrowserRescan) {
            _host.CheckFiles();
            return;
        }
        // The inspector that is the undo target takes the commands of its document; by index, as a command may open another asset
        for (size_t i = 0; i < _host.GetWindows().size(); ++i) {
            const AssetInspectorWindow& window = *_host.GetWindows()[i];
            if (!window.closing && window.inspector && window.inspector->RunCommand(event.commandId.ToStringView())) {
                return;
            }
        }
        const AssetInspectorDetail* const detail = _host.GetDetail();
        if (detail == nullptr || (detail->asConfig && detail->asConfig->RunCommand(event.commandId.ToStringView()))) {
            return;
        }
        if (detail->inspector) {
            detail->inspector->RunCommand(event.commandId.ToStringView());
        }
    }

    void AssetInspectorWidget::PlaceWindow(AssetInspectorWindow& window) {
        // A paged layout puts every window over the page area and never docks it
        if (IsPagedLayout(GetActiveEditorLayout())) {
            window.placeLike.clear();
            return;
        }
        const ImGuiWindow* const replaced = window.placeLike.empty() ? nullptr : ImGui::FindWindowByName(window.placeLike.c_str());
        window.placeLike.clear();
        if (replaced != nullptr) {
            ImGui::SetNextWindowDockID(replaced->DockId, ImGuiCond_Always);
            if (replaced->DockId == 0) {
                ImGui::SetNextWindowPos(replaced->Pos, ImGuiCond_Always);
                ImGui::SetNextWindowSize(replaced->SizeFull, ImGuiCond_Always);
            }
            return;
        }
        const float em = ImGui::GetFontSize();
        const ImVec2 corner = ImGui::GetMainViewport()->WorkPos;
        const float offset = em * (kFirstWindowEm + kCascadeEm * static_cast<float>(window.ordinal % kCascadeLength));
        ImGui::SetNextWindowPos(ImVec2(corner.x + offset, corner.y + offset), ImGuiCond_FirstUseEver);
        SetNextDesktopWindowSize(ImVec2(em * kWindowWidthEm, em * kWindowHeightEm));
    }

    void AssetInspectorWidget::Update() {
        // Nothing drawn in this frame names what a closed window drew
        _host.ApplyPending();
        if (_sceneEditorAsked) {
            _sceneEditorAsked = false;
            ShowSceneEditor();
        }
        PoolString focused;
        // By index: what an inspector draws may open another asset, which adds a window
        for (size_t i = 0; i < _host.GetWindows().size(); ++i) {
            AssetInspectorWindow& window = *_host.GetWindows()[i];
            if (!window.closing) {
                DrawWindow(window, focused);
            }
        }
        _focusedPath = focused;
    }

    void AssetInspectorWidget::DrawWindow(AssetInspectorWindow& window, PoolString& focused) {
        const bool unsaved = window.inspector && window.inspector->HasUnsavedEdits();
        ImGuiWindowFlags flags = unsaved ? ImGuiWindowFlags_UnsavedDocument : ImGuiWindowFlags_None;
        bool open = true;
        bool shown = false;
        if (BeginPhonePage(window.path, PhoneWindowRole::Floating, flags)) {
            PlaceWindow(window);
            if (window.focusRequested) {
                // Of a docked window this selects its tab too
                ImGui::SetNextWindowFocus();
                window.focusRequested = false;
            }
            shown = ImGui::Begin(window.title.c_str(), &open, flags);
            if (shown) {
                // A collapsed window can have the focus too: it arrives when the window shows
                if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                    focused = window.path;
                    if (window.inspector && _focusedPath != window.path) {
                        window.inspector->OnFocusGained();
                    }
                }
                DrawCommonPart(window);
                if (window.inspector) {
                    window.inspector->Draw();
                }
            }
            ImGui::End();
        }
        if (!open) {
            AssetInspectorHost::Close(window);
        }
        if (window.inspector && (!shown || !open)) {
            window.inspector->OnHidden();
        }
    }

    void AssetInspectorWidget::DrawCommonPart(AssetInspectorWindow& window) const {
        if (window.missing) {
            DrawAssetWarning("The file is gone. The window stays because it holds unsaved edits");
        }
        DrawProperty("Path", window.path.ToStringView());
        const StringView kind = EnumUtils<AssetKind>::ToString(window.kind);
        ImGui::TextDisabled("Kind");
        ImGui::SameLine(ImGui::GetFontSize() * kValueColumnEm);
        ImGui::Text("%s %.*s", IconOfAssetKind(window.kind), static_cast<int>(kind.size()), kind.data());
        DrawProperty("File", window.file.View());

        DrawPendingFields(window.path.ToStringView());
        SectionTitle("Used by");
        DrawReferences(window);
        ImGui::Separator();
    }

    void AssetInspectorWidget::DrawReferences(AssetInspectorWindow& window) const {
        if (IconTextButton(ICON_LC_REFRESH_CW, "Check again", "Look through the saved content files and scripts for users of this file again")) {
            _host.CheckReferences(window);
        }
        const AssetReferences& references = window.references;
        if (!references.uses.empty()) {
            DrawUses(references.uses);
        }
        if (!references.unchecked.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
            for (const String& name : references.unchecked) {
                ImGui::TextWrapped("%s: could not be checked", name.c_str());
            }
            ImGui::PopStyleColor();
        } else if (references.uses.empty()) {
            ImGui::TextDisabled("No saved content file or script names it");
        }
    }

    void AssetInspectorWidget::DrawDetail(PoolString path, AssetKind kind) {
        AssetInspectorDetail& detail = _host.ShowDetail(path, kind);
        // A window of the same asset draws the same inspector type, and the two share no widget id
        ImGui::PushID("assetDetail");
        ImGui::PushID(path.CStr());
        ConfigAssetInspector* const section = detail.asConfig.get();
        const bool hasSection = section != nullptr && section->TakesConfig();
        const bool unsaved = (detail.inspector && detail.inspector->HasUnsavedEdits()) || (hasSection && section->HasUnsavedEdits());
        const bool editor = detail.inspector || hasSection;
        if (detail.missing) {
            DrawAssetWarning(unsaved ? "The file is gone. It is still shown because of its unsaved edits" : "The file is gone");
        }
        DrawPendingFields(path.ToStringView());
        if (editor && (!detail.missing || unsaved)) {
            const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            const bool arrived = focused && !detail.focused;
            if (arrived && detail.inspector) {
                detail.inspector->OnFocusGained();
            }
            detail.focused = focused;
            // A file above that takes edits again claims the undo target in its draw; an open section takes it back
            const EditorUndoRegistry& undo = EditorUndoRegistry::GetInstance();
            const bool sectionHadTarget = hasSection && undo.IsTarget(*section);
            if (detail.inspector) {
                DrawDetailUses(detail);
                detail.inspector->Draw();
            }
            if (hasSection) {
                DrawConfigSection(detail, arrived || (sectionHadTarget && !undo.IsTarget(*section)));
            }
        } else if (editor) {
            // Nothing of a gone file is drawn, so it holds no undo target either
            detail.focused = false;
            if (detail.inspector) {
                detail.inspector->OnHidden();
            }
            if (section != nullptr) {
                section->OnHidden();
            }
        } else if (!detail.missing && kind != AssetKind::Scene) {
            DrawProperty("File", detail.file.View());
        }
        ImGui::PopID();
        ImGui::PopID();
    }

    void AssetInspectorWidget::DrawDetailUses(AssetInspectorDetail& detail) const {
        ImGui::SetNextItemOpen(detail.usesOpen);
        detail.usesOpen = SectionHeader("Used by");
        if (!detail.usesOpen) {
            return;
        }
        // Every content source is read, so never for a file that was only chosen
        if (!detail.referencesRead) {
            _host.CheckReferences(detail);
            detail.referencesRead = true;
        }
        DrawReferences(detail);
        ImGui::Separator();
    }

    void AssetInspectorWidget::DrawConfigSection(AssetInspectorDetail& detail, bool focusArrived) {
        ConfigAssetInspector& section = *detail.asConfig;
        const bool wasOpen = detail.configOpen;
        ImGui::SetNextItemOpen(wasOpen);
        detail.configOpen = SectionHeader("As config");
        if (detail.configOpen) {
            section.Draw();
            // After the inspector above, which claimed when the focus arrived
            if (detail.focused && (focusArrived || !wasOpen)) {
                section.OnFocusGained();
            }
        } else if (wasOpen) {
            section.Release();
            if (detail.focused && detail.inspector) {
                detail.inspector->OnFocusGained();
            }
        }
    }

    void AssetInspectorWidget::ShowSceneEditor() {
        if (IEditorPanel* const panel = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kSceneEditor)) {
            panel->SetOpen(true);
            ImGui::SetWindowFocus(kSceneEditorWindow);
        }
    }

}  // namespace BECore
