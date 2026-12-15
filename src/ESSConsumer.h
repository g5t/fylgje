// Copyright (C) 2023 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file ESSConsumer.h
///
/// \brief Pull decoded ar51 events from Kafka in batches
///
/// Capture-side: Kafka and decoding only. Where the events go (a file,
/// histograms, Python) is the caller's business.
//===----------------------------------------------------------------------===//

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <librdkafka/rdkafkacpp.h>
#include "Configuration.h"
#include "KafkaTime.h"
#include "Message.h"
#include "Network.h"

/// An event's time since the latest pulse at or before it, and that pulse
struct FrameTime {
  double time{-1.};        ///< seconds since the pulse; -1 if the event precedes both pulses
  uint32_t pulse_high{0};  ///< pulse integer seconds since epoch, 0 if time is -1
  uint32_t pulse_low{0};   ///< pulse 88.053 MHz ticks since pulse_high, 0 if time is -1
};

FrameTime frame_time(const ess::network::PulseTimes * header, uint32_t high, uint32_t low);


class ESSConsumer {
public:
  using clock_t = std::chrono::steady_clock;

  /// \brief Subscribe and position at the first message at or after from
  ///
  /// \param config Kafka and instrument configuration; must outlive the consumer
  /// \param from earliest message timestamp to consume
  /// \param to end of the window (exclusive); without it, consumption only
  ///        ends when the caller stops asking for batches
  /// \throws std::runtime_error on any Kafka setup or positioning failure
  ESSConsumer(Configuration & config, kafka::time::milliseconds from,
              std::optional<kafka::time::milliseconds> to = std::nullopt);

  // the decoding callbacks are bound to this: neither copyable nor movable
  ESSConsumer(const ESSConsumer &) = delete;
  ESSConsumer & operator=(const ESSConsumer &) = delete;

  /// \brief The next events, polling Kafka until there are at least
  ///        max_events of them, timeout has passed, or consumption has finished
  ///
  /// A message's events are never split across batches, so a batch can hold
  /// more than max_events. Kafka is polled at least once per call, in polls of
  /// at most a second, so timeout is a target rather than a hard limit.
  /// \return the events, none if timeout passed first; std::nullopt once
  ///         consumption has finished and every event has been returned.
  ///         Check failed() then: a Kafka error also finishes consumption.
  std::optional<std::vector<bifrost::message_t>> next_batch(std::size_t max_events, std::chrono::milliseconds timeout);

  /// \brief bound on how long next_batch may poll without any message or EOF
  ///        once the window has closed, before giving up (safety net;
  ///        all-partitions-done is the normal end). Only time spent polling
  ///        counts, so a caller that is slow between batches cannot trip it.
  ///        While the window end lies in the future the consumer waits
  ///        indefinitely for new data.
  void setMaximumIdle(std::chrono::milliseconds ms) { maximum_idle = ms; }

  /// \brief consumption stopped on a Kafka error or the idle safety net
  [[nodiscard]] bool failed() const { return error_.has_value(); }
  /// \brief why consumption failed, if it did
  [[nodiscard]] const std::optional<std::string> & error() const { return error_; }
  [[nodiscard]] int64_t message_count() const { return total_ar51; }
  [[nodiscard]] int64_t bad_messages() const { return bad_message_count; }
  [[nodiscard]] int64_t event_count() const { return good_readout_count; }
  [[nodiscard]] int64_t bad_readouts() const { return bad_readout_count; }
  /// \brief time next_batch has spent polling Kafka and decoding
  [[nodiscard]] clock_t::duration consume_duration() const { return consume_time; }

private:
  uint32_t parseCAENData(const uint8_t * Readout, int Size, const ess::network::PulseTimes * header);
  uint32_t parseVMM3aData(const uint8_t * Readout, int Size, const ess::network::PulseTimes * header);
  uint32_t parseCDTData(const uint8_t * Readout, int Size, const ess::network::PulseTimes * header);

  Configuration & configuration;
  /// \brief closes, then deletes, the librdkafka consumer
  struct ConsumerCloser {
    void operator()(RdKafka::KafkaConsumer * consumer) const {
      consumer->close();
      delete consumer;
    }
  };
  // a unique_ptr, not a destructor, so the consumer is also released when the
  // constructor throws after subscribing (e.g. an unknown topic)
  std::unique_ptr<RdKafka::KafkaConsumer, ConsumerCloser> mConsumer;
  int64_t earliest_timestamp{-1}, latest_timestamp{-1};
  ess::network::PartitionWindow window;
  std::chrono::milliseconds maximum_idle{30'000};
  /// polling time without a message or EOF since the last one
  clock_t::duration idle{0};
  /// events decoded during the current next_batch call
  std::vector<bifrost::message_t> batch;
  bool finished{false};
  std::optional<std::string> error_;
  int64_t total_ar51{0};
  int64_t good_readout_count{0};
  int64_t bad_message_count{0};
  int64_t bad_readout_count{0};
  clock_t::duration consume_time{0};

  ess::network::CallbacksType callbacks{
    {3, [this](const uint8_t * r, int s, const ess::network::PulseTimes * h) { return parseCAENData(r, s, h); }},
    {4, [this](const uint8_t * r, int s, const ess::network::PulseTimes * h) { return parseVMM3aData(r, s, h); }},
    {6, [this](const uint8_t * r, int s, const ess::network::PulseTimes * h) { return parseCDTData(r, s, h); }}
  };
};
