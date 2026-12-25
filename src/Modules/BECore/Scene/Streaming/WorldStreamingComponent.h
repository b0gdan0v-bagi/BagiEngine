#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Streaming/NodeFileRead.h>
#include <BECore/Scene/Streaming/StreamingPlan.h>
#include <BECore/Scene/Streaming/WorldPiece.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// Where a piece of a streamed world is; `Waiting` is wanted with nothing started yet, `Removing` is dropped and its node not out of the tree yet
    CORE_ENUM(WorldPieceState, uint8_t, Absent, Waiting, Reading, Shown, Removing, Failed)

    /**
     * @brief Loads the pieces of a large world ahead of a focus or along a path and drops them behind (`Scene/Streaming/CLAUDE.md`)
     *
     * A shown piece is a generated child of the component's node. It streams while the scene updates.
     */
    class WorldStreamingComponent : public IComponent {
        BE_CLASS(WorldStreamingComponent, ICON = layers, CATEGORY = logic)
    public:
        WorldStreamingComponent() = default;
        ~WorldStreamingComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        void OnAttached() override;
        void OnDetached() override;

        void OnPropertyWritten(StringView /*field*/) override {
            _dirty = true;
        }
        bool WantsInspectorWrites() const override {
            return true;
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Appends a piece: the ones loaded stay
        BE_FUNCTION void AddPiece(PoolString node, const Vec3d& place, float radius);
        /// Drops every piece at once
        BE_FUNCTION void ClearPieces();
        BE_FUNCTION void AddPathPoint(const Vec3d& place);
        BE_FUNCTION void ClearPath();

        /// Reads and shows every wanted piece before it returns, for a start or a teleport that may not show holes. Nothing on a detached component
        BE_FUNCTION void LoadNow();

        BE_FUNCTION [[nodiscard]] int32_t GetLoadedCount() const;
        /// Wanted pieces that are not shown yet and dropped ones that have not left; a broken piece is neither
        BE_FUNCTION [[nodiscard]] int32_t GetPendingCount() const;
        /// True once an update has taken in the pieces as they are now and nothing is pending
        BE_FUNCTION [[nodiscard]] bool IsSettled() const;

        /// For an app that makes its world at run time. A list that starts with the whole of the one before keeps what is loaded, any other drops all
        void SetPieces(Span<const WorldPiece> pieces);
        void SetPath(Span<const Vec3d> path);

    private:
        struct PieceRun {
            WorldPiece source;  // what it was made for: tells an appended list from another one
            WorldPieceState state = WorldPieceState::Absent;
            IntrusivePtr<NodeFileRead> read;  // while Reading
            IntrusivePtr<SceneNode> node;     // while Shown or Removing
            bool warnedLate = false;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// One step of the streaming; @p now reads and shows every wanted piece in it
        void Stream(bool now);
        /// Brings _runs up to _pieces and the plan up to _path
        void TakeInChanges();
        void FinishRemovals();
        /// The place the pieces are wanted around; none without a node to take it from
        [[nodiscard]] Optional<Vec3d> FindFocus() const;
        void Select(const Vec3d& focus);
        void Advance(const Vec3d& focus, bool now);
        /// Makes the node of a finished read and puts it into the scene
        void Show(size_t piece);
        /// One warning when the focus stands inside a piece that is still a hole
        void WarnWhenLate(size_t piece, const Vec3d& focus);
        void Drop(PieceRun& run);
        void DropAll();

        BE_REFLECT_FIELD Vector<WorldPiece> _pieces;
        BE_REFLECT_FIELD Vector<Vec3d> _path;  // places the focus moves along; fewer than two are no path
        BE_REFLECT_FIELD NodeRef _focus;       // empty: the first shown 3D camera
        BE_REFLECT_FIELD float _loadDistance = 100.0f;
        BE_REFLECT_FIELD float _unloadMargin = 20.0f;
        BE_REFLECT_FIELD float _pathAhead = 200.0f;
        BE_REFLECT_FIELD float _pathBehind = 50.0f;

        Vector<PieceRun> _runs;  // by piece index
        StreamingPlan _plan;
        StreamingSelection _selection;
        Vec3d _selectedFocus;   // of the last Select
        bool _dirty = true;     // a field was written since TakeInChanges()
        bool _reselect = true;  // the selection is stale wherever the focus stands
    };

}  // namespace BECore
