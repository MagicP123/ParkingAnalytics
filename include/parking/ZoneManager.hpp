#ifndef PARKING_ZONE_MANAGER_HPP
#define PARKING_ZONE_MANAGER_HPP

#include <opencv2/core.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace parking {

enum class ZoneType {
    Parking,
    Exclude
};

struct Zone {
    std::string name;
    ZoneType type = ZoneType::Parking;
    std::vector<cv::Point2f> points;
    bool enabled = true;
};

enum class ZoneHit {
    Parking,
    Exclude,
    Outside
};

struct ZoneAssignment {
    ZoneHit hit = ZoneHit::Outside;
    std::string zoneName;
};

class ZoneManager {
public:
    explicit ZoneManager(std::vector<Zone> zones = {});

    void setZones(std::vector<Zone> zones);
    const std::vector<Zone>& zones() const;

    ZoneAssignment classify(const cv::Point2f& normalizedPoint) const;

    static bool pointInPolygon(const cv::Point2f& point, const std::vector<cv::Point2f>& polygon);
    static cv::Point2f toNormalized(const cv::Point2f& point, const cv::Size& imageSize);
    static cv::Point2f toPixels(const cv::Point2f& point, const cv::Size& imageSize);

    static std::string typeToString(ZoneType type);
    static bool parseType(const std::string& text, ZoneType& type);

private:
    std::vector<Zone> zones_;
};

int runZoneEditor(const std::filesystem::path& imagePath,
                  const std::filesystem::path& configPath);

}

#endif
