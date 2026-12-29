#include "ArtGenGpuCatalog.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/Text/Utf8.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenFileText.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxCatalogFileBytes = 1024 * 1024;
        constexpr StringView kJson = ".json";
        constexpr StringView kInputsJson = ".inputs.json";
        constexpr StringView kSourceApp = "app";
        constexpr StringView kSourceEngine = "engine";
        constexpr StringView kKindImage = "image";
        /// The keys of `.inputs.json` that name no input
        constexpr StringView kKindKey = "kind";
        constexpr StringView kReservedKeys[] = {"output", "reference", kKindKey};

        /// A preset or a workflow by name, in the folder it is taken from
        struct Listed {
            String name;
            Path folder;
            StringView source;
        };

        void ListFolder(Vector<Listed>& listed, const Path& folder, StringView source) {
            Vector<String> names;
            // A folder that is not there lists nothing
            static_cast<void>(WalkDirectory(folder.View(), WalkMode::Folder, [&names](StringView file, FileKind kind) {
                if (kind == FileKind::File && file.ends_with(kJson) && !file.ends_with(kInputsJson)) {
                    const StringView name = file.substr(0, file.size() - kJson.size());
                    if (IsValidSpriteName(name)) {
                        names.push_back(String(name));
                    }
                }
                return true;
            }));
            std::sort(names.begin(), names.end());
            for (String& name : names) {
                if (std::none_of(listed.begin(), listed.end(), [&name](const Listed& known) { return known.name == name; })) {
                    listed.push_back({std::move(name), folder, source});
                }
            }
        }

        /// The project's files of @p kind, then the engine's it does not override
        Vector<Listed> List(const Path& appRoot, const Path& engineFolder, StringView kind) {
            Vector<Listed> listed;
            if (!appRoot.Empty()) {
                ListFolder(listed, appRoot / "artgen" / kind, kSourceApp);
            }
            if (!engineFolder.Empty()) {
                ListFolder(listed, engineFolder / kind, kSourceEngine);
            }
            return listed;
        }

        /// The JSON object of @p file, taped into @p tape over @p text
        std::expected<JsonView, String> ReadObject(const Path& file, String& text, JsonTape& tape) {
            auto read = ReadTextFile(file.View(), kMaxCatalogFileBytes);
            if (!read) {
                return std::unexpected(Format("'{}' cannot be read: {}", file.Filename().View(), read.error()));
            }
            text = std::move(*read);
            if (const auto parsed = tape.Parse(Utf8::WithoutByteOrderMark(StringView(text))); !parsed) {
                return std::unexpected(Format("'{}' is no JSON: {} at offset {}", file.Filename().View(), parsed.error().message, parsed.error().offset));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::unexpected(Format("'{}' is no JSON object", file.Filename().View()));
            }
            return root;
        }

        /// The kind and the named inputs of a workflow, each with the graph's own value as its default
        std::expected<void, String> Describe(const Listed& file, ArtGenWorkflow& workflow) {
            String graphText;
            JsonTape graphTape;
            const auto graph = ReadObject(file.folder / Format("{}{}", file.name, kJson), graphText, graphTape);
            if (!graph) {
                return std::unexpected(graph.error());
            }
            String inputsText;
            JsonTape inputsTape;
            const auto inputs = ReadObject(file.folder / Format("{}{}", file.name, kInputsJson), inputsText, inputsTape);
            if (!inputs) {
                return std::unexpected(inputs.error());
            }
            workflow.kind = GetParamString(*inputs, kKindKey).value_or(String(kKindImage));
            for (const JsonMember member : inputs->Members()) {
                String name;
                member.key.ReadText(name);
                if (std::find(std::begin(kReservedKeys), std::end(kReservedKeys), StringView(name)) != std::end(kReservedKeys)) {
                    continue;
                }
                // `[node, input]`, or a list of them when one value goes to several nodes: the first says the default
                JsonView target = member.value;
                if (target.IsArray() && target.Size() > 0 && (*target.Items().begin()).IsArray()) {
                    target = *target.Items().begin();
                }
                String node;
                String field;
                size_t part = 0;
                if (target.IsArray()) {
                    for (const JsonView item : target.Items()) {
                        if (part < 2) {
                            item.ReadText(part == 0 ? node : field);
                        }
                        ++part;
                    }
                }
                const Optional<JsonView> in = graph->Find(node);
                const Optional<JsonView> values = in ? in->Find("inputs") : Optional<JsonView>();
                const Optional<JsonView> value = values ? values->Find(field) : Optional<JsonView>();
                if (part != 2 || !value) {
                    return std::unexpected(Format("'{}' of the workflow '{}' names no input of its graph", name, file.name));
                }
                ArtGenWorkflowInput& input = workflow.inputs.emplace_back();
                input.name = std::move(name);
                input.defaultValue = ArtGenInputValue::Read(*value);
            }
            std::sort(workflow.inputs.begin(), workflow.inputs.end(), [](const ArtGenWorkflowInput& a, const ArtGenWorkflowInput& b) { return a.name < b.name; });
            return {};
        }

        /// Why @p data cannot run; its kind goes into @p preset
        std::expected<void, String> CheckPreset(JsonView data, const Vector<ArtGenWorkflow>& workflows, ArtGenPreset& preset) {
            if (auto shape = CheckArtGenPresetShape(data); !shape) {
                return shape;
            }
            const String name = GetParamString(data, "workflow").value_or(String());
            const auto workflow = std::find_if(workflows.begin(), workflows.end(), [&name](const ArtGenWorkflow& known) { return known.name == name; });
            if (workflow == workflows.end()) {
                return std::unexpected(Format("there is no workflow '{}'", name));
            }
            if (!workflow->error.empty()) {
                return std::unexpected(workflow->error);
            }
            if (const Optional<String> kind = GetParamString(data, kKindKey); kind && *kind != workflow->kind) {
                return std::unexpected(Format("the workflow '{}' makes {}, not {}", name, workflow->kind, *kind));
            }
            preset.kind = workflow->kind;
            return {};
        }

        /// None for a preset of another provider
        Optional<ArtGenPreset> ReadPreset(const Listed& file, const Vector<ArtGenWorkflow>& workflows) {
            ArtGenPreset preset;
            preset.name = file.name;
            preset.title = file.name;
            preset.source = String(file.source);
            preset.kind = String(kKindImage);
            String text;
            JsonTape tape;
            const auto data = ReadObject(file.folder / Format("{}{}", file.name, kJson), text, tape);
            if (!data) {
                preset.error = data.error();
                return preset;
            }
            if (StringView(ArtGenProviderOfContent(*data)) != kArtGenDefaultProvider) {
                return {};
            }
            preset.title = GetParamString(*data, "title").value_or(preset.name);
            preset.data = SortedTextOf(*data);
            preset.priceFacts = ArtGenPriceFactsOf(*data);
            if (auto checked = CheckPreset(*data, workflows, preset); !checked) {
                preset.error = std::move(checked.error());
            }
            return preset;
        }

    }  // namespace

    ArtGenGpuCatalog ReadArtGenGpuCatalog(const Path& appRoot, const Path& engineFolder) {
        ArtGenGpuCatalog catalog;
        for (const Listed& file : List(appRoot, engineFolder, "workflows")) {
            ArtGenWorkflow& workflow = catalog.workflows.emplace_back();
            workflow.name = file.name;
            workflow.source = String(file.source);
            if (auto described = Describe(file, workflow); !described) {
                workflow.error = std::move(described.error());
                workflow.inputs.clear();
            }
        }
        std::sort(catalog.workflows.begin(), catalog.workflows.end(), [](const ArtGenWorkflow& a, const ArtGenWorkflow& b) { return a.name < b.name; });
        for (const Listed& file : List(appRoot, engineFolder, "presets")) {
            if (Optional<ArtGenPreset> preset = ReadPreset(file, catalog.workflows)) {
                catalog.presets.push_back(std::move(*preset));
            }
        }
        return catalog;
    }

}  // namespace BECore
