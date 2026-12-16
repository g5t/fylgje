// Copyright (C) 2024 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file Configuration.h
///
/// \brief Fylgje configuration parameters
///
/// Provides some defaults values and allow loading from json file
//===----------------------------------------------------------------------===//

#pragma once

#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

class Configuration {
public:
  /// \brief constructor using default values
  /// Default are likely to be unsuitable and this should probably
  /// always be followed by a call to fromJsonFile()
  Configuration(){};

  /// \brief loads configuration from JSON file
  void fromJsonFile(const std::string &fname);

  // get the Kafka related config options
  void getKafkaConfig();

  /// \brief prints the settings
  void print();

  /// \brief return value of type T from the JSON object, possibly default,
  // and optionally throws if value is not found
  template <typename T>
  T getVal(std::string Group, std::string Option, T Default,
           bool Throw = false) const;

  // Configurable options
  struct Kafka {
    std::string Topic{"bifrost_detector_samples"};
    std::string Broker{"172.17.5.38:9092"};
    std::string MessageMaxBytes{"10000000"};
    std::string FetchMessagMaxBytes{"10000000"};
    std::string EnableAutoCommit{"false"};
    std::string EnableAutoOffsetStore{"false"};
    /// whether the broker maps timestamps to offsets (offsetsForTimes). When
    /// it does, a time with no message at or after it starts at the high
    /// watermark; when it does not (e.g. librdkafka's mock cluster) every
    /// lookup answers -1, so start at the low watermark and filter by timestamp
    bool TimestampLookup{true};
  };

  struct Kafka Kafka;

  std::string KafkaConfigFile{""};
  /// librdkafka settings applied after those in KafkaConfigFile
  std::vector<std::pair<std::string, std::string>> KafkaConfig;

  nlohmann::json JsonObj;
};
