#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/Model/ModelResource.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

/**
 * @file ModelShapeCache3D.h
 * @brief Cooks the convex hull or the triangle mesh of a model with Jolt once, and gives each collider a shape of its own made from the result
 *
 * The geometry is the model at rest (`ModelShapeSource3D.h`) scaled to metres, so the scale is part of the key and no `ScaledShape` is needed.
 * The hull of a model with collision parts is one hull per part, joined in a compound shape; the mesh is of the drawn meshes alone.
 *
 * What is kept is the cooked shape as the bytes of Jolt's binary state, not the shape: a Jolt shape has one user data, and a wrapper resolves to
 * the leaf's, so a shape shared as an object could not name each collider that uses it, and layers, masks, contacts and sensors read the leaf's.
 * Restoring a shape from the bytes copies them and builds neither a tree nor a hull, so every collider has leaves of its own at the price of a
 * copy (several parts are joined anew, which builds a small tree). The shape that Find() gives is the caller's: it dresses each leaf with the
 * density of a hull and the user data, and the cache never sees the shape again.
 *
 * A bad model (nothing to build from, a degenerate hull or part, a vertex that is not a number or too far, a size Jolt cannot hold) is kept as
 * its message, so it is cooked once too. The cook runs on the calling thread, which is the main thread of the step that first needs the shape;
 * the cache is not thread-safe.
 */

namespace BECore {

    /// What of a model is cooked: the convex hull of its vertices, or its triangles as one shape
    CORE_ENUM(ModelShapeKind3D, uint8_t, Hull, Mesh)

    class ModelShapeCache3D {
    public:
        using Result = std::expected<JPH::Ref<JPH::Shape>, String>;

        /**
         * @brief A new shape of @p kind for @p model with each vertex multiplied by @p metresPerUnit; the message of why not when there is none
         *
         * The cache keeps @p model (so its address is not reused for another resource while an entry names it) until Prune() drops the entry. A hull
         * has Jolt's default density, a mesh has no mass; the user data is 0. @p dress is called for each leaf before leaves are joined: the shape
         * itself, or each hull of a model with several collision parts, whose shape is then a compound.
         */
        [[nodiscard]] Result Find(const IntrusivePtr<ModelResource>& model, ModelShapeKind3D kind, float metresPerUnit, FunctionRef<void(JPH::Shape&)> dress = [](JPH::Shape&) {});

        /// Counts what was cooked of @p model at @p metresPerUnit, of either kind, as asked for, so that Prune() keeps it; makes no shape
        void Keep(const ModelResource& model, float metresPerUnit);

        /// Drops the entries that neither Find() nor Keep() was asked for since the last Prune() (or since the cache was made), and the models they held
        void Prune();

        /// How many shapes were cooked (a failed cook counts) over the life of the cache: what a test reads to see that a model was cooked once
        [[nodiscard]] uint32_t GetCookCount() const {
            return _cookCount;
        }

        [[nodiscard]] size_t GetEntryCount() const {
            return _entries.size();
        }

    private:
        struct Entry {
            IntrusivePtr<ModelResource> model;
            ModelShapeKind3D kind = ModelShapeKind3D::Hull;
            uint32_t scaleBits = 0;         // of the float, so that two scales are the same only when they are bit for bit
            Vector<Vector<uint8_t>> blobs;  // the binary state of each cooked leaf, several for a hull of collision parts; empty when it failed
            String error;                   // set when it failed
            bool used = false;              // asked for since the last Prune()
        };

        Vector<Entry> _entries;
        uint32_t _cookCount = 0;
    };

}  // namespace BECore
