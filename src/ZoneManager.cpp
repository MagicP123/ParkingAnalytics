#include "parking/ZoneManager.hpp"
#include "parking/Config.hpp"

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <sstream>

namespace parking {
namespace {

struct EditorState {
    cv::Mat displayImage;
    cv::Size originalSize;
    cv::Size displaySize;
    std::vector<Zone> zones;
    int currentZone = 0;
    ZoneType nextType = ZoneType::Parking;
    cv::Point2f cursor;
    std::string status = "Ready";
    bool showHelp = true;
};

cv::Point2f toDisplayPoint(const cv::Point2f& normalized, const cv::Size& displaySize) {
    return cv::Point2f(normalized.x * static_cast<float>(displaySize.width),
                       normalized.y * static_cast<float>(displaySize.height));
}

cv::Scalar zoneColor(ZoneType type) {
    return type == ZoneType::Parking ? cv::Scalar(60, 200, 80) : cv::Scalar(70, 80, 230);
}

void drawText(cv::Mat& image, const std::string& text, cv::Point point, double scale,
              const cv::Scalar& color, int thickness) {
    cv::putText(image, text, point, cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(0, 0, 0), thickness + 2,
                cv::LINE_AA);
    cv::putText(image, text, point, cv::FONT_HERSHEY_SIMPLEX, scale, color, thickness, cv::LINE_AA);
}

void drawEditor(EditorState& state) {
    cv::Mat canvas = state.displayImage.clone();

    for (std::size_t i = 0; i < state.zones.size(); ++i) {
        const Zone& zone = state.zones[i];
        if (zone.points.empty()) {
            continue;
        }

        std::vector<cv::Point> points;
        for (const auto& point : zone.points) {
            const cv::Point2f displayPoint = toDisplayPoint(point, state.displaySize);
            points.emplace_back(cvRound(displayPoint.x), cvRound(displayPoint.y));
        }

        const bool current = static_cast<int>(i) == state.currentZone;
        const cv::Scalar color = zoneColor(zone.type);
        if (points.size() >= 3) {
            cv::polylines(canvas, points, true, color, current ? 3 : 2, cv::LINE_AA);
        } else if (points.size() >= 2) {
            cv::polylines(canvas, points, false, color, current ? 3 : 2, cv::LINE_AA);
        }

        for (const auto& point : points) {
            cv::circle(canvas, point, current ? 5 : 3, color, cv::FILLED, cv::LINE_AA);
        }

        std::ostringstream label;
        label << (current ? "> " : "  ") << zone.name << " [" << ZoneManager::typeToString(zone.type) << "] "
              << zone.points.size() << " pts" << (zone.enabled ? "" : " OFF");
        drawText(canvas, label.str(), cv::Point(12, 28 + static_cast<int>(i) * 22), 0.55, color, 1);
    }

    if (!state.zones.empty() && state.currentZone >= 0 &&
        state.currentZone < static_cast<int>(state.zones.size())) {
        const Zone& zone = state.zones[static_cast<std::size_t>(state.currentZone)];
        if (!zone.points.empty()) {
            const cv::Point2f last = toDisplayPoint(zone.points.back(), state.displaySize);
            cv::line(canvas, cv::Point(cvRound(last.x), cvRound(last.y)),
                     cv::Point(cvRound(state.cursor.x), cvRound(state.cursor.y)),
                     cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
        }
    }

    if (state.showHelp) {
        const std::vector<std::string> lines = {
            "LMB add point | U undo point | C clear polygon | Enter finish polygon",
            "N new zone | E toggle type | Tab select zone | D delete zone",
            "S save YAML | H hide help | Esc exit without saving"
        };
        const int boxHeight = 24 * static_cast<int>(lines.size()) + 16;
        cv::rectangle(canvas, cv::Rect(0, canvas.rows - boxHeight, canvas.cols, boxHeight),
                      cv::Scalar(0, 0, 0), cv::FILLED);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            drawText(canvas, lines[i], cv::Point(12, canvas.rows - boxHeight + 20 + 24 * static_cast<int>(i)),
                     0.52, cv::Scalar(240, 240, 240), 1);
        }
    }

    drawText(canvas, state.status, cv::Point(12, canvas.rows - (state.showHelp ? 100 : 20)), 0.55,
             cv::Scalar(40, 240, 240), 2);
    cv::imshow("Zone Editor", canvas);
}

void onMouse(int event, int x, int y, int, void* userData) {
    auto* state = static_cast<EditorState*>(userData);
    if (state == nullptr || state->displaySize.width <= 0 || state->displaySize.height <= 0) {
        return;
    }

    state->cursor = cv::Point2f(static_cast<float>(x), static_cast<float>(y));
    if (event != cv::EVENT_LBUTTONDOWN) {
        return;
    }

    if (state->zones.empty()) {
        state->status = "Press N to create a zone first";
        return;
    }
    if (state->currentZone < 0 || state->currentZone >= static_cast<int>(state->zones.size())) {
        state->status = "No zone selected";
        return;
    }

    cv::Point2f normalized(static_cast<float>(x) / static_cast<float>(state->displaySize.width),
                           static_cast<float>(y) / static_cast<float>(state->displaySize.height));
    normalized.x = std::clamp(normalized.x, 0.0f, 1.0f);
    normalized.y = std::clamp(normalized.y, 0.0f, 1.0f);
    state->zones[static_cast<std::size_t>(state->currentZone)].points.push_back(normalized);
    state->status = "Point added";
}

std::string uniqueZoneName(const std::vector<Zone>& zones) {
    for (int index = 1;; ++index) {
        const std::string candidate = "zone_" + std::to_string(index);
        bool used = false;
        for (const auto& zone : zones) {
            if (zone.name == candidate) {
                used = true;
                break;
            }
        }
        if (!used) {
            return candidate;
        }
    }
}

}

ZoneManager::ZoneManager(std::vector<Zone> zones) : zones_(std::move(zones)) {
}

void ZoneManager::setZones(std::vector<Zone> zones) {
    zones_ = std::move(zones);
}

const std::vector<Zone>& ZoneManager::zones() const {
    return zones_;
}

ZoneAssignment ZoneManager::classify(const cv::Point2f& normalizedPoint) const {
    for (const auto& zone : zones_) {
        if (!zone.enabled || zone.type != ZoneType::Exclude) {
            continue;
        }
        if (pointInPolygon(normalizedPoint, zone.points)) {
            return {ZoneHit::Exclude, zone.name};
        }
    }

    for (const auto& zone : zones_) {
        if (!zone.enabled || zone.type != ZoneType::Parking) {
            continue;
        }
        if (pointInPolygon(normalizedPoint, zone.points)) {
            return {ZoneHit::Parking, zone.name};
        }
    }

    return {ZoneHit::Outside, ""};
}

bool ZoneManager::pointInPolygon(const cv::Point2f& point, const std::vector<cv::Point2f>& polygon) {
    if (polygon.size() < 3) {
        return false;
    }
    return cv::pointPolygonTest(polygon, point, false) >= 0;
}

cv::Point2f ZoneManager::toNormalized(const cv::Point2f& point, const cv::Size& imageSize) {
    return cv::Point2f(point.x / static_cast<float>(imageSize.width),
                       point.y / static_cast<float>(imageSize.height));
}

cv::Point2f ZoneManager::toPixels(const cv::Point2f& point, const cv::Size& imageSize) {
    return cv::Point2f(point.x * static_cast<float>(imageSize.width),
                       point.y * static_cast<float>(imageSize.height));
}

std::string ZoneManager::typeToString(ZoneType type) {
    return type == ZoneType::Parking ? "parking" : "exclude";
}

bool ZoneManager::parseType(const std::string& text, ZoneType& type) {
    if (text == "parking") {
        type = ZoneType::Parking;
        return true;
    }
    if (text == "exclude") {
        type = ZoneType::Exclude;
        return true;
    }
    return false;
}

int runZoneEditor(const std::filesystem::path& imagePath, const std::filesystem::path& configPath) {
    cv::Mat image = cv::imread(imagePath.string(), cv::IMREAD_COLOR);
    if (image.empty()) {
        throw std::runtime_error("Cannot open image for zone editor: " + imagePath.string());
    }

    EditorState state;
    state.originalSize = image.size();
    const double scale = std::min({1.0, 1600.0 / image.cols, 900.0 / image.rows});
    state.displaySize = cv::Size(std::max(1, cvRound(image.cols * scale)),
                                 std::max(1, cvRound(image.rows * scale)));
    cv::resize(image, state.displayImage, state.displaySize, 0.0, 0.0, cv::INTER_AREA);
    state.cursor = cv::Point2f(static_cast<float>(state.displaySize.width) / 2.0f,
                               static_cast<float>(state.displaySize.height) / 2.0f);
    state.zones = Config::load(configPath).zones;

    const std::string windowName = "Zone Editor";
    cv::namedWindow(windowName, cv::WINDOW_NORMAL);
    cv::resizeWindow(windowName, state.displaySize.width, state.displaySize.height);
    cv::setMouseCallback(windowName, onMouse, &state);

    while (true) {
        drawEditor(state);
        const int key = cv::waitKey(30) & 0xff;
        if (key == 27) {
            break;
        }

        const bool hasZone = !state.zones.empty() && state.currentZone >= 0 &&
                             state.currentZone < static_cast<int>(state.zones.size());
        if (key == 'u' || key == 'U') {
            if (hasZone && !state.zones[static_cast<std::size_t>(state.currentZone)].points.empty()) {
                state.zones[static_cast<std::size_t>(state.currentZone)].points.pop_back();
                state.status = "Last point removed";
            }
        } else if (key == 'c' || key == 'C') {
            if (hasZone) {
                state.zones[static_cast<std::size_t>(state.currentZone)].points.clear();
                state.status = "Polygon cleared";
            }
        } else if (key == '\n' || key == '\r') {
            if (hasZone && state.zones[static_cast<std::size_t>(state.currentZone)].points.size() >= 3) {
                state.status = "Polygon finished";
            } else {
                state.status = "Need at least 3 points";
            }
        } else if (key == 'n' || key == 'N') {
            Zone zone;
            zone.name = uniqueZoneName(state.zones);
            zone.type = state.nextType;
            state.zones.push_back(zone);
            state.currentZone = static_cast<int>(state.zones.size()) - 1;
            state.status = "New zone: " + zone.name;
        } else if (key == 'e' || key == 'E') {
            if (hasZone) {
                Zone& zone = state.zones[static_cast<std::size_t>(state.currentZone)];
                zone.type = zone.type == ZoneType::Parking ? ZoneType::Exclude : ZoneType::Parking;
                state.nextType = zone.type;
                state.status = "Type: " + ZoneManager::typeToString(zone.type);
            } else {
                state.nextType = state.nextType == ZoneType::Parking ? ZoneType::Exclude : ZoneType::Parking;
                state.status = "Next type: " + ZoneManager::typeToString(state.nextType);
            }
        } else if (key == '\t') {
            if (!state.zones.empty()) {
                state.currentZone = (state.currentZone + 1) % static_cast<int>(state.zones.size());
                state.status = "Selected: " + state.zones[static_cast<std::size_t>(state.currentZone)].name;
            }
        } else if (key == 'd' || key == 'D') {
            if (hasZone) {
                state.zones.erase(state.zones.begin() + state.currentZone);
                if (state.zones.empty()) {
                    state.currentZone = 0;
                } else if (state.currentZone >= static_cast<int>(state.zones.size())) {
                    state.currentZone = 0;
                }
                state.status = "Zone deleted";
            }
        } else if (key == 's' || key == 'S') {
            Config::saveZones(configPath, state.zones);
            state.status = "Saved to settings.yaml";
        } else if (key == 'h' || key == 'H') {
            state.showHelp = !state.showHelp;
        }
    }

    cv::destroyWindow(windowName);
    return 0;
}

}
