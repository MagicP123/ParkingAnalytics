#include "parking/AppSettings.hpp"
#include "parking/Config.hpp"
#include "parking/Database.hpp"
#include "parking/HistoryImport.hpp"
#include "parking/ImageLoader.hpp"
#include "parking/Pipeline.hpp"
#include "parking/TimeUtils.hpp"

#include <filesystem>
#include <iostream>
#include <string>

namespace {

void printHelp() {
    std::cout << "ParkingAnalytics CLI (legacy batch pipeline, editor, history import)\n\n"
              << "Usage:\n"
              << "  parking_analytics_cli [config.yaml]\n"
              << "  parking_analytics_cli editor [config.yaml] [image]\n"
              << "  parking_analytics_cli import <occupancy.csv> [label] [app.yaml]\n\n"
              << "Commands:\n"
              << "  (no command)  Run batch processing with detector config/settings.yaml\n"
              << "  editor        Open the zone editor\n"
              << "  import        Import occupancy.csv into SQLite history (config/app.yaml)\n\n"
              << "Default config: config/settings.yaml\n"
              << "Editor keys: LMB, U, C, Enter, N, E, Tab, D, S, H, Esc\n";
}

int runImport(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: parking_analytics_cli import <occupancy.csv> [label] [app.yaml]\n";
        return 1;
    }
    const std::filesystem::path csvPath = std::filesystem::absolute(argv[2]);
    const std::string label = argc > 3 && std::string(argv[3]) != "-" ? std::string(argv[3]) : "";
    const std::filesystem::path appConfig =
        argc > 4 ? std::filesystem::path(argv[4]) : std::filesystem::path("config/app.yaml");

    const parking::AppSettings settings = parking::AppSettings::load(appConfig);
    parking::Database database(settings.databasePath);

    parking::ImportOptions options;
    options.csvPath = csvPath;
    const std::filesystem::path detections = csvPath.parent_path() / "detections.csv";
    if (std::filesystem::exists(detections)) {
        options.detectionsPath = detections;
    }
    options.label = label.empty() ? "Импорт: " + csvPath.parent_path().filename().u8string() : label;
    options.qualityNote = settings.quality.detectorNote;
    options.modelParamsJson = "{\"source\":\"occupancy.csv\"}";
    options.makeActive = true;

    const parking::ImportResult result = parking::importOccupancyCsv(database, settings, options);
    if (!result.ok) {
        std::cerr << "Import failed: " << result.error << std::endl;
        return 1;
    }
    std::cout << "Imported rows read: " << result.rowsRead << "\n"
              << "Frames imported: " << result.framesImported << "\n"
              << "Duplicates updated: " << result.duplicatesUpdated << "\n"
              << "Skipped: " << result.skipped << "\n"
              << "Detector version id: " << result.detectorVersionId << "\n"
              << "Batch id: " << result.batchId << "\n"
              << "Database: " << settings.databasePath.u8string() << std::endl;
    for (const auto& warning : result.warnings) {
        std::cout << "Warning: " << warning << std::endl;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 2 &&
            (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
            printHelp();
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "import") {
            return runImport(argc, argv);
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
