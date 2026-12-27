"""A JUnit file in the form `ctest --output-junit` writes (cut from a real run): a passing shard with `OK` lines and a skipped
case, a failing shard with a `FAILED` case and its summary, a crashing shard, a skipped smoke entry and a per-case entry."""

PASSING_SHARD = """Note: This is test shard 1 of 16.
[==========] Running 3 tests from 2 test suites.
[----------] 1 test from AlphaTest
[ RUN      ] AlphaTest.Works
[       OK ] AlphaTest.Works (12 ms)
[----------] 1 test from AlphaTest (12 ms total)

[----------] 2 tests from BetaTest/0, where GetParam() = 3
[ RUN      ] BetaTest/0.Parameterised/1
[       OK ] BetaTest/0.Parameterised/1, where GetParam() = (1, 2) (7 ms)
[ RUN      ] BetaTest.Allocates
../../tests/Common/AllocCheck.h:24: Skipped

[  SKIPPED ] BetaTest.Allocates (3 ms)
[==========] 3 tests from 2 test suites ran. (30 ms total)
[  PASSED  ] 2 tests.
[  SKIPPED ] 1 test, listed below:
[  SKIPPED ] BetaTest.Allocates
"""

FAILING_SHARD = """[==========] Running 2 tests from 1 test suite.
[ RUN      ] GammaTest.Fine
[       OK ] GammaTest.Fine (1 ms)
[ RUN      ] GammaTest.Breaks
../../tests/GammaTest.cpp:40: Failure
Expected equality of these values: a < b
[  FAILED  ] GammaTest.Breaks (5 ms)
[==========] 2 tests from 1 test suite ran. (6 ms total)
[  PASSED  ] 1 test.
[  FAILED  ] 1 test, listed below:
[  FAILED  ] GammaTest.Breaks

 1 FAILED TEST
"""

CRASHING_SHARD = """[==========] Running 2 tests from 1 test suite.
[ RUN      ] DeltaTest.Fine
[       OK ] DeltaTest.Fine (2 ms)
[ RUN      ] DeltaTest.Crashes
"""


# A shard that announced more cases than it started: the second one hung or crashed
STOPPED_SHARD = """[==========] Running 5 tests from 1 test suite.
[ RUN      ] EpsilonTest.Fine
[       OK ] EpsilonTest.Fine (2 ms)
[ RUN      ] EpsilonTest.Stops
"""


def testcase(name, seconds, status="run", body="", output=""):
    out = f"<system-out>{output}</system-out>" if output else ""
    return f'\t<testcase name="{name}" classname="{name}" time="{seconds}" status="{status}">{body}{out}</testcase>\n'


def escape(text):
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


JUNIT = (
    '<?xml version="1.0" encoding="UTF-8"?>\n<testsuite name="(empty)" tests="6">\n'
    + testcase("AlphaTests.Shard0", 1.5, output=escape(PASSING_SHARD))
    + testcase("AlphaTests.Shard1", 2.0, "fail", '<failure message="Failed"/>', escape(FAILING_SHARD))
    + testcase("AlphaTests.Shard2", 9.0, "fail", '<failure message="Failed"/>', escape(CRASHING_SHARD))
    + testcase("AlphaControlSmoke", 0.25, "notrun", '<skipped message="Skipped"/>')
    + testcase("AlphaScenario.Open", 0.5)
    + testcase("AlphaTests.Shard3", 0.1, output="")
    + "</testsuite>\n"
)

STOPPED_JUNIT = (
    '<?xml version="1.0" encoding="UTF-8"?>\n<testsuite name="(empty)" tests="3">\n'
    + testcase("AlphaTests.Shard0", 600.0, "fail", '<failure message="Timeout"/>', escape(STOPPED_SHARD))
    + testcase("AlphaTests.Shard1", 1.5, "fail", '<failure message="SEGFAULT"/>', escape(STOPPED_SHARD))
    + testcase("AlphaSmoke", 2.0, "fail", '<failure message="Subprocess aborted"/>')
    + "</testsuite>\n"
)
