// Runs the area named on the command line, or all of them.

#include "tests/test.h"

#include <crtdbg.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace previewer::tests {

void run_core_tests();
void run_highlight_tests();
void run_document_tests();
void run_diagram_tests();
void run_picture_tests();
void run_program_tests();
void run_registration_tests();
void run_window_tests();
void run_random_tests();

namespace {

std::atomic<int> failures = 0;

struct Area {
    std::string_view name;
    void (*run)();
};

constexpr Area areas[]{
    {"core", run_core_tests},
    {"highlight", run_highlight_tests},
    {"document", run_document_tests},
    {"diagram", run_diagram_tests},
    {"picture", run_picture_tests},
    {"program", run_program_tests},
    {"registration", run_registration_tests},
    {"window", run_window_tests},
    {"random", run_random_tests},
};

[[nodiscard]] int run(std::string_view wanted)
{
    bool found = false;
    for (const Area& area : areas) {
        if (wanted.empty() || area.name == wanted) {
            found = true;
            try {
                area.run();
            } catch (const RequirementFailed&) {
                std::printf("The other tests of \"%s\" did not run\n", area.name.data());
            }
        }
    }
    if (!found) {
        std::printf("There are no such tests\n");
        return EXIT_FAILURE;
    }
    std::printf(failures == 0 ? "All tests passed\n" : "%d checks failed\n", failures.load());
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

}  // namespace

void report_failure(const char* file, int line, const char* condition)
{
    ++failures;
    std::printf("%s:%d: failed: %s\n", file, line, condition);
}

}  // namespace previewer::tests

int main(int argc, char** argv)
{
    // Assertions of the debug runtime must end the tests, not wait in a dialog.
    ::_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    for ([[maybe_unused]] const int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    return previewer::tests::run(argc > 1 ? argv[1] : "");
}
