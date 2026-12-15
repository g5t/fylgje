// Copyright (C) 2026 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief Byte-count string parsing and formatting, e.g. "512M" <-> 536870912
//===----------------------------------------------------------------------===//
#include <array>
#include <cctype>
#include <stdexcept>
#include <utility>
#include <fmt/format.h>

#include "Bytes.h"

int64_t fylgje::size_string_to_bytes(const std::string & size_str){
  // an empty string is "not given": callers treat 0 as disabled
  if (size_str.empty()){
    return 0;
  }
  const auto fail = [&size_str]() {
    return std::invalid_argument(fmt::format(
        "Invalid size '{}' (expected a non-negative integer with an optional K, M, G or T and optional B)", size_str));
  };
  if (!std::isdigit(static_cast<unsigned char>(size_str.front()))) {
    throw fail();
  }
  std::size_t used{0};
  int64_t count{0};
  try {
    count = std::stoll(size_str, &used);
  } catch (const std::exception &) {
    throw fail();
  }
  auto unit = size_str.substr(used);
  if (!unit.empty() && (unit.back() == 'B' || unit.back() == 'b')){
    unit.pop_back();
  }
  if (unit.empty()){
    // no scale suffix: the bare number is bytes
    return count;
  }
  if (unit.size() == 1) {
    switch (std::toupper(static_cast<unsigned char>(unit[0]))) {
      case 'K': return count << 10;
      case 'M': return count << 20;
      case 'G': return count << 30;
      case 'T': return count << 40;
      default: break;
    }
  }
  throw fail();
}

std::string fylgje::bytes_to_size_string(int64_t bytes){
  std::string sign;
  if (bytes < 0){
    sign = "-";
    bytes = -bytes;
  }
  constexpr std::array<std::pair<int64_t, char>, 4> scales{{
      {int64_t{1} << 40, 'T'}, {int64_t{1} << 30, 'G'}, {int64_t{1} << 20, 'M'}, {int64_t{1} << 10, 'K'}}};
  for (const auto & [scale, suffix] : scales){
    if (bytes >= scale){
      const auto whole = bytes / scale;
      const auto tenths = (bytes % scale) * 10 / scale;
      return tenths ? fmt::format("{}{}.{}{}", sign, whole, tenths, suffix)
                    : fmt::format("{}{}{}", sign, whole, suffix);
    }
  }
  return fmt::format("{}{}B", sign, bytes);
}
