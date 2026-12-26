#include "ScenePick.h"

#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/UI/UIPreviewOverlay.h>

namespace BECore::ScenePick {

    namespace {

        /// The box of a node that can be outlined: one with a positive size
        Optional<NodeBox> SizedBox(const SceneNode& node) {
            const Optional<NodeBox> box = FindNodeBox(node);
            if (!box || !(box->GetSize().x > 0.0f) || !(box->GetSize().y > 0.0f)) {
                return {};
            }
            return box;
        }

        /// The node and its subtree in tree order, skipping an invisible or hidden node with everything below it (the draw system does the same)
        template <typename Visitor>
        void VisitVisible(SceneNode& node, Visitor& visit) {
            if (!node.IsVisible() || node.HasEditorFlag(EditorFlags::Hidden)) {
                return;
            }
            visit(node);
            for (const auto& child : node.GetChildren()) {
                VisitVisible(*child, visit);
            }
        }

        /// The box of a node that can be picked: a positive size and something that is drawn or runs
        Optional<NodeBox> PickableBox(const SceneNode& node) {
            // The transform and the rect only place the node: a group that has just a size is no target
            const IComponent* const transform = node.FindTransform();
            const IComponent* const rect = node.FindRect();
            const auto& components = node.GetComponents();
            if (eastl::all_of(components.begin(), components.end(), [transform, rect](const IntrusivePtr<IComponent>& component) { return component.Get() == transform || component.Get() == rect; })) {
                return {};
            }
            return SizedBox(node);
        }

        /// The left and top edges belong to the box
        bool PointInBox(const NodeBox& box, float x, float y) {
            const Optional<NodeBox::Unturned> test = box.Unturn({x, y});
            if (!test) {
                return false;
            }
            const Rect& rect = test->rect;
            const Vec2 point = test->point;
            return point.x >= rect.x && point.y >= rect.y && point.x < rect.x + rect.w && point.y < rect.y + rect.h;
        }

        /// The canvas of a node that is drawn and has been laid out, or null
        IntrusivePtr<UICanvasComponent> LaidOutCanvas(const SceneNode& node) {
            auto canvas = node.GetComponent<UICanvasComponent>();
            return canvas && canvas->IsEnabled() && canvas->IsShown() && canvas->GetLayout().HasLayout() ? canvas : IntrusivePtr<UICanvasComponent>{};
        }

        Quad RectCorners(const Rect& rect) {
            return {Vec2{rect.x, rect.y}, Vec2{rect.x + rect.w, rect.y}, Vec2{rect.x + rect.w, rect.y + rect.h}, Vec2{rect.x, rect.y + rect.h}};
        }

        /// The corners of @p box taken to output pixels by the view of @p scene
        Quad OutputQuad(const Scene& scene, const NodeBox& box) {
            const ViewTransform& view = scene.GetViewTransform();
            Quad quad = box.GetCorners();
            for (Vec2& corner : quad) {
                const Rect output = view.ToOutput(corner.x, corner.y, 0.0f, 0.0f);
                corner = {output.x, output.y};
            }
            return quad;
        }

        struct Box {
            float x0, y0, x1, y1;  ///< x0 <= x1 and y0 <= y1
        };

        /// True when the convex @p quad and @p box share a point (touching edges count). The separating axis test: the axes of the box, then the two edge directions of the quad
        bool QuadTouchesBox(const Quad& quad, const Box& box) {
            float minX = quad[0].x;
            float maxX = quad[0].x;
            float minY = quad[0].y;
            float maxY = quad[0].y;
            for (const Vec2& corner : quad) {
                minX = std::min(minX, corner.x);
                maxX = std::max(maxX, corner.x);
                minY = std::min(minY, corner.y);
                maxY = std::max(maxY, corner.y);
            }
            if (maxX < box.x0 || minX > box.x1 || maxY < box.y0 || minY > box.y1) {
                return false;
            }
            const Array<Vec2, 4> boxCorners{Vec2{box.x0, box.y0}, Vec2{box.x1, box.y0}, Vec2{box.x1, box.y1}, Vec2{box.x0, box.y1}};
            constexpr size_t kEdgeAxes = 2;  // a quad is a parallelogram: its first two edges give both normals
            for (size_t edge = 0; edge < kEdgeAxes; ++edge) {
                const Vec2 direction{quad[edge + 1].x - quad[edge].x, quad[edge + 1].y - quad[edge].y};
                const Vec2 normal{-direction.y, direction.x};
                float quadMin = std::numeric_limits<float>::max();
                float quadMax = std::numeric_limits<float>::lowest();
                for (const Vec2& corner : quad) {
                    const float along = corner.x * normal.x + corner.y * normal.y;
                    quadMin = std::min(quadMin, along);
                    quadMax = std::max(quadMax, along);
                }
                float boxMin = std::numeric_limits<float>::max();
                float boxMax = std::numeric_limits<float>::lowest();
                for (const Vec2& corner : boxCorners) {
                    const float along = corner.x * normal.x + corner.y * normal.y;
                    boxMin = std::min(boxMin, along);
                    boxMax = std::max(boxMax, along);
                }
                if (boxMax < quadMin || boxMin > quadMax) {
                    return false;
                }
            }
            return true;
        }

        /// Offers every candidate at the point, one per node: the 2D ones in tree order and, where there is none, the one of the 3D
        template <typename Offer>
        void VisitHits(Scene& scene, float outputX, float outputY, Offer&& offer) {
            const float sceneX = scene.ScreenToSceneX(outputX);
            const float sceneY = scene.ScreenToSceneY(outputY);
            bool found = false;
            auto visit = [&](SceneNode& node) {
                if (auto canvas = LaidOutCanvas(node)) {
                    const auto [canvasX, canvasY] = canvas->GetLayout().OutputToCanvas(outputX, outputY);
                    if (UIElement* element = canvas->GetLayout().PickElement(canvasX, canvasY)) {
                        found = true;
                        offer(Hit{&node, element});
                        return;
                    }
                }
                if (const Optional<NodeBox> nodeBox = PickableBox(node); nodeBox && PointInBox(*nodeBox, sceneX, sceneY)) {
                    found = true;
                    offer(Hit{&node, nullptr});
                }
            };
            VisitVisible(scene.GetRootNode(), visit);
            // Every 2D layer is drawn over the 3D, so the 3D is asked only where no 2D candidate is
            if (!found) {
                if (const SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>()) {
                    if (const Optional<SpatialHit> spatialHit = spatial->PickAt({outputX, outputY}, SpatialPickKind::Editor)) {
                        offer(Hit{&spatialHit->component->GetNode(), nullptr});
                    }
                }
            }
        }

        UIElement* FindIn(UIElement& element, const UIElement* wanted) {
            if (&element == wanted) {
                return &element;
            }
            for (const auto& child : element.children) {
                if (UIElement* found = FindIn(*child, wanted)) {
                    return found;
                }
            }
            return nullptr;
        }

    }  // namespace

    bool PointInRotatedRect(const Rect& rect, float rotationDegrees, float pivotX, float pivotY, float x, float y) {
        return PointInBox(NodeBox(rect, rotationDegrees, {pivotX, pivotY}), x, y);
    }

    Hit PickAt(Scene& scene, float outputX, float outputY) {
        Hit best;
        int32_t bestRank = -1;
        VisitHits(scene, outputX, outputY, [&](const Hit& hit) {
            if (const int32_t rank = scene.GetDrawRank(*hit.node); rank > bestRank) {
                bestRank = rank;
                best = hit;
            }
        });
        return best;
    }

    void PickStack(Scene& scene, float outputX, float outputY, Vector<Hit>& out) {
        out.clear();
        VisitHits(scene, outputX, outputY, [&out](const Hit& hit) { out.push_back(hit); });
        eastl::sort(out.begin(), out.end(), [&scene](const Hit& left, const Hit& right) { return scene.GetDrawRank(*left.node) > scene.GetDrawRank(*right.node); });
    }

    void PickInRect(Scene& scene, float x0, float y0, float x1, float y1, Vector<SceneNode*>& out) {
        out.clear();
        const Box box{std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
        auto collect = [&](SceneNode& node) {
            bool touched = false;
            if (auto canvas = LaidOutCanvas(node)) {
                touched = QuadTouchesBox(RectCorners(UIPreviewOverlay::CanvasBounds(canvas->GetLayout().GetResolved())), box);
            }
            if (!touched) {
                if (const Optional<NodeBox> nodeBox = PickableBox(node)) {
                    touched = QuadTouchesBox(OutputQuad(scene, *nodeBox), box);
                }
            }
            if (touched) {
                out.push_back(&node);
            }
        };
        VisitVisible(scene.GetRootNode(), collect);
    }

    Outlines SelectionOutlines(const Scene& scene, const SceneNode& node) {
        Outlines outlines;
        if (const Optional<NodeBox> nodeBox = SizedBox(node)) {
            outlines.quads[outlines.count++] = OutputQuad(scene, *nodeBox);
        }
        if (auto canvas = node.GetComponent<UICanvasComponent>(); canvas && canvas->IsEnabled() && canvas->GetLayout().HasLayout()) {
            outlines.quads[outlines.count++] = RectCorners(UIPreviewOverlay::CanvasBounds(canvas->GetLayout().GetResolved()));
        }
        return outlines;
    }

    UIElement* FindElement(UICanvasComponent& canvas, const UIElement* wanted) {
        return wanted ? FindIn(canvas.GetRoot(), wanted) : nullptr;
    }

}  // namespace BECore::ScenePick
