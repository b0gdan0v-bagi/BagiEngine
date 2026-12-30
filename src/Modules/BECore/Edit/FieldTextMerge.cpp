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
        StringXmlWriter writer;
        // The form of XmlSerializer::SaveToString: the texts of fields are compared as strings
        held.save(writer, "  ");
        return eastl::move(writer.text);
    }

}  // namespace BECore
