#include "FieldTextMerge.h"

#include <BECore/Config/StringXmlWriter.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        bool HaveSameShape(const pugi::xml_node& a, const pugi::xml_node& b) {
            pugi::xml_node left = a.first_child();
            pugi::xml_node right = b.first_child();
            for (; left && right; left = left.next_sibling(), right = right.next_sibling()) {
                if (left.type() != right.type() || StringView(left.name()) != right.name() || !HaveSameShape(left, right)) {
                    return false;
                }
            }
            return !left && !right;
        }

        void MergeNode(const pugi::xml_node& base, const pugi::xml_node& mine, pugi::xml_node theirs) {
            const auto differs = [&base](const pugi::xml_attribute& attribute) {
                const pugi::xml_attribute was = base.attribute(attribute.name());
                return !was || StringView(was.value()) != attribute.value();
            };
            // The members of a quaternion mixed from two turns are neither of them
            const bool whole = mine.attribute("x") && mine.attribute("w") && eastl::any_of(mine.attributes_begin(), mine.attributes_end(), differs);
            for (const pugi::xml_attribute attribute : mine.attributes()) {
                if (whole || differs(attribute)) {
                    pugi::xml_attribute held = theirs.attribute(attribute.name());
                    if (!held) {
                        held = theirs.append_attribute(attribute.name());
                    }
                    held.set_value(attribute.value());
                }
            }
            for (const pugi::xml_attribute attribute : base.attributes()) {
                if (!mine.attribute(attribute.name())) {
                    theirs.remove_attribute(attribute.name());
                }
            }
            if (StringView(base.value()) != mine.value()) {
                theirs.set_value(mine.value());
            }
            pugi::xml_node was = base.first_child();
            pugi::xml_node held = theirs.first_child();
            for (pugi::xml_node now = mine.first_child(); now; now = now.next_sibling(), was = was.next_sibling(), held = held.next_sibling()) {
                MergeNode(was, now, held);
            }
        }

        /// Both absent, or both there with one value
        bool IsSame(const pugi::xml_attribute& a, const pugi::xml_attribute& b) {
            return static_cast<bool>(a) == static_cast<bool>(b) && StringView(a.value()) == b.value();
        }

        void ReplaceDrawnNode(const pugi::xml_node& authored, const pugi::xml_node& drawn, pugi::xml_node text, const pugi::xml_node& now) {
            const auto isDrawn = [&](const pugi::xml_attribute& attribute) { return !IsSame(authored.attribute(attribute.name()), drawn.attribute(attribute.name())); };
            const auto isHeld = [&](const pugi::xml_attribute& attribute) { return IsSame(text.attribute(attribute.name()), drawn.attribute(attribute.name())); };
            const auto take = [&](const pugi::xml_attribute& attribute) {
                const pugi::xml_attribute value = now.attribute(attribute.name());
                if (!value) {
                    text.remove_attribute(attribute.name());
                    return;
                }
                pugi::xml_attribute held = text.attribute(attribute.name());
                if (!held) {
                    held = text.append_attribute(attribute.name());
                }
                held.set_value(value.value());
            };
            // The members of a quaternion mixed from two turns are neither of them
            if (drawn.attribute("x") && drawn.attribute("w")) {
                if (eastl::any_of(drawn.attributes_begin(), drawn.attributes_end(), isDrawn) && eastl::all_of(drawn.attributes_begin(), drawn.attributes_end(), isHeld)) {
                    eastl::for_each(drawn.attributes_begin(), drawn.attributes_end(), take);
                }
            } else {
                for (const pugi::xml_attribute attribute : drawn.attributes()) {
                    if (isDrawn(attribute) && isHeld(attribute)) {
                        take(attribute);
                    }
                }
                // And what a draw took away
                for (const pugi::xml_attribute attribute : authored.attributes()) {
                    if (!drawn.attribute(attribute.name()) && isHeld(attribute)) {
                        take(attribute);
                    }
                }
            }
            if (StringView(authored.value()) != drawn.value() && StringView(text.value()) == drawn.value()) {
                text.set_value(now.value());
            }
            pugi::xml_node was = authored.first_child();
            pugi::xml_node written = drawn.first_child();
            pugi::xml_node current = now.first_child();
            for (pugi::xml_node held = text.first_child(); held; held = held.next_sibling(), was = was.next_sibling(), written = written.next_sibling(), current = current.next_sibling()) {
                ReplaceDrawnNode(was, written, held, current);
            }
        }

        /// The form of XmlSerializer::SaveToString: the texts of fields are compared as strings
        String SaveText(const pugi::xml_document& document) {
            StringXmlWriter writer;
            document.save(writer, "  ");
            return eastl::move(writer.text);
        }

    }  // namespace

    String MergeFieldText(const String& base, const String& mine, const String& theirs) {
        pugi::xml_document was;
        pugi::xml_document now;
        pugi::xml_document held;
        was.load_buffer(base.data(), base.size());
        now.load_buffer(mine.data(), mine.size());
        held.load_buffer(theirs.data(), theirs.size());
        if (!HaveSameShape(was, now) || !HaveSameShape(now, held)) {
            return mine;
        }
        MergeNode(was, now, held);
        return SaveText(held);
    }

    String ReplaceDrawnParts(const String& authored, const String& drawn, const String& text, const String& now) {
        pugi::xml_document was;
        pugi::xml_document written;
        pugi::xml_document held;
        pugi::xml_document current;
        was.load_buffer(authored.data(), authored.size());
        written.load_buffer(drawn.data(), drawn.size());
        held.load_buffer(text.data(), text.size());
        current.load_buffer(now.data(), now.size());
        if (!HaveSameShape(was, written) || !HaveSameShape(written, held) || !HaveSameShape(held, current)) {
            return text == drawn ? now : text;
        }
        ReplaceDrawnNode(was, written, held, current);
        return SaveText(held);
    }

}  // namespace BECore
