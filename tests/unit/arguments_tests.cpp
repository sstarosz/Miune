// Miune — tests for reading the command line (miune/core/arguments.hpp).

#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>

#include "miune/core/arguments.hpp"

using namespace miune;

namespace {

struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

const std::string seeHelp = ". Run ship --help to see the options.";

enum class Pace { fastest };
enum class Weather : std::uint8_t { calm, windy = 3, storm };

// A program's options, as an app keeps them: a plain struct.
struct Ship {
    bool headless = false;
    bool listScenarios = false;
    std::string scenario = "harbour";
    std::variant<double, Pace> speed = 1.0;
    std::optional<double> duration;
    int crew = 3;
    std::uint16_t port = 0;
    Weather weather = Weather::calm;
    std::optional<std::string> log;
    float drift_rate = 0.5f;
};

Arguments<Ship> arguments(Ship& s) {
    Arguments args(s, "ship", "Sails a ship.");
    args.describe(s.headless, "run without a window")
        .describe(s.listScenarios, "list the scenarios and stop")
        .describe(s.scenario, "NAME", "the scenario to run")
        .describe(s.speed, "simulated seconds per real second")
        .describe(s.duration, "SECONDS", "stop after this much ship time");
    return args;
}

void test_names() {
    using namespace detail::arguments;
    static_assert(fieldCount<Ship>() == 10);
    CHECK((fieldName<Ship, 0>() == "headless"));
    CHECK((fieldName<Ship, 1>() == "listScenarios"));
    CHECK((fieldName<Ship, 3>() == "speed"));
    CHECK((fieldName<Ship, 9>() == "drift_rate"));
    CHECK(optionName("listScenarios") == "list-scenarios");
    CHECK(optionName("drift_rate") == "drift-rate");
    CHECK(optionName("maxHTTPRetries") == "max-httpretries");
    const auto weather = enumerators<Weather>();
    CHECK(weather.size() == 3);
    CHECK(weather.size() == 3 && weather[1].first == "windy" &&
          weather[1].second == Weather::windy);
    CHECK(weather.size() == 3 && weather[2].first == "storm");
    std::printf("ok: names of fields and enumerators (%.*s, %.*s)\n",
                static_cast<int>(fieldName<Ship, 1>().size()),
                fieldName<Ship, 1>().data(),
                static_cast<int>(enumeratorName<Weather, 3>().size()),
                enumeratorName<Weather, 3>().data());
}

void test_nothing_given() {
    Ship s;
    const auto parsed = arguments(s).parse({});
    CHECK(parsed && *parsed == Parsed::Run);
    CHECK(!s.headless);
    CHECK(s.scenario == "harbour"); // the defaults stay
    CHECK(std::get<double>(s.speed) == 1.0);
    CHECK(!s.duration);
    CHECK(s.crew == 3);
    CHECK(s.weather == Weather::calm);
    std::printf("ok: nothing given\n");
}

void test_values() {
    Ship s;
    const auto parsed = arguments(s).parse({"--headless",
                                            "--list-scenarios",
                                            "--scenario",
                                            "reef",
                                            "--speed=2.5",
                                            "--duration",
                                            "30",
                                            "--crew",
                                            "-1",
                                            "--port",
                                            "8080",
                                            "--weather",
                                            "storm",
                                            "--log=ship.log",
                                            "--drift-rate",
                                            "0.25"});
    CHECK(parsed && *parsed == Parsed::Run);
    CHECK(s.headless);
    CHECK(s.listScenarios);
    CHECK(s.scenario == "reef");
    CHECK(std::get<double>(s.speed) == 2.5);
    CHECK(s.duration && *s.duration == 30.0);
    CHECK(s.crew == -1); // one dash is a value
    CHECK(s.port == 8080);
    CHECK(s.weather == Weather::storm);
    CHECK(s.log && *s.log == "ship.log");
    CHECK(s.drift_rate == 0.25f);

    CHECK(arguments(s).parse({"--speed", "fastest"}));
    CHECK(std::holds_alternative<Pace>(s.speed));
    std::printf("ok: values\n");
}

void test_value_forms() {
    Ship s;
    const Arguments args = arguments(s);
    CHECK(args.parse({"--scenario="}) && s.scenario.empty()); // given, but empty
    CHECK(args.parse({"--scenario=a=b"}) && s.scenario == "a=b");
    CHECK(args.parse({"--crew", "1", "--crew", "2"}) && s.crew == 2); // the last one wins
    CHECK(args.parse({"--headless", "--headless"}) && s.headless);
    std::printf("ok: value forms\n");
}

void test_argv() {
    Ship s;
    const char* argv[] = {"ship.exe", "--headless", "--crew", "4"};
    CHECK(arguments(s).parse(4, argv));
    CHECK(s.headless && s.crew == 4);
    CHECK(arguments(s).parse(1, argv)); // the program alone
    CHECK(arguments(s).parse(0, nullptr));
    std::printf("ok: argc and argv\n");
}

void test_help() {
    Ship s;
    const Arguments args = arguments(s);
    const auto parsed = args.parse({"--crew", "9", "--help"});
    CHECK(parsed && *parsed == Parsed::Help);
    CHECK(s.crew == 3); // with --help nothing is written
    CHECK(args.parse({"--x", "--help"}) == Parsed::Help);
    CHECK(args.parse({"--help=yes"}).error() == "--help takes no value" + seeHelp);
    std::printf("ok: --help\n");
}

void test_errors() {
    Ship s;
    const Arguments args = arguments(s);
    const auto error = [&](std::initializer_list<std::string_view> words) {
        const auto parsed = args.parse(words);
        return parsed ? std::string("(no error)") : parsed.error();
    };
    CHECK(error({"--x"}) == "Unknown option --x" + seeHelp);
    CHECK(error({"--"}) == "Unknown option --" + seeHelp);
    CHECK(error({"--listScenarios"}) == "Unknown option --listScenarios" + seeHelp);
    CHECK(error({"--crew"}) == "--crew needs a value (N)" + seeHelp);
    CHECK(error({"--scenario", "--headless"}) == "--scenario needs a value (NAME)" + seeHelp);
    CHECK(error({"--headless=yes"}) == "--headless takes no value" + seeHelp);
    CHECK(error({"--headless", "reef"}) == "Unexpected \"reef\"" + seeHelp);
    CHECK(error({"-h"}) == "Unexpected \"-h\"" + seeHelp);
    CHECK(error({"--speed", "fast"}) ==
          "--speed takes a number or \"fastest\", got \"fast\"" + seeHelp);
    CHECK(error({"--duration=1x"}) == "--duration takes a number, got \"1x\"" + seeHelp);
    CHECK(error({"--duration="}) == "--duration takes a number, got \"\"" + seeHelp);
    CHECK(error({"--crew", "2.5"}) == "--crew takes a whole number, got \"2.5\"" + seeHelp);
    CHECK(error({"--port", "-1"}) ==
          "--port takes a whole number of 0 or more, got \"-1\"" + seeHelp);
    CHECK(error({"--port", "70000"}) ==
          "--port takes a whole number of 0 or more, got \"70000\"" + seeHelp);
    CHECK(error({"--weather", "fog"}) ==
          "--weather takes \"calm\", \"windy\" or \"storm\", got \"fog\"" + seeHelp);
    std::printf("ok: errors\n");
}

void test_help_text() {
    Ship s;
    CHECK(arguments(s).help() ==
          "Usage: ship [options]\n"
          "\n"
          "Sails a ship.\n"
          "\n"
          "Options:\n"
          "  --headless                  run without a window\n"
          "  --list-scenarios            list the scenarios and stop\n"
          "  --scenario NAME             the scenario to run (default harbour)\n"
          "  --speed NUMBER|fastest      simulated seconds per real second (default 1)\n"
          "  --duration SECONDS          stop after this much ship time\n"
          "  --crew N                    (default 3)\n"
          "  --port N                    (default 0)\n"
          "  --weather calm|windy|storm  (default calm)\n"
          "  --log TEXT\n"
          "  --drift-rate NUMBER         (default 0.5)\n"
          "  --help                      print this help and stop\n");

    struct Nothing {};
    Nothing n;
    CHECK(Arguments(n, "tool").help() == "Usage: tool [options]\n"
                                         "\n"
                                         "Options:\n"
                                         "  --help  print this help and stop\n");
    std::printf("ok: help text\n");
}

void test_own_help_field() {
    struct Tool {
        bool help = false;
        int level = 1;
    };
    Tool t;
    Arguments args(t, "tool");
    args.describe(t.help, "show the options");
    CHECK(args.parse({"--help", "--level", "2"}) == Parsed::Run); // an ordinary flag
    CHECK(t.help && t.level == 2);
    CHECK(args.help() == "Usage: tool [options]\n"
                         "\n"
                         "Options:\n"
                         "  --help     show the options\n"
                         "  --level N  (default 1)\n");
    std::printf("ok: a field called help\n");
}

void test_describe_needs_a_field() {
    Ship s;
    int other = 0;
    bool thrown = false;
    try {
        arguments(s).describe(other, "not an option");
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    CHECK(thrown);
    std::printf("ok: describe needs a field\n");
}

} // namespace

int main() {
    test_names();
    test_nothing_given();
    test_values();
    test_value_forms();
    test_argv();
    test_help();
    test_errors();
    test_help_text();
    test_own_help_field();
    test_describe_needs_a_field();
    std::printf("Arguments tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
