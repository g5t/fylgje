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
  HighFive::CompoundType message_type();
}

HIGHFIVE_REGISTER_TYPE(bifrost::message_t, bifrost::message_type)
