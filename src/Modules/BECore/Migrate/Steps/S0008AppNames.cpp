/*
 * Step 8 to 9: what a program runs is an app, no longer a game. No content file says so, and the step changes none. The names stand in documents, which carry no
 * version, so every rule below leaves alone what it wrote itself.
 *
 * A bindings document (`<Bindings>`): only one whose `<context>` declares the level `game`, the source the engine now registers as `app`. The level takes the new
 * name, and every path that starts at it, in `on`, `call`, `when`, `args`, `expr`, `from` and `path`, starts at `app`. A string literal keeps what it says. A
 * context that declares `app` beside `game` is refused: two levels cannot take one name.
 *
 * A panel asset (`<PanelAsset>`): the command ids of the App panel and of the play mode, the renamed models of `<sources>`, and every path of the source `game`: in
 * `bind`, `source`, `items` and each attribute that ends in `Bind`, and in the conditions `visible`, `enableWhen`, `open` and `fillWhen`. A path of a table's row is
 * of no source. A declared source `game` of the model `ActiveGameSourceModel` is the engine's old one, so it takes the name `app` (an asset that declares `app`
 * beside it is refused); a declared source `game` of another model is the game's own: its name and paths stay. The menu category `Game`, the `category` of the
 * asset and of a `PanelMenu`, is `App`, and the fields `hasGame` and `gameName` of the App panel's view are `hasApp` and `appName` under each source of its model.
 *
 * `GamesConfig.xml`: `defaultGame` is `defaultApp` and the file is `AppsConfig.xml`. A file that has both elements is refused.
 *
 * `ApplicationConfig.xml`: the run mode `Game`, the attribute `mode`, is `Play`.
 *
 * `GameWidgetsConfig.xml`, the widgets of that mode, is `PlayWidgetsConfig.xml`.
 *
 * The dialog that makes a project is the panel asset `NewAppPanel` over `NewAppPanelModel`: a panel asset that declares the model under its old name takes the
 * new one.
 *
 * The App panel was the panel asset `GamePanel`, the dialog `NewGamePanel`. A program finds an asset by its file name, so an app's own copy, `GamePanel.xml` or
 * `NewGamePanel.xml`, takes the new file name and the engine's new `id`, and so does a line of `WidgetsConfig.xml` that hosts either.
 *
 * `GameParticlePresets.xml` and `GameFieldHelpConfig.xml`, the app's own particle presets and field descriptions, are `AppParticlePresets.xml` and
 * `AppFieldHelpConfig.xml`; their text stays.
 */

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kBindingsRoot = "Bindings";
        constexpr StringView kPanelAssetRoot = "PanelAsset";
        constexpr StringView kConfigRoot = "root";

        constexpr StringView kGamesConfigFile = "GamesConfig.xml";
        constexpr StringView kAppsConfigFile = "AppsConfig.xml";
        constexpr StringView kDefaultGameElement = "defaultGame";
        constexpr StringView kDefaultAppElement = "defaultApp";

        constexpr StringView kApplicationConfigFile = "ApplicationConfig.xml";
        constexpr StringView kGameWidgetsConfigFile = "GameWidgetsConfig.xml";
        constexpr StringView kPlayWidgetsConfigFile = "PlayWidgetsConfig.xml";
        constexpr StringView kWidgetsConfigFile = "WidgetsConfig.xml";
        constexpr StringView kAssetAttribute = "asset";
        constexpr StringView kGameParticlePresetsFile = "GameParticlePresets.xml";
        constexpr StringView kAppParticlePresetsFile = "AppParticlePresets.xml";
        constexpr StringView kGameFieldHelpFile = "GameFieldHelpConfig.xml";
        constexpr StringView kAppFieldHelpFile = "AppFieldHelpConfig.xml";
        constexpr StringView kModeName = "mode";
        constexpr StringView kOldMode = "Game";
        constexpr StringView kNewMode = "Play";

        constexpr StringView kOldLevel = "game";
        constexpr StringView kNewLevel = "app";
        constexpr StringView kOldPath = "game.";
        constexpr StringView kNewPath = "app.";

        constexpr StringView kContextElement = "context";
        constexpr StringView kLevelElement = "level";
        constexpr StringView kNameAttribute = "name";

        /// The attributes of a bindings document that hold a path or a formula
        constexpr Array<StringView, 7> kPathAttributes{"on", "call", "when", "args", "expr", "from", "path"};

        /// The mark a formula's string literal stands between, written as it is or as a reference
        struct QuoteReference {
            StringView text;
            char mark;
        };

        constexpr Array<QuoteReference, 6> kQuoteReferences{
            QuoteReference{"&apos;", '\''}, QuoteReference{"&#39;", '\''}, QuoteReference{"&#x27;", '\''}, QuoteReference{"&quot;", '"'}, QuoteReference{"&#34;", '"'}, QuoteReference{"&#x22;", '"'},
        };

        /// One character of a value: its source text and what a parser reads there (0 for a reference to anything but a quote)
        struct ValueCharacter {
            size_t length = 1;
            char decoded = 0;
        };

        ValueCharacter CharacterAt(StringView raw, size_t at) {
            if (raw[at] != '&') {
                return {1, raw[at]};
            }
            const size_t end = raw.find(';', at);
            if (end == StringView::npos) {
                return {1, '&'};
            }
            const StringView reference = raw.substr(at, end + 1 - at);
            const auto found = eastl::find_if(kQuoteReferences.begin(), kQuoteReferences.end(), [reference](const QuoteReference& quote) { return quote.text == reference; });
            return {reference.size(), found != kQuoteReferences.end() ? found->mark : '\0'};
        }

        /// What may stand before a name that is not the first of its path
        bool ContinuesPath(char before) {
            return AsciiText::IsAlpha(before) || AsciiText::IsDigit(before) || before == '_' || before == '.';
        }

        /// Whether a name that stands before @p rest ends there
        bool EndsName(StringView rest) {
            return rest.empty() || !(AsciiText::IsAlpha(rest.front()) || AsciiText::IsDigit(rest.front()) || rest.front() == '_');
        }

        /// The source text of a formula or a condition with every path that starts at @p from starting at @p to; string literals keep theirs. A @p from that
        /// does not end in `.` is a whole name: a longer one that starts with it stays
        String RenamePaths(StringView raw, StringView from, StringView to) {
            String out;
            char literal = 0;  // the mark of the string literal the scan is in
            char before = 0;
            size_t at = 0;
            while (at < raw.size()) {
                const ValueCharacter character = CharacterAt(raw, at);
                if (literal != 0) {
                    literal = character.decoded == literal ? '\0' : literal;
                } else if (character.decoded == '\'' || character.decoded == '"') {
                    literal = character.decoded;
                } else if (!ContinuesPath(before) && raw.substr(at).starts_with(from) && (from.ends_with(".") || EndsName(raw.substr(at + from.size())))) {
                    out.append(to.data(), to.size());
                    before = from.back();
                    at += from.size();
                    continue;
                }
                out.append(raw.data() + at, character.length);
                before = character.decoded;
                at += character.length;
            }
            return out;
        }

        /// Writes @p raw as the source text of @p attribute; a value the model refuses fails the file
        void WriteRaw(XmlTextElement& element, StringView attribute, StringView raw, StringView note, MigrationContext& context) {
            if (!element.SetRaw(attribute, raw)) {
                context.Fail(&element, Format("<{} {}>: the value cannot be written with the new name", element.Name(), attribute));
                return;
            }
            context.Report(&element, note);
        }

        void MigrateBindings(XmlTextElement& root, MigrationContext& context) {
            XmlTextElement* declaration = root.Child(kContextElement);
            if (declaration == nullptr) {
                return;
            }
            const bool shorthand = declaration->Has(kOldLevel);
            bool taken = declaration->Has(kNewLevel);
            XmlTextElement* listed = nullptr;
            for (XmlTextElement* level : declaration->Elements()) {
                if (StringView(level->Name()) != kLevelElement) {
                    continue;
                }
                const String name = level->Get(kNameAttribute).value_or(String{});
                if (StringView(name) == kOldLevel) {
                    listed = level;
                }
                taken = taken || StringView(name) == kNewLevel;
            }
            if (!shorthand && listed == nullptr) {
                return;
            }
            if (taken) {
                context.Fail(declaration, "the context declares both the level game and the level app: rename one of them and the paths that start at it");
                return;
            }

            if (shorthand) {
                if (!declaration->RenameAttribute(kOldLevel, kNewLevel)) {
                    context.Fail(declaration, "<context>: the level game cannot take the name app");
                    return;
                }
                context.Report(declaration, "<context>: the level game is app");
            }
            if (listed != nullptr) {
                listed->Set(kNameAttribute, kNewLevel);
                context.Report(listed, "<level>: the level game is app");
            }
            for (XmlTextElement* element : root.Descendants()) {
                for (const StringView attribute : kPathAttributes) {
                    const Optional<String> raw = element->GetRaw(attribute);
                    if (!raw) {
                        continue;
                    }
                    const String renamed = RenamePaths(*raw, kOldPath, kNewPath);
                    if (renamed != *raw) {
                        WriteRaw(*element, attribute, renamed, Format("<{} {}>: the paths of the level game start at app", element->Name(), attribute), context);
                    }
                }
            }
        }

        constexpr StringView kSourcesElement = "sources";
        constexpr StringView kModelAttribute = "model";
        constexpr StringView kOldSourceModel = "ActiveGameSourceModel";
        constexpr StringView kCommandAttribute = "command";
        constexpr StringView kCommandSuffix = "Command";
        constexpr StringView kBindingSuffix = "Bind";

        /// The attributes of a panel asset that hold a path of a source, besides those that end in `Bind`
        constexpr Array<StringView, 3> kBindingAttributes{"bind", "source", "items"};
        constexpr Array<StringView, 4> kConditionAttributes{"visible", "enableWhen", "open", "fillWhen"};

        constexpr StringView kCategoryAttribute = "category";
        constexpr StringView kOldCategory = "Game";
        constexpr StringView kNewCategory = "App";
        constexpr StringView kTypeAttribute = "type";
        constexpr StringView kPanelMenuType = "PanelMenu";
        constexpr StringView kAppPanelModel = "AppPanelAssetModel";

        /// A name of the engine that changed; a command id with a trailing `.` is a prefix of ids
        struct RenamedName {
            StringView from;
            StringView to;
        };

        constexpr Array<RenamedName, 6> kCommands{
            RenamedName{"view.game", "view.app"},    RenamedName{"gamePanel.", "appPanel."}, RenamedName{"game.play", "play.play"},
            RenamedName{"game.pause", "play.pause"}, RenamedName{"game.step", "play.step"},  RenamedName{"game.timeScale", "play.timeScale"},
        };

        /// The fields of the App panel's view that changed their names
        constexpr Array<RenamedName, 2> kAppViewFields{
            RenamedName{"hasGame", "hasApp"},
            RenamedName{"gameName", "appName"},
        };

        constexpr Array<RenamedName, 3> kModels{
            RenamedName{"GamePanelAssetModel", "AppPanelAssetModel"},
            RenamedName{kOldSourceModel, "ActiveAppSourceModel"},
            RenamedName{"NewGamePanelModel", "NewAppPanelModel"},
        };

        /// A panel asset of the engine that changed its name; `id` is what its window and its place in a workspace go by
        struct RenamedPanel {
            RenamedName asset;
            RenamedName id;
        };

        constexpr Array<RenamedPanel, 2> kPanels{
            RenamedPanel{{"GamePanel", "AppPanel"}, {"GamePanel", "AppPanel"}},
            RenamedPanel{{"NewGamePanel", "NewAppPanel"}, {"NewGame", "NewApp"}},
        };

        constexpr StringView kIdAttribute = "id";

        Optional<String> RenamedCommandId(StringView id) {
            for (const RenamedName& command : kCommands) {
                if (command.from.ends_with(".") ? id.starts_with(command.from) : id == command.from) {
                    return Format("{}{}", command.to, id.substr(command.from.size()));
                }
            }
            return std::nullopt;
        }

        /// A binding is one path, or a source alone
        String RenameBindingPath(StringView path) {
            if (path == kOldLevel) {
                return String(kNewLevel);
            }
            if (path.starts_with(kOldPath)) {
                return Format("{}{}", kNewPath, path.substr(kOldPath.size()));
            }
            return String(path);
        }

        XmlTextElement* DeclaredSource(const XmlTextElement& root, StringView name) {
            const XmlTextElement* sources = root.Child(kSourcesElement);
            if (sources == nullptr) {
                return nullptr;
            }
            const Vector<XmlTextElement*> declared = sources->Elements();
            const auto found = eastl::find_if(declared.begin(), declared.end(), [name](const XmlTextElement* source) { return StringView(source->Get(kNameAttribute).value_or(String{})) == name; });
            return found != declared.end() ? *found : nullptr;
        }

        void MigrateSourceModels(const XmlTextElement& root, MigrationContext& context) {
            const XmlTextElement* sources = root.Child(kSourcesElement);
            if (sources == nullptr) {
                return;
            }
            for (XmlTextElement* source : sources->Elements()) {
                const String model = source->Get(kModelAttribute).value_or(String{});
                const auto renamed = eastl::find_if(kModels.begin(), kModels.end(), [&model](const RenamedName& entry) { return entry.from == StringView(model); });
                if (renamed != kModels.end()) {
                    source->Set(kModelAttribute, renamed->to);
                    context.Report(source, Format("<{} model>: {} is {}", source->Name(), renamed->from, renamed->to));
                }
            }
        }

        bool HoldsBinding(StringView attribute) {
            return attribute.ends_with(kBindingSuffix) || eastl::find(kBindingAttributes.begin(), kBindingAttributes.end(), attribute) != kBindingAttributes.end();
        }

        bool HoldsCondition(StringView attribute) {
            return eastl::find(kConditionAttributes.begin(), kConditionAttributes.end(), attribute) != kConditionAttributes.end();
        }

        /// The paths of @p attribute that start at the source `game`, renamed; other attributes hold none
        void MigrateSourcePaths(XmlTextElement& element, StringView attribute, MigrationContext& context) {
            const bool binding = HoldsBinding(attribute);
            const bool condition = HoldsCondition(attribute);
            if (!binding && !condition) {
                return;
            }
            const String raw = element.GetRaw(attribute).value_or(String{});
            const String renamed = binding ? RenameBindingPath(raw) : RenamePaths(raw, kOldPath, kNewPath);
            if (renamed != raw) {
                WriteRaw(element, attribute, renamed, Format("<{} {}>: {} is {}", element.Name(), attribute, raw, renamed), context);
            }
        }

        /// The names of the declared sources whose model is the App panel's view
        Vector<String> AppPanelSources(const XmlTextElement& root) {
            Vector<String> names;
            if (const XmlTextElement* sources = root.Child(kSourcesElement)) {
                for (const XmlTextElement* source : sources->Elements()) {
                    if (StringView(source->Get(kModelAttribute).value_or(String{})) == kAppPanelModel) {
                        names.push_back(source->Get(kNameAttribute).value_or(String{}));
                    }
                }
            }
            return names;
        }

        void MigrateViewFields(XmlTextElement& element, StringView attribute, const Vector<String>& sources, MigrationContext& context) {
            if (!HoldsBinding(attribute) && !HoldsCondition(attribute)) {
                return;
            }
            const String raw = element.GetRaw(attribute).value_or(String{});
            String renamed = raw;
            for (const String& source : sources) {
                for (const RenamedName& field : kAppViewFields) {
                    renamed = RenamePaths(renamed, Format("{}.{}", source, field.from), Format("{}.{}", source, field.to));
                }
            }
            if (renamed != raw) {
                WriteRaw(element, attribute, renamed, Format("<{} {}>: {} is {}", element.Name(), attribute, raw, renamed), context);
            }
        }

        void MigrateCategory(XmlTextElement& element, MigrationContext& context) {
            if (element.Get(kCategoryAttribute).value_or(String{}) == kOldCategory) {
                element.Set(kCategoryAttribute, kNewCategory);
                context.Report(&element, Format("<{} category>: the category Game is App", element.Name()));
            }
        }

        void MigratePanelAsset(XmlTextElement& root, MigrationContext& context) {
            XmlTextElement* declared = DeclaredSource(root, kOldLevel);
            const bool engineSource = declared != nullptr && StringView(declared->Get(kModelAttribute).value_or(String{})) == kOldSourceModel;
            const bool ownSource = declared != nullptr && !engineSource;
            if (engineSource) {
                if (DeclaredSource(root, kNewLevel) != nullptr) {
                    context.Fail(declared, "<sources> declares the engine's source game beside a source app: rename the source app and the paths that start at it");
                    return;
                }
                declared->Set(kNameAttribute, kNewLevel);
                context.Report(declared, "<sources>: the source game is app");
            }
            MigrateSourceModels(root, context);
            MigrateCategory(root, context);
            const Vector<String> appPanelSources = AppPanelSources(root);

            for (XmlTextElement* element : root.Descendants()) {
                if (element->Get(kTypeAttribute).value_or(String{}) == kPanelMenuType) {
                    MigrateCategory(*element, context);
                }
                for (const String& attribute : element->AttributeNames()) {
                    if (StringView(attribute) == kCommandAttribute || StringView(attribute).ends_with(kCommandSuffix)) {
                        const String id = element->Get(attribute).value_or(String{});
                        if (const Optional<String> renamed = RenamedCommandId(id)) {
                            element->Set(attribute, *renamed);
                            context.Report(element, Format("<{} {}>: {} is {}", element->Name(), attribute, id, *renamed));
                        }
                    } else {
                        if (!ownSource) {
                            MigrateSourcePaths(*element, attribute, context);
                        }
                        MigrateViewFields(*element, attribute, appPanelSources, context);
                    }
                }
            }
        }

        /// An app's copy of an engine panel asset that changed its name, told by the file name
        void MigratePanelCopy(XmlTextElement& root, StringView fileName, MigrationContext& context) {
            for (const RenamedPanel& panel : kPanels) {
                if (fileName != StringView(Format("{}.xml", panel.asset.from))) {
                    continue;
                }
                if (root.Get(kIdAttribute).value_or(String{}) == panel.id.from) {
                    root.Set(kIdAttribute, panel.id.to);
                    context.Report(&root, Format("<PanelAsset id>: {} is {}", panel.id.from, panel.id.to));
                }
                context.Rename(Format("{}.xml", panel.asset.to));
            }
        }

        void MigrateWidgetsConfig(XmlTextElement& root, MigrationContext& context) {
            for (XmlTextElement* widget : root.Descendants()) {
                const String asset = widget->Get(kAssetAttribute).value_or(String{});
                for (const RenamedPanel& panel : kPanels) {
                    if (StringView(asset) == panel.asset.from) {
                        widget->Set(kAssetAttribute, panel.asset.to);
                        context.Report(widget, Format("<widget asset>: {} is {}", panel.asset.from, panel.asset.to));
                    }
                }
            }
        }

        void MigrateAppsConfig(XmlTextElement& root, MigrationContext& context) {
            if (XmlTextElement* defaultGame = root.Child(kDefaultGameElement)) {
                if (root.Child(kDefaultAppElement) != nullptr) {
                    context.Fail(defaultGame, "<defaultGame> stands beside <defaultApp>: remove one of them");
                    return;
                }
                defaultGame->Rename(kDefaultAppElement);
                context.Report(defaultGame, "<defaultGame> is <defaultApp>");
            }
            context.Rename(kAppsConfigFile);
        }

        void MigrateApplicationConfig(XmlTextElement& root, MigrationContext& context) {
            if (root.Get(kModeName).value_or(String{}) == kOldMode) {
                root.Set(kModeName, kNewMode);
                context.Report(&root, "mode: the run mode Game is Play");
            }
        }

    }  // namespace

    void MigrateAppNames(XmlTextDocument& /*document*/, MigrationContext& /*context*/) {}

    void MigrateAppNameDocuments(XmlTextDocument& document, StringView fileName, MigrationContext& context) {
        XmlTextElement& root = document.Root();
        if (StringView(root.Name()) == kBindingsRoot) {
            MigrateBindings(root, context);
        } else if (StringView(root.Name()) == kPanelAssetRoot) {
            MigratePanelAsset(root, context);
            MigratePanelCopy(root, fileName, context);
        } else if (StringView(root.Name()) == kConfigRoot) {
            if (fileName == kGamesConfigFile) {
                MigrateAppsConfig(root, context);
            } else if (fileName == kApplicationConfigFile) {
                MigrateApplicationConfig(root, context);
            } else if (fileName == kWidgetsConfigFile) {
                MigrateWidgetsConfig(root, context);
            } else if (fileName == kGameWidgetsConfigFile) {
                context.Rename(kPlayWidgetsConfigFile);
            } else if (fileName == kGameParticlePresetsFile) {
                context.Rename(kAppParticlePresetsFile);
            } else if (fileName == kGameFieldHelpFile) {
                context.Rename(kAppFieldHelpFile);
            }
        }
    }

}  // namespace BECore::Migrate
