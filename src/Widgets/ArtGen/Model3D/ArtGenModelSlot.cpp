#include "ArtGenModelSlot.h"

#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenPanelSlots.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kPreviewHeightEm = 18.0f;

        ArtGenModelSlot::Row ReadRow(const ArtGenVariant& variant) {
            ArtGenModelSlot::Row row;
            row.path = variant.path;
            row.revision = variant.revision;
            const auto model = ReadArtGenModelFile(StringView(variant.path));
            if (!model) {
                row.error = model.error();
                row.label = Format("{}  the engine cannot read it###model", variant.seed);
                return row;
            }
            row.counts = CountModel(*model);
            row.label = Format("{}  {} triangles, {} vertices, {} meshes, {} clips###model", variant.seed, CountModelLevels(*model).front().triangles, row.counts.vertices, row.counts.meshes,
                               row.counts.clips);
            return row;
        }

    }  // namespace

    void ArtGenModelSlot::Sync(const ArtGenRun& run, const Optional<int64_t>& picked) {
        SyncRows(run);
        SyncPreview(run, picked);
    }

    void ArtGenModelSlot::Drop() {
        _rows.clear();
        _view.Show({});
    }

    void ArtGenModelSlot::SyncRows(const ArtGenRun& run) {
        // A run that kept its variants appends to them
        bool same = _rows.size() <= run.variants.size();
        for (size_t i = 0; same && i < _rows.size(); ++i) {
            same = _rows[i].path == run.variants[i].path && _rows[i].revision == run.variants[i].revision;
        }
        if (!same) {
            // The preview goes too: the view does not read the path it shows again
            Drop();
        }
        while (_rows.size() < run.variants.size()) {
            _rows.push_back(ReadRow(run.variants[_rows.size()]));
        }
    }

    void ArtGenModelSlot::SyncPreview(const ArtGenRun& run, const Optional<int64_t>& picked) {
        StringView path;
        for (const ArtGenVariant& candidate : run.variants) {
            if (picked == candidate.seed) {
                path = StringView(candidate.path);
            }
        }
        _view.Show(path);
    }

    void ArtGenModelSlot::Draw(ArtGenPanelModel& model, const Vector<ArtGenVerdict>& verdicts) {
        _view.Draw(kPreviewHeightEm);
        const ArtGenRun& run = model.GetSession().GetRun();
        const Optional<int64_t>& selected = model.GetSelectedSeed();
        const float markSide = ImGui::GetFrameHeight();
        ImGui::BeginChild("##models");
        for (size_t i = 0; i < run.variants.size() && i < _rows.size(); ++i) {
            const ArtGenVariant& variant = run.variants[i];
            const Row& row = _rows[i];
            ImGui::PushID(static_cast<int>(i));
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(markSide, markSide));
            if (i < verdicts.size()) {
                DrawArtGenVerdictMark(ImGui::GetWindowDrawList(), origin, markSide, verdicts[i]);
            }
            ImGui::SameLine();
            if (IconButton(ICON_LC_DICES, kArtGenSeedDiceTip, "##seed")) {
                model.NoteDice(variant.seed);
            }
            ImGui::SameLine();
            {
                ScopedMonoFont mono;
                ImGui::AlignTextToFramePadding();
                if (ImGui::Selectable(row.label.c_str(), selected == variant.seed)) {
                    model.NotePick(variant.seed);
                }
            }
            if (!row.error.empty()) {
                ItemTooltip(row.error.c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

}  // namespace BECore
