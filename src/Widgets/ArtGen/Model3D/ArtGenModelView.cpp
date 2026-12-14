#include "ArtGenModelView.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/IRenderer.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <Widgets/AssetInspector/PreviewPicture.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kNoRenderer = "There is no renderer to draw the model with";

    }  // namespace

    std::expected<ModelData, String> ReadArtGenModelFile(StringView path) {
        const auto bytes = ReadFileBytes(path);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        return ImportGlb({bytes->data(), bytes->size()});
    }

    ArtGenModelView::ArtGenModelView() = default;
    ArtGenModelView::~ArtGenModelView() = default;
    ArtGenModelView::ArtGenModelView(ArtGenModelView&&) noexcept = default;
    ArtGenModelView& ArtGenModelView::operator=(ArtGenModelView&&) noexcept = default;

    void ArtGenModelView::Show(StringView path) {
        if (StringView(_path) == path) {
            return;
        }
        _path = String(path);
        _problem.clear();
        if (path.empty()) {
            _preview.reset();
            return;
        }
        auto data = ReadArtGenModelFile(path);
        if (!data) {
            _preview.reset();
            _problem = data.error();
            return;
        }
        IntrusivePtr<ModelResource> resource = ModelResource::Create(PoolString(), std::move(*data));
        // The same preview for the next file, so two variants are seen from one side
        if (_preview) {
            _preview->SetModel(std::move(resource));
        } else {
            _preview = MakeUnique<ModelPreview>(std::move(resource));
        }
    }

    void ArtGenModelView::Draw(float heightEm) {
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
                    const Vec2 turn = DrawPreviewPicture(*target, ImGui::GetFontSize() * heightEm);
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

}  // namespace BECore
