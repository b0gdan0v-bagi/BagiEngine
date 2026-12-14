#include "ArtGenModelSlot.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/IRenderer.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenPanelSlots.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <Widgets/AssetInspector/PreviewPicture.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kNoRenderer = "There is no renderer to draw the model with";
        constexpr float kPreviewHeightEm = 18.0f;

        std::expected<ModelData, String> ReadModel(StringView path) {
            const auto bytes = ReadFileBytes(path);
            if (!bytes) {
                return std::unexpected(bytes.error());
            }
            return ImportGlb({bytes->data(), bytes->size()});
        }

        ArtGenModelSlot::Row ReadRow(const ArtGenVariant& variant) {
            ArtGenModelSlot::Row row;
            row.path = variant.path;
            const auto model = ReadModel(StringView(variant.path));
            if (!model) {
                row.error = model.error();
                row.label = Format("{}  the engine cannot read it###model", variant.seed);
                return row;
            }
            row.counts = CountModel(*model);
            row.label = Format("{}  {} triangles, {} vertices, {} meshes, {} clips###model", variant.seed, row.counts.triangles, row.counts.vertices, row.counts.meshes, row.counts.clips);
            return row;
        }

    }  // namespace

    ArtGenModelSlot::ArtGenModelSlot() = default;
    ArtGenModelSlot::~ArtGenModelSlot() = default;

    void ArtGenModelSlot::Sync(const ArtGenRun& run, const Optional<int64_t>& picked) {
        SyncRows(run);
        SyncPreview(run, picked);
    }

    void ArtGenModelSlot::Drop() {
        _rows.clear();
        _preview.reset();
        _previewPath.clear();
        _problem.clear();
    }

    void ArtGenModelSlot::SyncRows(const ArtGenRun& run) {
        // A run that kept its variants appends to them
        bool same = _rows.size() <= run.variants.size();
        for (size_t i = 0; same && i < _rows.size(); ++i) {
            same = _rows[i].path == run.variants[i].path;
        }
        if (!same) {
            _rows.clear();
        }
        while (_rows.size() < run.variants.size()) {
            _rows.push_back(ReadRow(run.variants[_rows.size()]));
        }
    }

    void ArtGenModelSlot::SyncPreview(const ArtGenRun& run, const Optional<int64_t>& picked) {
        const ArtGenVariant* variant = nullptr;
        for (const ArtGenVariant& candidate : run.variants) {
            if (picked == candidate.seed) {
                variant = &candidate;
            }
        }
        if (variant == nullptr) {
            _preview.reset();
            _previewPath.clear();
            _problem.clear();
            return;
        }
        if (_previewPath == variant->path) {
            return;
        }
        _previewPath = variant->path;
        _problem.clear();
        auto data = ReadModel(StringView(variant->path));
        if (!data) {
            _preview.reset();
            _problem = data.error();
            return;
        }
        IntrusivePtr<ModelResource> resource = ModelResource::Create(PoolString(), std::move(*data));
        // The same preview for the next pick, so two variants are seen from one side
        if (_preview) {
            _preview->SetModel(std::move(resource));
        } else {
            _preview = MakeUnique<ModelPreview>(std::move(resource));
        }
    }

    void ArtGenModelSlot::DrawPreview() {
        if (_preview) {
            IRenderer* const renderer = CoreManager::GetRenderer().Get();
            if (renderer == nullptr) {
                _preview->ReleaseTarget();
                _problem.assign(kNoRenderer.data(), kNoRenderer.size());
            } else {
                // Not game time, which stands still while the editor edits
                _preview->Advance(ImGui::GetIO().DeltaTime);
                if (const IRenderTarget* const target = _preview->Render(*renderer)) {
                    _problem.clear();
                    const Vec2 turn = DrawPreviewPicture(*target, ImGui::GetFontSize() * kPreviewHeightEm);
                    _preview->Turn(turn.x, turn.y);
                    return;
                }
                const StringView problem = _preview->GetProblem();
                _problem.assign(problem.data(), problem.size());
            }
        }
        if (!_problem.empty()) {
            DrawAssetWarning(_problem);
        }
    }

    void ArtGenModelSlot::Draw(ArtGenPanelModel& model, const Vector<ArtGenVerdict>& verdicts) {
        DrawPreview();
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
