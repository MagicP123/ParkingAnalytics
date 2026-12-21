#ifndef PARKING_TIME_UTILS_HPP
#define PARKING_TIME_UTILS_HPP

#include <ctime>
#include <optional>
#include <string>

namespace parking {

// Parses the capture time from an image filename. Supported examples:
//   2026-11-16_001_05_02_50.jpg
//   2026-11-16_05_02_50.jpg
//   20261116_050250.jpg
//   2026-11-16T05:02:50.jpg
// Returns local time as seconds since the Unix epoch.
std::optional<std::time_t> parseCaptureTime(const std::string& filename);

// Parses the timestamp column produced by the legacy pipeline
// (YYYYMMDD_HHMMSS) or ISO-like text (YYYY-MM-DD HH:MM:SS).
std::optional<std::time_t> parseTimestampText(const std::string& text);

std::string formatIso(std::time_t value);
std::string formatCompact(std::time_t value);
std::string formatDate(std::time_t value);
std::string formatTime(std::time_t value);
std::string formatDateTimeRu(std::time_t value);

std::tm localTime(std::time_t value);
std::time_t makeLocalTime(int year, int month, int day, int hour, int minute, int second);
std::time_t now();

std::time_t floorToBin(std::time_t value, int binMinutes);
std::time_t dayStart(std::time_t value);
std::time_t addMinutes(std::time_t value, int minutes);
std::time_t addDays(std::time_t value, int days);

int dayOfWeek(std::time_t value);      // 0 = Sunday, 1 = Monday, ...
int hourOfDay(std::time_t value);
int minuteOfDay(std::time_t value);
bool sameDay(std::time_t a, std::time_t b);

std::string weekdayNameRu(int dayOfWeek);
std::string monthNameRu(int month);

}  // namespace parking

#endif
