#include <BECore/UI/UIBoxMesh.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIChartHeatmap.h>
#include <BECore/UI/UIChartMath.h>
#include <BECore/UI/UIChartView.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UINineSlice.h>
#include <BECore/UI/UIScrollView.h>
#include <Fuzz/FuzzTargets.h>
#include <Fuzz/FuzzUiGeometryInput.h>
#include <bit>
#include <cmath>

namespace BECore::Fuzz {

    namespace {

        using namespace UiGeometryInput;

        // =============================================================================
        // The numbers of a content file that reach the pure UI geometry without a scene, a renderer, a texture or CoreManager:
        //   UIBoxMesh        AppendFill, AppendBorder, AppendShadow, AppendHighlight, CornerSegments; UICorners::Clamped and Inset
        //   UINineSlice      Compute
        //   UILayout         EffectiveAnchors, Inset, ResolveRect (every field of UIRectSpec), LayoutStack (UIStackSpec and the specs of the children)
        //   UICanvasScaler   Resolve (the settings of a canvas and the context of a window)
        //   UICanvasLayout   Update over a tree of elements (anchor and stack layout, variants of an empty list), HitTest, PickElement, Validate
        //   UIScrollView     the content of a view that is one of those elements, ScrollTo and ScrollToItem
        //   UIListView       a list or a grid in the place of that view: any count, any size of the item template
        //   UIChartMath      ranges, ticks and labels, the mapping, the reduced and clipped lines and the marks of a series of any floats
        //   UIChartHeatmap   the colour scale, the rects of the cells and of its bar, and the cell at a point, of a grid of any floats
        // Out of reach (they need a service): the text layout and the fit of a text (fonts), the sizes of a picture (a texture), the draw of the elements (a renderer), UIDropdown
        // popups (LayoutPopup of a control), the numbers of UIProgressBar and UISlider (a variable of UIVars).
        // =============================================================================

        constexpr float kMaxExtent = UIBounds::kMaxExtent;

        /// A side below this (a hundredth of a unit) is not checked for the sum of its two radii
        constexpr float kSmallestSide = 0.01f;

        bool Bounded(float value) {
            return std::isfinite(value) && std::fabs(value) <= kMaxExtent;
        }

        bool BoundedRect(const Rect& rect) {
            return Bounded(rect.x) && Bounded(rect.y) && Bounded(rect.w) && Bounded(rect.h);
        }

        /// A rect a layout gives: bounded numbers and no negative size
        void CheckLaidOutRect(const Rect& rect) {
            FUZZ_CHECK(BoundedRect(rect));
            FUZZ_CHECK(rect.w >= 0.0f);
            FUZZ_CHECK(rect.h >= 0.0f);
        }

        // =============================================================================
        // UIBoxMesh and UICorners
        // =============================================================================

        /// What one call may append: counts under the constants of the builder, whole triangles, indices that are positions in the list, finite vertices
        struct MeshJudge {
            Vector<GeometryVertex> vertices;
            Vector<int> indices;
            size_t checkedVertices = 0;
            size_t checkedIndices = 0;

            void Check() {
                const size_t addedVertices = vertices.size() - checkedVertices;
                const size_t addedIndices = indices.size() - checkedIndices;
                FUZZ_CHECK(addedVertices <= static_cast<size_t>(UIBoxMesh::kMaxVerticesPerCall));
                FUZZ_CHECK(addedIndices <= static_cast<size_t>(UIBoxMesh::kMaxIndicesPerCall));
                FUZZ_CHECK(addedIndices % 3 == 0);
                for (size_t i = checkedVertices; i < vertices.size(); ++i) {
                    FUZZ_CHECK(std::isfinite(vertices[i].x));
                    FUZZ_CHECK(std::isfinite(vertices[i].y));
                }
                for (size_t i = checkedIndices; i < indices.size(); ++i) {
                    FUZZ_CHECK(indices[i] >= 0);
                    FUZZ_CHECK(static_cast<size_t>(indices[i]) < vertices.size());
                }
                checkedVertices = vertices.size();
                checkedIndices = indices.size();
            }
        };

        void CheckCorners(const UICorners& corners) {
            for (const float radius : {corners.topLeft, corners.topRight, corners.bottomRight, corners.bottomLeft}) {
                FUZZ_CHECK(std::isfinite(radius));
                FUZZ_CHECK(radius >= 0.0f);
            }
        }

        void RunBox(const BoxCase& box) {
            const UIGradientSpec gradient{PickEnum<UIGradientDirection>(box.gradientDirection), box.gradientEnd};

            MeshJudge mesh;
            UIBoxMesh::AppendFill(mesh.vertices, mesh.indices, box.rect, box.corners, box.color, gradient, box.pixelsPerUnit);
            mesh.Check();
            UIBoxMesh::AppendBorder(mesh.vertices, mesh.indices, box.rect, box.corners, box.borderWidth, box.color, box.pixelsPerUnit);
            mesh.Check();
            UIBoxMesh::AppendShadow(mesh.vertices, mesh.indices, box.rect, box.corners, box.shadow, box.pixelsPerUnit);
            mesh.Check();
            UIBoxMesh::AppendHighlight(mesh.vertices, mesh.indices, box.rect, box.corners, box.color, box.pixelsPerUnit);
            mesh.Check();

            const int segments = UIBoxMesh::CornerSegments(box.radiusPixels);
            FUZZ_CHECK(segments >= 0 && segments <= UIBoxMesh::kMaxCornerSegments);

            const UICorners clamped = box.corners.Clamped(box.rect.w, box.rect.h);
            CheckCorners(clamped);
            if (!std::isfinite(box.rect.w) || !std::isfinite(box.rect.h) || box.rect.w <= 0.0f || box.rect.h <= 0.0f) {
                FUZZ_CHECK(clamped.IsZero());
            } else if (box.rect.w >= kSmallestSide && box.rect.h >= kSmallestSide) {
                // The shrink is a product with a factor that can be a denormal (a radius of 1e38 on a side of a unit), which has few bits: a side under the limit is only finite
                constexpr float kRoundingSlack = 1.001f;
                FUZZ_CHECK(clamped.topLeft + clamped.topRight <= box.rect.w * kRoundingSlack);
                FUZZ_CHECK(clamped.bottomLeft + clamped.bottomRight <= box.rect.w * kRoundingSlack);
                FUZZ_CHECK(clamped.topLeft + clamped.bottomLeft <= box.rect.h * kRoundingSlack);
                FUZZ_CHECK(clamped.topRight + clamped.bottomRight <= box.rect.h * kRoundingSlack);
            }
            CheckCorners(clamped.Inset(box.inset));
        }

        // =============================================================================
        // UINineSlice
        // =============================================================================

        void RunNineSlice(const NineSliceCase& slice) {
            const auto pieces = UINineSlice::Compute(slice.source, slice.border, slice.destination);
            for (const UINineSlicePiece& piece : pieces) {
                for (const Rect& rect : {piece.source, piece.destination}) {
                    FUZZ_CHECK(std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.w) && std::isfinite(rect.h));
                    FUZZ_CHECK(rect.w >= 0.0f && rect.h >= 0.0f);
                }
                // A piece the drawer draws has area on both sides, one with none has neither
                FUZZ_CHECK((piece.source.w > 0.0f && piece.source.h > 0.0f) == (piece.destination.w > 0.0f && piece.destination.h > 0.0f));
            }
        }

        // =============================================================================
        // UILayout
        // =============================================================================

        void RunRect(const Rect& parent, const SpecCase& specCase) {
            const UIRectSpec spec = specCase.ToSpec();

            const UIEffectiveAnchors anchors = UILayout::EffectiveAnchors(spec);
            for (const float value : {anchors.min.x, anchors.min.y, anchors.max.x, anchors.max.y, anchors.pivot.x, anchors.pivot.y}) {
                FUZZ_CHECK(Bounded(value));
            }
            FUZZ_CHECK(anchors.min.x <= anchors.max.x);
            FUZZ_CHECK(anchors.min.y <= anchors.max.y);

            CheckLaidOutRect(UILayout::ResolveRect(parent, spec));
            CheckLaidOutRect(UILayout::Inset(parent, spec.margin));
        }

        void RunStack(const StackCase& stackCase) {
            UIStackSpec stack;
            stack.direction = PickEnum<UIStackDirection>(stackCase.direction);
            stack.crossAlign = PickEnum<UIStackAlign>(stackCase.align);
            stack.wrap = (stackCase.wrap & 1) != 0;
            stack.spacing = stackCase.spacing;
            stack.padding = stackCase.padding;

            Vector<UIRectSpec> specs;
            for (size_t i = 0; i < stackCase.childCount % (kMaxStackChildren + 1); ++i) {
                specs.push_back(stackCase.children[i].ToSpec());
            }
            Vector<Rect> rects;
            UILayout::LayoutStack(stackCase.parent, stack, specs, rects);
            FUZZ_CHECK(rects.size() == specs.size());
            for (const Rect& rect : rects) {
                CheckLaidOutRect(rect);
            }
        }

        // =============================================================================
        // UICanvasScaler and UICanvasLayout
        // =============================================================================

        void CheckResolved(const UICanvasResolved& resolved) {
            FUZZ_CHECK(std::isfinite(resolved.scale) && resolved.scale > 0.0f);
            FUZZ_CHECK(resolved.transform.scale > 0.0f && std::isfinite(resolved.transform.scale));
            FUZZ_CHECK(std::isfinite(resolved.transform.offsetX) && std::isfinite(resolved.transform.offsetY));
            for (const Rect& rect : {resolved.bounds, resolved.viewBounds, resolved.safeBounds, resolved.contentBounds}) {
                CheckLaidOutRect(rect);
            }
        }

        void CheckTree(const UIElement& element) {
            CheckLaidOutRect(element.rect);
            for (const auto& child : element.GetShownChildren()) {
                CheckTree(*child);
            }
        }

        class FuzzListSource : public UIListSource {
        public:
            explicit FuzzListSource(uint32_t count) : _count(count) {}

            [[nodiscard]] uint32_t GetCount() const override {
                return _count;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t index, UIElement& /*item*/) override {
                FUZZ_CHECK(index < _count && index < UIListView::kMaxItemCount);
            }

        private:
            uint32_t _count;
        };

        IntrusivePtr<UIListView> MakeList(const CanvasCase& canvasCase) {
            auto list = New<UIListView>();
            list->scrollAxis = (canvasCase.stackBits & 0x08) != 0 ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
            list->snap = PickEnum<UIScrollSnap>(canvasCase.stack.align);
            list->style.stack.wrap = (canvasCase.stack.wrap & 1) != 0;
            list->style.stack.spacing = canvasCase.stack.spacing;
            list->style.stack.padding = canvasCase.stack.padding;
            list->AddChild("Item"_intern)->style.rect = canvasCase.grandChildren[0].ToSpec();
            list->SetSource(New<FuzzListSource>(std::bit_cast<uint32_t>(canvasCase.referenceHeight) % (2 * UIListView::kMaxItemCount)));
            return list;
        }

        /// The offsets are the raw floats of the point; a second layout places the content at the offset that was left
        void RunScroll(UICanvasLayout& canvas, UIScrollView& view, const CanvasCase& canvasCase) {
            FUZZ_CHECK(Bounded(view.GetContentExtent()) && view.GetContentExtent() >= 0.0f);
            FUZZ_CHECK(Bounded(view.GetMaxOffset()) && view.GetMaxOffset() >= 0.0f);

            for (const float offset : {canvasCase.pointY, canvasCase.pointX}) {
                view.ScrollTo(offset);
                FUZZ_CHECK(view.GetOffset() >= 0.0f && view.GetOffset() <= view.GetMaxOffset());
                CheckTree(*canvas.root);
            }
            view.ScrollToItem(canvasCase.grandChildCount);
            FUZZ_CHECK(view.GetOffset() >= 0.0f && view.GetOffset() <= view.GetMaxOffset());
            CheckTree(*canvas.root);

            canvas.Invalidate();
            canvas.Update(canvasCase.context);
            CheckTree(*canvas.root);
        }

        void RunCanvas(const CanvasCase& canvasCase) {
            UICanvasLayout canvas;
            canvas.params.space = PickEnum<CanvasSpace>(canvasCase.space);
            canvas.params.scaleMode = PickEnum<CanvasScaleMode>(canvasCase.scaleMode);
            canvas.params.useSafeArea = (canvasCase.flags & 0x01) != 0;
            canvas.params.extendToOutput = (canvasCase.flags & 0x02) != 0;
            canvas.params.referenceWidth = canvasCase.referenceWidth;
            canvas.params.referenceHeight = canvasCase.referenceHeight;
            canvas.params.match = canvasCase.match;
            canvas.params.minScale = canvasCase.minScale;
            canvas.params.maxScale = canvasCase.maxScale;

            CheckResolved(UICanvasScaler::Resolve(canvas.params, canvasCase.context));

            if ((canvasCase.stackBits & 0x02) != 0) {
                canvas.root->layout = UILayoutKind::Stack;
                canvas.root->style.stack.direction = PickEnum<UIStackDirection>(canvasCase.stack.direction);
                canvas.root->style.stack.crossAlign = PickEnum<UIStackAlign>(canvasCase.stack.align);
                canvas.root->style.stack.wrap = (canvasCase.stack.wrap & 1) != 0;
                canvas.root->style.stack.spacing = canvasCase.stack.spacing;
                canvas.root->style.stack.padding = canvasCase.stack.padding;
            }
            const size_t children = canvasCase.childCount % (kMaxCanvasChildren + 1);
            IntrusivePtr<UIScrollView> scrollView;
            for (size_t i = 0; i < children; ++i) {
                IntrusivePtr<UIElement> child;
                if (i == 0 && (canvasCase.stackBits & 0x10) != 0) {
                    child = MakeList(canvasCase);
                    scrollView = IntrusivePtr<UIScrollView>(child->AsScrollView());
                    canvas.root->children.push_back(child);
                } else if (i == 0 && (canvasCase.stackBits & 0x04) != 0) {
                    scrollView = New<UIScrollView>();
                    scrollView->scrollAxis = (canvasCase.stackBits & 0x08) != 0 ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
                    canvas.root->children.push_back(scrollView);
                    child = scrollView;
                } else {
                    child = canvas.root->AddChild("Child"_intern);
                }
                child->style.rect = canvasCase.children[i].ToSpec();
                if (i == 0 && (canvasCase.stackBits & 0x01) != 0) {
                    child->layout = UILayoutKind::Stack;
                    child->style.stack.direction = PickEnum<UIStackDirection>(canvasCase.stack.direction);
                    child->style.stack.spacing = canvasCase.stack.spacing;
                    child->style.stack.padding = canvasCase.stack.padding;
                }
                if (i == 0 && !child->AsListView()) {
                    for (size_t g = 0; g < canvasCase.grandChildCount % (kMaxGrandChildren + 1); ++g) {
                        const auto grandChild = child->AddChild("Grandchild"_intern);
                        grandChild->style.rect = canvasCase.grandChildren[g].ToSpec();
                    }
                }
            }

            canvas.Update(canvasCase.context);
            CheckResolved(canvas.GetResolved());
            CheckTree(*canvas.root);
            if (scrollView) {
                FUZZ_CHECK(scrollView->GetShownChildren().size() <= (scrollView->AsListView() ? UIListView::kMaxPoolItems : kMaxGrandChildren));
            }

            if (scrollView) {
                RunScroll(canvas, *scrollView, canvasCase);
            }

            // The hit test and the validator read the rects; neither may fail on any of them
            (void)canvas.HitTest(canvasCase.pointX, canvasCase.pointY);
            FUZZ_CHECK(canvas.PickElement(canvasCase.pointX, canvasCase.pointY) != canvas.root.Get());
            (void)canvas.Validate(UILayoutValidatorOptions{});
        }

    }  // namespace

    namespace {

        // =============================================================================
        // UIChartMath
        // =============================================================================

        bool Inside(const Rect& plot, const Vec2& at) {
            return at.x >= plot.x && at.x <= plot.x + plot.w && at.y >= plot.y && at.y <= plot.y + plot.h;
        }

        void CheckTicks(const UIChartMath::Range& range, float axis, float spacing) {
            const UIChartMath::Ticks ticks = UIChartMath::MakeTicks(range, axis, spacing);
            FUZZ_CHECK(ticks.count <= UIChartMath::kMaxTickIntervals + 1);
            String label;
            for (uint32_t i = 0; i < ticks.count; ++i) {
                FUZZ_CHECK(std::isfinite(ticks.Value(i)));
                UIChartMath::FormatTick(ticks, i, label);
                FUZZ_CHECK(!label.empty() && label != "-0");
            }
        }

        /// A few turns of the wheel and drags over one axis, the data of which may change in between: the shown range stays one an axis can be divided in, and a change keeps its centre over the data
        void RunChartView(const ChartCase& chart, const UIChartMath::Range& first, const UIChartMath::Range& second) {
            constexpr int kSteps = 8;
            /// Of the largest number involved: what the rounding of a shift may leave outside
            constexpr double kRounding = 1.0e-9;

            UIChartView view;
            const UIChartAxis axis = (chart.viewBits & 0x04) != 0 ? UIChartAxis::Y : UIChartAxis::X;
            String label;
            for (int step = 0; step < kSteps; ++step) {
                const UIChartMath::Range& data = (chart.viewBits & 0x08) != 0 && step >= kSteps / 2 ? second : first;
                const uint32_t revision = view.GetRevision();
                if ((chart.viewBits & 0x01) != 0) {
                    view.Zoom(axis, data, chart.zoomShare, chart.zoomFactor);
                }
                if ((chart.viewBits & 0x02) != 0) {
                    view.Pan(axis, data, chart.panShare);
                }
                const UIChartMath::Range shown = view.Show(axis, data);
                FUZZ_CHECK(UIChartMath::IsUsable(shown) || !view.IsMoved());
                if (view.IsMoved() && view.GetRevision() != revision) {
                    const double centre = 0.5 * shown.min + 0.5 * shown.max;
                    const double slack = kRounding * (std::abs(shown.min) + std::abs(shown.max) + std::abs(data.min) + std::abs(data.max));
                    FUZZ_CHECK(centre >= data.min - slack && centre <= data.max + slack);
                }
                CheckTicks(shown, chart.plot.w, chart.tickSpacing);
                UIChartMath::FormatValue(shown.min, UIChartMath::MakeTicks(shown, chart.plot.w, chart.tickSpacing), label);
                FUZZ_CHECK(!label.empty() && label != "-0");
            }
        }

        /// Every rect is a rect on whole pixels of @p bounds, give or take the snapping
        void CheckCells(Span<const UIChartHeatmap::Cell> cells, const Rect& bounds, float pixelsPerUnit) {
            /// Of the largest coordinate: what the float sums of a rect may leave outside
            constexpr float kRounding = 1.0e-5f;

            const float pixel = 1.0f / (std::isfinite(pixelsPerUnit) ? std::clamp(pixelsPerUnit, UIBounds::kMinScale, UIBounds::kMaxScale) : 1.0f);
            const float slackX = pixel + kRounding * (std::abs(bounds.x) + bounds.w);
            const float slackY = pixel + kRounding * (std::abs(bounds.y) + bounds.h);
            for (const UIChartHeatmap::Cell& cell : cells) {
                FUZZ_CHECK(cell.level < UIChartHeatmap::kLevels);
                FUZZ_CHECK(cell.area.w > 0.0f && cell.area.h > 0.0f);
                FUZZ_CHECK(cell.area.x >= bounds.x - slackX && cell.area.x + cell.area.w <= bounds.x + bounds.w + slackX);
                FUZZ_CHECK(cell.area.y >= bounds.y - slackY && cell.area.y + cell.area.h <= bounds.y + bounds.h + slackY);
            }
        }

        /// A grid of any floats on the axes of its own area and on those of the series beside it
        void RunChartHeatmap(const ChartCase& chart, const UIChartMath::Mapping& series) {
            constexpr uint32_t kMaxColumns = 64;
            constexpr uint32_t kMaxRows = 16;

            const uint32_t columns = 1 + chart.gridColumns % kMaxColumns;
            const uint32_t rows = 1 + chart.gridRows % kMaxRows;
            Vector<float> cells(columns * rows);
            for (size_t i = 0; i < cells.size(); ++i) {
                cells[i] = chart.cells[i % kMaxChartCells];
            }
            const UIChartGrid grid{.columns = columns, .rows = rows, .area = {chart.areaX.x, chart.areaX.y, chart.areaY.x, chart.areaY.y}, .cells = {cells.data(), cells.size()}};

            const Optional<double> valueMin = (chart.valueBits & 0x01) != 0 ? Optional<double>(chart.valueMin) : Optional<double>();
            const Optional<double> valueMax = (chart.valueBits & 0x02) != 0 ? Optional<double>(chart.valueMax) : Optional<double>();
            const Optional<UIChartMath::Range> scale = UIChartHeatmap::ResolveScale(grid.cells, valueMin, valueMax);
            FUZZ_CHECK(!scale || (std::isfinite(scale->min) && std::isfinite(scale->max) && scale->min <= scale->max));

            UIChartMath::Extent extent;
            extent.Add(grid.area);
            UIChartMath::Mapping own;
            own.plot = UIBounds::Bound(chart.plot);
            own.x = UIChartMath::ResolveRange(extent.x, {}, {});
            own.y = UIChartMath::ResolveRange(extent.y, {}, {});
            FUZZ_CHECK(UIChartMath::IsUsable(own.x));
            FUZZ_CHECK(UIChartMath::IsUsable(own.y));
            UIChartMath::Mapping beside = series;
            beside.plot = own.plot;

            const UIChartHeatmap::Pixels pixels{chart.pixelsPerUnit, chart.phase};
            UIChartHeatmap heatmap;
            for (const UIChartMath::Mapping& map : {own, beside}) {
                if (scale) {
                    heatmap.Build(grid, map, pixels, *scale);
                    FUZZ_CHECK(heatmap.GetCells().size() <= cells.size());
                    CheckCells(heatmap.GetCells(), map.plot, chart.pixelsPerUnit);
                }
                const Optional<UIChartHeatmap::Index> at = UIChartHeatmap::FindCell(grid, map.XAt(chart.phase.x), map.YAt(chart.phase.y));
                FUZZ_CHECK(!at || (at->column < columns && at->row < rows));
            }
            heatmap.BuildBar(own.plot, pixels);
            FUZZ_CHECK(heatmap.GetBar().size() <= UIChartHeatmap::kLevels);
            CheckCells(heatmap.GetBar(), own.plot, chart.pixelsPerUnit);
        }

        void RunChart(const ChartCase& chart) {
            Vector<UIChartPoint> points;
            const size_t count = chart.pointCount % (kMaxChartPoints + 1);
            for (size_t i = 0; i < count; ++i) {
                points.push_back({chart.points[i].x, chart.points[i].y});
            }
            // As a ring that wrapped reads
            const size_t split = count / 2;
            const UIChartPoints view{.older = {points.data(), split}, .newer = {points.data() + split, count - split}};

            const Optional<double> fixedMin = (chart.fixedBits & 0x01) != 0 ? Optional<double>(chart.fixedMin) : Optional<double>();
            const Optional<double> fixedMax = (chart.fixedBits & 0x02) != 0 ? Optional<double>(chart.fixedMax) : Optional<double>();
            UIChartMath::Extent extent;
            extent.Add(view);
            UIChartMath::Mapping map;
            map.plot = chart.plot;
            map.x = UIChartMath::ResolveRange(extent.x, {}, {});
            map.y = UIChartMath::ResolveRange(extent.y, fixedMin, fixedMax);
            FUZZ_CHECK(UIChartMath::IsUsable(map.x));
            FUZZ_CHECK(UIChartMath::IsUsable(map.y));
            CheckTicks(map.x, chart.plot.w, chart.tickSpacing);
            CheckTicks(map.y, chart.plot.h, chart.tickSpacing);
            RunChartView(chart, map.x, map.y);
            RunChartHeatmap(chart, map);

            const Rect plot = UIBounds::Bound(chart.plot);
            Vector<Vec2> line;
            UIChartMath::ReduceLine(view, map, chart.pixelsPerUnit, line);
            FUZZ_CHECK(line.size() <= count);
            for (const Vec2& corner : line) {
                FUZZ_CHECK(std::isfinite(corner.x) && std::isfinite(corner.y));
            }
            Vector<UIChartMath::Segment> segments;
            UIChartMath::ClipLine({line.data(), line.size()}, chart.plot, segments);
            for (const UIChartMath::Segment& segment : segments) {
                FUZZ_CHECK(Inside(plot, segment.a));
                FUZZ_CHECK(Inside(plot, segment.b));
            }
            UIChartMath::Cells cells;
            UIChartMath::ReducePoints(view, map, chart.pixelsPerUnit, cells, line);
            FUZZ_CHECK(line.size() <= count);
            for (const Vec2& mark : line) {
                FUZZ_CHECK(Inside(plot, mark));
            }
        }

    }  // namespace

    /**
     * The input is a stream of rounds (`FuzzUiGeometryInput.h`): the numbers of a box, of a nine-slice, of a rect spec, of a stack, of a canvas and of a chart, as the raw bits of floats, so NaN,
     * infinity, denormals and the largest floats all appear. Every round runs every builder of the list above with them; the properties are the `FUZZ_CHECK`s below, and the
     * sanitizers carry the rest (a float to integer conversion that overflows, a division by zero, an overflow of an index).
     */
    void FuzzUiGeometry(const uint8_t* data, size_t size) {
        Reader reader(data, size);
        for (size_t round = 0; round < kMaxRounds && !reader.Done(); ++round) {
            RoundCase input;
            Transfer(reader, input);
            RunBox(input.box);
            RunNineSlice(input.slice);
            RunRect(input.parent, input.spec);
            RunStack(input.stack);
            RunCanvas(input.canvas);
            RunChart(input.chart);
        }
    }

}  // namespace BECore::Fuzz
