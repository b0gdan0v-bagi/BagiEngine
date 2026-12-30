#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Format/Format.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * What a suite of the `doc_*` methods stands on. It holds no member: the service and the registries are the suite's, so the suite alone
     * sets the order they die in
     */
    class DocumentControlFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        virtual ControlService& Service() = 0;
        virtual EditorDocuments& Panels() = 0;

        /// Who the calls are posted as; none is the engine's own call
        virtual IntrusivePtr<ControlClient> Client() {
            return {};
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(Service(), 1, method, params, Client());
        }

        /// The raw `value` of the answer, or the code of the refusal
        String Value(StringView method, StringView params) {
            const ControlReply reply = Call(method, params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        /// `<id> <open> <dirty>` of every material row of `doc_list`
        Vector<String> Listed() {
            return ListedOfKind("material");
        }

        /// The same of the node file rows
        Vector<String> ListedNodes() {
            return ListedOfKind("nodeFile");
        }

        /// The same of the screen rows
        Vector<String> ListedScreens() {
            return ListedOfKind("uiDocument");
        }

        /// The ids of the rows of `editor_state` that are unsaved
        Vector<String> DirtyRows() {
            Vector<String> ids;
            for (const EditorDocumentState& row : Panels().Collect()) {
                if (row.dirty) {
                    ids.push_back(row.id);
                }
            }
            return ids;
        }

    private:
        Vector<String> ListedOfKind(StringView kind) {
            const ControlReply reply = Call("doc_list", Format(R"({{"kind":"{}"}})", kind));
            Vector<String> rows;
            for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                rows.push_back(Format("{} {} {}", StringOf(item, "id"), BoolOf(item, "open").value_or(false), BoolOf(item, "dirty").value_or(false)));
            }
            return rows;
        }
    };

}  // namespace BECore::Tests
