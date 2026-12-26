// SPDX-License-Identifier: MIT
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "common/cli.h"
#include "common/logging.h"
#include "common/status.h"
#include "test_framework.h"

using namespace kds;

namespace {

CliParseResult parse(std::vector<std::string_view> args) {
    return parse_command_line(args);
}

// A log file path that does not exist yet; the file and its rotated copy are removed afterwards.
class TempLog {
public:
    explicit TempLog(const char* name) : path_(std::filesystem::temp_directory_path() / name) { remove(); }
    ~TempLog() { remove(); }
    TempLog(const TempLog&) = delete;
    TempLog& operator=(const TempLog&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const { return path_; }
    [[nodiscard]] std::filesystem::path rotated() const { return std::filesystem::path(path_) += ".1"; }

private:
    void remove() const {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
        std::filesystem::remove(rotated(), ec);
    }
    std::filesystem::path path_;
};

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

TEST(Cli, NoArgumentsShowsHelp) {
    const auto r = parse({});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->command == Command::Help);
}

TEST(Cli, Commands) {
    const std::vector<std::pair<std::string_view, Command>> cases{
        {"run", Command::Run},         {"start", Command::Start},         {"stop", Command::Stop},
        {"restart", Command::Restart}, {"reload", Command::Reload},       {"status", Command::Status},
        {"install", Command::Install}, {"uninstall", Command::Uninstall}, {"config", Command::Config},
        {"version", Command::Version}, {"--version", Command::Version},   {"help", Command::Help},
        {"-h", Command::Help},         {"windows-service", Command::WindowsService},
        {"windows-agent", Command::WindowsAgent},
    };
    for (const auto& [name, command] : cases) {
        const auto r = parse({name});
        ASSERT_TRUE(r.options.has_value());
        EXPECT_TRUE(r.options->command == command);
    }
}

TEST(Cli, UnknownCommandIsAnError) {
    const auto r = parse({"frobnicate"});
    EXPECT_FALSE(r.options.has_value());
    EXPECT_NE(r.error.find("frobnicate"), std::string::npos);
}

TEST(Cli, LogLevelOption) {
    auto r = parse({"run", "--log-level", "debug"});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->log_level == LogLevel::Debug);
    r = parse({"windows-agent", "--log-level=error"});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->log_level == LogLevel::Error);
    EXPECT_FALSE(parse({"run", "--log-level"}).options.has_value());
    EXPECT_FALSE(parse({"run", "--log-level", "loud"}).options.has_value());
    EXPECT_FALSE(parse({"status", "--log-level", "debug"}).options.has_value());
}

TEST(Cli, PurgeOnlyForUninstall) {
    const auto r = parse({"uninstall", "--purge"});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->purge);
    EXPECT_FALSE(parse({"stop", "--purge"}).options.has_value());
}

TEST(Cli, EventHandlesOnlyForWindowsAgent) {
    const auto r = parse({"windows-agent", "--stop-event", "1234", "--reload-event=5678"});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->stop_event == std::optional<std::uint64_t>(1234));
    EXPECT_TRUE(r.options->reload_event == std::optional<std::uint64_t>(5678));
    EXPECT_FALSE(parse({"run", "--stop-event", "1"}).options.has_value());
    for (const std::string_view bad : {"abc", "12abc", "12 ", "-1", "", "99999999999999999999"}) {
        EXPECT_FALSE(parse({"windows-agent", "--stop-event", bad}).options.has_value());
        EXPECT_FALSE(parse({"windows-agent", "--reload-event", bad}).options.has_value());
    }
    EXPECT_FALSE(parse({"windows-agent", "--stop-event"}).options.has_value());
}

TEST(Cli, DryRunOnlyForRun) {
    const auto r = parse({"run", "--dry-run"});
    ASSERT_TRUE(r.options.has_value());
    EXPECT_TRUE(r.options->dry_run);
    EXPECT_FALSE(parse({"start", "--dry-run"}).options.has_value());
}

TEST(Cli, UnexpectedArgument) {
    EXPECT_FALSE(parse({"status", "extra"}).options.has_value());
    EXPECT_FALSE(parse({"run", "--config", "x.toml"}).options.has_value());  // configuration is code
}

TEST(Cli, UsageMentionsEveryCommand) {
    const std::string usage = usage_text();
    for (const char* word : {"status", "start", "stop", "restart", "reload", "install", "uninstall", "config", "run",
                             "version"}) {
        EXPECT_NE(usage.find(word), std::string::npos);
    }
}

TEST(Status, DescribeShowsEverything) {
    AgentStatus s;
    s.pid = 4242;
    s.hook_active = true;
    s.started_at = 1'000'000;
    s.counters = {.remapped_keys = 17, .desktop_switches = 5, .injection_failures = 3};
    const std::string text = describe_status(s, s.started_at + 90061);
    for (const char* part : {"pid 4242", "up 1d 1h 1m", "hook:      active", "remapped:      17", "switches:   5",
                             "failures: 3"}) {
        EXPECT_NE(text.find(part), std::string::npos);
    }
    EXPECT_EQ(text.find("Dry run"), std::string::npos);
}

TEST(Status, DescribeInactiveHookAndDryRun) {
    AgentStatus s;
    s.dry_run = true;
    s.started_at = 1'000'000;
    const std::string text = describe_status(s, 999'000);  // clock set back: no negative uptime
    EXPECT_NE(text.find("NOT active"), std::string::npos);
    EXPECT_NE(text.find("Dry run"), std::string::npos);
    EXPECT_NE(text.find("up 0m"), std::string::npos);
}

TEST(Logging, ParsesLevels) {
    for (const LogLevel level : {LogLevel::Error, LogLevel::Warning, LogLevel::Info, LogLevel::Debug}) {
        EXPECT_TRUE(parse_log_level(to_string(level)) == level);
    }
    EXPECT_FALSE(parse_log_level("INFO").has_value());
}

TEST(Logging, FiltersByLevel) {
    const TempLog file("kds_common_tests_level.log");
    ASSERT_TRUE(log::logger().use_file(file.path()));
    log::logger().set_level(LogLevel::Warning);
    log::error("an error");
    log::warning("count ", 3);
    log::info("too detailed");
    log::logger().set_level(LogLevel::Info);
    log::info("two\nlines");
    // The log must be readable while the agent has it open.
    const std::string text = read(file.path());
    log::logger().use_stderr();
    EXPECT_NE(text.find("[error] an error\n"), std::string::npos);
    EXPECT_NE(text.find("[warning] count 3\n"), std::string::npos);
    EXPECT_EQ(text.find("too detailed"), std::string::npos);
    EXPECT_NE(text.find("[info] two lines\n"), std::string::npos);  // one record per line
}

TEST(Logging, RotatesAtTheLimit) {
    const TempLog file("kds_common_tests_rotate.log");
    log::Logger logger;
    ASSERT_TRUE(logger.use_file(file.path(), 200));
    logger.write(LogLevel::Info, std::string(200, 'a'));
    logger.write(LogLevel::Info, "second");
    EXPECT_NE(read(file.rotated()).find("aaa"), std::string::npos);
    const std::string current = read(file.path());
    EXPECT_EQ(current.find("aaa"), std::string::npos);
    EXPECT_NE(current.find("second"), std::string::npos);
    logger.write(LogLevel::Info, std::string(200, 'b'));  // replaces the older rotated file
    EXPECT_EQ(read(file.rotated()).find("aaa"), std::string::npos);
    logger.use_stderr();
}

TEST(Logging, UnwritablePathIsReported) {
    log::Logger logger;
    EXPECT_FALSE(logger.use_file(std::filesystem::temp_directory_path() / "kds_no_such_dir" / "x.log"));
}

KDS_TEST_MAIN()
