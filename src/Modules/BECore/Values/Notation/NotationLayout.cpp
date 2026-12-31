#include "NotationLayout.h"

namespace BECore {

    namespace {

        // Every length below is in font sizes of the node it belongs to

        /// Where a fraction bar runs and a root starts, above the baseline
        constexpr float kAxisHeight = 0.3f;
        constexpr float kLineThickness = 0.06f;
        constexpr float kMinLinePixels = 1.0f;

        constexpr float kScriptScale = 0.7f;
        constexpr float kFractionScale = 0.85f;
        /// Of the size of the whole formula: nested scripts stop shrinking here
        constexpr float kSmallestScale = 0.55f;

        /// On each side of a sign between two operands
        constexpr float kSignSpace = 0.22f;
        constexpr float kDotSpace = 0.16f;
        /// After a sign before its operand
        constexpr float kPrefixSpace = 0.06f;
        constexpr float kCommaSpace = 0.22f;
        constexpr float kUnitSpace = 0.18f;
        constexpr float kLogicWidth = 0.55f;
        constexpr float kLogicHeight = 0.55f;

        constexpr float kFractionGap = 0.14f;
        /// How far the bar passes the wider part, and the room beside it
        constexpr float kFractionOverhang = 0.12f;
        constexpr float kFractionMargin = 0.08f;

        constexpr float kSubscriptDrop = 0.2f;
        /// The exponent's baseline is this far under the top of its base, and at least so far over the baseline
        constexpr float kSuperscriptHang = 0.3f;
        constexpr float kSuperscriptRise = 0.35f;

        constexpr float kFenceAscent = 0.75f;
        constexpr float kFenceDescent = 0.22f;
        constexpr float kFenceOvershoot = 0.06f;
        constexpr float kFenceWidth = 0.32f;
        constexpr float kBarWidth = 0.2f;
        constexpr float kFencePad = 0.04f;

        constexpr float kRootHook = 0.6f;
        constexpr float kRootGap = 0.12f;
        constexpr float kRootPad = 0.05f;
        /// How far the sign's first stroke rises before it falls
        constexpr float kRootTick = 0.05f;

        constexpr StringView kDegree = "°";
        constexpr StringView kMinusSign = "−";

        struct Extent {
            float width = 0.0f;
            float ascent = 0.0f;
            float descent = 0.0f;
        };

        /// Appends after @p row, on one baseline
        void Widen(Extent& row, const Extent& next) {
            row.width += next.width;
            row.ascent = std::max(row.ascent, next.ascent);
            row.descent = std::max(row.descent, next.descent);
        }

        bool StartsWithDegree(const NotationNode& unit) {
            if (unit.kind == NotationKind::Word) {
                return unit.text == kDegree;
            }
            return !unit.children.empty() && StartsWithDegree(unit.children.front());
        }

        /// Every `Set` lays its node with its baseline starting at the origin; the caller then moves what was appended to its place
        class Layouter {
        public:
            Layouter(float size, FunctionRef<NotationTextSize(StringView, float)> measure) : _smallest(size * kSmallestScale), _measure(measure) {}

            NotationLayout Run(const NotationNode& node, float size) {
                const Extent extent = Set(node, size);
                _out.width = extent.width;
                _out.ascent = extent.ascent;
                _out.descent = extent.descent;
                return std::move(_out);
            }

        private:
            struct Mark {
                size_t texts = 0;
                size_t strokes = 0;
            };

            [[nodiscard]] Mark Here() const {
                return {_out.texts.size(), _out.strokes.size()};
            }

            void Move(Mark from, float dx, float dy) {
                Move(from, Here(), dx, dy);
            }

            void Move(Mark from, Mark to, float dx, float dy) {
                const Vec2 by{dx, dy};
                for (size_t i = from.texts; i < to.texts; ++i) {
                    _out.texts[i].position = _out.texts[i].position + by;
                }
                for (size_t i = from.strokes; i < to.strokes; ++i) {
                    for (Vec2& point : _out.strokes[i].points) {
                        point = point + by;
                    }
                }
            }

            [[nodiscard]] float Scaled(float size, float scale) const {
                return std::min(size, std::max(size * scale, _smallest));
            }

            static float Thickness(float size) {
                return std::max(size * kLineThickness, kMinLinePixels);
            }

            NotationStroke& Stroke(float size) {
                NotationStroke& stroke = _out.strokes.emplace_back();
                stroke.thickness = Thickness(size);
                return stroke;
            }

            Extent Text(StringView text, float size) {
                const NotationTextSize box = _measure(text, size);
                _out.texts.push_back(NotationText{String(text), {}, size});
                return {box.width, box.ascent, box.descent};
            }

            /// @p text followed by @p subscript, lowered and smaller
            Extent Subscripted(StringView text, StringView subscript, float size) {
                Extent extent = Text(text, size);
                if (subscript.empty()) {
                    return extent;
                }
                const Mark mark = Here();
                const Extent below = Text(subscript, Scaled(size, kScriptScale));
                const float drop = size * kSubscriptDrop;
                Move(mark, extent.width, drop);
                extent.width += below.width;
                extent.ascent = std::max(extent.ascent, below.ascent - drop);
                extent.descent = std::max(extent.descent, below.descent + drop);
                return extent;
            }

            /// @p next placed after @p row
            void Follow(Extent& row, const NotationNode& next, float size) {
                const Mark mark = Here();
                const Extent extent = Set(next, size);
                Move(mark, row.width, 0.0f);
                Widen(row, extent);
            }

            void FollowText(Extent& row, StringView text, float size) {
                const Mark mark = Here();
                const Extent extent = Text(text, size);
                Move(mark, row.width, 0.0f);
                Widen(row, extent);
            }

            Extent Set(const NotationNode& node, float size) {
                switch (node.kind) {
                    case NotationKind::Number: {
                        if (!StringView{node.text}.starts_with('-')) {
                            return Text(node.text, size);
                        }
                        // The hyphen is shorter than the sign of the operators
                        String shown(kMinusSign);
                        shown.append(node.text, 1);
                        return Text(shown, size);
                    }
                    case NotationKind::Symbol:
                    case NotationKind::Word:
                        return Subscripted(node.text, node.subscript, size);
                    case NotationKind::Sign:
                        return SetSign(node.sign, size);
                    case NotationKind::Row: {
                        Extent row;
                        for (const NotationNode& child : node.children) {
                            Follow(row, child, size);
                        }
                        return row;
                    }
                    case NotationKind::Fraction:
                        return SetFraction(node, size);
                    case NotationKind::Power:
                        return SetPower(node, size);
                    case NotationKind::Root:
                        return SetRoot(node, size);
                    case NotationKind::Fence:
                        return SetFence(node.fence, size, [&] { return Set(node.children[0], size); });
                    case NotationKind::Function: {
                        Extent call = Subscripted(node.text, node.subscript, size);
                        const Mark mark = Here();
                        const Extent arguments = SetFence(NotationFence::Parentheses, size, [&] { return SetArguments(node, size); });
                        Move(mark, call.width, 0.0f);
                        Widen(call, arguments);
                        return call;
                    }
                    case NotationKind::Quantity: {
                        Extent quantity = Set(node.children[0], size);
                        const NotationNode& unit = node.children[1];
                        quantity.width += StartsWithDegree(unit) ? 0.0f : size * kUnitSpace;
                        Follow(quantity, unit, size);
                        return quantity;
                    }
                }
                return {};
            }

            Extent SetArguments(const NotationNode& call, float size) {
                Extent row;
                for (size_t i = 0; i < call.children.size(); ++i) {
                    if (i > 0) {
                        FollowText(row, ",", size);
                        row.width += size * kCommaSpace;
                    }
                    Follow(row, call.children[i], size);
                }
                return row;
            }

            Extent SetSign(NotationSign sign, float size) {
                float before = size * kSignSpace;
                float after = before;
                StringView glyph;
                switch (sign) {
                    case NotationSign::Plus:
                        glyph = "+";
                        break;
                    case NotationSign::Minus:
                        glyph = kMinusSign;
                        break;
                    case NotationSign::Dot:
                        glyph = "·";
                        before = after = size * kDotSpace;
                        break;
                    case NotationSign::Slash:
                        glyph = "/";
                        before = after = 0.0f;
                        break;
                    case NotationSign::Negate:
                        glyph = kMinusSign;
                        before = 0.0f;
                        after = size * kPrefixSpace;
                        break;
                    case NotationSign::Not:
                        glyph = "¬";
                        before = 0.0f;
                        after = size * kPrefixSpace;
                        break;
                    case NotationSign::And:
                    case NotationSign::Or:
                        break;
                    case NotationSign::Equal:
                        glyph = "=";
                        break;
                    case NotationSign::NotEqual:
                        glyph = "≠";
                        break;
                    case NotationSign::Less:
                        glyph = "<";
                        break;
                    case NotationSign::LessEqual:
                        glyph = "≤";
                        break;
                    case NotationSign::Greater:
                        glyph = ">";
                        break;
                    case NotationSign::GreaterEqual:
                        glyph = "≥";
                        break;
                }
                Extent extent;
                const Mark mark = Here();
                if (glyph.empty()) {
                    // Drawn: a font need not have the two
                    const float width = size * kLogicWidth;
                    const float height = size * kLogicHeight;
                    const bool wedge = sign == NotationSign::And;
                    const float ends = wedge ? 0.0f : -height;
                    const float tip = wedge ? -height : 0.0f;
                    NotationStroke& stroke = Stroke(size);
                    stroke.points.push_back({0.0f, ends});
                    stroke.points.push_back({width * 0.5f, tip});
                    stroke.points.push_back({width, ends});
                    extent = {width, height + stroke.thickness, stroke.thickness};
                } else {
                    extent = Text(glyph, size);
                }
                Move(mark, before, 0.0f);
                extent.width += before + after;
                return extent;
            }

            Extent SetFraction(const NotationNode& node, float size) {
                const float partSize = Scaled(size, kFractionScale);
                const Mark above = Here();
                const Extent numerator = Set(node.children[0], partSize);
                const Mark below = Here();
                const Extent denominator = Set(node.children[1], partSize);

                const float margin = size * kFractionMargin;
                const float bar = std::max(numerator.width, denominator.width) + 2.0f * size * kFractionOverhang;
                const float axis = -size * kAxisHeight;
                const float clear = Thickness(size) * 0.5f + size * kFractionGap;
                const float numeratorLine = axis - clear - numerator.descent;
                const float denominatorLine = axis + clear + denominator.ascent;
                Move(above, below, margin + (bar - numerator.width) * 0.5f, numeratorLine);
                Move(below, margin + (bar - denominator.width) * 0.5f, denominatorLine);
                NotationStroke& line = Stroke(size);
                line.points.push_back({margin, axis});
                line.points.push_back({margin + bar, axis});
                return {bar + 2.0f * margin, numerator.ascent - numeratorLine, std::max(0.0f, denominatorLine + denominator.descent)};
            }

            Extent SetPower(const NotationNode& node, float size) {
                const NotationNode& base = node.children[0];
                const size_t first = _out.texts.size();
                Extent power = Set(base, size);
                // The exponent of a symbol stands over its subscript, which is its second text
                const bool stacked = base.kind == NotationKind::Symbol && !base.subscript.empty();
                const float after = stacked ? _out.texts[first + 1].position.x : power.width;
                const float exponentSize = Scaled(size, kScriptScale);
                const Mark mark = Here();
                const Extent exponent = Set(node.children[1], exponentSize);
                // A tall exponent (a fraction) is raised until it clears the middle of the line
                const float rise = std::max(power.ascent - exponentSize * kSuperscriptHang, exponent.descent + size * kSuperscriptRise);
                Move(mark, after, -rise);
                power.width = std::max(power.width, after + exponent.width);
                power.ascent = std::max(power.ascent, exponent.ascent + rise);
                power.descent = std::max(power.descent, exponent.descent - rise);
                return power;
            }

            Extent SetRoot(const NotationNode& node, float size) {
                const Mark mark = Here();
                const Extent content = Set(node.children[0], size);
                const float hook = size * kRootHook;
                const float pad = size * kRootPad;
                Move(mark, hook + pad, 0.0f);

                const float top = content.ascent + size * kRootGap;
                const float bottom = content.descent;
                const float axis = size * kAxisHeight;
                const float width = hook + content.width + 2.0f * pad;
                NotationStroke& stroke = Stroke(size);
                // The corners, across as parts of the hook
                stroke.points.push_back({0.0f, -axis});
                stroke.points.push_back({hook * 0.2f, -axis - size * kRootTick});
                stroke.points.push_back({hook * 0.5f, bottom});
                stroke.points.push_back({hook * 0.85f, -top});
                stroke.points.push_back({width, -top});
                return {width, top + stroke.thickness * 0.5f, bottom + stroke.thickness * 0.5f};
            }

            /// @p content, which lays itself at the origin, between the two brackets of @p fence, as tall as it is
            Extent SetFence(NotationFence fence, float size, FunctionRef<Extent()> content) {
                const Mark mark = Here();
                const Extent inner = content();
                const float width = size * (fence == NotationFence::Bars ? kBarWidth : kFenceWidth);
                const float pad = size * kFencePad;
                Move(mark, width + pad, 0.0f);

                const float top = std::max(inner.ascent, size * kFenceAscent) + size * kFenceOvershoot;
                const float bottom = std::max(inner.descent, size * kFenceDescent) + size * kFenceOvershoot;
                Bracket(fence, size, 0.0f, width, top, bottom);
                // The closing one is the mirror of the opening one
                Bracket(fence, size, 2.0f * (width + pad) + inner.width, -width, top, bottom);
                const float half = Thickness(size) * 0.5f;
                return {2.0f * (width + pad) + inner.width, top + half, bottom + half};
            }

            /// A bracket from @p x over @p width, which is negative for a closing one
            void Bracket(NotationFence fence, float size, float x, float width, float top, float bottom) {
                // The corners, across as parts of the width; a parenthesis is bent at parts of its height
                NotationStroke& stroke = Stroke(size);
                const auto at = [&](float part, float y) { stroke.points.push_back({x + width * part, y}); };
                switch (fence) {
                    case NotationFence::Parentheses: {
                        const float bend = (top + bottom) * 0.18f;
                        at(0.75f, -top);
                        at(0.4f, -top + bend);
                        at(0.25f, (bottom - top) * 0.5f);
                        at(0.4f, bottom - bend);
                        at(0.75f, bottom);
                        return;
                    }
                    case NotationFence::Bars:
                        at(0.5f, -top);
                        at(0.5f, bottom);
                        return;
                    case NotationFence::Floor:
                        at(0.3f, -top);
                        at(0.3f, bottom);
                        at(0.8f, bottom);
                        return;
                    case NotationFence::Ceiling:
                        at(0.8f, -top);
                        at(0.3f, -top);
                        at(0.3f, bottom);
                        return;
                }
            }

            const float _smallest;
            FunctionRef<NotationTextSize(StringView, float)> _measure;
            NotationLayout _out;
        };

    }  // namespace

    NotationLayout LayoutNotation(const NotationNode& node, float size, FunctionRef<NotationTextSize(StringView text, float size)> measure) {
        return Layouter(size, measure).Run(node, size);
    }

}  // namespace BECore
