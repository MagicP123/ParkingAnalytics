#include "parking/Pipeline.hpp"

#include "parking/Batch.hpp"

#include <iostream>
#include <utility>

namespace parking {

Pipeline::Pipeline(AppConfig config) : config_(std::move(config)) {
}

int Pipeline::run() {
    BatchOptions options;
    options.imagesDir = config_.imagesDir;
    options.outputDir = config_.outputDir;
    options.previewEnabled = config_.preview.enabled;
    options.previewEveryN = config_.preview.everyN;
    options.log = [](const std::string& message) { std::cout << message << std::endl; };

    const BatchResult result = BatchProcessor::run(config_, options);
    if (!result.success) {
        std::cerr << "Error: " << result.error << std::endl;
        return 1;
    }
    return 0;
}

}  // namespace parking
