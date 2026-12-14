#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ModelPreview;

    /// A `.glb` on disk as ImportGlb, the engine's own reader, gives it: what a game would get
    [[nodiscard]] std::expected<ModelData, String> ReadArtGenModelFile(StringView path);

    /**
     * @brief The preview of one `.glb` on disk in an ImGui window, turned by a drag, with no asset written and nothing in the resource cache
     *
     * Show() lets go of GPU objects, so it belongs between two frames or before this frame's Draw(): the draw data of a frame names the
     * preview's target.
     */
    class ArtGenModelView {
    public:
        ArtGenModelView();
        ~ArtGenModelView();
        ArtGenModelView(ArtGenModelView&&) noexcept;
        ArtGenModelView& operator=(ArtGenModelView&&) noexcept;

        /// Makes the preview follow the file @p path; empty: none. The path shown already is not read again, so `Show({})` comes first for a
        /// file that was rewritten
        void Show(StringView path);

        /// ImGui: the picture, @p heightEm ems high, or why there is none; nothing without a file
        void Draw(float heightEm);

        /// Null with no file, or one the engine refuses
        [[nodiscard]] ModelPreview* GetPreview() {
            return _preview.get();
        }

        /// Why there is no picture; empty when there is one, or no file
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

    private:
        UniquePtr<ModelPreview> _preview;
        String _path;  // the file the preview was made of, also when it could not be
        String _problem;
    };

}  // namespace BECore
