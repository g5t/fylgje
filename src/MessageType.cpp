// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief details needed for fylgje BIFROST to write-out AR51 message events to HDF5
//===----------------------------------------------------------------------===//
#include "MessageType.h"

namespace {
  // member order and types, shared by the memory and file layouts
  template<class Offset>
  std::vector<HighFive::CompoundType::member_def> members(Offset offset) {
    using HighFive::create_datatype;
    using bifrost::message_t;
    return {
        {"event_high", create_datatype<uint32_t>(), offset(offsetof(message_t, event_high), 4)},
        {"event_low", create_datatype<uint32_t>(), offset(offsetof(message_t, event_low), 4)},
        {"pulse_high", create_datatype<uint32_t>(), offset(offsetof(message_t, pulse_high), 4)},
        {"pulse_low", create_datatype<uint32_t>(), offset(offsetof(message_t, pulse_low), 4)},
        {"prev_pulse_high", create_datatype<uint32_t>(), offset(offsetof(message_t, prev_pulse_high), 4)},
        {"prev_pulse_low", create_datatype<uint32_t>(), offset(offsetof(message_t, prev_pulse_low), 4)},
        {"a", create_datatype<int16_t>(), offset(offsetof(message_t, a), 2)},
        {"b", create_datatype<int16_t>(), offset(offsetof(message_t, b), 2)},
        {"fiber", create_datatype<uint8_t>(), offset(offsetof(message_t, fiber), 1)},
        {"group", create_datatype<uint8_t>(), offset(offsetof(message_t, group), 1)},
    };
  }
}

HighFive::CompoundType bifrost::message_type() {
  // explicit offsets and size: the struct layout, not HighFive's packing rules
  return {members([](const size_t at, size_t) { return at; }), sizeof(bifrost::message_t)};
}

HighFive::CompoundType bifrost::message_file_type() {
  size_t next{0};
  auto packed = members([&next](size_t, const size_t size) { const auto at = next; next += size; return at; });
  return {std::move(packed), next};
}
