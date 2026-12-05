#pragma once

#include <BECore/Board/BoardSlots.h>
#include <BECore/Types/Types.h>
#include <Widgets/Viewport/ViewportGizmos.h>

namespace BECore {

    class Scene;
    class SceneNode;

    /// The outlines of the zones and slots of item boards over the image of the viewport (AppendBoardOutlines() says which nodes have one)
    class ViewportZoneGizmos {
    public:
        /// Draws into the window the outlines of what @p nodes, live nodes of @p scene, stand for, in target pixels of the scene's last draw through @p frame
        void Draw(const Scene& scene, Span<SceneNode* const> nodes, const ViewportFrame& frame);

    private:
        // Scratch of Draw(), kept for their capacities
        Vector<BoardZone> _zones;
        Vector<BoardOutlineQuad> _quads;
    };

}  // namespace BECore
