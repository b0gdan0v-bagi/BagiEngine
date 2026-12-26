#include "ArtInboxPanelSlots.h"

#include <Widgets/ArtGen/Inbox/ArtInboxPanelModel.h>
#include <Widgets/ArtGen/Inbox/ArtInboxWaveform.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kVariantsSlotName = "artInboxVariants";
        constexpr float kThumbnailSize = 128.0f;
        constexpr float kRejectedShade = 0.65f;
        constexpr float kMarkPadding = 4.0f;

        constexpr float kWaveformWidth = 220.0f;
        constexpr float kWaveformHeight = 40.0f;
        constexpr float kPreviewHeightEm = 14.0f;

        const char* MarkOf(const ArtInboxTile& tile) {
            return tile.chosen ? ICON_LC_CHECK : (tile.rejected ? ICON_LC_X : "");
        }

        /// The chosen or rejected mark in the corner of a tile
        void DrawMark(ImDrawList* drawList, ImVec2 origin, const ArtInboxTile& tile) {
            const auto& palette = GetImGuiPalette();
            const ImVec2 at(origin.x + kMarkPadding, origin.y + kMarkPadding);
            if (tile.chosen) {
                drawList->AddText(at, ImGui::GetColorU32(palette.accent), ICON_LC_CHECK);
            } else if (tile.rejected) {
                drawList->AddText(at, ImGui::GetColorU32(palette.error), ICON_LC_X);
            }
        }

    }  // namespace

    void ArtInboxPanelSlots::Register() {
        _variants = PanelSlots::GetInstance().Register(kVariantsSlotName, [this] { DrawVariants(); });
    }

    void ArtInboxPanelSlots::DrawVariants() {
        if (_model.GetTiles().empty()) {
            return;
        }
        ImGui::BeginChild("##variants");
        DrawModels();
        DrawSounds();
        DrawPictures();
        ImGui::EndChild();
    }

    void ArtInboxPanelSlots::DrawPictures() {
        const auto& palette = GetImGuiPalette();
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / (kThumbnailSize + spacing)));
        const Optional<int64_t>& selected = _model.GetSelectedSeed();
        int shown = 0;
        for (const ArtInboxTile& tile : _model.GetTiles()) {
            if (tile.kind != kKindImage) {
                continue;
            }
            if (shown++ % columns != 0) {
                ImGui::SameLine();
            }
            ImGui::PushID(static_cast<int>(shown));
            ImGui::BeginGroup();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const ImVec2 corner(origin.x + kThumbnailSize, origin.y + kThumbnailSize);
            if (ImGui::InvisibleButton("##thumb", ImVec2(kThumbnailSize, kThumbnailSize))) {
                _model.NotePick(tile.seed);
            }
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            if (tile.texture && tile.texture->GetState() == ResourceState::Loaded) {
                const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(tile.texture->GetNativeHandle()));
                DrawArtGenChecker(drawList, origin, kThumbnailSize, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg));
                drawList->AddImage(id, origin, corner);
            } else {
                drawList->AddRectFilled(origin, corner, ImGui::GetColorU32(palette.frameBg));
            }
            if (tile.rejected) {
                drawList->AddRectFilled(origin, corner, ImGui::GetColorU32(ImVec4(palette.panelBg.x, palette.panelBg.y, palette.panelBg.z, kRejectedShade)));
            }
            DrawMark(drawList, origin, tile);
            if (selected == tile.seed) {
                drawList->AddRect(origin, corner, ImGui::GetColorU32(palette.accent), 0.0f, 0, kSelectedBorder);
            }
            {
                ScopedMonoFont mono;
                ImGui::TextDisabled("%lld", static_cast<long long>(tile.seed));
            }
            ImGui::EndGroup();
            ImGui::PopID();
        }
    }

    void ArtInboxPanelSlots::DrawSounds() {
        const auto& palette = GetImGuiPalette();
        const Optional<int64_t>& selected = _model.GetSelectedSeed();
        for (const ArtInboxTile& tile : _model.GetTiles()) {
            if (tile.kind != kKindAudio) {
                continue;
            }
            ImGui::PushID(tile.path.c_str());
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##wave", ImVec2(kWaveformWidth, kWaveformHeight))) {
                _model.NotePick(tile.seed);
            }
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const ImU32 waveColor = ImGui::GetColorU32(_model.GetPlayingSeed() == tile.seed ? palette.accent : palette.text);
            DrawArtGenWaveform(drawList, origin, ImVec2(kWaveformWidth, kWaveformHeight), tile.waveform, ImGui::GetColorU32(palette.frameBg), waveColor);
            if (selected == tile.seed) {
                drawList->AddRect(origin, ImVec2(origin.x + kWaveformWidth, origin.y + kWaveformHeight), ImGui::GetColorU32(palette.accent), 0.0f, 0, kSelectedBorder);
            }
            ImGui::SameLine();
            {
                ScopedMonoFont mono;
                if (tile.measured) {
                    ImGui::Text("%lld %s %.2f s", static_cast<long long>(tile.seed), MarkOf(tile), static_cast<double>(tile.seconds));
                } else {
                    ImGui::TextDisabled("%lld %s", static_cast<long long>(tile.seed), MarkOf(tile));
                }
            }
            ImGui::PopID();
        }
    }

    void ArtInboxPanelSlots::DrawModels() {
        _model.GetModelView().Draw(kPreviewHeightEm);
        const Optional<int64_t>& selected = _model.GetSelectedSeed();
        for (const ArtInboxTile& tile : _model.GetTiles()) {
            if (tile.kind != kKindModel) {
                continue;
            }
            ImGui::PushID(tile.path.c_str());
            ScopedMonoFont mono;
            char label[64];
            ImFormatString(label, sizeof(label), "%lld %s###model", static_cast<long long>(tile.seed), MarkOf(tile));
            if (ImGui::Selectable(label, selected == tile.seed)) {
                _model.NotePick(tile.seed);
            }
            ImGui::PopID();
        }
    }

}  // namespace BECore
