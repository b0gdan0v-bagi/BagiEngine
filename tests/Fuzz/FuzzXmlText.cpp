#include <BECore/Migrate/XmlTextDocument.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        using Migrate::XmlTextDocument;
        using Migrate::XmlTextElement;

        /// Everything a writer must escape
        constexpr StringView kNastyValue = "<&\"'>\r\n\t ]]>-->";
        constexpr StringView kAddedName = "fuzz-added";
        constexpr StringView kFragment = "<fuzz a=\"1\">\n<b><c/></b>\n</fuzz>";
        /// Attributes of one element that are edited: each edit searches them all
        constexpr size_t kMaxEditedAttributes = 4;

        /// Names, attributes and shape in document order, to compare a model with the parse of its text
        uint64_t DigestTree(XmlTextElement& root) {
            FuzzDigest digest;
            for (XmlTextElement* element : root.Descendants()) {
                digest.AddText(element->Name());
                digest.Add(element->Elements().size());
                for (const auto& [name, value] : element->Items()) {
                    digest.AddText(name);
                    digest.AddText(value);
                }
            }
            return digest.Value();
        }

        void SetSameValues(XmlTextElement& element) {
            const Vector<String> names = element.AttributeNames();
            for (size_t i = 0; i < names.size() && i < kMaxEditedAttributes; ++i) {
                const Optional<String> raw = element.GetRaw(names[i]);
                const Optional<String> value = element.Get(names[i]);
                FUZZ_CHECK(raw.has_value() && value.has_value());
                element.Set(names[i], *value);
                FUZZ_CHECK(element.GetRaw(names[i]) == raw);
            }
        }

        void EditAttributes(XmlTextElement& element) {
            const Vector<String> names = element.AttributeNames();
            for (size_t i = 0; i < names.size() && i < kMaxEditedAttributes; ++i) {
                if (i % 2 == 0) {
                    element.Set(names[i], kNastyValue);
                    FUZZ_CHECK(element.Get(names[i]) == String(kNastyValue));
                } else {
                    FUZZ_CHECK(element.Remove(names[i]));
                    FUZZ_CHECK(!element.Has(names[i]));
                }
            }
            element.Set(kAddedName, kNastyValue);
            FUZZ_CHECK(element.Get(kAddedName) == String(kNastyValue));
        }

        /// The only refusal a good fragment at a good position can meet is the depth limit
        void AddFragment(XmlTextElement& element, Optional<size_t> position, bool expand) {
            const size_t count = element.Elements().size();
            const auto added = element.AddChild(kFragment, position, expand);
            if (added) {
                FUZZ_CHECK((*added)->Parent() == &element);
                FUZZ_CHECK(element.Elements().size() == count + 1);
            } else {
                FUZZ_CHECK(added.error().message.find("nested deeper") != String::npos);
                FUZZ_CHECK(element.Elements().size() == count);
            }
        }

    }  // namespace

    /**
     * The input is the text of a file. It is refused with a place, or it is written back byte for byte, setting values to what they
     * are changes nothing, and after edits of every kind the text parses to the tree the model holds.
     */
    void FuzzXmlText(const uint8_t* data, size_t size) {
        const StringView text(reinterpret_cast<const char*>(data), size);
        auto parsed = XmlTextDocument::Parse(text);
        if (!parsed) {
            FUZZ_CHECK(!parsed.error().message.empty());
            FUZZ_CHECK(parsed.error().line >= 1 && parsed.error().column >= 1);
            return;
        }
        XmlTextDocument& document = **parsed;
        FUZZ_CHECK(StringView(document.ToText()) == text);

        const Vector<XmlTextElement*> all = document.Root().Descendants();
        XmlTextElement& first = *all.front();
        XmlTextElement& middle = *all[all.size() / 2];
        XmlTextElement& last = *all.back();
        SetSameValues(first);
        SetSameValues(middle);
        SetSameValues(last);
        FUZZ_CHECK(StringView(document.ToText()) == text);

        EditAttributes(last);
        last.Rename("fuzz-renamed");
        AddFragment(last, std::nullopt, true);
        AddFragment(middle, size_t{0}, false);
        AddFragment(middle, std::nullopt, true);
        if (XmlTextElement* parent = last.Parent(); parent != nullptr) {
            FUZZ_CHECK(parent->RemoveChild(last));
            AddFragment(*parent, parent->Elements().size() / 2, true);
        }
        // By the length, so that half of the inputs keep what stands below the middle
        if (size % 2 == 0) {
            const String fragments[] = {String(kFragment), String("<d/>")};
            const Span<const String> chosen = size % 4 == 0 ? Span<const String>{} : Span<const String>{fragments};
            if (const auto replaced = middle.ReplaceChildren(chosen); !replaced) {
                FUZZ_CHECK(replaced.error().message.find("nested deeper") != String::npos);
            }
        }
        EditAttributes(first);
        AddFragment(first, std::nullopt, true);

        const String edited = document.ToText();
        auto again = XmlTextDocument::Parse(edited);
        FUZZ_CHECK(again.has_value());
        FUZZ_CHECK((*again)->ToText() == edited);
        FUZZ_CHECK(DigestTree((*again)->Root()) == DigestTree(document.Root()));
    }

}  // namespace BECore::Fuzz
