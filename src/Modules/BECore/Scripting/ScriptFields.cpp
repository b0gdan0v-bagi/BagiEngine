#include "ScriptFields.h"

#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIValueText.h>
#include <EASTL/algorithm.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr FieldAttributes kReadOnly{.readOnly = true};

        constexpr ReferenceInfo kNodeReference{.target = ReferenceTarget::Node};
        constexpr ReferenceInfo kKeptReference{.target = ReferenceTarget::Node, .dormant = true};

        /// Whether the pool takes @p text as a reference
        bool IsReferenceText(StringView text) {
            return text.size() <= ReaderLimits::kMaxPoolStringBytes;
        }

        /// A reference text is content, so it goes into the pool as that of a `NodeRef` field does at a load
        PoolString InternReference(StringView text) {
            return text.empty() ? PoolString() : PoolString::Intern(text);
        }

        bool IsOption(const ScriptFieldDecl& field, StringView text) {
            return eastl::any_of(field.options.begin(), field.options.end(), [text](const String& option) { return StringView(option) == text; });
        }

        /// A link no field reads: visited so that a copy repoints it, and it names the right node when its field comes back
        bool VisitKeptLink(IPropertyVisitor& v, StringView name, String& text) {
            if (!IsReferenceText(StringView(text))) {
                return v.Visit(name, text);
            }
            PoolString link = InternReference(StringView(text));
            if (!v.VisitReference(name, kKeptReference, link)) {
                return false;
            }
            text.assign(link.ToStringView().data(), link.ToStringView().size());
            return true;
        }

        bool VisitKeptLinks(IPropertyVisitor& v, Vector<String>& links) {
            if (!v.BeginList("items", ListInfo{links.size(), false, false, false})) {
                return false;
            }
            bool changed = false;
            ListRequest request;
            PropVisit::Detail::LabelBuffer label;
            for (size_t i = 0; i < links.size(); ++i) {
                changed |= VisitKeptLink(v, PropVisit::Detail::FormatLabel(label, "[{}]", i), links[i]);
                v.EndListElement(i, request);
            }
            v.EndList(request);
            return changed;
        }

        /// How a line names a link: the field, with the place in its list
        String LinkPlace(const ScriptFieldDecl& field, Optional<size_t> index) {
            return index ? "{}[{}]"_format(field.name, *index) : field.name;
        }

        /// The node the links of @p owner are read from; null without one
        const SceneNode* NodeOf(const IComponent* owner) {
            return owner != nullptr ? owner->TryGetNode() : nullptr;
        }

        /// The `targets` of a link field in the declared list: what each link of @p field names, seen from @p node
        void SaveTargets(ISerializer& s, const ScriptFieldValues& values, const ScriptFieldDecl& field, const SceneNode& node) {
            size_t count = 0;
            values.ForEachLink(field, [&count](Optional<size_t>, StringView) { ++count; });
            if (count == 0 || !s.BeginArray("targets", kGenericElementName, count)) {
                return;
            }
            values.ForEachLink(field, [&s, &node](Optional<size_t>, StringView link) {
                if (!s.BeginArrayElement()) {
                    return;
                }
                s.WriteAttribute("ref", link);
                if (const SceneNode* const target = FindReferencedNode(node, link)) {
                    String path;
                    AppendSceneNodePath(path, *target);
                    s.WriteAttribute("path", path);
                } else {
                    s.WriteAttribute("missing", true);
                }
                s.EndArrayElement();
            });
            s.EndArray();
        }

        Optional<Vec3> ParseVector(StringView text) {
            Vec3 result;
            if (!StrictText::ParseTriple(text, result.x, result.y, result.z)) {
                return std::nullopt;
            }
            return result;
        }

        bool IsFinite(const Vec3& value) {
            return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        }

        bool IsInside(const ScriptFieldDecl& field, double value) {
            return (!field.min || value >= *field.min) && (!field.max || value <= *field.max);
        }

        /// Whether @p entry gives a value to @p field, whatever its name; allocates nothing
        bool Fits(const ScriptFieldDecl& field, const ScriptFieldEntry& entry) {
            if (!entry.type.empty() && StringView(entry.type) != ScriptFieldTypeName(field.type)) {
                return false;
            }
            if (field.type == ScriptFieldType::Nodes) {
                return entry.value.empty() && entry.items.size() <= kMaxScriptListItems &&
                       eastl::all_of(entry.items.begin(), entry.items.end(), [](const String& item) { return IsReferenceText(StringView(item)); });
            }
            if (!entry.items.empty()) {
                return false;
            }
            // Parsing a text would copy it
            switch (field.type) {
                case ScriptFieldType::String:
                    return true;
                case ScriptFieldType::Node:
                    return IsReferenceText(StringView(entry.value));
                case ScriptFieldType::Choice:
                    return IsOption(field, StringView(entry.value));
                default:
                    return ParseScriptFieldValue(field, StringView(entry.value)).has_value();
            }
        }

    }  // namespace

    StringView ScriptFieldTypeName(ScriptFieldType type) {
        switch (type) {
            case ScriptFieldType::Number:
                return "number";
            case ScriptFieldType::Boolean:
                return "boolean";
            case ScriptFieldType::String:
                return "string";
            case ScriptFieldType::Vector:
                return "vector";
            case ScriptFieldType::Color:
                return "color";
            case ScriptFieldType::Node:
                return "node";
            case ScriptFieldType::Nodes:
                return "nodes";
            case ScriptFieldType::Choice:
                return "choice";
        }
        return {};
    }

    Optional<ScriptFieldType> ParseScriptFieldType(StringView name) {
        for (const ScriptFieldType type : EnumUtils<ScriptFieldType>::Values()) {
            if (ScriptFieldTypeName(type) == name) {
                return type;
            }
        }
        return std::nullopt;
    }

    const ScriptFieldDecl* ScriptFieldSchema::Find(StringView name) const {
        for (const ScriptFieldDecl& field : _fields) {
            if (StringView(field.name) == name) {
                return &field;
            }
        }
        return nullptr;
    }

    void ScriptFieldSchema::Assign(Vector<ScriptFieldDecl> fields, Vector<ScriptFieldProblem> problems) {
        if (fields.size() > kMaxScriptFields) {
            fields.resize(kMaxScriptFields);
        }
        _fields = eastl::move(fields);
        _problems = eastl::move(problems);
        _unread = false;
        ++_revision;
    }

    void ScriptFieldEntry::Serialize(ISerializer& s) const {
        Ser::Save(s, name, "name");
        if (!type.empty()) {
            Ser::Save(s, type, "type");
        }
        Ser::Save(s, value, "value");
        if (!items.empty()) {
            Ser::Save(s, items, "items");
        }
    }

    void ScriptFieldEntry::Deserialize(IDeserializer& d) {
        Ser::Load(d, name, "name");
        Ser::Load(d, type, "type");
        d.ExpectForm("a text, such as \"80\" or \"true\": every value is written as a text");
        Ser::Load(d, value, "value");
        Ser::Load(d, items, "items");
    }

    bool ScriptFieldEntry::VisitProperties(IPropertyVisitor& v) {
        bool changed = PropVisit::VisitField(v, kReadOnly, [&] { return v.Visit("name", name); });
        changed |= PropVisit::VisitField(v, kReadOnly, [&] { return v.Visit("type", type); });
        const bool isLink = StringView(type) == ScriptFieldTypeName(ScriptFieldType::Node);
        changed |= PropVisit::VisitField(v, kReadOnly, [&] { return isLink ? VisitKeptLink(v, "value", value) : v.Visit("value", value); });
        if (!items.empty()) {
            const bool areLinks = StringView(type) == ScriptFieldTypeName(ScriptFieldType::Nodes);
            changed |= PropVisit::VisitField(v, kReadOnly, [&] { return areLinks ? VisitKeptLinks(v, items) : PropVisit::Visit(v, items, "items"); });
        }
        return changed;
    }

    String FormatScriptFieldValue(const ScriptFieldValue& value) {
        return std::visit(
            [](const auto& held) -> String {
                using T = std::remove_cvref_t<decltype(held)>;
                if constexpr (std::is_same_v<T, double>) {
                    return Format("{}", held);
                } else if constexpr (std::is_same_v<T, bool>) {
                    return held ? "true" : "false";
                } else if constexpr (std::is_same_v<T, String>) {
                    return held;
                } else if constexpr (std::is_same_v<T, Vec3>) {
                    return Format("{},{},{}", held.x, held.y, held.z);
                } else if constexpr (std::is_same_v<T, Vector<String>>) {
                    String text;
                    for (const String& item : held) {
                        if (!text.empty()) {
                            text.push_back(',');
                        }
                        text += item;
                    }
                    return text;
                } else {
                    String text = Format("#{:02X}{:02X}{:02X}", static_cast<int>(held.r), static_cast<int>(held.g), static_cast<int>(held.b));
                    if (held.a != std::numeric_limits<uint8_t>::max()) {
                        text += Format("{:02X}", static_cast<int>(held.a));
                    }
                    return text;
                }
            },
            value);
    }

    Optional<ScriptFieldValue> ParseScriptFieldValue(const ScriptFieldDecl& field, StringView text) {
        switch (field.type) {
            case ScriptFieldType::Number: {
                double number = 0.0;
                if (StrictText::ParseNumber(text, number) == StrictText::Status::Ok && IsInside(field, number)) {
                    return ScriptFieldValue(number);
                }
                break;
            }
            case ScriptFieldType::Boolean: {
                bool flag = false;
                if (StrictText::ParseBool(text, flag) == StrictText::Status::Ok) {
                    return ScriptFieldValue(flag);
                }
                break;
            }
            case ScriptFieldType::String:
                return ScriptFieldValue(std::in_place_type<String>, text.data(), text.size());
            case ScriptFieldType::Vector:
                if (const Optional<Vec3> vector = ParseVector(text)) {
                    return ScriptFieldValue(*vector);
                }
                break;
            case ScriptFieldType::Color:
                if (const Optional<Color> color = UIText::ParseColor(text)) {
                    return ScriptFieldValue(*color);
                }
                break;
            case ScriptFieldType::Node:
                if (IsReferenceText(text)) {
                    return ScriptFieldValue(std::in_place_type<String>, text.data(), text.size());
                }
                break;
            case ScriptFieldType::Nodes:
                break;
            case ScriptFieldType::Choice:
                if (IsOption(field, text)) {
                    return ScriptFieldValue(std::in_place_type<String>, text.data(), text.size());
                }
                break;
        }
        return std::nullopt;
    }

    ScriptFieldValues& ScriptFieldValues::operator=(ScriptFieldValues&& other) noexcept {
        if (other._schema) {
            _schema = eastl::move(other._schema);
        }
        _entries = eastl::move(other._entries);
        _text = eastl::move(other._text);
        return *this;
    }

    bool ScriptFieldValues::SetEntries(Vector<ScriptFieldEntry> entries) {
        const bool whole = entries.size() <= kMaxScriptFieldEntries;
        if (!whole) {
            entries.resize(kMaxScriptFieldEntries);
        }
        _entries = eastl::move(entries);
        return whole;
    }

    Optional<size_t> ScriptFieldValues::FindFitting(const ScriptFieldDecl& field) const {
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (_entries[i].name == field.name && Fits(field, _entries[i])) {
                return i;
            }
        }
        return std::nullopt;
    }

    ScriptFieldValue ScriptFieldValues::Effective(const ScriptFieldDecl& field) const {
        if (const Optional<size_t> at = FindFitting(field)) {
            if (field.type == ScriptFieldType::Nodes) {
                return ScriptFieldValue(_entries[*at].items);
            }
            if (Optional<ScriptFieldValue> value = ParseScriptFieldValue(field, StringView(_entries[*at].value))) {
                return std::move(*value);
            }
        }
        return field.defaultValue;
    }

    bool ScriptFieldValues::IsUsed(size_t index) const {
        const ScriptFieldDecl* const field = _schema ? _schema->Find(StringView(_entries[index].name)) : nullptr;
        return field != nullptr && FindFitting(*field) == index;
    }

    void ScriptFieldValues::ForEachUnused(FunctionRef<void(StringView)> add) const {
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (IsUsed(i)) {
                continue;
            }
            const ScriptFieldEntry& entry = _entries[i];
            const ScriptFieldDecl* const field = _schema ? _schema->Find(StringView(entry.name)) : nullptr;
            String reason;
            if (_schema && _schema->IsUnread()) {
                reason = "the declarations of the script could not be read";
            } else if (field == nullptr) {
                reason = "the script declares no such field";
            } else if (!entry.type.empty() && StringView(entry.type) != ScriptFieldTypeName(field->type)) {
                reason = "the field is a {} now"_format(ScriptFieldTypeName(field->type));
            } else if (!Fits(*field, entry)) {
                reason = "the value does not fit the field";
            } else {
                reason = "another value of the field stands ahead of it";
            }
            const String type = entry.type.empty() ? String("no type") : entry.type;
            const String shown = entry.items.empty() ? entry.value : FormatScriptFieldValue(entry.items);
            const String line = "value '{}' ({}) of field '{}' is kept and not used: {}"_format(shown, type, entry.name, reason);
            add(StringView(line));
        }
    }

    void ScriptFieldValues::ForEachLink(const ScriptFieldDecl& field, FunctionRef<void(Optional<size_t>, StringView)> link) const {
        if (field.type != ScriptFieldType::Node && field.type != ScriptFieldType::Nodes) {
            return;
        }
        // A link has no default, so only a stored entry holds one
        const Optional<size_t> at = FindFitting(field);
        if (!at) {
            return;
        }
        const ScriptFieldEntry& entry = _entries[*at];
        if (field.type == ScriptFieldType::Node) {
            if (!entry.value.empty()) {
                link(std::nullopt, StringView(entry.value));
            }
            return;
        }
        for (size_t i = 0; i < entry.items.size(); ++i) {
            if (!entry.items[i].empty()) {
                link(i, StringView(entry.items[i]));
            }
        }
    }

    void ScriptFieldValues::ForEachUnsetLink(const ScriptFieldDecl& field, FunctionRef<void(StringView)> add) const {
        if (field.optional || (field.type != ScriptFieldType::Node && field.type != ScriptFieldType::Nodes)) {
            return;
        }
        const auto unset = [&](Optional<size_t> index) {
            const String line = "field '{}': the link is not set"_format(LinkPlace(field, index));
            add(StringView(line));
        };
        const Optional<size_t> at = FindFitting(field);
        if (field.type == ScriptFieldType::Node) {
            if (!at || _entries[*at].value.empty()) {
                unset(std::nullopt);
            }
            return;
        }
        if (!at || _entries[*at].items.empty()) {
            unset(std::nullopt);
            return;
        }
        const Vector<String>& items = _entries[*at].items;
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].empty()) {
                unset(i);
            }
        }
    }

    void ScriptFieldValues::ForEachBrokenLink(const ScriptFieldDecl& field, const SceneNode& node, FunctionRef<void(StringView)> add) const {
        ForEachLink(field, [&](Optional<size_t> index, StringView link) {
            const SceneNode* const target = FindReferencedNode(node, link);
            if (target == nullptr || target->IsPendingRemoval()) {
                const String line = "field '{}': no node has the id '{}'"_format(LinkPlace(field, index), link);
                add(StringView(line));
            }
        });
    }

    ScriptFieldEntry& ScriptFieldValues::Claim(const ScriptFieldDecl& field, Optional<size_t> at) {
        // The first entry that fits wins, and a kept one may fit again after a change of the script: a new one goes ahead of them
        ScriptFieldEntry& entry =
            at ? _entries[*at] : *_entries.insert(eastl::find_if(_entries.begin(), _entries.end(), [&field](const ScriptFieldEntry& other) { return other.name == field.name; }), ScriptFieldEntry{});
        const StringView type = ScriptFieldTypeName(field.type);
        entry.name = field.name;
        entry.type.assign(type.data(), type.size());
        return entry;
    }

    void ScriptFieldValues::Store(const ScriptFieldDecl& field, Optional<size_t> at, const ScriptFieldValue& value) {
        Claim(field, at).value = FormatScriptFieldValue(value);
    }

    bool ScriptFieldValues::VisitDeclared(IPropertyVisitor& v, const ScriptFieldDecl& field) {
        const Optional<size_t> at = FindFitting(field);

        FieldAttributes attributes;
        attributes.tooltip = StringView(field.tooltip);
        // A write would need an entry the list has no room for
        attributes.readOnly = !at && _entries.size() >= kMaxScriptFieldEntries;
        if (field.type == ScriptFieldType::Number) {
            // Always a range, so that a write of a non-finite number is refused and not stored as a text no reader takes
            attributes.hasRange = true;
            attributes.rangeMin = field.min.value_or(std::numeric_limits<double>::lowest());
            attributes.rangeMax = field.max.value_or(std::numeric_limits<double>::max());
        }

        const StringView name(field.name);
        bool changed = false;
        v.BeginField(attributes);
        switch (field.type) {
            case ScriptFieldType::Number: {
                double number = std::get<double>(Effective(field));
                changed = v.Visit(name, number) && std::isfinite(number);
                if (changed) {
                    // An inspector writes past the range the path writes are refused by
                    number = std::min(std::max(number, attributes.rangeMin), attributes.rangeMax);
                    Store(field, at, number);
                }
                break;
            }
            case ScriptFieldType::Boolean: {
                bool flag = std::get<bool>(Effective(field));
                changed = v.Visit(name, flag);
                if (changed) {
                    Store(field, at, flag);
                }
                break;
            }
            case ScriptFieldType::String:
                _text = at ? _entries[*at].value : std::get<String>(field.defaultValue);
                changed = v.Visit(name, _text);
                if (changed) {
                    Store(field, at, ScriptFieldValue(_text));
                }
                break;
            case ScriptFieldType::Vector: {
                Vec3 vector = std::get<Vec3>(Effective(field));
                changed = PropVisit::Visit(v, vector, name) && IsFinite(vector);
                if (changed) {
                    Store(field, at, vector);
                }
                break;
            }
            case ScriptFieldType::Color: {
                const Color before = std::get<Color>(Effective(field));
                // A UIColor, so that a whole write (a script's "#FF8800") reaches it; a theme token is stored as the channels it has now
                UIColor color(before);
                bool wholeChanged = false;
                if (v.VisitCustom(name, FieldTypeId::Of<UIColor>(), &color, wholeChanged)) {
                    // A refused whole write reports a change too, so only another colour counts
                    changed = wholeChanged && !ColorsEqual(color, before);
                } else if (v.BeginCompound(name)) {
                    changed = color.VisitProperties(v);
                    v.EndCompound();
                }
                if (changed) {
                    Store(field, at, Color(color));
                }
                break;
            }
            case ScriptFieldType::Node: {
                PoolString text = InternReference(at ? StringView(_entries[*at].value) : StringView());
                changed = v.VisitReference(name, kNodeReference, text) && IsReferenceText(text.ToStringView());
                if (changed) {
                    Store(field, at, ScriptFieldValue(std::in_place_type<String>, text.ToStringView().data(), text.ToStringView().size()));
                }
                break;
            }
            case ScriptFieldType::Nodes:
                changed = VisitNodeList(v, field, at, attributes.readOnly);
                break;
            case ScriptFieldType::Choice: {
                FixedVector<StringView, kMaxScriptOptions> options;
                size_t selected = 0;
                const StringView current(at ? _entries[*at].value : std::get<String>(field.defaultValue));
                for (const String& option : field.options) {
                    if (options.size() == kMaxScriptOptions) {
                        break;
                    }
                    if (StringView(option) == current) {
                        selected = options.size();
                    }
                    options.push_back(StringView(option));
                }
                // A visitor reads the selected name, so there has to be one
                changed = !options.empty() && v.VisitEnum(name, options.data(), options.size(), selected) && selected < options.size();
                if (changed) {
                    Store(field, at, ScriptFieldValue(std::in_place_type<String>, options[selected].data(), options[selected].size()));
                }
                break;
            }
        }
        v.EndField();
        return changed;
    }

    bool ScriptFieldValues::VisitNodeList(IPropertyVisitor& v, const ScriptFieldDecl& field, Optional<size_t> at, bool readOnly) {
        const size_t count = at ? _entries[*at].items.size() : 0;
        const ListInfo info{count, !readOnly && count < kMaxScriptListItems, !readOnly && count != 0, false};
        if (!v.BeginList(StringView(field.name), info)) {
            return false;
        }
        bool changed = false;
        ListRequest request;
        PropVisit::Detail::LabelBuffer label;
        for (size_t i = 0; i < count; ++i) {
            PoolString text = InternReference(StringView(_entries[*at].items[i]));
            if (v.VisitReference(PropVisit::Detail::FormatLabel(label, "[{}]", i), kNodeReference, text) && IsReferenceText(text.ToStringView())) {
                _entries[*at].items[i].assign(text.ToStringView().data(), text.ToStringView().size());
                changed = true;
            }
            v.EndListElement(i, request);
        }
        v.EndList(request);

        if (request.action == ListAction::Add && info.canAdd) {
            Claim(field, at).items.emplace_back();
            changed = true;
        } else if (request.action == ListAction::Insert && info.canAdd && request.index <= count) {
            Vector<String>& items = Claim(field, at).items;
            items.emplace(items.begin() + static_cast<ptrdiff_t>(request.index));
            changed = true;
        } else if (request.action == ListAction::Remove && info.canRemove && request.index < count) {
            Vector<String>& items = _entries[*at].items;
            items.erase(items.begin() + static_cast<ptrdiff_t>(request.index));
            changed = true;
        }
        return changed;
    }

    bool ScriptFieldValues::VisitUnused(IPropertyVisitor& v) {
        // Who compares the read-only values of two objects would take every entry of one with no schema for unused
        if (!_schema) {
            return false;
        }
        FixedVector<uint16_t, kMaxScriptFieldEntries> unused;
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (!IsUsed(i)) {
                unused.push_back(static_cast<uint16_t>(i));
            }
        }
        if (unused.empty()) {
            return false;
        }

        const ListInfo info{unused.size(), false, true, false};
        ListRequest request;
        bool changed = false;
        v.BeginField(FieldAttributes{});
        if (v.BeginList(kScriptUnusedName, info)) {
            PropVisit::Detail::LabelBuffer label;
            for (size_t i = 0; i < unused.size(); ++i) {
                if (v.BeginCompound(PropVisit::Detail::FormatLabel(label, "[{}]", i))) {
                    changed |= _entries[unused[i]].VisitProperties(v);
                    v.EndCompound();
                }
                v.EndListElement(i, request);
            }
            v.EndList(request);
        }
        v.EndField();

        if (request.action == ListAction::Remove && request.index < unused.size()) {
            _entries.erase(_entries.begin() + unused[request.index]);
            changed = true;
        }
        return changed;
    }

    bool ScriptFieldValues::VisitProperties(IPropertyVisitor& v) {
        bool changed = false;
        if (_schema) {
            for (const ScriptFieldDecl& field : _schema->GetFields()) {
                changed |= VisitDeclared(v, field);
            }
        }
        changed |= VisitUnused(v);
        return changed;
    }

    String FormatScriptFieldProblem(const ScriptFieldProblem& problem) {
        return "line {}: {}"_format(problem.line, problem.message);
    }

    void ScriptFieldWarnings::Collect(String& out) const {
        if (values == nullptr) {
            return;
        }
        const auto add = [&out](StringView line) {
            if (!out.empty()) {
                out.push_back('\n');
            }
            out.append(line.data(), line.size());
        };
        if (const ScriptFieldSchema* const schema = values->GetSchema()) {
            for (const ScriptFieldProblem& problem : schema->GetProblems()) {
                const String line = FormatScriptFieldProblem(problem);
                add(StringView(line));
            }
        }
        values->ForEachUnused(add);

        const ScriptFieldSchema* const schema = values->GetSchema();
        if (schema == nullptr) {
            return;
        }
        const SceneNode* const node = NodeOf(owner);
        for (const ScriptFieldDecl& field : schema->GetFields()) {
            values->ForEachUnsetLink(field, add);
            if (node != nullptr) {
                values->ForEachBrokenLink(field, *node, add);
            }
        }
    }

    namespace PropVisit {

        bool Visit(IPropertyVisitor& v, ScriptFieldWarnings& warnings, StringView key) {
            warnings.text.clear();
            warnings.Collect(warnings.text);
            return !warnings.text.empty() && v.Visit(key, warnings.text);
        }

    }  // namespace PropVisit

    namespace Ser {

        void DataAccessor<ScriptFieldList>::Save(ISerializer& s, const ScriptFieldList& list, StringView key) {
            const ScriptFieldSchema* const schema = list.values != nullptr ? list.values->GetSchema() : nullptr;
            if (schema == nullptr || schema->GetFields().empty()) {
                return;
            }
            size_t count = schema->GetFields().size();
            if (!s.BeginArray(key, kGenericElementName, count)) {
                return;
            }
            for (const ScriptFieldDecl& field : schema->GetFields()) {
                if (s.BeginArrayElement()) {
                    s.WriteAttribute("name", field.name);
                    const StringView type = ScriptFieldTypeName(field.type);
                    s.WriteAttribute("type", type);
                    const ScriptFieldValue value = list.values->Effective(field);
                    if (const Vector<String>* const items = std::get_if<Vector<String>>(&value)) {
                        Ser::Save(s, *items, "value");
                    } else {
                        s.WriteAttribute("value", FormatScriptFieldValue(value));
                    }
                    s.WriteAttribute("set", list.values->IsSet(field));
                    if (field.min) {
                        s.WriteAttribute("min", *field.min);
                    }
                    if (field.max) {
                        s.WriteAttribute("max", *field.max);
                    }
                    if (!field.tooltip.empty()) {
                        s.WriteAttribute("tooltip", field.tooltip);
                    }
                    if (field.optional) {
                        s.WriteAttribute("optional", true);
                    }
                    if (field.type == ScriptFieldType::Choice) {
                        Ser::Save(s, field.options, "options");
                    }
                    if (const SceneNode* const node = NodeOf(list.owner)) {
                        SaveTargets(s, *list.values, field, *node);
                    }
                    s.EndArrayElement();
                }
            }
            s.EndArray();
        }

        void DataAccessor<ScriptFieldWarnings>::Save(ISerializer& s, const ScriptFieldWarnings& warnings, StringView key) {
            String text;
            warnings.Collect(text);
            if (!text.empty()) {
                Ser::Save(s, text, key);
            }
        }

        void DataAccessor<ScriptFieldValues>::Save(ISerializer& s, const ScriptFieldValues& values, StringView key) {
            // A script with nothing written leaves no trace in a scene file
            if (!values.GetEntries().empty()) {
                Ser::Save(s, values.GetEntries(), key);
            }
        }

        bool DataAccessor<ScriptFieldValues>::Load(IDeserializer& d, ScriptFieldValues& values, StringView key) {
            Vector<ScriptFieldEntry> entries;
            d.ExpectForm("a list of values, such as [{\"name\": \"speed\", \"value\": \"80\"}]");
            if (!Ser::Load(d, entries, key)) {
                return false;
            }
            const size_t offered = entries.size();
            if (!values.SetEntries(eastl::move(entries))) {
                d.ReportError(key, Format("Data lost, too many entries: kept {} of {}", kMaxScriptFieldEntries, offered));
            }
            return true;
        }

    }  // namespace Ser

}  // namespace BECore
