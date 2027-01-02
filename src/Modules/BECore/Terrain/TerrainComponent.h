#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/SpatialRegistration.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Terrain/TerrainHeights.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class FileSystem;
    class HeightMapResource;
    class Scene;
    class TerrainPreparation;

    /**
     * @brief One tile of ground: a height map over a rectangle centred on the node in X and Z (`Terrain/CLAUDE.md`)
     *
     * The node's world position places the tile; a turn or a scale of the node is not read. The heights come from `_heightMap`, or from SetHeights().
     * The height map and the texture and material file of `_material` are loaded at the attach and on OnPropertyWritten(), which code that writes
     * a name in them calls. CollectAssets() names them for who loads them ahead: a height map in the resource cache is taken from there.
     */
    class TerrainComponent : public IComponent {
        BE_CLASS(TerrainComponent, ICON = mountain, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(TerrainComponent)

        TerrainComponent();
        ~TerrainComponent() override;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        /// The heights, the strips and the meshes, of a height map in the resource cache or of SetHeights()
        bool PrepareAttach(Scene& scene, const SceneNode& node, const Mat4& world) override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /**
         * @brief Takes generated ground: @p side x @p side heights in metres above the node, laid out as HeightField's, over `_size`
         *
         * They are not saved, and they stay until `_heightMap` is written. A refusal changes nothing.
         */
        BE_CPP_ONLY("a call carries no std::expected") [[nodiscard]] std::expected<void, String> SetHeights(Vector<float> samples, uint32_t side);

        /// Reads the file `_heightMap` names again, after it was rewritten. Heights of SetHeights() stay; a file that no longer reads leaves no ground
        BE_CPP_ONLY("engine: SceneSpatialSystem") void ReloadHeightMap();

        /// The height in the world of the ground of this tile under (@p x, @p z) of the world; nothing off the tile
        BE_FUNCTION [[nodiscard]] Optional<float> GetHeightAt(float x, float z) const;
        /// The normal of the ground where GetHeightAt() answers
        BE_FUNCTION [[nodiscard]] Optional<Vec3> GetNormalAt(float x, float z) const;

        /// Where the node puts the middle of the tile, at height 0 of the samples
        BE_CPP_ONLY("engine: TerrainSets") [[nodiscard]] Vec3 GetPlacement() const;

        /// The samples as they are drawn and collided, around the placement; empty without any
        BE_CPP_ONLY("a call carries no HeightField") [[nodiscard]] const HeightField& GetHeightField() const;

        /// The object GetHeightField() is of, which a pool thread may go on reading whatever the tile does; null without ground
        BE_CPP_ONLY("engine: TerrainSets") [[nodiscard]] const IntrusivePtr<const TerrainHeights>& GetHeights() const {
            return _heights;
        }

        /// The object GetHeights() is once the tile is attached, if nothing the ground is made from changes until then; null while PrepareAttach() has
        /// not made it, and when it has nothing to make it of
        BE_CPP_ONLY("engine: what else is made of the ground ahead") [[nodiscard]] IntrusivePtr<const TerrainHeights> FindHeightsAhead() const;

        /// What the renderer draws the tile with. It prepares a material file at its first use
        BE_CPP_ONLY("engine: TerrainSets") [[nodiscard]] Material MakeMaterial() const;

        /// Moves when the height field or the size of the chunks changes, not when the node moves: what was built for another number is stale
        BE_CPP_ONLY("engine: TerrainSets") [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(HeightMap)) PoolString _heightMap;  ///< a `.r16` file of raw 16-bit samples
        BE_REFLECT_FIELD Vec2 _size{64.0f, 64.0f};                                ///< metres along X and (`y` here) Z
        BE_REFLECT_FIELD float _minHeight = 0.0f;                                 ///< of a sample of 0 in the file, above the node
        BE_REFLECT_FIELD float _maxHeight = 10.0f;                                ///< of a sample of 65535
        BE_REFLECT_FIELD uint32_t _chunkCells = 64;                               ///< along a side of a chunk, as MakeTerrainChunkGrid() takes it
        BE_REFLECT_FIELD float _lodDistance = 64.0f;                              ///< from the camera to a chunk, below which it is drawn in full; 0: always
        BE_REFLECT_FIELD MeshRendererMaterial _material;
        BE_REFLECT_FIELD Vector<TerrainStrip> _strips;  ///< in the node's space; a later one wins
        BE_REFLECT_FIELD bool _receiveDecals = true;    ///< MeshInstance::receiveDecals of the chunks, read at every draw

    private:
        /// The fields the height field is made from, as it was last made
        struct Inputs {
            PoolString heightMap;
            Vec2 size;
            float minHeight = 0.0f;
            float maxHeight = 0.0f;
            uint32_t chunkCells = 0;
            Vector<TerrainStrip> strips;
        };

        /// What PrepareAttach() has under way, and what it is made from
        struct Ahead {
            Inputs inputs;
            IntrusivePtr<const HeightMapResource> heightMap;  // null for ground that was there
            IntrusivePtr<const TerrainHeights> heights;       // that ground
            UniquePtr<TerrainPreparation> ground;             // null until there is room for its build
        };

        [[nodiscard]] Inputs MakeInputs() const;
        /// Whether the fields are still @p inputs
        [[nodiscard]] bool HasInputs(const Inputs& inputs) const;
        /// Whether an attach now would make what @p ahead is made of
        [[nodiscard]] bool IsCurrent(const Ahead& ahead) const;
        /// Ends the preparation. What it made becomes the ground of the tile if it is still that, and is then returned for its meshes
        [[nodiscard]] UniquePtr<TerrainPreparation> TakeAhead();
        /// Whether the ground is there and made of the fields as they are
        [[nodiscard]] bool IsGroundMade() const {
            return _revision != 0 && HasInputs(_inputs);
        }
        /// The height map in the resource cache, loaded; null without one
        [[nodiscard]] IntrusivePtr<const HeightMapResource> FindCachedHeightMap() const;
        /// Makes the height field again when the fields it is made from differ from the last time
        void Refresh();
        /// Takes the samples of the file `_heightMap` names, none without a name or for one that does not read
        void ReadHeightMap();
        /// Replaces the samples with those of @p loaded; none, and a logged error, when it holds one
        void TakeSamples(const std::expected<HeightField, String>& loaded);
        void LoadMaterial();
        /// Makes `_heights` of the samples held under `_strips`, null when the samples or `_size` make none
        void BuildField();
        /// The field of the height map as the resource cache has it, else of its file
        [[nodiscard]] std::expected<HeightField, String> TakeHeightMap() const;
        /// The field of the file of the height map, whatever the cache has
        [[nodiscard]] std::expected<HeightField, String> LoadHeightMap(const FileSystem& files) const;
        /// @p bytes are those of the height map
        [[nodiscard]] std::expected<HeightField, String> MakeHeightField(Span<const uint8_t> bytes) const;

        Vector<float> _samples;  // of the height map, or of SetHeights()
        uint32_t _side = 0;
        IntrusivePtr<const TerrainHeights> _heights;  // as they are drawn and collided
        Inputs _inputs;
        UniquePtr<Ahead> _ahead;                     // from PrepareAttach() to the attach
        MeshRendererComponent::LoadedPart _surface;  // of `_material`
        SpatialRegistration _registration;
        uint32_t _revision = 0;
        bool _isGenerated = false;  // `_samples` are those of SetHeights()
    };

    /// The height of the ground of @p scene under (@p x, @p z): that of the first enabled tile that covers the point, in the order they were attached
    [[nodiscard]] Optional<float> FindTerrainHeight(const Scene& scene, float x, float z);

    /// The normal of the ground where FindTerrainHeight() answers
    [[nodiscard]] Optional<Vec3> FindTerrainNormal(const Scene& scene, float x, float z);

    /// ReloadHeightMap() of every attached tile of @p scenes whose `heightMap` is @p path, as written; the number of those tiles.
    /// Drops the cached height map of @p path first, so later attaches read the file too. Main thread only
    size_t ReloadTerrainHeightMaps(Span<const IntrusivePtr<Scene>> scenes, PoolString path);

}  // namespace BECore
