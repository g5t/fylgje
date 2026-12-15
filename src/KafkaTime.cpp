// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief Utilities to help convert times to Kafka's standard: milliseconds since epoch
//===----------------------------------------------------------------------===//
#include "KafkaTime.h"

#include <fmt/format.h>

#include <cctype>
#include <iostream>
#include <iomanip>
#include <chrono>
#include <sstream>
#include <stdexcept>

using namespace kafka::time;

std::time_t kafka::time::now_to_time_t() {
  return std::time(nullptr);
}

milliseconds kafka::time::now_milliseconds() {
  return std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch());
}

// std::string kafka::time::time_t_to_string(const std::time_t time) {
//   char timeString[std::size("yyyy-mm-ddThh:mm:ssZ")];
//   timeString[0] = '\0';
//   std::strftime(std::data(timeString), std::size(timeString), "%FT%TZ", std::gmtime(&time));
//   return timeString;
// }

milliseconds kafka::time::time_t_to_milliseconds(std::time_t time) {
  return std::chrono::duration<int64_t, std::milli>(time * 1000);
}

milliseconds kafka::time::time_string_to_milliseconds(const std::string & time_str){
  // YYYY-MM-DDThh:mm:ss[.fff...]Z, UTC; digits past milliseconds are dropped
  const auto fail = [&time_str]() {
    return std::invalid_argument(fmt::format("Failed to parse UTC time from '{}' (expected YYYY-MM-DDThh:mm:ss[.fff]Z)", time_str));
  };
  struct std::tm tm{};
  std::istringstream ss(time_str);
  ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%S");
  if (ss.fail()){
    throw fail();
  }
  int64_t ms{0};
  if (ss.peek() == '.') {
    ss.ignore();
    int digits{0};
    while (std::isdigit(ss.peek())) {
      const auto digit = ss.get() - '0';
      if (digits++ < 3) ms = 10 * ms + digit;
    }
    if (digits == 0) {
      throw fail();
    }
    for (; digits < 3; ++digits) ms *= 10;
  }
  if (ss.get() != 'Z' || ss.peek() != std::char_traits<char>::eof()){
    throw fail();
  }
  return time_t_to_milliseconds(timegm(&tm)) + milliseconds(ms);
}

milliseconds kafka::time::duration_string_to_milliseconds(const std::string & duration_str){
  // an empty string is "not given": callers treat 0 as disabled
  if (duration_str.empty()){
    return milliseconds(0);
  }
  const auto fail = [&duration_str]() {
    return std::invalid_argument(fmt::format(
        "Invalid duration '{}' (expected a non-negative integer with an optional unit d, h, m, s, ms, us or ns)", duration_str));
  };
  if (!std::isdigit(static_cast<unsigned char>(duration_str.front()))) {
    throw fail();
  }
  std::size_t used{0};
  int64_t count{0};
  try {
    count = std::stoll(duration_str, &used);
  } catch (const std::exception &) {
    throw fail();
  }
  using namespace std::chrono;
  const auto unit = duration_str.substr(used);
  // a bare number means seconds
  if (unit.empty() || unit == "s") return duration_cast<milliseconds>(seconds(count));
  if (unit == "d") return duration_cast<milliseconds>(hours(24 * count));
  if (unit == "h") return duration_cast<milliseconds>(hours(count));
  if (unit == "m") return duration_cast<milliseconds>(minutes(count));
  if (unit == "ms") return milliseconds(count);
  if (unit == "us") return duration_cast<milliseconds>(microseconds(count));
  if (unit == "ns") return duration_cast<milliseconds>(nanoseconds(count));
  throw fail();
}

std::string kafka::time::milliseconds_to_duration_string(milliseconds duration){
  auto ms = duration.count();
  std::string sign;
  if (ms < 0){
    sign = "-";
    ms = -ms;
  }
  if (ms == 0){
    return "0s";
  }
  if (ms < 1'000){
    return fmt::format("{}{}ms", sign, ms);
  }
  const auto seconds = ms / 1'000;
  if (seconds < 60){
    const auto tenths = (ms % 1'000) / 100;
    return tenths ? fmt::format("{}{}.{}s", sign, seconds, tenths)
                  : fmt::format("{}{}s", sign, seconds);
  }
  const auto minutes = seconds / 60;
  if (minutes < 60){
    return fmt::format("{}{}m{:02}s", sign, minutes, seconds % 60);
  }
  return fmt::format("{}{}h{:02}m{:02}s", sign, minutes / 60, minutes % 60, seconds % 60);
}
