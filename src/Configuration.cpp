// Copyright (C) 2020 - 2021 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file Configuration.cpp
///
//===----------------------------------------------------------------------===//

#include "Configuration.h"
#include "Verbosity.h"
#include <fmt/format.h>

void Configuration::fromJsonFile(const std::string &fname) {
  std::ifstream ifs(fname, std::ofstream::in);
  if (!ifs.good()) {
    throw(std::runtime_error("Unable to create ifstream (bad filename?), exiting ..."));
  }

  try {
    ifs >> JsonObj;
  } catch (...) {
    throw(std::runtime_error("File is not valid JSON"));
  }

  getKafkaConfig();
  if (fylgje::log::debug()) {
    print();
  }
}

void Configuration::getKafkaConfig() {
  /// 'broker' and 'topic' must be specified
  using std::operator""s;
  Kafka.Broker = getVal("kafka", "broker", "n/a"s, true);
  Kafka.Topic = getVal("kafka", "topic", "n/a"s, true);
  /// The rest are optional, using default values
  Kafka.MessageMaxBytes =
      getVal("kafka", "message.max.bytes", Kafka.MessageMaxBytes);
  Kafka.FetchMessagMaxBytes =
      getVal("kafka", "fetch.message.max.bytes", Kafka.FetchMessagMaxBytes);
  Kafka.EnableAutoCommit =
      getVal("kafka", "enable.auto.commit", Kafka.EnableAutoCommit);
  Kafka.EnableAutoOffsetStore =
      getVal("kafka", "enable.auto.offset.store", Kafka.EnableAutoOffsetStore);
  Kafka.TimestampLookup = getVal("kafka", "timestamp.lookup", Kafka.TimestampLookup);
}

void Configuration::print() {
  fmt::print("[Kafka]\n");
  fmt::print("  broker {}\n", Kafka.Broker);
  fmt::print("  topic {}\n", Kafka.Topic);
  fmt::print("  message.max.bytes {}\n", Kafka.MessageMaxBytes);
  fmt::print("  fetch.message.max.bytes {}\n", Kafka.FetchMessagMaxBytes);
  fmt::print("  enable.auto.commit {}\n", Kafka.EnableAutoCommit);
  fmt::print("  enable.auto.offset.store {}\n", Kafka.EnableAutoOffsetStore);
  fmt::print("  timestamp.lookup {}\n", Kafka.TimestampLookup);
}

//\brief getVal() template is used to effectively achieve
// getInt(), getString() and getBool() functionality through T
template <typename T>
T Configuration::getVal(std::string Group, std::string Option, T Default, const bool Throw) const {
  T ConfigVal;
  try {
    // at(), not []: on a const json, [] with a missing key is undefined
    // behaviour (an assertion in debug builds), not a catchable exception
    ConfigVal = JsonObj.at(Group).at(Option);
  } catch (nlohmann::json::exception &e) {
    if (Throw) {
      fmt::print("Missing [{}][{}] configuration\n", Group, Option);
      throw std::runtime_error("Daqlite config error");
    }
    if (fylgje::log::debug()) {
      fmt::print("Missing [{}][{}] configuration; using default: {}\n", Group, Option, Default);
    }
    return Default;
  }
  return ConfigVal;
}
