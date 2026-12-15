// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief HDF5 compound type of bifrost::message_t, for the writer
//===----------------------------------------------------------------------===//
#pragma once
#include <highfive/highfive.hpp>

#include "Message.h"

namespace bifrost {
  /// \brief message_t as laid out in memory, padding included
  HighFive::CompoundType message_type();
  /// \brief message_t as stored: the same fields packed, so no padding
  ///        (uninitialised, and incompressible) reaches the file
  HighFive::CompoundType message_file_type();
  /// \brief ticks per second of the ESS clock counting the *_low times
  inline constexpr uint32_t tick_frequency{88'052'500};
}

HIGHFIVE_REGISTER_TYPE(bifrost::message_t, bifrost::message_type)
