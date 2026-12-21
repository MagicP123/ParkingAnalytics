#include "parking/Sha256.hpp"

#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace parking {
namespace {

std::string toHex(const unsigned char* bytes, std::size_t size) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.resize(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out[i * 2] = digits[(bytes[i] >> 4) & 0x0F];
        out[i * 2 + 1] = digits[bytes[i] & 0x0F];
    }
    for (char& c : out) {
        if (c >= 'a' && c <= 'f') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return out;
}

#ifdef _WIN32
class AlgorithmHandle {
public:
    AlgorithmHandle() {
        const NTSTATUS status = BCryptOpenAlgorithmProvider(&handle_, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        if (status < 0) {
            throw std::runtime_error("BCryptOpenAlgorithmProvider(SHA-256) failed: " +
                                     std::to_string(static_cast<long>(status)));
        }
    }
    ~AlgorithmHandle() {
        if (handle_ != nullptr) {
            BCryptCloseAlgorithmProvider(handle_, 0);
        }
    }
    BCRYPT_ALG_HANDLE get() const { return handle_; }

private:
    BCRYPT_ALG_HANDLE handle_ = nullptr;
};

class HashHandle {
public:
    explicit HashHandle(BCRYPT_ALG_HANDLE algorithm) {
        const NTSTATUS status = BCryptCreateHash(algorithm, &handle_, nullptr, 0, nullptr, 0, 0);
        if (status < 0) {
            throw std::runtime_error("BCryptCreateHash failed: " +
                                     std::to_string(static_cast<long>(status)));
        }
    }
    ~HashHandle() {
        if (handle_ != nullptr) {
            BCryptDestroyHash(handle_);
        }
    }
    BCRYPT_HASH_HANDLE get() const { return handle_; }

private:
    BCRYPT_HASH_HANDLE handle_ = nullptr;
};

std::string finishHash(BCRYPT_ALG_HANDLE algorithm, BCRYPT_HASH_HANDLE hash) {
    DWORD hashLength = 0;
    DWORD resultLength = 0;
    const NTSTATUS propertyStatus = BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                                                       reinterpret_cast<PUCHAR>(&hashLength),
                                                       sizeof(hashLength), &resultLength, 0);
    if (propertyStatus < 0 || hashLength == 0) {
        throw std::runtime_error("BCryptGetProperty(BCRYPT_HASH_LENGTH) failed");
    }
    std::vector<unsigned char> digest(hashLength, 0);
    const NTSTATUS finishStatus = BCryptFinishHash(hash, digest.data(), hashLength, 0);
    if (finishStatus < 0) {
        throw std::runtime_error("BCryptFinishHash failed: " +
                                 std::to_string(static_cast<long>(finishStatus)));
    }
    return toHex(digest.data(), digest.size());
}
#endif

}  // namespace

std::string sha256Bytes(const std::string& data) {
#ifdef _WIN32
    AlgorithmHandle algorithm;
    HashHandle hash(algorithm.get());
    const NTSTATUS status = BCryptHashData(hash.get(),
                                            reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                                            static_cast<ULONG>(data.size()), 0);
    if (status < 0) {
        throw std::runtime_error("BCryptHashData failed");
    }
    return finishHash(algorithm.get(), hash.get());
#else
    (void)data;
    throw std::runtime_error("SHA-256 is implemented for Windows only");
#endif
}

std::string sha256File(const std::filesystem::path& path) {
#ifdef _WIN32
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open file for SHA-256: " + path.u8string());
    }
    AlgorithmHandle algorithm;
    HashHandle hash(algorithm.get());
    std::vector<char> buffer(64 * 1024);
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            const NTSTATUS status =
                BCryptHashData(hash.get(), reinterpret_cast<PUCHAR>(buffer.data()),
                               static_cast<ULONG>(count), 0);
            if (status < 0) {
                throw std::runtime_error("BCryptHashData failed while reading " + path.u8string());
            }
        }
    }
    if (!input.eof()) {
        throw std::runtime_error("Error while reading " + path.u8string());
    }
    return finishHash(algorithm.get(), hash.get());
#else
    (void)path;
    throw std::runtime_error("SHA-256 is implemented for Windows only");
#endif
}

std::string detectorVersionSha(const std::string& modelSha256, const std::string& paramsJson) {
    return sha256Bytes(modelSha256 + "|" + paramsJson);
}

}  // namespace parking
