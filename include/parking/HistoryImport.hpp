#ifndef PARKING_HISTORY_IMPORT_HPP
#define PARKING_HISTORY_IMPORT_HPP

#include "parking/AppSettings.hpp"
#include "parking/Database.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace parking {

struct ImportOptions {
    std::filesystem::path csvPath;
    std::filesystem::path detectionsPath;
    std::filesystem::path modelPath;
    std::string label;
    std::string modelParamsJson;
    std::string qualityNote;
    bool makeActive = true;
};

struct ImportResult {
    bool ok = false;
    std::string error;
    int batchId = 0;
    int detectorVersionId = 0;
    int rowsRead = 0;
    int framesImported = 0;
    int duplicatesUpdated = 0;
    int skipped = 0;
    std::vector<std::string> warnings;
};

ImportResult importOccupancyCsv(Database& database, const AppSettings& settings,
                               const ImportOptions& options);

}  // namespace parking

#endif
