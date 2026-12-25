#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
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

    class IResource;

    /// Where a piece of a streamed world is
    CORE_ENUM(WorldPieceState, uint8_t,
              Absent,     ///< not wanted
              Waiting,    ///< wanted, nothing started yet
              Reading,    ///< its node file is on the way
              Preparing,  ///< its node is made and in no scene, its assets are on the way
              Ready,      ///< its assets are there, it goes into the scene within the same update
              Shown,      ///< its node is in the scene
              Removing,   ///< dropped, its node not out of the tree yet
              Failed      ///< its node file gives no node; not tried again
    )

    /**
     * @brief Loads the pieces of a large world ahead of a focus or along a path and drops them behind (`Scene/Streaming/CLAUDE.md`)
     *
     * A shown piece is a generated child of the component's node; its assets are loaded before it goes in and released after it left.
     * It streams while the scene updates.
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

        /// Reads, loads the assets of and shows every wanted piece before it returns, for a start or a teleport that may not show holes. Nothing on a detached component
        BE_FUNCTION void LoadNow();

        BE_FUNCTION [[nodiscard]] int32_t GetLoadedCount() const;
        /// Wanted pieces that are not shown yet and dropped ones that have not left; a broken piece and one the budget leaves out are neither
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
            IntrusivePtr<SceneNode> node;     // from Preparing to Removing
            PoolString group;                 // the asset group that holds its assets, empty without one
            Vector<PoolString> paths;         // what that group was asked for
            Vector<uint32_t> assets;          // what it held when last its assets were there, by number: what a budget weighs
            bool warnedLate = false;
        };

        /// A node that left its run before it left the tree: its assets are released after it
        struct Leaving {
            IntrusivePtr<SceneNode> node;
            PoolString group;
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
        /// Takes every wanted piece as far towards Ready as it can; true when one got there, so that what it weighs is known
        bool Advance(bool now);
        /// Makes the node of a finished read and asks for its assets
        void Build(size_t piece);
        /// Whether the assets of the piece and what they name are there, a failed one included; @p now loads them on this thread
        bool LoadAssets(PieceRun& run, bool now);
        void LoadAssetsNow(PieceRun& run);
        /// Adds to run.paths what _named has and it does not
        void AppendNamed(PieceRun& run) const;
        /// Notes that the piece holds @p resource and what that takes
        void Weigh(PieceRun& run, PoolString path, const IResource& resource);
        /// Puts the node of a Ready piece into the scene
        void Show(size_t piece);
        /// One warning when the focus stands inside a piece that is still a hole
        void WarnWhenLate(size_t piece, const Vec3d& focus);
        void Drop(PieceRun& run);
        void DropAll();
        /// A name for the asset group of one piece that no other piece has
        [[nodiscard]] PoolString TakeGroup();
        /// Releases the group and gives its name back; nothing for an empty one
        void Release(PoolString& group);

        BE_REFLECT_FIELD Vector<WorldPiece> _pieces;
        BE_REFLECT_FIELD Vector<Vec3d> _path;  // places the focus moves along; fewer than two are no path
        BE_REFLECT_FIELD NodeRef _focus;       // empty: the first shown 3D camera
        BE_REFLECT_FIELD float _loadDistance = 100.0f;
        BE_REFLECT_FIELD float _unloadMargin = 20.0f;
        BE_REFLECT_FIELD float _pathAhead = 200.0f;
        BE_REFLECT_FIELD float _pathBehind = 50.0f;
        BE_REFLECT_FIELD float _budgetMB = 0.0f;  // of the assets the pieces hold; 0: no limit

        Vector<PieceRun> _runs;  // by piece index
        Vector<Leaving> _leaving;
        Vector<PoolString> _freeGroups;  // released names, taken again: a group and its name live as long as the process
        uint32_t _groupCount = 0;
        UnorderedPoolMap<uint32_t> _assetNumbers;  // one more than the number of an asset
        Vector<uint64_t> _assetBytes;              // by asset number
        Vector<PoolString> _named;                 // scratch: what components and resources name
        StreamingPlan _plan;
        StreamingSelection _selection;
        Vec3d _selectedFocus;   // of the last Select
        bool _dirty = true;     // a field was written since TakeInChanges()
        bool _reselect = true;  // the selection is stale wherever the focus stands
    };

}  // namespace BECore
