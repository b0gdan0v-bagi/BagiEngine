#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>

namespace BECore {

    /// The layout in force as an asset reads it: `visible="!layout.phone"` hides a block the Phone layout has no room for
    struct EditorLayoutView {
        BE_CLASS(EditorLayoutView)

        BE_REFLECT_FIELD bool phone = false;
        BE_REFLECT_FIELD bool desktop = true;
        BE_REFLECT_FIELD bool chat = false;
    };

    /**
     * @brief The global panel source `layout`, for as long as the object lives
     *
     * The layout widget owns one and sets it with the layout (before the panels draw). An asset names it like any source of `PanelDataSources`;
     * a host with no layout widget has none, and a term that cannot be read counts as true, so every block shows there.
     */
    class EditorLayoutSource {
    public:
        EditorLayoutSource();

        EditorLayoutSource(const EditorLayoutSource&) = delete;
        EditorLayoutSource& operator=(const EditorLayoutSource&) = delete;

        void Set(EditorLayoutKind kind);

        [[nodiscard]] const EditorLayoutView& GetView() const {
            return _view;
        }

    private:
        EditorLayoutView _view;
        PanelSourceHandle _handle;
    };

}  // namespace BECore
