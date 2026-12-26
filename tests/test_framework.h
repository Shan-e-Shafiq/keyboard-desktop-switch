// SPDX-License-Identifier: MIT
//
// Minimal self-contained test harness. Keeps the project free of build-time downloads.
//
//   TEST(group, name) { EXPECT_EQ(a, b); ASSERT_TRUE(x); }
//
// Each test binary runs every registered test, or only those whose "group.name" contains the
// first command-line argument.
#pragma once

#include <cstdio>
#include <exception>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace kds_test {

struct TestCase {
    std::string name;
    std::function<void()> body;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failure_count() {
    static int failures = 0;
    return failures;
}

struct Registrar {
    Registrar(std::string name, std::function<void()> body) {
        registry().push_back({std::move(name), std::move(body)});
    }
};

struct AssertionAbort {};

template <typename T>
std::string describe(const T& value) {
    if constexpr (requires(std::ostream& os, const T& v) { os << v; }) {
        std::ostringstream out;
        out << value;
        return out.str();
    } else {
        return "<unprintable>";
    }
}

inline void report_failure(const char* file, int line, const std::string& message) {
    ++failure_count();
    std::fprintf(stderr, "    %s:%d: %s\n", file, line, message.c_str());
}

inline int run_all(int argc, char** argv) {
    const std::string_view filter = argc > 1 ? argv[1] : "";
    int run = 0;
    int failed_tests = 0;
    for (const TestCase& test : registry()) {
        if (!filter.empty() && test.name.find(filter) == std::string::npos) {
            continue;
        }
        ++run;
        const int before = failure_count();
        try {
            test.body();
        } catch (const AssertionAbort&) {
        } catch (const std::exception& e) {
            report_failure(__FILE__, __LINE__, std::string("unexpected exception: ") + e.what());
        } catch (...) {
            report_failure(__FILE__, __LINE__, "unexpected non-standard exception");
        }
        if (failure_count() != before) {
            ++failed_tests;
            std::fprintf(stderr, "[ FAIL ] %s\n", test.name.c_str());
        } else {
            std::printf("[  OK  ] %s\n", test.name.c_str());
        }
    }
    std::printf("\n%d test(s) run, %d failed\n", run, failed_tests);
    if (run == 0) {
        std::fprintf(stderr, "no tests matched filter '%.*s'\n", static_cast<int>(filter.size()), filter.data());
        return 1;
    }
    return failed_tests == 0 ? 0 : 1;
}

}  // namespace kds_test

#define KDS_TEST_CONCAT_INNER(a, b) a##b
#define KDS_TEST_CONCAT(a, b) KDS_TEST_CONCAT_INNER(a, b)

#define TEST(group, name)                                                                                  \
    static void KDS_TEST_CONCAT(test_body_, KDS_TEST_CONCAT(group, KDS_TEST_CONCAT(_, name)))();            \
    static const ::kds_test::Registrar KDS_TEST_CONCAT(test_registrar_,                                     \
                                                       KDS_TEST_CONCAT(group, KDS_TEST_CONCAT(_, name))){   \
        #group "." #name, &KDS_TEST_CONCAT(test_body_, KDS_TEST_CONCAT(group, KDS_TEST_CONCAT(_, name)))};  \
    static void KDS_TEST_CONCAT(test_body_, KDS_TEST_CONCAT(group, KDS_TEST_CONCAT(_, name)))()

#define KDS_CHECK_BINARY(op, a, b, fatal)                                                                   \
    do {                                                                                                     \
        const auto& kds_lhs_ = (a);                                                                          \
        const auto& kds_rhs_ = (b);                                                                          \
        if (!(kds_lhs_ op kds_rhs_)) {                                                                       \
            ::kds_test::report_failure(__FILE__, __LINE__,                                                   \
                                       std::string("expected ") + #a " " #op " " #b ", got " +               \
                                           ::kds_test::describe(kds_lhs_) + " vs " +                         \
                                           ::kds_test::describe(kds_rhs_));                                  \
            if (fatal) throw ::kds_test::AssertionAbort{};                                                   \
        }                                                                                                    \
    } while (false)

#define KDS_CHECK_BOOL(cond, expected, fatal)                                                               \
    do {                                                                                                     \
        if (static_cast<bool>(cond) != (expected)) {                                                         \
            ::kds_test::report_failure(__FILE__, __LINE__,                                                   \
                                       std::string("expected ") + #cond " to be " #expected);                \
            if (fatal) throw ::kds_test::AssertionAbort{};                                                   \
        }                                                                                                    \
    } while (false)

#define EXPECT_EQ(a, b) KDS_CHECK_BINARY(==, a, b, false)
#define EXPECT_NE(a, b) KDS_CHECK_BINARY(!=, a, b, false)
#define EXPECT_LT(a, b) KDS_CHECK_BINARY(<, a, b, false)
#define EXPECT_LE(a, b) KDS_CHECK_BINARY(<=, a, b, false)
#define EXPECT_GE(a, b) KDS_CHECK_BINARY(>=, a, b, false)
#define EXPECT_TRUE(c) KDS_CHECK_BOOL(c, true, false)
#define EXPECT_FALSE(c) KDS_CHECK_BOOL(c, false, false)
#define ASSERT_EQ(a, b) KDS_CHECK_BINARY(==, a, b, true)
#define ASSERT_TRUE(c) KDS_CHECK_BOOL(c, true, true)
#define ASSERT_FALSE(c) KDS_CHECK_BOOL(c, false, true)

#define KDS_TEST_MAIN()                                                                                     \
    int main(int argc, char** argv) { return ::kds_test::run_all(argc, argv); }
