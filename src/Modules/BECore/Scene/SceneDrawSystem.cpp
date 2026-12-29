#include "SceneDrawSystem.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/ClipRectComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneEllipseMesh.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr Color kNoTint{255, 255, 255, 255};  // a sprite is drawn as it is: white leaves the texel as it is
        constexpr float kCullMarginPixels = 1.0f;     // a backend may round a rect that ends just outside the output onto its outermost pixels

        // What reaches the render output, in scene units. The default is everything.
        struct VisibleArea {
            float left = -std::numeric_limits<float>::infinity();
            float top = -std::numeric_limits<float>::infinity();
            float right = std::numeric_limits<float>::infinity();
            float bottom = std::numeric_limits<float>::infinity();
        };

        // The whole output, not only the view: what lies in the bars of a letterbox shows. Everything while the output has no size.
        VisibleArea FindVisibleArea(const IRenderer& renderer, const ViewTransform& view) {
            const float width = renderer.GetOutputWidth();
            const float height = renderer.GetOutputHeight();
            if (width <= 0.0f || height <= 0.0f) {
                return {};
            }
            return {view.ToViewX(-kCullMarginPixels), view.ToViewY(-kCullMarginPixels), view.ToViewX(width + kCullMarginPixels), view.ToViewY(height + kCullMarginPixels)};
        }

        // Whether both ends of a span are before @p low or both are after @p high. The ends come in either order (a negative size), and a
        // NaN end is never outside.
        bool IsOutside(float end, float otherEnd, float low, float high) {
            return (end < low && otherEnd < low) || (end > high && otherEnd > high);
        }

        // Whether the quad or the sprite of a node can touch @p area. Both draw inside the node's box (a Contain sprite is fitted into it).
        bool CanReach(const SceneDrawEntry& entry, const NodeBoxValues& box, const VisibleArea& area) {
            if (box.flat) {
                return false;
            }
            if (box.sheared) {
                const Rect bounds = NodeBox(box.size, box.rect, entry.transform->GetWorld2D(entry.rect)).GetBounds();
                return !IsOutside(bounds.x, bounds.x + bounds.w, area.left, area.right) && !IsOutside(bounds.y, bounds.y + bounds.h, area.top, area.bottom);
            }
            float left = box.rect.x;
            float top = box.rect.y;
            float right = box.rect.x + box.rect.w;
            float bottom = box.rect.y + box.rect.h;
            if (box.rotationDegrees != 0.0f) {
                // No turn takes a point of the rect further from the pivot along an axis than the sum of its x and y distances from it: a
                // loose bound that needs no trigonometry and holds for a pivot outside the rect
                const float pivotX = box.rect.x + box.pivot.x * box.rect.w;
                const float pivotY = box.rect.y + box.pivot.y * box.rect.h;
                const float reach = std::max(std::abs(left - pivotX), std::abs(right - pivotX)) + std::max(std::abs(top - pivotY), std::abs(bottom - pivotY));
                left = pivotX - reach;
                top = pivotY - reach;
                right = pivotX + reach;
                bottom = pivotY + reach;
            }
            return !IsOutside(left, right, area.left, area.right) && !IsOutside(top, bottom, area.top, area.bottom);
        }

        // The components of a node that the draw list needs. The first of each type counts, as GetComponent<T>().
        struct NodeParts {
            const TransformComponent* transform = nullptr;
            const RectComponent* rect = nullptr;
            const QuadRendererComponent* quad = nullptr;
            const SpriteRendererComponent* sprite = nullptr;
            const ClipRectComponent* clipRect = nullptr;

            // Whether the node clips its subtree: it has a ClipRectComponent and a TransformComponent.
            bool ClipsSubtree() const {
                return clipRect != nullptr && transform != nullptr;
            }
        };

        // One pass over the components, by type name (a subclass is another type, as for GetComponent<T>()). Rebuild only.
        NodeParts FindParts(const SceneNode& node) {
            NodeParts parts;
            parts.transform = node.FindTransform();
            parts.rect = node.FindRect();
            for (const auto& component : node.GetComponents()) {
                const StringView typeName = component->GetTypeMeta().typeName;
                if (!parts.quad && typeName == QuadRendererComponent::GetStaticTypeName()) {
                    parts.quad = static_cast<const QuadRendererComponent*>(component.Get());
                } else if (!parts.sprite && typeName == SpriteRendererComponent::GetStaticTypeName()) {
                    parts.sprite = static_cast<const SpriteRendererComponent*>(component.Get());
                } else if (!parts.clipRect && typeName == ClipRectComponent::GetStaticTypeName()) {
                    parts.clipRect = static_cast<const ClipRectComponent*>(component.Get());
                }
            }
            return parts;
        }

        // The turn of a node: about the pivot of the node's box (not of the rect a Contain sprite is fitted into), as an absolute point
        // in scene units, which is what DrawTransform wants.
        DrawTransform MakeDrawTransform(const NodeBoxValues& box, bool flipX, bool flipY) {
            return DrawTransform{box.rotationDegrees, box.rect.x + box.pivot.x * box.rect.w, box.rect.y + box.pivot.y * box.rect.h, flipX, flipY};
        }

        // A sheared box is no turned rect, so it is drawn as the geometry of its corners. @p part is a rect of box space, @p uvs go with its corners.
        void DrawSheared(IRenderer& renderer, ITexture* texture, const SceneDrawEntry& entry, const Rect& part, const Array<Vec2, 4>& uvs, const Color& color) {
            const Affine2D boxToScene = entry.transform->GetWorld2D(entry.rect);
            const Array<Vec2, 4> corners = MakeTransformedQuad(part, {});
            Array<GeometryVertex, 4> vertices;
            for (size_t index = 0; index < vertices.size(); ++index) {
                const Vec2 point = boxToScene.TransformPoint(corners[index]);
                vertices[index] = {point.x, point.y, color, uvs[index].x, uvs[index].y};
            }
            renderer.DrawGeometry(texture, {vertices.data(), vertices.size()}, {kQuadIndexOrder.data(), kQuadIndexOrder.size()}, 0.0f, 0.0f);
        }

        // The upright or turned rect of a box that is not sheared, one colour all over: a mirrored box needs no flip
        void FillBox(IRenderer& renderer, const NodeBoxValues& box, const Color& color) {
            const DrawTransform drawTransform = MakeDrawTransform(box, false, false);
            if (drawTransform.IsIdentity()) {
                renderer.DrawFilledRect(box.rect.x, box.rect.y, box.rect.w, box.rect.h, color);
            } else {
                renderer.DrawTransformedRect(box.rect.x, box.rect.y, box.rect.w, box.rect.h, color, drawTransform);
            }
        }

        // Built from the map of box space, so a turned, mirrored or sheared box needs no path of its own
        void DrawEllipse(IRenderer& renderer, const SceneDrawEntry& entry, const NodeBoxValues& box, const Color& color, float pixelsPerUnit) {
            SceneEllipseMesh mesh;
            mesh.Build(box.size, entry.transform->GetWorld2D(entry.rect), color, pixelsPerUnit);
            if (!mesh.GetIndices().empty()) {
                renderer.DrawGeometry(nullptr, mesh.GetVertices(), mesh.GetIndices(), 0.0f, 0.0f);
            }
        }

        // The blend mode is the quad's alone: the guard puts the previous one back.
        void DrawQuad(IRenderer& renderer, const SceneDrawEntry& entry, const NodeBoxValues& box, float pixelsPerUnit) {
            const auto& quad = static_cast<const QuadRendererComponent&>(*entry.component);
            const ScopedBlendMode blend(renderer, quad._blend);
            if (quad._shape == QuadShape::Ellipse) {
                DrawEllipse(renderer, entry, box, quad._color, pixelsPerUnit);
                return;
            }
            if (box.sheared) {
                DrawSheared(renderer, nullptr, entry, {0.0f, 0.0f, box.size.x, box.size.y}, {}, quad._color);
                return;
            }
            FillBox(renderer, box, quad._color);
        }

        // The rect of a sprite within the upright rect of its box. The sprite is fitted into the unscaled box and goes where the scale takes that;
        // the fitted rect is centred, so a mirror of the box leaves it where it is.
        Rect FitInUpright(float srcWidth, float srcHeight, const NodeBoxValues& box, SpriteFit fit) {
            if (fit == SpriteFit::Stretch || !(box.size.x > 0.0f && box.size.y > 0.0f)) {
                return box.rect;
            }
            const Rect part = FitSpriteRect(srcWidth, srcHeight, {0.0f, 0.0f, box.size.x, box.size.y}, fit);
            const float scaleX = box.rect.w / box.size.x;
            const float scaleY = box.rect.h / box.size.y;
            return {box.rect.x + part.x * scaleX, box.rect.y + part.y * scaleY, part.w * scaleX, part.h * scaleY};
        }

        // A sprite without a texture draws nothing, one whose texture is on the way a placeholder. An empty source rect means the whole texture.
        void DrawSprite(IRenderer& renderer, const SceneDrawEntry& entry, const NodeBoxValues& box) {
            const auto& sprite = static_cast<const SpriteRendererComponent&>(*entry.component);
            const ResourceHandle<ITexture>& handle = sprite.GetTexture();
            if (!handle) {
                // The size of the picture is not known yet, so the placeholder fills the box whatever the fit
                if (sprite.IsTextureLoading() && !box.sheared) {
                    FillBox(renderer, box, CoreManager::GetResourceManager().GetSettings()._placeholder);
                }
                return;
            }
            // Dereferencing the handle marks the texture as used (updates its access time)
            ITexture& texture = *handle;
            const Rect* src = sprite._srcRect.IsEmpty() ? nullptr : &sprite._srcRect;
            const float srcWidth = src ? src->w : texture.GetWidth();
            const float srcHeight = src ? src->h : texture.GetHeight();
            const ScopedBlendMode blend(renderer, sprite._blend);
            const ScopedDrawMaterial material(renderer, sprite._material.GetResource(), sprite._material.GetValues());
            if (box.sheared) {
                // The map holds the mirror of the world: only the sprite's own flips are in the UVs
                if (const Optional<Array<Vec2, 4>> uvs = MakeQuadUvs(texture, src, sprite._flipX, sprite._flipY)) {
                    DrawSheared(renderer, &texture, entry, FitSpriteRect(srcWidth, srcHeight, {0.0f, 0.0f, box.size.x, box.size.y}, sprite._fit), *uvs, kNoTint);
                }
                return;
            }
            const Rect dst = FitInUpright(srcWidth, srcHeight, box, sprite._fit);
            // A mirror of the world and one of the sprite undo each other
            const DrawTransform drawTransform = MakeDrawTransform(box, sprite._flipX != box.flipX, sprite._flipY != box.flipY);
            if (drawTransform.IsIdentity()) {
                renderer.DrawTexture(texture, src, dst.x, dst.y, dst.w, dst.h);
            } else {
                renderer.DrawTransformedTexture(texture, src, dst.x, dst.y, dst.w, dst.h, kNoTint, drawTransform);
            }
        }

        // What a node takes from the ones above it while the items are written (the fields of SceneDrawItem)
        struct Inherited {
            const SceneNode* clip = nullptr;
            int32_t clipIndex = -1;
            int32_t group = -1;
            int32_t groupKey = 0;
            bool hidden = false;
        };

        // Depth-first, a parent before its children: the traversal index is the scene order. The push_back does not allocate once the
        // vector has its capacity. A hidden node hides its whole subtree but keeps its rank. A node that clips appends its owner.
        void WriteDrawItems(SceneDrawList& list, SceneNode& node, Inherited inherited) {
            inherited.hidden = inherited.hidden || !node.IsDrawn() || node.HasEditorFlag(EditorFlags::Hidden);
            const NodeParts parts = FindParts(node);
            if (parts.ClipsSubtree()) {
                list.clips.push_back(SceneClipOwner{parts.transform, parts.rect, parts.clipRect, inherited.clipIndex});
                inherited.clip = &node;
                inherited.clipIndex = static_cast<int32_t>(list.clips.size() - 1);
            }
            const auto order = static_cast<uint32_t>(list.items.size());
            const bool isGroup = node.IsDrawGroup();
            list.items.push_back(SceneDrawItem{node.GetLayer(), order, &node, inherited.clip, inherited.clipIndex, inherited.group, inherited.groupKey, isGroup, inherited.hidden});
            if (isGroup) {
                inherited.group = static_cast<int32_t>(order);
            }
            for (const auto& child : node.GetChildren()) {
                Inherited below = inherited;
                if (isGroup) {
                    below.groupKey = child->GetDrawKey();
                }
                WriteDrawItems(list, *child, below);
            }
        }

        // The blocks side by side, the nodes outside every group first, each by (layer, key, scene order): without a group that is the draw
        // order. No two items compare equal.
        bool IsBeforeInBlocks(const SceneDrawItem& a, const SceneDrawItem& b) {
            if (a.group != b.group) {
                return a.group < b.group;
            }
            if (a.layer != b.layer) {
                return a.layer < b.layer;
            }
            return a.groupKey != b.groupKey ? a.groupKey < b.groupKey : a.order < b.order;
        }

        // Appends the block of @p group out of @p blocks (sorted by IsBeforeInBlocks), every group node followed at once by its own block
        void AppendBlock(const Vector<SceneDrawItem>& blocks, int32_t group, Vector<SceneDrawItem>& ordered) {
            auto it = eastl::lower_bound(blocks.begin(), blocks.end(), group, [](const SceneDrawItem& item, int32_t wanted) { return item.group < wanted; });
            for (; it != blocks.end() && it->group == group; ++it) {
                ordered.push_back(*it);
                if (it->isGroup) {
                    AppendBlock(blocks, static_cast<int32_t>(it->order), ordered);
                }
            }
        }

        // One entry per drawing component of every visible node, in the order of the sorted items and, inside a node, of its components:
        // the order of the entries is the draw order. The first quad and the first sprite of a node draw when the node has a transform.
        void FillEntries(SceneDrawList& list) {
            for (const SceneDrawItem& item : list.items) {
                if (item.hidden) {
                    continue;
                }
                const NodeParts parts = FindParts(*item.node);
                for (const auto& component : item.node->GetComponents()) {
                    const IComponent* const current = component.Get();
                    if (current == parts.quad) {
                        if (parts.transform) {
                            list.entries.push_back(SceneDrawEntry{component.Get(), parts.transform, parts.rect, item.clipIndex, SceneDrawKind::Quad});
                        }
                    } else if (current == parts.sprite) {
                        if (parts.transform) {
                            list.entries.push_back(SceneDrawEntry{component.Get(), parts.transform, parts.rect, item.clipIndex, SceneDrawKind::Sprite});
                        }
                    } else if (component->HasOnDraw()) {
                        list.entries.push_back(SceneDrawEntry{component.Get(), nullptr, nullptr, item.clipIndex, SceneDrawKind::Custom});
                    }
                }
            }
        }

        using ClipChain = FixedVector<int32_t, SceneDrawSystem::kMaxClipDepth>;

        // The enabled clip owners of @p owner and of the ones around it, outermost first. Past the depth limit the outermost owners are left out.
        void CollectClipChain(const Vector<SceneClipOwner>& clips, int32_t owner, ClipChain& outermostFirst) {
            outermostFirst.clear();
            ClipChain nearestFirst;
            while (owner >= 0 && !nearestFirst.full()) {
                const SceneClipOwner& clip = clips[static_cast<size_t>(owner)];
                if (clip.clipRect->IsEnabled()) {
                    nearestFirst.push_back(owner);
                }
                owner = clip.outer;
            }
            outermostFirst.assign(nearestFirst.rbegin(), nearestFirst.rend());
        }

        // The clips the draw loop has pushed on the renderer, for the owner `current` of the entry it drew last.
        struct PushedClips {
            ClipChain chain;
            ClipChain wanted;  // kept as a member so a switch builds nothing new
            int32_t current = -1;

            // Makes the renderer's clip the one of @p owner: pops down to the part the two chains share and pushes the rest.
            void Switch(IRenderer& renderer, const Vector<SceneClipOwner>& clips, const ViewTransform& view, int32_t owner) {
                if (owner == current) {
                    return;
                }
                current = owner;
                CollectClipChain(clips, owner, wanted);
                size_t shared = 0;
                while (shared < chain.size() && shared < wanted.size() && chain[shared] == wanted[shared]) {
                    ++shared;
                }
                while (chain.size() > shared) {
                    renderer.PopClipRect();
                    chain.pop_back();
                }
                for (size_t index = shared; index < wanted.size(); ++index) {
                    const SceneClipOwner& clip = clips[static_cast<size_t>(wanted[index])];
                    const Rect rect = ReadNodeBox(*clip.transform, clip.rect).rect;
                    renderer.PushClipRect(view.ToOutput(rect.x, rect.y, rect.w, rect.h));
                    chain.push_back(wanted[index]);
                }
            }
        };

    }  // namespace

    void SceneDrawSystem::BuildItems(SceneNode& root, SceneDrawList& list) {
        list.items.clear();
        list.clips.clear();
        {
            BE_PROFILE_SCOPE("Sync draw items");
            WriteDrawItems(list, root, {});
        }

        // The keys are unique (order is the traversal index), so the result does not depend on the sort being stable, and an unstable
        // sort needs no scratch buffer to allocate.
        BE_PROFILE_SCOPE("Sort draw items");
        eastl::sort(list.items.begin(), list.items.end(), &IsBeforeInBlocks);
        // Sorted by block first, so the last item tells whether any node is in one
        if (list.items.back().group >= 0) {
            list.scratch.clear();
            list.scratch.reserve(list.items.size());
            AppendBlock(list.items, -1, list.scratch);
            list.items.swap(list.scratch);
        }
    }

    void SceneDrawSystem::Run(Scene& scene) {
        BE_PROFILE_SCOPE("SceneDrawSystem::Run");
        SceneDrawList& list = scene.GetDrawList({});
        scene.SetDrawing(true, {});

        // Every edit that clears the ranks clears the list too, so the list flag says it all.
        if (!scene.IsDrawListValid()) {
            BE_PROFILE_SCOPE("Rebuild draw list");
            list.entries.clear();
            BuildItems(scene.GetRootNode(), list);

            // The rank is the index in the ordered items; written before the first OnDraw() because a component may ask for it there.
            scene.DrawRanksWritten({});

            FillEntries(list);
            scene.DrawListBuilt({});
        }

        // Without a renderer nothing is drawn by the system, but a component's OnDraw() still runs (a test, a tool).
        BE_PROFILE_SCOPE("Draw items");
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        const ViewTransform& view = scene.GetViewTransform();
        const VisibleArea visible = renderer != nullptr ? FindVisibleArea(*renderer, view) : VisibleArea{};
        PushedClips clips;
        for (const SceneDrawEntry& entry : list.entries) {
            // Read in every pass, like the clips, so enabling and disabling leave the list as it is
            if (!entry.component->IsEnabled()) {
                continue;
            }
            // Read once for a quad or a sprite: the cull and the draw see the same box
            NodeBoxValues box;
            if (entry.kind != SceneDrawKind::Custom) {
                box = ReadNodeBox(*entry.transform, entry.rect);
                // Culled before the clip switch, so that a clip subtree off the output pushes nothing and splits no batch
                if (!CanReach(entry, box, visible)) {
                    continue;
                }
            }
            if (renderer != nullptr) {
                clips.Switch(*renderer, list.clips, view, entry.clip);
            }
            switch (entry.kind) {
                case SceneDrawKind::Quad:
                    if (renderer != nullptr) {
                        DrawQuad(*renderer, entry, box, view.scale);
                    }
                    break;
                case SceneDrawKind::Sprite:
                    if (renderer != nullptr) {
                        DrawSprite(*renderer, entry, box);
                    }
                    break;
                case SceneDrawKind::Custom:
                    entry.component->OnDraw();
                    break;
            }
        }
        if (renderer != nullptr) {
            clips.Switch(*renderer, list.clips, view, -1);
            renderer->Flush();  // so the zone holds the submissions and nothing stays queued past the pass
        }
        scene.SetDrawing(false, {});
    }

}  // namespace BECore
