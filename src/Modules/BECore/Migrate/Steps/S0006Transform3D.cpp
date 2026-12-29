/*
 * Step 6 to 7: the TransformComponent of a scene node places it in the space of its parent, with a quaternion as its rotation; the size and the pivot of its box are
 * the RectComponent's alone.
 *
 *     <component type="TransformComponent" x="10" y="20" width="64" height="32" pivotX="0"/>
 * becomes
 *     <component type="TransformComponent" x="10" y="20"/>
 *     <component type="RectComponent" width="64" height="32" pivotX="0"/>
 *
 * It matches a TransformComponent in the `components` of a `node` (an inline node, a node of `<children>`, a node file, an override of a `<node ref>`).
 * Up to version 7 a `<node ref>` inside `<children>` is no reference to the engine, which expands none there: it loads as an inline node of what is written, and its
 * node file plays no part. It is converted by the rules of a node, with what is below it, and noted, since an instance was probably meant. Every rule below about a
 * `<node ref>` is about the others.
 *
 * - A node: `width`, `height`, `pivotX` and `pivotY` move into a RectComponent added after the transform, also when none of them is written: a transform without them
 *   was a box of 1 by 1 about its centre, which is what an empty RectComponent says, and an override of a reference needs the component to be in the node file. A node
 *   that already has a RectComponent keeps it: the engine read its values, so the four attributes of the transform are dropped.
 * - An override of a `<node ref>`: the attributes move into a RectComponent entry added after the transform entry, and a transform entry with nothing left is
 *   dropped. An override that already has a RectComponent entry overrides a node file that holds one (an entry for a component the file lacks drops the reference),
 *   so the engine read the rect and the transform's four attributes of the override are dropped. Without such an entry the step cannot see whether the node file held
 *   a RectComponent at version 6 (it reads one file); if it did, the engine ignored these attributes until now, so every such override is noted to be checked.
 *
 * Then the position and the turn of every node become relative to the nearest node above it that has a TransformComponent (one without passes through), since a child
 * follows that node now. At version 6 they were numbers of the scene; the new ones give the same box there, computed top down from the old ones:
 *
 * - Under an unturned node: x and y less those of that node, in decimal. An axis the node above does not move is left as written.
 * - Under a turned node: x and y are taken back through the turn about its pivot, for the pivot of the child's own box, and the rotation is the difference of the two.
 *
 * Every such node is noted, changed or not: code that wrote scene numbers into it writes numbers of the parent now. An override of a `<node ref>` that sets the
 * position, the turn, the size or the pivot is noted too: the nodes below the instance's root follow it now, and the step reads one file, so it cannot tell whether
 * the node file has any.
 *
 * Last, the attribute `rotation`, degrees about the Z axis (clockwise on the screen), becomes the child element of the quaternion:
 *
 *     <component type="TransformComponent" rotation="90"/>
 * becomes
 *     <component type="TransformComponent">
 *       <rotation x="0" y="0" z="0.70710677" w="0.70710677"/>
 *     </component>
 *
 * Each number is the shortest text that reads back as the same single precision value; what is nearer to zero than the sine and cosine of a double can say is 0. A
 * rotation of 0 is dropped from a node, where it is the default; in an override it replaces the rotation of the node file, so it is written as the element of no turn.
 *
 * Refused: a rotation that is no finite number, a value the relative position needs that is none, and a relative position through a turn that no single precision
 * value holds.
 *
 * A relative position cannot be told from a scene one, so unlike the other steps this one must not meet its own output: the version stamp holds that.
 *
 * The file compiles without floating-point contraction (BECore/CMakeLists.txt): a fused multiply-add would give some positions another last bit.
 */

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/ExactDecimal.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <cmath>
#include <numbers>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kTransform = "TransformComponent";
        constexpr StringView kRect = "RectComponent";
        constexpr StringView kPlaceFields[] = {"x", "y", "rotation"};
        constexpr StringView kRectFields[] = {"width", "height", "pivotX", "pivotY"};
        /// A position computed through a turn that is nearer to zero than this is the sine and cosine's own error
        constexpr double kZeroBelow = 1e-6;
        /// The same for a component of a quaternion, computed straight from the angle: a real turn of a millionth of a degree is far above it
        constexpr double kQuaternionZeroBelow = 1e-12;
        constexpr StringView kNoTurn = R"(<rotation x="0" y="0" z="0" w="1"/>)";
        constexpr double kFloat32Max = std::numeric_limits<float>::max();
        /// Enough significant digits to name any single precision value
        constexpr int kFloat32Digits = 9;

        /// What a field left out reads as
        StringView DefaultOf(StringView name) {
            if (name == "width" || name == "height") {
                return "1";
            }
            return name == "pivotX" || name == "pivotY" ? "0.5" : "0";
        }

        bool IsRectField(StringView name) {
            return std::find(std::begin(kRectFields), std::end(kRectFields), name) != std::end(kRectFields);
        }

        bool IsPlaceField(StringView name) {
            return std::find(std::begin(kPlaceFields), std::end(kPlaceFields), name) != std::end(kPlaceFields);
        }

        String Joined(const Vector<String>& parts) {
            String out;
            for (const String& part : parts) {
                if (!out.empty()) {
                    out += ", ";
                }
                out += part;
            }
            return out;
        }

        bool IsComponentsOfNode(const XmlTextElement& element) {
            return StringView(element.Name()) == "components" && element.Parent() != nullptr && StringView(element.Parent()->Name()) == "node";
        }

        Vector<XmlTextElement*> ComponentsOfType(const XmlTextElement& components, StringView kind) {
            Vector<XmlTextElement*> found;
            for (XmlTextElement* component : components.Elements()) {
                if (StringView(component->Name()) == "component" && StringView(component->Get("type").value_or(String{})) == kind) {
                    found.push_back(component);
                }
            }
            return found;
        }

        /// The components of @p node of type @p kind
        Vector<XmlTextElement*> Entries(const XmlTextElement& node, StringView kind) {
            const XmlTextElement* components = node.Child("components");
            return components != nullptr ? ComponentsOfType(*components, kind) : Vector<XmlTextElement*>{};
        }

        /// A `<node ref>` the engine of version 6 expands: one inside `<children>` loads as an inline node of what is written
        bool IsInstance(const XmlTextElement& node) {
            return node.Has("ref") && (node.Parent() == nullptr || StringView(node.Parent()->Name()) != "children");
        }

        /// The attributes of the transform that belong to the box, (name, decoded value)
        using Fields = Vector<Pair<String, String>>;

        String NamesOf(const Fields& fields) {
            Vector<String> names;
            for (const auto& [name, value] : fields) {
                names.push_back(name);
            }
            return Joined(names);
        }

        /// False after a refusal
        bool AddRectAfter(XmlTextElement& components, XmlTextElement& transform, const Fields& fields, MigrationContext& context) {
            String attributes;
            for (const auto& [name, value] : fields) {
                AppendFormat(attributes, " {}=\"{}\"", name, EscapeXmlAttribute(value));
            }
            // The new element closes as the transform does, `/>` or ` />`
            const StringView tail = StringView(transform.Tail()) == " " ? " " : "";
            const Vector<XmlTextElement*> siblings = components.Elements();
            const size_t after = static_cast<size_t>(std::find(siblings.begin(), siblings.end(), &transform) - siblings.begin()) + 1;
            const auto added = components.AddChild(Format("<component type=\"{}\"{}{}/>", kRect, attributes, tail), after);
            if (!added) {
                context.Fail(&transform, Format("{}: the {} cannot be added ({})", kTransform, kRect, added.error().message));
            }
            return added.has_value();
        }

        void DropFields(XmlTextElement& transform, const Fields& fields) {
            for (const auto& [name, value] : fields) {
                transform.Remove(name);
            }
        }

        void MoveInNode(XmlTextElement& components, XmlTextElement& transform, const Fields& fields, bool& hasRect, MigrationContext& context) {
            if (hasRect) {
                if (!fields.empty()) {
                    context.Report(&transform, Format("{}: removed {}, which the engine ignored beside the {}", kTransform, NamesOf(fields), kRect));
                }
            } else {
                if (!AddRectAfter(components, transform, fields, context)) {
                    return;
                }
                hasRect = true;
                const String what = fields.empty() ? Format("a {} of the default box added", kRect) : Format("{} moved into a new {}", NamesOf(fields), kRect);
                context.Report(&transform, Format("{}: {}", kTransform, what));
            }
            DropFields(transform, fields);
        }

        void MoveInOverride(XmlTextElement& components, XmlTextElement& transform, const Fields& fields, bool& hasRect, MigrationContext& context) {
            if (fields.empty()) {
                return;
            }
            if (hasRect) {
                context.Report(&transform, Format("{}: removed {} of the override, which the engine ignored: the node file holds a {}. Set them on the {} entry if they were meant", kTransform,
                                                  NamesOf(fields), kRect, kRect));
            } else {
                if (!AddRectAfter(components, transform, fields, context)) {
                    return;
                }
                hasRect = true;
                context.Report(&transform, Format("{}: {} moved into a new {} entry of the override. If the node file already held a {}, the engine ignored them until now: check the instance",
                                                  kTransform, NamesOf(fields), kRect, kRect));
            }
            DropFields(transform, fields);
            const Vector<String> left = transform.AttributeNames();
            if (left.size() == 1 && StringView(left.front()) == "type" && transform.Elements().empty()) {
                components.RemoveChild(transform);
            }
        }

        /// The box a node had at version 6, as written: taken before the node is converted, for it and for the nodes below it
        class Box {
        public:
            Box(XmlTextElement& transform, const XmlTextElement* rect) : _transform(&transform) {
                Take(transform, &IsPlaceField);
                if (rect != nullptr) {
                    Take(*rect, &IsRectField);
                }
            }

            [[nodiscard]] XmlTextElement& Transform() const {
                return *_transform;
            }

            /// The value of @p name, its default when left out; nothing after a refusal of what is no finite number
            [[nodiscard]] Optional<ExactDecimal> Number(StringView name, MigrationContext& context) const {
                const XmlTextElement* element = _transform;
                StringView text = DefaultOf(name);
                for (const Written& written : _written) {
                    if (StringView(written.name) == name) {
                        element = written.element;
                        text = written.text;
                        break;
                    }
                }
                Optional<ExactDecimal> value = ExactDecimal::Parse(text);
                if (!value) {
                    context.Fail(element, Format("{}: {}=\"{}\" is not a number, so the position of a nested node cannot be computed", element->Get("type").value_or(String{}), name, text));
                }
                return value;
            }

        private:
            struct Written {
                const XmlTextElement* element = nullptr;
                String name;
                String text;
            };

            void Take(const XmlTextElement& element, bool (*isField)(StringView)) {
                for (auto& [name, value] : element.Items()) {
                    if (isField(name)) {
                        _written.push_back({&element, std::move(name), std::move(value)});
                    }
                }
            }

            XmlTextElement* _transform = nullptr;
            Vector<Written> _written;
        };

        struct Point {
            double x = 0.0;
            double y = 0.0;
        };

        /// The pivot of the turn in box space
        Optional<Point> PivotPoint(const Box& box, MigrationContext& context) {
            double values[std::size(kRectFields)] = {};
            for (size_t i = 0; i < std::size(kRectFields); ++i) {
                const Optional<ExactDecimal> value = box.Number(kRectFields[i], context);
                if (!value) {
                    return std::nullopt;
                }
                values[i] = value->ToDouble();
            }
            const auto [width, height, pivotX, pivotY] = values;
            return Point{width * pivotX, height * pivotY};
        }

        /// The shortest text that the engine reads as the same float as @p value, which is finite and in the range of a float
        String ComputedText(double value, double zeroBelow = kZeroBelow) {
            if (std::abs(value) < zeroBelow) {
                return "0";
            }
            String text;
            for (int digits = 1; digits <= kFloat32Digits; ++digits) {
                text = Format("{:.{}g}", value, digits);
                const Optional<double> read = StringUtils::ParseNumber<double>(text);
                if (read && static_cast<float>(*read) == static_cast<float>(value)) {
                    break;
                }
            }
            const Optional<ExactDecimal> decimal = ExactDecimal::Parse(text);
            ASSERT(decimal);
            return decimal ? decimal->ToPlainText() : text;
        }

        /// (name, text) of every field to write
        using Values = Vector<Pair<StringView, String>>;

        /// x and y less those of an unturned node above, for the axes it moves
        Optional<Values> ShiftedValues(const Box& box, const Box& above, MigrationContext& context) {
            const Optional<ExactDecimal> aboveX = above.Number("x", context);
            if (!aboveX) {
                return std::nullopt;
            }
            const Optional<ExactDecimal> aboveY = above.Number("y", context);
            if (!aboveY) {
                return std::nullopt;
            }
            Values values;
            for (const auto& [axis, offset] : {Pair<StringView, ExactDecimal>{"x", *aboveX}, Pair<StringView, ExactDecimal>{"y", *aboveY}}) {
                if (offset.IsZero()) {
                    continue;
                }
                const Optional<ExactDecimal> own = box.Number(axis, context);
                if (!own) {
                    return std::nullopt;
                }
                values.push_back({axis, (*own - offset).ToPlainText()});
            }
            return values;
        }

        Optional<Values> TurnedValues(const Box& box, const Box& above, const ExactDecimal& turn, MigrationContext& context) {
            const Optional<Point> own = PivotPoint(box, context);
            if (!own) {
                return std::nullopt;
            }
            const Optional<Point> pivot = PivotPoint(above, context);
            if (!pivot) {
                return std::nullopt;
            }
            const Pair<const Box*, StringView> needed[] = {{&box, "x"}, {&above, "x"}, {&box, "y"}, {&above, "y"}};
            double places[std::size(needed)] = {};
            for (size_t i = 0; i < std::size(needed); ++i) {
                const Optional<ExactDecimal> value = needed[i].first->Number(needed[i].second, context);
                if (!value) {
                    return std::nullopt;
                }
                places[i] = value->ToDouble();
            }
            const auto [boxX, aboveX, boxY, aboveY] = places;
            // From the pivot of the node above to that of the box, in the scene
            const double dx = boxX + own->x - aboveX - pivot->x;
            const double dy = boxY + own->y - aboveY - pivot->y;
            const double angle = turn.ToDouble() * (std::numbers::pi / 180.0);
            const double cos = std::cos(angle);
            const double sin = std::sin(angle);
            const double x = dx * cos + dy * sin + pivot->x - own->x;
            const double y = -dx * sin + dy * cos + pivot->y - own->y;
            // False for NaN too
            if (!(std::abs(x) <= kFloat32Max && std::abs(y) <= kFloat32Max)) {
                context.Fail(&box.Transform(), Format("{}: the numbers are too large to compute the position of a nested node", kTransform));
                return std::nullopt;
            }
            const Optional<ExactDecimal> rotation = box.Number("rotation", context);
            if (!rotation) {
                return std::nullopt;
            }
            return Values{{"x", ComputedText(x)}, {"y", ComputedText(y)}, {"rotation", (*rotation - turn).ToPlainText()}};
        }

        /// Writes what makes @p box stand where it did, now that it is measured from @p above
        void MakeRelative(const Box& box, const Box& above, MigrationContext& context) {
            const Optional<ExactDecimal> turn = above.Number("rotation", context);
            if (!turn) {
                return;
            }
            const Optional<Values> values = turn->IsZero() ? ShiftedValues(box, above, context) : TurnedValues(box, above, *turn, context);
            if (!values) {
                return;
            }
            XmlTextElement& transform = box.Transform();
            Vector<String> changes;
            for (const auto& [name, text] : *values) {
                const Optional<String> before = transform.Get(name);
                if (before ? *before == text : StringView(text) == "0") {
                    continue;
                }
                transform.Set(name, text);
                changes.push_back(Format("{} {} to {}", name, before ? StringView(*before) : DefaultOf(name), text));
            }
            const String what = changes.empty() ? String("the same numbers") : Joined(changes);
            context.Report(&transform, Format("{}: measured from the node above now ({}); code that writes this position writes it from there too", kTransform, what));
        }

        void NoteInstance(const XmlTextElement& node, MigrationContext& context) {
            Vector<String> placed;
            for (const auto& [kind, isField] : {Pair<StringView, bool (*)(StringView)>{kTransform, &IsPlaceField}, Pair<StringView, bool (*)(StringView)>{kRect, &IsRectField}}) {
                for (const XmlTextElement* entry : Entries(node, kind)) {
                    for (String& name : entry->AttributeNames()) {
                        if (isField(name)) {
                            placed.push_back(std::move(name));
                        }
                    }
                }
            }
            if (!placed.empty()) {
                context.Report(&node, Format("<node ref=\"{}\">: the override sets {}. Nodes nested in the node file follow the instance now: if it has any, check where they stand",
                                             node.Get("ref").value_or(String{}), Joined(placed)));
            }
        }

        /// Converts @p node and what is below it; @p above is the box of the nearest node above that has a transform, or nullptr.
        /// Recurses as deep as the document, which ReaderLimits::kMaxXmlNesting bounds
        void Nest(const XmlTextElement& node, const Box* above, MigrationContext& context) {
            if (IsInstance(node)) {
                NoteInstance(node, context);
                return;
            }
            if (node.Has("ref")) {
                context.Report(
                    &node, Format("<node ref=\"{}\"> inside <children>: the engine expands no reference there, so it is converted as the inline node it loads as", node.Get("ref").value_or(String{})));
            }
            const Vector<XmlTextElement*> rects = Entries(node, kRect);
            Vector<Box> boxes;
            for (XmlTextElement* transform : Entries(node, kTransform)) {
                boxes.push_back(Box(*transform, rects.empty() ? nullptr : rects.front()));
            }
            if (above != nullptr) {
                for (const Box& box : boxes) {
                    MakeRelative(box, *above, context);
                }
            }
            if (const XmlTextElement* children = node.Child("children"); children != nullptr) {
                for (const XmlTextElement* child : children->Elements()) {
                    if (StringView(child->Name()) == "node") {
                        Nest(*child, boxes.empty() ? above : &boxes.front(), context);
                    }
                }
            }
        }

        /// The number @p text writes, or nothing for what is no finite single precision number
        Optional<double> DegreesOf(StringView text) {
            const Optional<ExactDecimal> value = ExactDecimal::Parse(text);
            if (!value) {
                return std::nullopt;
            }
            const double degrees = value->ToDouble();
            return std::abs(degrees) <= kFloat32Max ? Optional<double>(degrees) : std::nullopt;
        }

        String QuaternionOf(double degrees) {
            const double half = degrees * (std::numbers::pi / 180.0) / 2.0;
            return Format(R"(<rotation x="0" y="0" z="{}" w="{}"/>)", ComputedText(std::sin(half), kQuaternionZeroBelow), ComputedText(std::cos(half), kQuaternionZeroBelow));
        }

        void MakeQuaternion(XmlTextElement& transform, bool isOverride, MigrationContext& context) {
            const Optional<String> text = transform.Get("rotation");
            if (!text) {
                return;
            }
            const Optional<double> degrees = DegreesOf(*text);
            if (!degrees) {
                context.Fail(&transform, Format("{}: rotation=\"{}\" is not a number", kTransform, *text));
                return;
            }
            transform.Remove("rotation");
            if (*degrees == 0.0 && !isOverride) {
                context.Report(&transform, Format("{}: removed rotation {}, the default", kTransform, *text));
                return;
            }
            const auto added = transform.AddChild(*degrees == 0.0 ? String(kNoTurn) : QuaternionOf(*degrees), 0);
            if (!added) {
                context.Fail(&transform, Format("{}: the rotation cannot be written ({})", kTransform, added.error().message));
                return;
            }
            context.Report(&transform, Format("{}: rotation {} is a quaternion now", kTransform, *text));
        }

    }  // namespace

    void MigrateTransform3D(XmlTextDocument& document, MigrationContext& context) {
        for (XmlTextElement* components : document.Root().FindAll(&IsComponentsOfNode)) {
            const bool isOverride = IsInstance(*components->Parent());
            // Read once here: asking again for each transform is quadratic in a large `components`
            bool hasRect = !ComponentsOfType(*components, kRect).empty();
            for (XmlTextElement* transform : ComponentsOfType(*components, kTransform)) {
                Fields fields;
                for (auto& [name, value] : transform->Items()) {
                    if (IsRectField(name)) {
                        fields.push_back({std::move(name), std::move(value)});
                    }
                }
                (isOverride ? MoveInOverride : MoveInNode)(*components, *transform, fields, hasRect, context);
            }
        }
        // The boxes are whole in the rects now
        const auto isTopNode = [](const XmlTextElement& element) { return StringView(element.Name()) == "node" && (element.Parent() == nullptr || StringView(element.Parent()->Name()) == "nodes"); };
        for (const XmlTextElement* node : document.Root().FindAll(isTopNode)) {
            Nest(*node, nullptr, context);
        }
        // The turns are still degrees until here: the relative places are computed from them
        for (XmlTextElement* components : document.Root().FindAll(&IsComponentsOfNode)) {
            for (XmlTextElement* transform : ComponentsOfType(*components, kTransform)) {
                MakeQuaternion(*transform, IsInstance(*components->Parent()), context);
            }
        }
    }

}  // namespace BECore::Migrate
