#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::ScriptTableData {

    // =========================================================================
    // Reflected test data of the composite arguments and results of a script call (ScriptCallTablesTest). The names are unique among all
    // test headers: a type is found by its simple name.
    // =========================================================================

    CORE_ENUM(TableShade, uint8_t, Light, Dark)

    class TableProbeComponent : public IComponent {
        BE_CLASS(TableProbeComponent)

    public:
        BE_REFLECT_FIELD int32_t probe = 0;
    };

    class TableOtherComponent : public IComponent {
        BE_CLASS(TableOtherComponent)

    public:
        BE_REFLECT_FIELD int32_t other = 0;
    };

    struct TableLeaf {
        BE_CLASS(TableLeaf)

        BE_REFLECT_FIELD int32_t count = 3;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 10)) float ratio = 0.5f;
        BE_REFLECT_FIELD String label = "leaf";
        BE_REFLECT_FIELD Vec3 spot;
        BE_REFLECT_FIELD TableShade shade = TableShade::Light;
    };

    struct TableSpec {
        BE_CLASS(TableSpec)

        BE_REFLECT_FIELD TableLeaf leaf;
        BE_REFLECT_FIELD Vector<TableLeaf> leaves;
        BE_REFLECT_FIELD Vector<int32_t> numbers;
        BE_REFLECT_FIELD Optional<int32_t> maybe;
    };

    struct TableWrapped {
        BE_CLASS(TableWrapped)

        BE_REFLECT_FIELD int32_t value = 0;
        BE_REFLECT_FIELD int32_t weight = 1;
    };

    struct TableTree {
        BE_CLASS(TableTree)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD Vector<TableTree> children;
    };

    struct TableTags {
        BE_CLASS(TableTags)

        BE_REFLECT_FIELD PoolString tag;
    };

    struct TableLinks {
        BE_CLASS(TableLinks)

        BE_REFLECT_FIELD SceneNode* node = nullptr;
        BE_REFLECT_FIELD Vector<SceneNode*> nodes;
        BE_REFLECT_FIELD TableProbeComponent* probe = nullptr;
        BE_REFLECT_FIELD NodeId id;
    };

    struct TableUncarried {
        BE_CLASS(TableUncarried)

        BE_REFLECT_FIELD Map<String, int32_t> byName;
    };

    struct TableDeep {
        BE_CLASS(TableDeep)

        BE_REFLECT_FIELD Vector<TableUncarried> inner;
    };

    struct TableConstLink {
        BE_CLASS(TableConstLink)

        BE_REFLECT_FIELD const SceneNode* seen = nullptr;
    };

    /// Every method counts its runs, so a refused call is the one that leaves `calls` as it was
    struct TableTool {
        BE_CLASS(TableTool)

        BE_REFLECT_FIELD int32_t calls = 0;

        BE_FUNCTION void Keep(const TableSpec& spec) {
            ++calls;
            kept = spec;
        }

        BE_FUNCTION TableSpec Echo(const TableSpec& spec) {
            ++calls;
            return spec;
        }

        BE_FUNCTION Optional<TableLeaf> MaybeLeaf(const Optional<TableLeaf>& leaf) {
            ++calls;
            return leaf;
        }

        BE_FUNCTION int32_t Sum(const Vector<int32_t>& numbers) {
            ++calls;
            int32_t sum = 0;
            for (const int32_t number : numbers) {
                sum += number;
            }
            return sum;
        }

        BE_FUNCTION int32_t SumPair(const Array<int32_t, 2>& numbers) {
            ++calls;
            return numbers[0] + numbers[1];
        }

        BE_FUNCTION int32_t Weigh(const Vector<TableWrapped>& items) {
            ++calls;
            int32_t sum = 0;
            for (const TableWrapped& item : items) {
                sum += item.value * item.weight;
            }
            return sum;
        }

        BE_FUNCTION void Fill(int32_t count, Vector<TableLeaf>& out) {
            ++calls;
            for (int32_t i = 0; i < count; ++i) {
                out.push_back(TableLeaf{});
                out.back().count = i;
            }
        }

        BE_FUNCTION int32_t Walk(const TableTree& tree) {
            ++calls;
            return tree.id;
        }

        BE_FUNCTION void Tag(const TableTags& tags) {
            ++calls;
            tagged = tags.tag;
        }

        BE_FUNCTION SceneNode* Pick(SceneNode* node) {
            ++calls;
            return node;
        }

        BE_FUNCTION TableProbeComponent* Hold(TableProbeComponent* probe) {
            ++calls;
            return probe;
        }

        BE_FUNCTION void Read(const IComponent* component) {
            ++calls;
            read = component;
        }

        BE_FUNCTION TableLinks Link(const TableLinks& links) {
            ++calls;
            linked = links;
            return links;
        }

        BE_FUNCTION NodeId Name(NodeId id) {
            ++calls;
            return id;
        }

        BE_FUNCTION const SceneNode* Frozen() {
            ++calls;
            return nullptr;
        }

        BE_FUNCTION TableConstLink FrozenInside() {
            ++calls;
            return {};
        }

        BE_FUNCTION TableDeep Deep() {
            ++calls;
            return {};
        }

        BE_FUNCTION void TakeDeep(const TableDeep& /*deep*/) {
            ++calls;
        }

        TableSpec kept;
        TableLinks linked;
        PoolString tagged;
        const IComponent* read = nullptr;
    };

}  // namespace BECore::ScriptTableData
