#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <akriti/leave.hpp>

#include <cstdio>
#include <mutex>

namespace {
// Prints each test case's name to stderr, unbuffered, as it starts and when it ends, so that a run which
// crashes (an illegal instruction or access violation kills the process before doctest reports) still shows
// which case it was in.
struct ProgressListener : doctest::IReporter {
  explicit ProgressListener(const doctest::ContextOptions&) {}
  void report_query(const doctest::QueryData&) override {}
  void test_run_start() override {}
  void test_run_end(const doctest::TestRunStats&) override {}
  void test_case_start(const doctest::TestCaseData& tc) override {
    std::fprintf(stderr, "[start] %s (%s:%d)\n", tc.m_name, tc.m_file.c_str(), tc.m_line);
    std::fflush(stderr);
  }
  void test_case_reenter(const doctest::TestCaseData&) override {}
  void test_case_end(const doctest::CurrentTestCaseStats& st) override {
    std::fprintf(stderr, "[end]   %s\n", st.testCaseSuccess ? "ok" : "FAILED");
    std::fflush(stderr);
  }
  void test_case_exception(const doctest::TestCaseException&) override {}
  void subcase_start(const doctest::SubcaseSignature&) override {}
  void subcase_end() override {}
  void log_assert(const doctest::AssertData&) override {}
  void log_message(const doctest::MessageData&) override {}
  void test_case_skipped(const doctest::TestCaseData&) override {}
};
}  // namespace

DOCTEST_REGISTER_LISTENER("progress", 1, ProgressListener);

int main(int argc, char** argv) {
  // Unbuffered output: doctest's own report reaches the console even if a later case crashes the run.
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  doctest::Context ctx(argc, argv);
  ak::leave(ctx.run());
}
