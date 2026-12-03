#include "relinker/Relinker.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv)
{
    try {
        if (argc != 2) {
            throw std::runtime_error("expected game package path");
        }
        const anyps1::RelinkProject project =
            anyps1::inspect_relink_project(argv[1]);
        if (project.discs.size() != 2u ||
            project.boot_disc != 2u ||
            project.discs[0].number != 1u ||
            project.discs[1].number != 2u ||
            project.discs[0].boot_executable.filename() !=
                "SCUS_000.01" ||
            project.discs[1].boot_executable.filename() !=
                "SCUS_000.02" ||
            anyps1::resolve_relink_input(argv[1]) !=
                project.discs[1].boot_executable) {
            throw std::runtime_error(
                "multi-disc project executables were not kept independent");
        }
        const std::string report =
            anyps1::format_project_compatibility_report(
                argv[1], anyps1::TargetPlatform::Linux);
        if (report.find("\"bootDisc\":2") == std::string::npos ||
            report.find("\"number\":1") == std::string::npos ||
            report.find("\"number\":2") == std::string::npos ||
            report.find("\"schemaVersion\":1") == std::string::npos ||
            report.find("\"error\"") != std::string::npos) {
            throw std::runtime_error(
                "multi-disc compatibility report is incomplete");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
