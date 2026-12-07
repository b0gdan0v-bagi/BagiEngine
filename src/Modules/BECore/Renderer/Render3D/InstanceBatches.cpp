#include "InstanceBatches.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr uint8_t kOpaqueAlpha = 255;

        /// An order of addresses, only to bring equal ones together
        uintptr_t AddressOf(const void* pointer) {
            return reinterpret_cast<uintptr_t>(pointer);
        }

        /// Adds the instance at @p position to the last draw of @p draws, or starts one
        void Append(Vector<InstanceBatch>& draws, Mesh* mesh, ITexture* texture, uint32_t position) {
            if (!draws.empty() && draws.back().mesh == mesh && draws.back().texture == texture) {
                ++draws.back().instanceCount;
                return;
            }
            draws.push_back(InstanceBatch{mesh, texture, position, 1});
        }

    }  // namespace

    InstanceBatches::Key InstanceBatches::KeyOf(const MeshInstance& instance) {
        return Key{instance.mesh, instance.material.texture.Get(), instance.material.tint.a == kOpaqueAlpha};
    }

    bool InstanceBatches::HasSameKeys(Span<const MeshInstance> instances) const {
        if (_keys.size() != instances.size()) {
            return false;
        }
        for (size_t i = 0; i < instances.size(); ++i) {
            if (_keys[i] != KeyOf(instances[i])) {
                return false;
            }
        }
        return true;
    }

    void InstanceBatches::MakeOrder(Span<const MeshInstance> instances) {
        _keys.clear();
        _gathered.clear();
        for (uint32_t i = 0; i < instances.size(); ++i) {
            const Key key = KeyOf(instances[i]);
            _keys.push_back(key);
            if (key.mesh != nullptr && key.opaque) {
                _gathered.push_back(Gathered{key, i});
            }
        }

        // Equal meshes and textures are brought together to learn where each appears first, then put in that order
        eastl::sort(_gathered.begin(), _gathered.end(), [](const Gathered& a, const Gathered& b) {
            if (a.key.mesh != b.key.mesh) {
                return AddressOf(a.key.mesh) < AddressOf(b.key.mesh);
            }
            if (a.key.texture != b.key.texture) {
                return AddressOf(a.key.texture) < AddressOf(b.key.texture);
            }
            return a.index < b.index;
        });
        for (size_t begin = 0; begin < _gathered.size();) {
            size_t end = begin;
            uint32_t meshFirst = _gathered[begin].index;
            uint32_t textureFirst = _gathered[begin].index;
            for (; end < _gathered.size() && _gathered[end].key.mesh == _gathered[begin].key.mesh; ++end) {
                Gathered& entry = _gathered[end];
                if (end != begin && entry.key.texture != _gathered[end - 1].key.texture) {
                    textureFirst = entry.index;
                }
                entry.textureFirst = textureFirst;
                meshFirst = eastl::min(meshFirst, entry.index);
            }
            for (; begin < end; ++begin) {
                _gathered[begin].meshFirst = meshFirst;
            }
        }
        eastl::sort(_gathered.begin(), _gathered.end(), [](const Gathered& a, const Gathered& b) {
            if (a.meshFirst != b.meshFirst) {
                return a.meshFirst < b.meshFirst;
            }
            if (a.textureFirst != b.textureFirst) {
                return a.textureFirst < b.textureFirst;
            }
            return a.index < b.index;
        });

        _order.clear();
        for (const Gathered& entry : _gathered) {
            _order.push_back(entry.index);
        }
        for (uint32_t i = 0; i < _keys.size(); ++i) {
            if (_keys[i].mesh != nullptr && !_keys[i].opaque) {
                _order.push_back(i);
            }
        }

        _litDraws.clear();
        _shadowDraws.clear();
        for (uint32_t position = 0; position < _order.size(); ++position) {
            const Key& key = _keys[_order[position]];
            Append(_litDraws, key.mesh, key.texture, position);
            Append(_shadowDraws, key.mesh, nullptr, position);
        }
    }

    bool InstanceBatches::Build(Span<const MeshInstance> instances) {
        const bool reorder = !HasSameKeys(instances);
        if (reorder) {
            MakeOrder(instances);
        }
        _data.resize(_order.size());
        for (size_t position = 0; position < _order.size(); ++position) {
            const MeshInstance& instance = instances[_order[position]];
            const Rect& uv = instance.material.uvRect;
            _data[position] = InstanceData{instance.model, ColorToLinear(instance.material.tint), Vec4{uv.x, uv.y, uv.w, uv.h}};
        }
        return reorder;
    }

}  // namespace BECore
