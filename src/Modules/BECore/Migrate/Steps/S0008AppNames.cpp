/*
 * Step 8 to 9: what a program runs is an app, no longer a game. No content file says so, and the step changes none. The names stand in documents, which carry no
 * version, so every rule below leaves alone what it wrote itself.
 *
 * A bindings document (`<Bindings>`): only one whose `<context>` declares the level `game`, the source the engine now registers as `app`. The level takes the new
 * name, and every path that starts at it, in `on`, `call`, `when`, `args`, `expr`, `from` and `path`, starts at `app`. A string literal keeps what it says. A
 * context that declares `app` beside `game` is refused: two levels cannot take one name.
 *
 * A panel asset (`<PanelAsset>`): the command ids of the App panel and of the play mode, and `bind` of the source `game` unless the asset declares a source of that name itself.
 *
 * `GamesConfig.xml`: `defaultGame` is `defaultApp` and the file is `AppsConfig.xml`. A file that has both elements is refused.
 *
 * `ApplicationConfig.xml`: the run mode `Game`, the attribute `mode`, is `Play`.
 *
 * `GameWidgetsConfig.xml`, the widgets of that mode, is `PlayWidgetsConfig.xml`.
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

        /// The source text of a value with every path of the level `game` starting at `app`; string literals keep theirs
        String RenameLevelPaths(StringView raw) {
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
                } else if (!ContinuesPath(before) && raw.substr(at).starts_with(kOldPath)) {
                    out.append(kNewPath.data(), kNewPath.size());
                    before = '.';
                    at += kOldPath.size();
                    continue;
                }
                out.append(raw.data() + at, character.length);
                before = character.decoded;
                at += character.length;
            }
            return out;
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
                declaration->RenameAttribute(kOldLevel, kNewLevel);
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
                    const String renamed = RenameLevelPaths(*raw);
                    if (renamed != *raw) {
                        element->SetRaw(attribute, renamed);
                        context.Report(element, Format("<{} {}>: the paths of the level game start at app", element->Name(), attribute));
                    }
                }
            }
        }

        constexpr StringView kSourcesElement = "sources";
        constexpr StringView kBindAttribute = "bind";
        constexpr StringView kCommandAttribute = "command";
        constexpr StringView kCommandSuffix = "Command";

        /// A command id, or with a trailing `.` a prefix of ids
        struct RenamedCommand {
            StringView from;
            StringView to;
        };

        constexpr Array<RenamedCommand, 6> kCommands{
            RenamedCommand{"view.game", "view.app"},    RenamedCommand{"gamePanel.", "appPanel."}, RenamedCommand{"game.play", "play.play"},
            RenamedCommand{"game.pause", "play.pause"}, RenamedCommand{"game.step", "play.step"},  RenamedCommand{"game.timeScale", "play.timeScale"},
        };

        Optional<String> RenamedCommandId(StringView id) {
            for (const RenamedCommand& command : kCommands) {
                if (command.from.ends_with(".") ? id.starts_with(command.from) : id == command.from) {
                    return Format("{}{}", command.to, id.substr(command.from.size()));
                }
            }
            return std::nullopt;
        }

        Optional<String> RenamedBind(StringView path) {
            if (path == kOldLevel) {
                return String(kNewLevel);
            }
            if (path.starts_with(kOldPath)) {
                return Format("{}{}", kNewPath, path.substr(kOldPath.size()));
            }
            return std::nullopt;
        }

        bool DeclaresSource(const XmlTextElement& root, StringView name) {
            const XmlTextElement* sources = root.Child(kSourcesElement);
            if (sources == nullptr) {
                return false;
            }
            const Vector<XmlTextElement*> declared = sources->Elements();
            return eastl::any_of(declared.begin(), declared.end(), [name](const XmlTextElement* source) { return StringView(source->Get(kNameAttribute).value_or(String{})) == name; });
        }

        void MigratePanelAsset(XmlTextElement& root, MigrationContext& context) {
            const bool ownSource = DeclaresSource(root, kOldLevel);
            for (XmlTextElement* element : root.Descendants()) {
                for (const String& attribute : element->AttributeNames()) {
                    const bool command = StringView(attribute) == kCommandAttribute || StringView(attribute).ends_with(kCommandSuffix);
                    if (!command && (ownSource || StringView(attribute) != kBindAttribute)) {
                        continue;
                    }
                    const String value = element->Get(attribute).value_or(String{});
                    const Optional<String> renamed = command ? RenamedCommandId(value) : RenamedBind(value);
                    if (renamed) {
                        element->Set(attribute, *renamed);
                        context.Report(element, Format("<{} {}>: {} is {}", element->Name(), attribute, value, *renamed));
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
        } else if (StringView(root.Name()) == kConfigRoot) {
            if (fileName == kGamesConfigFile) {
                MigrateAppsConfig(root, context);
            } else if (fileName == kApplicationConfigFile) {
                MigrateApplicationConfig(root, context);
            } else if (fileName == kGameWidgetsConfigFile) {
                context.Rename(kPlayWidgetsConfigFile);
            }
        }
    }

}  // namespace BECore::Migrate
