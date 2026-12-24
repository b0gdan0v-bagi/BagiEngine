#include "ScriptFields.h"

#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIValueText.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr FieldAttributes kReadOnly{.readOnly = true};

        Optional<Vec3> ParseVector(StringView text) {
            Vec3 result;
            float* const components[] = {&result.x, &result.y, &result.z};
            size_t start = 0;
            for (size_t i = 0; i < 3; ++i) {
                const size_t comma = text.find(',', start);
                // The last component takes the rest, so a fourth one makes it malformed
                if (i < 2 && comma == StringView::npos) {
                    return std::nullopt;
                }
                const StringView part = text.substr(start, i < 2 ? comma - start : StringView::npos);
                if (StrictText::ParseNumber(part, *components[i]) != StrictText::Status::Ok) {
                    return std::nullopt;
                }
                start = comma + 1;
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
            // Any text is a string, and parsing one would copy it
            return field.type == ScriptFieldType::String || ParseScriptFieldValue(field, StringView(entry.value)).has_value();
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
        ++_revision;
    }

    void ScriptFieldEntry::Serialize(ISerializer& s) const {
        Ser::Save(s, name, "name");
        if (!type.empty()) {
            Ser::Save(s, type, "type");
        }
        Ser::Save(s, value, "value");
    }

    void ScriptFieldEntry::Deserialize(IDeserializer& d) {
        Ser::Load(d, name, "name");
        Ser::Load(d, type, "type");
        Ser::Load(d, value, "value");
    }

    bool ScriptFieldEntry::VisitProperties(IPropertyVisitor& v) {
        bool changed = PropVisit::VisitField(v, kReadOnly, [&] { return v.Visit("name", name); });
        changed |= PropVisit::VisitField(v, kReadOnly, [&] { return v.Visit("type", type); });
        changed |= PropVisit::VisitField(v, kReadOnly, [&] { return v.Visit("value", value); });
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
            if (field == nullptr) {
                reason = "the script declares no such field";
            } else if (!entry.type.empty() && StringView(entry.type) != ScriptFieldTypeName(field->type)) {
                reason = "the field is a {} now"_format(ScriptFieldTypeName(field->type));
            } else if (!Fits(*field, entry)) {
                reason = "the value does not fit the field";
            } else {
                reason = "another value of the field stands ahead of it";
            }
            const String type = entry.type.empty() ? String("no type") : entry.type;
            const String line = "value '{}' ({}) of field '{}' is kept and not used: {}"_format(entry.value, type, entry.name, reason);
            add(StringView(line));
        }
    }

    void ScriptFieldValues::Store(const ScriptFieldDecl& field, Optional<size_t> at, const ScriptFieldValue& value) {
        ScriptFieldEntry& entry = at ? _entries[*at] : _entries.push_back();
        const StringView type = ScriptFieldTypeName(field.type);
        entry.name = field.name;
        entry.type.assign(type.data(), type.size());
        entry.value = FormatScriptFieldValue(value);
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
        }
        v.EndField();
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
                    s.WriteAttribute("value", FormatScriptFieldValue(list.values->Effective(field)));
                    s.WriteAttribute("set", list.values->IsSet(field));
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
