#include "parking/VehicleDetector.hpp"

#ifdef _WIN32
#include <windows.h>
#undef _Check_return_
#undef _In_reads_
#undef _In_reads_opt_
#undef _Inout_updates_
#undef _Out_writes_
#undef _Out_writes_opt_
#undef _Inout_updates_all_
#undef _Out_writes_bytes_all_
#undef _Out_writes_all_
#undef _Success_
#undef _Outptr_result_buffer_maybenull_
#endif

#include <onnxruntime_c_api.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace parking {
namespace {

using GetApiBaseFunction = const OrtApiBase*(ORT_API_CALL*)();

void checkStatus(const OrtApi* api, OrtStatus* status, const std::string& action) {
    if (status == nullptr) {
        return;
    }
    const std::string message = api->GetErrorMessage(status);
    api->ReleaseStatus(status);
    throw std::runtime_error(action + ": " + message);
}

std::string dimensionsToString(const std::vector<int64_t>& dimensions) {
    std::string result = "[";
    for (std::size_t i = 0; i < dimensions.size(); ++i) {
        if (i > 0) {
            result += ",";
        }
        result += std::to_string(dimensions[i]);
    }
    result += "]";
    return result;
}

float intersectionOverUnion(const cv::Rect& a, const cv::Rect& b) {
    const cv::Rect intersection = a & b;
    if (intersection.empty()) {
        return 0.0f;
    }
    const float areaA = static_cast<float>(a.width) * static_cast<float>(a.height);
    const float areaB = static_cast<float>(b.width) * static_cast<float>(b.height);
    const float areaIntersection = static_cast<float>(intersection.width) * static_cast<float>(intersection.height);
    const float areaUnion = areaA + areaB - areaIntersection;
    return areaUnion > 0.0f ? areaIntersection / areaUnion : 0.0f;
}

bool isSameObject(const Detection& a, const Detection& b, double mergeIou) {
    if (a.classId != b.classId) {
        return false;
    }

    const cv::Rect intersection = a.box & b.box;
    if (intersection.empty()) {
        return false;
    }

    const float areaA = static_cast<float>(a.box.area());
    const float areaB = static_cast<float>(b.box.area());
    const float areaIntersection = static_cast<float>(intersection.area());
    const float unionArea = areaA + areaB - areaIntersection;
    const float iou = unionArea > 0.0f ? areaIntersection / unionArea : 0.0f;
    const float containment = areaIntersection / std::min(areaA, areaB);
    if (std::max(iou, containment) < static_cast<float>(mergeIou)) {
        return false;
    }

    const cv::Point2f centerA(static_cast<float>(a.box.x) + a.box.width / 2.0f,
                              static_cast<float>(a.box.y) + a.box.height / 2.0f);
    const cv::Point2f centerB(static_cast<float>(b.box.x) + b.box.width / 2.0f,
                              static_cast<float>(b.box.y) + b.box.height / 2.0f);
    const float distance = std::hypot(centerA.x - centerB.x, centerA.y - centerB.y);
    const float maxSide = std::max({static_cast<float>(a.box.width), static_cast<float>(a.box.height),
                                    static_cast<float>(b.box.width), static_cast<float>(b.box.height)});
    if (distance > 0.35f * maxSide) {
        return false;
    }

    const float widthRatio = static_cast<float>(std::max(a.box.width, b.box.width)) /
                             static_cast<float>(std::max(1, std::min(a.box.width, b.box.width)));
    const float heightRatio = static_cast<float>(std::max(a.box.height, b.box.height)) /
                              static_cast<float>(std::max(1, std::min(a.box.height, b.box.height)));
    return std::max(widthRatio, heightRatio) <= 2.0f;
}

bool nmsCanSuppress(const Detection& a, const Detection& b) {
    if (a.classId != b.classId) {
        return false;
    }

    const cv::Point2f centerA(static_cast<float>(a.box.x) + a.box.width / 2.0f,
                              static_cast<float>(a.box.y) + a.box.height / 2.0f);
    const cv::Point2f centerB(static_cast<float>(b.box.x) + b.box.width / 2.0f,
                              static_cast<float>(b.box.y) + b.box.height / 2.0f);
    const float distance = std::hypot(centerA.x - centerB.x, centerA.y - centerB.y);
    const float maxSide = std::max({static_cast<float>(a.box.width), static_cast<float>(a.box.height),
                                    static_cast<float>(b.box.width), static_cast<float>(b.box.height)});
    return distance <= 0.50f * maxSide;
}

std::vector<int64_t> tensorDimensions(const OrtApi* api, const OrtTensorTypeAndShapeInfo* info) {
    std::size_t count = 0;
    checkStatus(api, api->GetDimensionsCount(info, &count), "GetDimensionsCount");
    std::vector<int64_t> dimensions(count);
    if (count > 0) {
        checkStatus(api, api->GetDimensions(info, dimensions.data(), count), "GetDimensions");
    }
    return dimensions;
}

std::string tensorName(const OrtApi* api, const OrtSession* session, std::size_t index, bool input) {
    OrtAllocator* allocator = nullptr;
    checkStatus(api, api->GetAllocatorWithDefaultOptions(&allocator), "GetAllocatorWithDefaultOptions");

    char* name = nullptr;
    OrtStatus* status = input ? api->SessionGetInputName(session, index, allocator, &name)
                              : api->SessionGetOutputName(session, index, allocator, &name);
    checkStatus(api, status, input ? "SessionGetInputName" : "SessionGetOutputName");

    const std::string result(name);
    allocator->Free(allocator, name);
    return result;
}

std::vector<int64_t> sessionTensorDimensions(const OrtApi* api, const OrtSession* session,
                                             std::size_t index, bool input) {
    OrtTypeInfo* typeInfo = nullptr;
    OrtStatus* status = input ? api->SessionGetInputTypeInfo(session, index, &typeInfo)
                              : api->SessionGetOutputTypeInfo(session, index, &typeInfo);
    checkStatus(api, status, input ? "SessionGetInputTypeInfo" : "SessionGetOutputTypeInfo");

    const OrtTensorTypeAndShapeInfo* tensorInfo = nullptr;
    checkStatus(api, api->CastTypeInfoToTensorInfo(typeInfo, &tensorInfo), "CastTypeInfoToTensorInfo");
    const std::vector<int64_t> dimensions = tensorDimensions(api, tensorInfo);
    api->ReleaseTypeInfo(typeInfo);
    return dimensions;
}

}

std::string className(int classId) {
    switch (classId) {
        case 2: return "car";
        case 3: return "motorcycle";
        case 5: return "bus";
        case 7: return "truck";
        default: return "class_" + std::to_string(classId);
    }
}

LetterboxParams computeLetterbox(const cv::Size& sourceSize, int inputSize) {
    LetterboxParams params;
    params.scale = std::min(static_cast<float>(inputSize) / static_cast<float>(sourceSize.width),
                            static_cast<float>(inputSize) / static_cast<float>(sourceSize.height));
    params.resized = cv::Size(std::max(1, cvRound(sourceSize.width * params.scale)),
                              std::max(1, cvRound(sourceSize.height * params.scale)));
    params.padX = (inputSize - params.resized.width) / 2;
    params.padY = (inputSize - params.resized.height) / 2;
    return params;
}

cv::Point2f mapInputPointToSource(const cv::Point2f& point, const LetterboxParams& params) {
    return cv::Point2f((point.x - static_cast<float>(params.padX)) / params.scale,
                       (point.y - static_cast<float>(params.padY)) / params.scale);
}

std::vector<int> tileAxis(int size, int count, double overlap, int& tileSize) {
    count = std::max(1, count);
    overlap = std::clamp(overlap, 0.0, 0.75);

    if (count == 1 || size <= 1) {
        tileSize = size;
        return {0};
    }

    const double denominator = static_cast<double>(count) - overlap * static_cast<double>(count - 1);
    tileSize = std::min(size, std::max(1, cvRound(static_cast<double>(size) / denominator)));
    if (tileSize >= size) {
        tileSize = size - 1;
    }

    const int step = std::max(1, cvRound(static_cast<double>(tileSize) * (1.0 - overlap)));
    const int lastStart = size - tileSize;
    std::vector<int> starts;
    starts.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        starts.push_back(std::min(lastStart, cvRound(static_cast<double>(index) * step)));
    }
    return starts;
}

std::vector<cv::Rect> makeTiles(const cv::Size& imageSize, int rows, int cols, double overlap) {
    int tileHeight = 0;
    int tileWidth = 0;
    const std::vector<int> ys = tileAxis(imageSize.height, rows, overlap, tileHeight);
    const std::vector<int> xs = tileAxis(imageSize.width, cols, overlap, tileWidth);

    std::vector<cv::Rect> tiles;
    tiles.reserve(ys.size() * xs.size());
    for (const int y : ys) {
        for (const int x : xs) {
            tiles.emplace_back(x, y, tileWidth, tileHeight);
        }
    }
    return tiles;
}

std::vector<Detection> mergeDetections(const std::vector<Detection>& detections, double mergeIou) {
    std::vector<Detection> sorted = detections;
    std::sort(sorted.begin(), sorted.end(), [](const Detection& a, const Detection& b) {
        return a.confidence > b.confidence;
    });

    std::vector<Detection> result;
    for (const auto& detection : sorted) {
        bool duplicate = false;
        for (const auto& kept : result) {
            if (isSameObject(kept, detection, mergeIou)) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            result.push_back(detection);
        }
    }
    std::sort(result.begin(), result.end(), [](const Detection& a, const Detection& b) {
        if (a.box.y != b.box.y) {
            return a.box.y < b.box.y;
        }
        return a.box.x < b.box.x;
    });
    return result;
}

struct VehicleDetector::Impl {
    explicit Impl(const DetectorSettings& settingsValue) : settings(settingsValue) {
        if (!std::filesystem::exists(settings.modelPath)) {
            throw std::runtime_error("ONNX model not found: " + settings.modelPath.string());
        }
        if (settings.mode != "whole" && settings.mode != "tiling") {
            throw std::runtime_error("Detector mode must be whole or tiling");
        }

#ifdef _WIN32
        library = LoadLibraryW(L"onnxruntime.dll");
        if (library == nullptr) {
            throw std::runtime_error("Cannot load onnxruntime.dll. Put it next to parking_analytics.exe.");
        }
        GetApiBaseFunction getApiBase = nullptr;
        FARPROC apiProcedure = GetProcAddress(library, "OrtGetApiBase");
        std::memcpy(&getApiBase, &apiProcedure, sizeof(getApiBase));
        if (getApiBase == nullptr) {
            FreeLibrary(library);
            library = nullptr;
            throw std::runtime_error("onnxruntime.dll does not export OrtGetApiBase");
        }
        const OrtApiBase* base = getApiBase();
        api = base->GetApi(ORT_API_VERSION);
        if (api == nullptr) {
            FreeLibrary(library);
            library = nullptr;
            throw std::runtime_error("ONNX Runtime version is incompatible with the C API header");
        }
        version = base->GetVersionString() != nullptr ? base->GetVersionString() : "unknown";
#else
        throw std::runtime_error("Windows build is required for ONNX Runtime dynamic loading");
#endif

        checkStatus(api, api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "ParkingAnalytics", &env), "CreateEnv");
        checkStatus(api, api->CreateSessionOptions(&options), "CreateSessionOptions");
        checkStatus(api, api->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_EXTENDED),
                    "SetSessionGraphOptimizationLevel");
        checkStatus(api, api->SetIntraOpNumThreads(options, 0), "SetIntraOpNumThreads");

        std::wstring modelPath = settings.modelPath.wstring();
        checkStatus(api, api->CreateSession(env, modelPath.c_str(), options, &session), "CreateSession");

        std::size_t inputCount = 0;
        std::size_t outputCount = 0;
        checkStatus(api, api->SessionGetInputCount(session, &inputCount), "SessionGetInputCount");
        checkStatus(api, api->SessionGetOutputCount(session, &outputCount), "SessionGetOutputCount");
        if (inputCount != 1 || outputCount != 1) {
            throw std::runtime_error("Expected exactly one input and one output tensor in the ONNX model");
        }

        inputName = tensorName(api, session, 0, true);
        outputName = tensorName(api, session, 0, false);
        inputDimensions = sessionTensorDimensions(api, session, 0, true);
        outputDimensions = sessionTensorDimensions(api, session, 0, false);

        if (inputDimensions.size() != 4 || inputDimensions[1] != 3) {
            throw std::runtime_error("Expected YOLO input shape [1,3,H,W], got " +
                                     dimensionsToString(inputDimensions));
        }
        if (outputDimensions.size() != 3 || outputDimensions[0] != 1) {
            throw std::runtime_error("Expected YOLO output shape [1,N,C] or [1,C,N], got " +
                                     dimensionsToString(outputDimensions));
        }

        const int modelSize = static_cast<int>(std::min(inputDimensions[2], inputDimensions[3]));
        if (inputDimensions[2] > 0 && inputDimensions[3] > 0 && inputDimensions[2] != inputDimensions[3]) {
            throw std::runtime_error("Only square YOLO input tensors are supported");
        }
        if (modelSize > 0) {
            inputSize = modelSize;
            if (inputSize != settings.imgsz) {
                std::cerr << "Warning: model input is " << inputSize << ", config imgsz=" << settings.imgsz
                          << "; using " << inputSize << ". Re-export ONNX with the required size to change it.\n";
            }
        } else {
            inputSize = settings.imgsz;
        }

        if (outputDimensions[1] < 84 && outputDimensions[2] < 84) {
            throw std::runtime_error("Unexpected YOLO output tensor size: " + dimensionsToString(outputDimensions));
        }
    }

    ~Impl() {
        if (api != nullptr) {
            if (session != nullptr) {
                api->ReleaseSession(session);
            }
            if (options != nullptr) {
                api->ReleaseSessionOptions(options);
            }
            if (env != nullptr) {
                api->ReleaseEnv(env);
            }
        }
#ifdef _WIN32
        if (library != nullptr) {
            FreeLibrary(library);
        }
#endif
    }

    std::vector<Detection> detectWhole(const cv::Mat& image) {
        cv::Mat source;
        if (image.channels() == 1) {
            cv::cvtColor(image, source, cv::COLOR_GRAY2BGR);
        } else if (image.channels() == 4) {
            cv::cvtColor(image, source, cv::COLOR_BGRA2BGR);
        } else {
            source = image;
        }

        const LetterboxParams params = computeLetterbox(source.size(), inputSize);
        cv::Mat padded(inputSize, inputSize, CV_8UC3, cv::Scalar(114, 114, 114));
        cv::Mat resized;
        cv::resize(source, resized, params.resized, 0.0, 0.0, cv::INTER_LINEAR);
        resized.copyTo(padded(cv::Rect(params.padX, params.padY, params.resized.width, params.resized.height)));

        std::vector<float> tensor(static_cast<std::size_t>(3) * inputSize * inputSize);
        for (int y = 0; y < inputSize; ++y) {
            for (int x = 0; x < inputSize; ++x) {
                const cv::Vec3b pixel = padded.at<cv::Vec3b>(y, x);
                const std::size_t offset = static_cast<std::size_t>(y) * inputSize + static_cast<std::size_t>(x);
                tensor[offset] = pixel[2] / 255.0f;
                tensor[static_cast<std::size_t>(inputSize) * inputSize + offset] = pixel[1] / 255.0f;
                tensor[static_cast<std::size_t>(2) * inputSize * inputSize + offset] = pixel[0] / 255.0f;
            }
        }

        const int64_t inputShape[4] = {1, 3, inputSize, inputSize};
        OrtMemoryInfo* memoryInfo = nullptr;
        checkStatus(api, api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memoryInfo),
                    "CreateCpuMemoryInfo");

        OrtValue* inputValue = nullptr;
        checkStatus(api, api->CreateTensorWithDataAsOrtValue(
                             memoryInfo, tensor.data(), tensor.size() * sizeof(float), inputShape, 4,
                             ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputValue),
                    "CreateTensorWithDataAsOrtValue");

        const char* inputNames[1] = {inputName.c_str()};
        const char* outputNames[1] = {outputName.c_str()};
        const OrtValue* inputValues[1] = {inputValue};
        OrtValue* outputValue = nullptr;
        checkStatus(api, api->Run(session, nullptr, inputNames, inputValues, 1,
                                  outputNames, 1, &outputValue),
                    "Run");

        OrtTensorTypeAndShapeInfo* outputInfo = nullptr;
        checkStatus(api, api->GetTensorTypeAndShape(outputValue, &outputInfo), "GetTensorTypeAndShape");
        const std::vector<int64_t> dims = tensorDimensions(api, outputInfo);
        if (dims.size() != 3 || dims[0] != 1) {
            api->ReleaseTensorTypeAndShapeInfo(outputInfo);
            api->ReleaseValue(outputValue);
            api->ReleaseValue(inputValue);
            api->ReleaseMemoryInfo(memoryInfo);
            throw std::runtime_error("Unexpected runtime output shape: " + dimensionsToString(dims));
        }

        float* outputData = nullptr;
        checkStatus(api, api->GetTensorMutableData(outputValue, reinterpret_cast<void**>(&outputData)),
                    "GetTensorMutableData");
        std::vector<Detection> detections = postprocess(outputData, dims, source.size(), params);

        api->ReleaseTensorTypeAndShapeInfo(outputInfo);
        api->ReleaseValue(outputValue);
        api->ReleaseValue(inputValue);
        api->ReleaseMemoryInfo(memoryInfo);
        return detections;
    }

    std::vector<Detection> postprocess(const float* data, const std::vector<int64_t>& dims,
                                       const cv::Size& sourceSize, const LetterboxParams& params) const {
        const bool channelsFirst = dims[1] < dims[2];
        const int anchors = channelsFirst ? static_cast<int>(dims[2]) : static_cast<int>(dims[1]);
        const int channels = channelsFirst ? static_cast<int>(dims[1]) : static_cast<int>(dims[2]);
        if (channels < 84) {
            throw std::runtime_error("Unexpected number of YOLO output channels: " + std::to_string(channels));
        }

        const bool hasObjectness = channels >= 85;
        const int classCount = channels - 4 - (hasObjectness ? 1 : 0);
        std::unordered_set<int> allowed(settings.classes.begin(), settings.classes.end());

        auto valueAt = [&](int channel, int anchor) -> float {
            const std::size_t index = channelsFirst
                                          ? static_cast<std::size_t>(channel) * anchors + anchor
                                          : static_cast<std::size_t>(anchor) * channels + channel;
            return data[index];
        };

        std::vector<Detection> candidates;
        for (int anchor = 0; anchor < anchors; ++anchor) {
            int bestClass = -1;
            float bestScore = settings.confidence;
            for (int classId = 0; classId < classCount; ++classId) {
                if (allowed.find(classId) == allowed.end()) {
                    continue;
                }
                float score = valueAt(4 + classId, anchor);
                if (hasObjectness) {
                    score *= valueAt(4 + classCount, anchor);
                }
                if (score > bestScore) {
                    bestScore = score;
                    bestClass = classId;
                }
            }
            if (bestClass < 0) {
                continue;
            }

            const cv::Point2f center = mapInputPointToSource(
                cv::Point2f(valueAt(0, anchor), valueAt(1, anchor)), params);
            const float width = valueAt(2, anchor) / params.scale;
            const float height = valueAt(3, anchor) / params.scale;
            if (width <= 0.0f || height <= 0.0f) {
                continue;
            }

            cv::Rect box(cvRound(center.x - width / 2.0f), cvRound(center.y - height / 2.0f),
                         cvRound(width), cvRound(height));
            box &= cv::Rect(0, 0, sourceSize.width, sourceSize.height);
            if (box.empty()) {
                continue;
            }

            Detection detection;
            detection.box = box;
            detection.classId = bestClass;
            detection.confidence = bestScore;
            detection.bottomCenter = cv::Point2f(static_cast<float>(box.x) + box.width / 2.0f,
                                                 static_cast<float>(box.y + box.height));
            candidates.push_back(detection);
        }

        std::sort(candidates.begin(), candidates.end(), [](const Detection& a, const Detection& b) {
            return a.confidence > b.confidence;
        });

        std::vector<bool> suppressed(candidates.size(), false);
        std::vector<Detection> result;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (suppressed[i]) {
                continue;
            }
            result.push_back(candidates[i]);
            for (std::size_t j = i + 1; j < candidates.size(); ++j) {
                if (suppressed[j] || candidates[i].classId != candidates[j].classId) {
                    continue;
                }
                if (nmsCanSuppress(candidates[i], candidates[j]) &&
                    intersectionOverUnion(candidates[i].box, candidates[j].box) >= settings.iou) {
                    suppressed[j] = true;
                }
            }
        }
        return result;
    }

    std::string modelInfo() const {
        std::ostringstream out;
        out << "runtime=" << version
            << "; input=" << inputName << dimensionsToString(inputDimensions)
            << "; output=" << outputName << dimensionsToString(outputDimensions)
            << "; effective_imgsz=" << inputSize;
        return out.str();
    }

    DetectorSettings settings;
    int inputSize = 0;
    std::string inputName;
    std::string outputName;
    std::string version;
    std::vector<int64_t> inputDimensions;
    std::vector<int64_t> outputDimensions;
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtSessionOptions* options = nullptr;
    OrtSession* session = nullptr;
#ifdef _WIN32
    HMODULE library = nullptr;
#endif
};

VehicleDetector::VehicleDetector(const DetectorSettings& settings) : impl_(std::make_unique<Impl>(settings)) {
}

VehicleDetector::~VehicleDetector() = default;

std::vector<Detection> VehicleDetector::detect(const cv::Mat& image) {
    std::vector<Detection> result;
    if (image.empty()) {
        return result;
    }

    if (impl_->settings.mode == "whole" ||
        (impl_->settings.tiling.rows == 1 && impl_->settings.tiling.cols == 1)) {
        return impl_->detectWhole(image);
    }

    const std::vector<cv::Rect> tiles = makeTiles(image.size(), impl_->settings.tiling.rows,
                                                  impl_->settings.tiling.cols, impl_->settings.tiling.overlap);
    for (const auto& tile : tiles) {
        const cv::Mat part = image(tile);
        if (part.empty()) {
            continue;
        }
        std::vector<Detection> tileDetections = impl_->detectWhole(part);
        for (auto& detection : tileDetections) {
            detection.box.x += tile.x;
            detection.box.y += tile.y;
            detection.box &= cv::Rect(0, 0, image.cols, image.rows);
            detection.bottomCenter += cv::Point2f(static_cast<float>(tile.x), static_cast<float>(tile.y));
            if (!detection.box.empty()) {
                result.push_back(detection);
            }
        }
    }
    return mergeDetections(result, impl_->settings.tiling.mergeIou);
}

std::string VehicleDetector::modelInfo() const {
    return impl_->modelInfo();
}

int VehicleDetector::inputSize() const {
    return impl_->inputSize;
}

}
