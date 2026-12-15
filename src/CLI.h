// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief CLI application entrypoint for fylgje
//===----------------------------------------------------------------------===//
#pragma once
#include "Configuration.h"
#include "KafkaTime.h"

#include <optional>
#include <string>

int fylgjeAppCli(
    Configuration & configuration,
    kafka::time::milliseconds from,
    std::optional<kafka::time::milliseconds> to = std::nullopt,
    const std::optional<std::string> & output_file = std::nullopt,
    kafka::time::milliseconds write_every = kafka::time::milliseconds{60'000},
    bool verbose = false,
    int64_t write_buffer = int64_t{2} << 30
);
