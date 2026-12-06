#include "relinker/Relinker.h"
#include "diagnostics/StructuredLog.h"

#include <string>
#include <vector>

int main(int argc, char** argv)
{
    if (!anyps1_log_configure(argc, argv)) {
        char error[512];
        anyps1_log_configuration_error(error, sizeof(error));
        anyps1_log_record(
            "relinker", ANYPS1_LOG_ERROR, "invalid_logging_configuration",
            error, nullptr);
        return 2;
    }

    std::vector<std::string> arguments;
    for (int index = 1; index < argc;) {
        const int consumed =
            anyps1_log_consume_argument(argc, argv, index);
        if (consumed != 0) {
            index += consumed;
            continue;
        }
        arguments.emplace_back(argv[index]);
        ++index;
    }
    if (arguments.size() != 3 || arguments[0] != "--target") {
        std::string usage =
            "Usage: anyps1 [logging-options] --target "
            "linux|windows <extracted-game-root>\n";
        usage += anyps1_log_usage();
        anyps1_log_record(
            "relinker", ANYPS1_LOG_ERROR, "usage", usage.c_str(), nullptr);
        return 2;
    }
    anyps1::TargetPlatform target;
    if (arguments[1] == "linux") {
        target = anyps1::TargetPlatform::Linux;
    } else if (arguments[1] == "windows") {
        target = anyps1::TargetPlatform::Windows;
    } else {
        anyps1_log_record(
            "relinker", ANYPS1_LOG_ERROR, "invalid_target",
            "--target must be linux or windows", nullptr);
        anyps1_log_shutdown();
        return 2;
    }

    anyps1::RelinkOptions options;
    options.input = arguments[2];
    options.target = target;
    options.architecture = anyps1::TargetArchitecture::X64;
    try {
        if (!anyps1::relink(options)) {
            anyps1_log_shutdown();
            return 1;
        }
        const std::string message =
            "Native executable written to " + options.output;
        anyps1_log_record(
            "relinker", ANYPS1_LOG_INFO, "relink_complete",
            message.c_str(), nullptr);
        anyps1_log_shutdown();
        return 0;
    } catch (const anyps1::RelinkDiagnosticError& error) {
        const std::string report =
            anyps1::format_relink_diagnostic_json(error, options, true);
        anyps1_log_record(
            "relinker", ANYPS1_LOG_ERROR, "relink_failed",
            error.what(), report.c_str());
        anyps1_log_shutdown();
        return 1;
    } catch (const std::exception& error) {
        anyps1_log_record(
            "relinker", ANYPS1_LOG_ERROR, "unexpected_failure",
            error.what(), nullptr);
        anyps1_log_shutdown();
        return 1;
    }
}
