#include "parking/Config.hpp"
#include "parking/ImageLoader.hpp"
#include "parking/Pipeline.hpp"
#include "parking/ZoneManager.hpp"

#include <filesystem>
#include <iostream>
#include <string>

namespace {

void printHelp() {
    std::cout << "Usage:\n"
              << "  parking_analytics [config.yaml]\n"
              << "  parking_analytics editor [config.yaml] [image]\n\n"
              << "Default config: config/settings.yaml\n"
              << "Editor keys: LMB, U, C, Enter, N, E, Tab, D, S, H, Esc\n";
}

}

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "--help") {
            printHelp();
            return 0;
        }

        const bool editorMode = argc >= 2 && std::string(argv[1]) == "editor";
        const int configArgument = editorMode ? 2 : 1;
        const std::filesystem::path configPath = argc > configArgument
                                                     ? std::filesystem::path(argv[configArgument])
                                                     : std::filesystem::path("config/settings.yaml");

        if (editorMode) {
            std::filesystem::path imagePath;
            if (argc > 3) {
                imagePath = argv[3];
            } else {
                const parking::AppConfig config = parking::Config::load(configPath);
                const auto images = parking::ImageLoader(config.imagesDir, 1).list();
                if (images.empty()) {
                    std::cerr << "No image found for editor in: " << config.imagesDir << std::endl;
                    return 1;
                }
                imagePath = images.front().path;
            }
            return parking::runZoneEditor(imagePath, configPath);
        }

        const parking::AppConfig config = parking::Config::load(configPath);
        parking::Pipeline pipeline(config);
        return pipeline.run();
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << std::endl;
        return 1;
    }
}
