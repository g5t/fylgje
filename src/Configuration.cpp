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

  getInstrumentConfig();
  getKafkaConfig();
  getPlotConfig();
  if (fylgje::log::debug()) {
    print();
  }
}

void Configuration::getInstrumentConfig() {
  using std::operator""s;
  Instrument.Name = getVal("instrument", "name", "n/a"s, true);
  Instrument.groups = getVal("instrument", "groups", Instrument.groups);
  Instrument.units_per_group = getVal("instrument", "units_per_group", Instrument.units_per_group);
  Instrument.pixels_per_unit = getVal("instrument", "pixels_per_unit", Instrument.pixels_per_unit);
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

void Configuration::getPlotConfig() {
  // Plot options - all are optional
  Plot.ClearPeriodic = getVal("plot", "clear_periodic", Plot.ClearPeriodic);
  Plot.ClearEverySeconds =
      getVal("plot", "clear_interval_seconds", Plot.ClearEverySeconds);
  Plot.ColorGradient = getVal("plot", "color_gradient", Plot.ColorGradient);
  Plot.InvertGradient = getVal("plot", "invert_gradient", Plot.InvertGradient);
  Plot.LogScale = getVal("plot", "log_scale", Plot.LogScale);

  // Window options - all are optional
  Plot.WindowTitle = getVal("plot", "window_title", Plot.WindowTitle);
  Plot.Width = getVal("plot", "window_width", Plot.Width);
  Plot.Height = getVal("plot", "window_height", Plot.Height);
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
  fmt::print("[Plot]\n");
  fmt::print("  WindowTitle {}\n", Plot.WindowTitle);
  fmt::print("  Clear periodically {}\n", Plot.ClearPeriodic);
  fmt::print("  Clear interval (s) {}\n", Plot.ClearEverySeconds);
  fmt::print("  Color gradient {}\n", Plot.ColorGradient);
  fmt::print("  Invert gradient {}\n", Plot.InvertGradient);
  fmt::print("  Log Scale {}\n", Plot.LogScale);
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
