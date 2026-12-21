#include "parking/TimeUtils.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <iomanip>
#include <regex>
#include <sstream>
#include <vector>

namespace parking {
namespace {

std::tm safeLocalTime(std::time_t value) {
    std::tm result{};
#ifdef _WIN32
    localtime_s(&result, &value);
#else
    localtime_r(&value, &result);
#endif
    return result;
}

bool validDate(int year, int month, int day) {
    if (year < 2000 || year > 2200 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    static const std::array<int, 12> days = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int limit = days[static_cast<std::size_t>(month - 1)];
    const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    if (month == 2 && leap) {
        limit = 29;
    }
    return day <= limit;
}

std::optional<std::time_t> makeCheckedTime(int year, int month, int day, int hour, int minute, int second) {
    if (!validDate(year, month, day) || hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
        second < 0 || second > 59) {
        return std::nullopt;
    }
    const std::time_t value = makeLocalTime(year, month, day, hour, minute, second);
    if (value == static_cast<std::time_t>(-1)) {
        return std::nullopt;
    }
    const std::tm check = safeLocalTime(value);
    if (check.tm_year + 1900 != year || check.tm_mon + 1 != month || check.tm_mday != day ||
        check.tm_hour != hour || check.tm_min != minute || check.tm_sec != second) {
        return std::nullopt;
    }
    return value;
}

std::vector<int> twoDigitGroups(const std::string& text) {
    static const std::regex pattern(R"((?:^|[^0-9])(\d{2})(?=[^0-9]|$))");
    std::vector<int> groups;
    for (std::sregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it) {
        groups.push_back(std::stoi((*it)[1].str()));
    }
    return groups;
}

std::optional<std::time_t> parseIsoLike(const std::string& text) {
    static const std::regex pattern(
        R"(^\s*(\d{4})[-/.](\d{2})[-/.](\d{2})(?:[ T_-](\d{2}):?(\d{2})(?::?(\d{2}))?)?\s*$)");
    std::smatch match;
    if (!std::regex_match(text, match, pattern)) {
        return std::nullopt;
    }
    const int hour = match[4].matched ? std::stoi(match[4].str()) : 0;
    const int minute = match[5].matched ? std::stoi(match[5].str()) : 0;
    const int second = match[6].matched ? std::stoi(match[6].str()) : 0;
    return makeCheckedTime(std::stoi(match[1].str()), std::stoi(match[2].str()),
                           std::stoi(match[3].str()), hour, minute, second);
}

std::optional<std::time_t> parseCompact(const std::string& text) {
    static const std::regex pattern(
        R"(^\s*(\d{4})(\d{2})(\d{2})[_-]?(\d{2})(\d{2})(\d{2})\s*$)");
    std::smatch match;
    if (!std::regex_match(text, match, pattern)) {
        return std::nullopt;
    }
    return makeCheckedTime(std::stoi(match[1].str()), std::stoi(match[2].str()),
                           std::stoi(match[3].str()), std::stoi(match[4].str()),
                           std::stoi(match[5].str()), std::stoi(match[6].str()));
}

}  // namespace

std::optional<std::time_t> parseCaptureTime(const std::string& filename) {
    static const std::regex datePattern(R"((\d{4})[-_.]?(\d{2})[-_.]?(\d{2}))");
    std::smatch dateMatch;
    if (!std::regex_search(filename, dateMatch, datePattern)) {
        return std::nullopt;
    }

    const int year = std::stoi(dateMatch[1].str());
    const int month = std::stoi(dateMatch[2].str());
    const int day = std::stoi(dateMatch[3].str());
    const std::string tail = filename.substr(dateMatch.position() + dateMatch.length());

    std::vector<int> groups = twoDigitGroups(tail);
    if (groups.size() >= 3) {
        const std::size_t base = groups.size() - 3;
        return makeCheckedTime(year, month, day, groups[base], groups[base + 1], groups[base + 2]);
    }

    // Compact time without separators: 20261116_050250.jpg
    static const std::regex compactTime(R"((?:^|[^0-9])(\d{2})(\d{2})(\d{2})(?=[^0-9]|$))");
    std::smatch timeMatch;
    if (std::regex_search(tail, timeMatch, compactTime)) {
        return makeCheckedTime(year, month, day, std::stoi(timeMatch[1].str()),
                               std::stoi(timeMatch[2].str()), std::stoi(timeMatch[3].str()));
    }
    return std::nullopt;
}

std::optional<std::time_t> parseTimestampText(const std::string& text) {
    if (const auto compact = parseCompact(text)) {
        return compact;
    }
    if (const auto iso = parseIsoLike(text)) {
        return iso;
    }
    return std::nullopt;
}

std::string formatIso(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    std::ostringstream out;
    out << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    return out.str();
}

std::string formatCompact(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    std::ostringstream out;
    out << std::put_time(&tm, "%Y%m%d_%H%M%S");
    return out.str();
}

std::string formatDate(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    std::ostringstream out;
    out << std::put_time(&tm, "%d.%m.%Y");
    return out.str();
}

std::string formatTime(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    std::ostringstream out;
    out << std::put_time(&tm, "%H:%M");
    return out.str();
}

std::string formatDateTimeRu(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    std::ostringstream out;
    out << std::put_time(&tm, "%d.%m.%Y %H:%M");
    return out.str();
}

std::tm localTime(std::time_t value) {
    return safeLocalTime(value);
}

std::time_t makeLocalTime(int year, int month, int day, int hour, int minute, int second) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

std::time_t now() {
    return std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
}

std::time_t floorToBin(std::time_t value, int binMinutes) {
    const std::time_t seconds = static_cast<std::time_t>(std::max(1, binMinutes)) * 60;
    std::time_t result = (value / seconds) * seconds;
    if (value < 0 && value % seconds != 0) {
        result -= seconds;
    }
    return result;
}

std::time_t dayStart(std::time_t value) {
    std::tm tm = safeLocalTime(value);
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

std::time_t addMinutes(std::time_t value, int minutes) {
    return value + static_cast<std::time_t>(minutes) * 60;
}

std::time_t addDays(std::time_t value, int days) {
    std::tm tm = safeLocalTime(value);
    tm.tm_mday += days;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

int dayOfWeek(std::time_t value) {
    return safeLocalTime(value).tm_wday;
}

int hourOfDay(std::time_t value) {
    return safeLocalTime(value).tm_hour;
}

int minuteOfDay(std::time_t value) {
    const std::tm tm = safeLocalTime(value);
    return tm.tm_hour * 60 + tm.tm_min;
}

bool sameDay(std::time_t a, std::time_t b) {
    return dayStart(a) == dayStart(b);
}

std::string weekdayNameRu(int dayOfWeek) {
    static const std::array<const char*, 7> names = {
        "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота"};
    if (dayOfWeek < 0 || dayOfWeek > 6) {
        return "—";
    }
    return names[static_cast<std::size_t>(dayOfWeek)];
}

std::string monthNameRu(int month) {
    static const std::array<const char*, 12> names = {
        "января", "февраля", "марта", "апреля", "мая", "июня",
        "июля", "августа", "сентября", "октября", "ноября", "декабря"};
    if (month < 1 || month > 12) {
        return "—";
    }
    return names[static_cast<std::size_t>(month - 1)];
}

}  // namespace parking
