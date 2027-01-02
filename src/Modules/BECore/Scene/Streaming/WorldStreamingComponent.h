#pragma once

#include <BECore/FileSystem/RemoteContent.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/ModelPreparation.h>
#include <BECore/Scene/Streaming/NodeFileRead.h>
#include <BECore/Scene/Streaming/StreamingPlan.h>
#include <BECore/Scene/Streaming/WorldPiece.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class IResource;

    /// Where a piece of a streamed world is
    CORE_ENUM(WorldPieceState, uint8_t,
              Absent,       ///< not wanted
              Waiting,      ///< wanted, nothing started yet
              Downloading,  ///< a web page is bringing its node files
              Reading,      ///< its node file is on the way
              Making,       ///< its nodes are being made, in no scene
              Preparing,    ///< its nodes are made and in no scene, its assets are on the way
              Uploading,    ///< its assets are there; its models and what its components make ahead are on their way
              Ready,        ///< it can go into the scene
              Adding,       ///< its node is in the scene, hidden, and its children are going in
              Shown,        ///< its node and children are in the scene
              Removing,     ///< dropped, its node not out of the tree yet
              Failed,       ///< its node file gives no node, not tried again; or a file did not come, tried again once the piece is wanted anew
              Opened        ///< an authored instance of its node file stands at its place: nothing is read and nothing is removed
    )

    /**
     * @brief Loads the pieces of a large world ahead of a focus or along a path and drops them behind (`Scene/Streaming/CLAUDE.md`)
     *
     * A shown piece is a generated child of the component's node; its assets are loaded and its models uploaded before it goes in, and released
     * after it left. It streams while the scene updates, and one update makes, attaches or removes a bounded number of nodes. A piece goes in as its
     * node, hidden, and then the children of that node one at a time, so **a component of a piece may look up as it attaches only its
     * own subtree and the piece's node**, and one of the piece's node finds no children of the file then.
     *
     * A web page downloads the files of a piece that it does not carry before the piece is read and shown (`FileSystem/CLAUDE.md`). Nothing waits
     * for a download, so there `LoadNow()` and the manual clock show such a piece in a later update, and IsSettled() is false until then.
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
        /// `{failed, heldBytes, loaded, pending}`: the indices of the broken and of the shown pieces, what the assets the pieces hold take
        void WriteLiveMember(JsonWriter& writer) const override;

        /// The shown pieces, and the names of every piece node in the scene
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        /// Loads the dumped pieces before it returns, so that their nodes take the dumped ones
        void StartRunState(const IComponent& dumped) override;
        /// Takes out the dumped piece nodes that no piece here holds: a piece half in or half out streams anew
        void ApplyRunState(const IComponent& dumped) override;

        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const WorldPiece> GetPieces() const {
            return {_pieces.data(), _pieces.size()};
        }
        /// The authored instance that is the piece of this index (`Scene/Streaming/CLAUDE.md`, "Opened pieces"); null without one
        BE_CPP_ONLY("tools and tests: the editor of world pieces") [[nodiscard]] SceneNode* FindOpened(size_t piece) const;

        /// Appends a piece: the ones loaded stay
        BE_FUNCTION void AddPiece(PoolString node, const Vec3d& place, float radius);
        /// Drops every piece; the shown ones leave as any dropped piece does
        BE_FUNCTION void ClearPieces();
        BE_FUNCTION void AddPathPoint(const Vec3d& place);
        BE_FUNCTION void ClearPath();

        /// Reads, loads the assets of and shows every wanted piece before it returns, without the bound of nodes, for a start or a teleport that may not
        /// show holes. Nothing on a detached component, nor from what a piece runs as this component attaches it. A piece of a web page whose files are
        /// not there is only asked for: a later update shows it
        BE_FUNCTION void LoadNow();

        BE_FUNCTION [[nodiscard]] int32_t GetLoadedCount() const;
        /// Wanted pieces that are not shown yet and dropped ones that have not left; a failed piece, an opened one and one the budget leaves out are none
        /// of them
        BE_FUNCTION [[nodiscard]] int32_t GetPendingCount() const;
        /// True once an update has taken in the pieces as they are now and nothing is pending
        BE_FUNCTION [[nodiscard]] bool IsSettled() const;

        /// For an app that makes its world at run time. A list that starts with the whole of the one before keeps what is loaded, any other drops all
        BE_CPP_ONLY("a call carries no Span") void SetPieces(Span<const WorldPiece> pieces);
        BE_CPP_ONLY("a call carries no Span") void SetPath(Span<const Vec3d> path);

    private:
        struct PieceRun {
            WorldPiece source;  // what it was made for: tells an appended list from another one
            WorldPieceState state = WorldPieceState::Absent;
            IntrusivePtr<NodeFileRead> read;                      // while Reading and Making
            IntrusivePtr<SceneNode> node;                         // from Making to Removing; the authored instance while Opened
            Vector<IntrusivePtr<SceneNode>> parts;                // the children of `node` that are to go into the scene after it, in order
            size_t nextPart = 0;                                  // while Adding: the parts before it are in
            PoolString group;                                     // the asset group that holds its assets, empty without one
            Vector<PoolString> paths;                             // what that group was asked for
            Vector<uint32_t> assets;                              // what it held when last its assets were there, by number: what a budget weighs
            Vector<PoolString> drawn;                             // what its model components name: the models to upload before it goes in
            Vector<IntrusivePtr<ModelPreparation>> preparations;  // parallel to drawn, held until it is shown
            IntrusivePtr<RemoteFiles> files;                      // what a web page downloads for it, released with the group
            size_t requested = 0;                                 // the paths before it went to the group
            bool lost = false;                                    // Failed because a file did not come
            bool warnedLate = false;
        };

        /// What one update may still make, attach or remove. Its first part always goes, so that one larger than the whole bound does too
        struct NodeBudget {
            size_t limit = 0;
            size_t used = 0;

            [[nodiscard]] bool Allows(size_t nodes) const {
                return used == 0 || used + nodes <= limit;
            }
        };

        /// A node that left its run before it left the tree: its assets are released after it
        struct Leaving {
            IntrusivePtr<SceneNode> node;
            PoolString group;
            IntrusivePtr<RemoteFiles> files;
        };

        /// A disabled component takes back the piece that is half in and removes at once what was leaving
        void OnEnabledChanged() override;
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
        bool Advance(bool now, NodeBudget& budget);
        /// Whether the node files of a waiting or downloading piece are there; keeps it Downloading while they are on their way, @p downloads of them
        bool FetchNodeFiles(size_t piece, bool now, size_t& downloads);
        /// Asks for the files of the paths the group does not have yet; whether they are there
        bool FetchAssetFiles(size_t piece);
        /// Whether what the piece holds of the downloads is there; a download that failed makes it a hole
        bool AreFilesThere(size_t piece);
        /// Gives up everything of a piece whose file did not come
        void MakeHole(size_t piece);
        /// Makes the nodes of a finished read as far as the budget goes, and once all are made asks for their assets
        void Make(size_t piece, NodeBudget& budget);
        /// Takes note of what the nodes of the piece load as they attach
        void AskAssets(PieceRun& run);
        /// Whether the assets of the piece and what they name are there, a failed one included; @p now loads them on this thread. Never while a file
        /// of them is not: the group is asked only for what is there
        bool LoadAssets(size_t piece, bool now);
        bool LoadAssetsNow(size_t piece);
        /// Whether the renderer has the models of the piece, or never will ahead of the draw
        [[nodiscard]] bool PrepareModels(PieceRun& run);
        /// Whether the components of the piece have made ahead what their attach needs (IComponent::PrepareAttach())
        [[nodiscard]] bool PrepareNodes(PieceRun& run);
        /// Lets go of the models of a piece that will not be shown
        void GiveUpModels(PieceRun& run);
        /// Adds to run.paths what _named has and it does not
        void AppendNamed(PieceRun& run) const;
        /// Notes that the piece holds @p resource and what that takes
        void Weigh(PieceRun& run, PoolString path, const IResource& resource);
        /// Goes on with the piece that is half in; false while it stays so
        bool FinishAdding(NodeBudget& budget);
        /// Puts Ready pieces into the scene as far as the budget goes, the one that is half in first
        void AttachPieces(NodeBudget& budget);
        /// Takes a Ready or Adding piece towards Shown
        void Attach(size_t piece, NodeBudget& budget);
        /// Whether the piece is still the one that was going in, after what its nodes ran as they attached, and they did not disable the component
        [[nodiscard]] bool IsStillAdding(size_t piece, const SceneNode& node) const;
        /// Takes out what was dropped, as far as the budget goes
        void RemoveDropped(NodeBudget& budget);
        /// Takes out of the scene what the budget allows of a dropped piece: the children of its node first, the node, hidden from the first call, last
        static void RemoveStep(SceneNode& node, NodeBudget& budget);
        /// The end of a step: what a disabled component does not keep half way, then ReleaseHold()
        void EndStep();
        /// Ends the hold of the reference checks once no piece is partly in the scene
        void ReleaseHold();
        /// One warning when the focus stands inside a piece that is still a hole
        void WarnWhenLate(size_t piece, const Vec3d& focus);
        void Drop(PieceRun& run);
        void DropAll();
        /// Whether a run of this component holds @p node
        [[nodiscard]] bool IsPieceNode(const SceneNode& node) const;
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
        BE_REFLECT_FIELD float _budgetMB = 0.0f;        // of the assets the pieces hold; 0: no limit
        BE_REFLECT_FIELD int32_t _nodesPerFrame = 100;  // what one update makes, attaches or removes; 0: no limit

        Vector<PieceRun> _runs;  // by piece index
        Vector<Leaving> _leaving;
        Vector<IntrusivePtr<SceneNode>> _halfRemoved;  // dropped while Adding and not out of the tree yet
        // Held while a piece is partly in: its parts may name each other, and each would else be checked before the others are there
        Optional<Scene::ReferenceCheckHold> _hold;
        Vector<PoolString> _freeGroups;  // released names, taken again: a group and its name live as long as the process
        uint32_t _groupCount = 0;
        UnorderedPoolMap<uint32_t> _assetNumbers;  // one more than the number of an asset
        Vector<uint64_t> _assetBytes;              // by asset number
        Vector<PoolString> _named;                 // scratch: what components and resources name
        Vector<uint32_t> _keptPieces;              // of a run state that was read, on the detached component only: the shown pieces
        Vector<String> _keptNodes;                 // and the names of its piece nodes
        StreamingPlan _plan;
        StreamingSelection _selection;
        Vec3d _selectedFocus;    // of the last Select
        bool _dirty = true;      // _runs may not match the fields: one was written, or DropAll(), since TakeInChanges()
        bool _detached = false;  // OnDetached() ran since the last OnAttached()
        bool _reselect = true;   // the selection is stale wherever the focus stands
        bool _streaming = false;
        bool _disabledInStep = false;  // SetEnabled(false) came while a step ran
    };

}  // namespace BECore
