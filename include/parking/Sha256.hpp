#ifndef PARKING_SHA256_HPP
#define PARKING_SHA256_HPP

#include <filesystem>
#include <string>

namespace parking {

std::string sha256Bytes(const std::string& data);
std::string sha256File(const std::filesystem::path& path);
// Stable fingerprint of a detector version: the same model file with different
// detection parameters must be stored as a separate version.
std::string detectorVersionSha(const std::string& modelSha256, const std::string& paramsJson);

}  // namespace parking

#endif
