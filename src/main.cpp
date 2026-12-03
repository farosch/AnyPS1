#include "relinker/Relinker.h"

#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    const bool analyze =
        argc == 5 && std::string(argv[1]) == "--analyze" &&
        std::string(argv[2]) == "--target";
    if ((!analyze && argc != 4) ||
        (!analyze && std::string(argv[1]) != "--target")) {
        std::cerr
            << "Usage:\n"
            << "  anyps1 --target linux <extracted-game-root>\n"
            << "  anyps1 --target windows <extracted-game-root>\n"
            << "  anyps1 --analyze --target <linux|windows> "
               "<extracted-game-root>\n";
        return 2;
    }
    {
        anyps1::TargetPlatform target;
        const std::string target_name = argv[analyze ? 3 : 2];
        if (target_name == "linux") {
            target = anyps1::TargetPlatform::Linux;
        } else if (target_name == "windows") {
            target = anyps1::TargetPlatform::Windows;
        } else {
            std::cerr << "Error: --target must be linux or windows\n";
            return 2;
        }

        if (analyze) {
            try {
                std::cout << anyps1::format_project_compatibility_report(
                    argv[4], target) << '\n';
                return 0;
            } catch (const std::exception& error) {
                std::cerr << "Error: " << error.what() << "\n";
                return 1;
            }
        }
        anyps1::RelinkOptions options;
        options.input = argv[3];
        options.target = target;
        options.architecture = anyps1::TargetArchitecture::X64;
        try {
            if (!anyps1::relink(options)) {
                return 1;
            }
            std::cout << "Native executable written to " << options.output << "\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "Error: " << error.what() << "\n";
            return 1;
        }
    }
}
