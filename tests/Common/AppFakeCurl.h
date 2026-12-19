#pragma once

#include <BECore/File/File.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>

namespace BECore::Tests {

    /**
     * A shell script in @p folder that stands in for curl, so that no test reaches the network. It keeps the arguments and the config it
     * was given as the files `arguments` and `config` of the folder, then runs @p body, where `$config` and `$output` name the files of
     * `--config` and `--output`. POSIX only.
     */
    inline String MakeFakeCurl(const TestTempFolder& folder, StringView body) {
        const String script = folder.Write("curl", Format("#!/bin/sh\n"
                                                          "printf '%s\\n' \"$@\" > '{}'\n"
                                                          "while [ $# -gt 0 ]; do\n"
                                                          "  case \"$1\" in\n"
                                                          "    --config) config=\"$2\";;\n"
                                                          "    --output) output=\"$2\";;\n"
                                                          "  esac\n"
                                                          "  shift\n"
                                                          "done\n"
                                                          "cat \"$config\" > '{}'\n"
                                                          "{}\n",
                                                          folder.PathOf("arguments"), folder.PathOf("config"), body));
        const StringView runnable[] = {"/bin/chmod", "700", script};
        EXPECT_TRUE(RunSystemTool(runnable).has_value());
        return script;
    }

}  // namespace BECore::Tests
