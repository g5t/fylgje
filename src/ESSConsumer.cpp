// Copyright (C) 2023 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file ESSConsumer.cpp
///
//===----------------------------------------------------------------------===//

#include "ESSConsumer.h"
#include "KafkaConfig.h"
#include "Verbosity.h"
#include <algorithm>
#include <cstdio>
#include <fmt/format.h>
#include <utility>


ESSConsumer::ESSConsumer(Configuration & config, const kafka::time::milliseconds from,
                         const std::optional<kafka::time::milliseconds> to)
    : configuration{config} {
  // the file's settings, then any given directly (e.g. from Python)
  auto kafka_config = KafkaConfig(configuration.KafkaConfigFile).CfgParms;
  kafka_config.insert(kafka_config.end(), configuration.KafkaConfig.begin(), configuration.KafkaConfig.end());
  mConsumer.reset(ess::network::subscribe_topic(configuration, kafka_config)); // throws on failure
  earliest_timestamp = ess::network::consume_from(configuration, mConsumer.get(), from);
  latest_timestamp = to.has_value() ? to->count() : -1;
  window.reset(mConsumer.get());
}


std::optional<std::vector<bifrost::message_t>> ESSConsumer::next_batch(
    const std::size_t max_events, const std::chrono::milliseconds timeout) {
  using ess::network::Status;
  if (finished) {
    return std::nullopt;
  }
  const auto deadline = clock_t::now() + timeout;
  do {
    // at most a second per poll, so a closed window is noticed promptly
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - clock_t::now());
    const auto poll_ms = static_cast<int>(std::clamp<int64_t>(remaining.count(), 0, 1'000));
    const auto poll_start = clock_t::now();
    const std::unique_ptr<RdKafka::Message> message{mConsumer->consume(poll_ms)};
    const auto handled = ess::network::handle_message(mConsumer.get(), earliest_timestamp, latest_timestamp,
                                                      message.get(), callbacks, window);
    const auto poll_end = clock_t::now();
    consume_time += poll_end - poll_start;
    total_ar51 += handled.ar51;
    bad_message_count += handled.bad;
    idle = message->err() == RdKafka::ERR__TIMED_OUT ? idle + (poll_end - poll_start) : clock_t::duration{0};

    if (handled.status == Status::Failed) {
      error_ = fmt::format("Consume failed: {}", message->errstr());
      finished = true;
    } else if (handled.status == Status::Halt) {
      finished = true;
    } else if (latest_timestamp >= 0 && kafka::time::now_milliseconds().count() >= latest_timestamp) {
      // the window has closed: partitions that are caught up cannot receive
      // in-window data any more, and EOF is not re-emitted while idle
      window.finish_eof_partitions();
      if (window.all_done()) {
        finished = true;
      } else if (idle > maximum_idle) {
        error_ = fmt::format("No messages or partition EOFs for {} ms after the window closed",
                             maximum_idle.count());
        finished = true;
      }
    }
  } while (!finished && batch.size() < max_events && clock_t::now() < deadline);

  if (finished && batch.empty()) {
    return std::nullopt;
  }
  return std::exchange(batch, {});
}


uint32_t ESSConsumer::parseCAENData(const uint8_t * Readout, const int Size, const ess::network::PulseTimes * header) {
  uint32_t processed{0};
  int BytesLeft = Size;
  constexpr auto bytes = sizeof(ess::network::CAENReadout);
  while (BytesLeft >= static_cast<int>(bytes)) {
    if (auto * crd = reinterpret_cast<const ess::network::CAENReadout *>(Readout); crd->FEN != 0){
      // FIXME: this is BIFROST specific; other instruments actually use their FEN counter -- remove or make flexible
      if (fylgje::log::debug()) {
        printf("FEN %u, Length %u, HighTime %u, LowTime %u, Flags %u, Group %u\n",
               crd->FEN, crd->Length, crd->HighTime, crd->LowTime, crd->Flags_OM, crd->Group);
      }
      ++bad_readout_count;
    } else {
      // stored as given: which pulse the event belongs to is the reader's call
      batch.push_back({crd->HighTime, crd->LowTime, header->PulseHigh, header->PulseLow,
                       header->PrevPulseHigh, header->PrevPulseLow, crd->A, crd->B, crd->Fiber, crd->Group});
      ++processed;
    }
    BytesLeft -= bytes;
    Readout += bytes;
  }
  if (BytesLeft) {
    ++bad_message_count;
  }

  good_readout_count += processed;
  return processed;
}

uint32_t ESSConsumer::parseVMM3aData(const uint8_t * Readout, const int Size, const ess::network::PulseTimes * header) {
  uint32_t processed{0};
  int BytesLeft = Size;
  constexpr auto bytes = sizeof(ess::network::VMM3aReadout);
  while (BytesLeft >= static_cast<int>(bytes)) {
    auto * vmm = reinterpret_cast<const ess::network::VMM3aReadout *>(Readout);

    const auto ring = vmm->Fiber/2;
    const auto fen = vmm->FEN;
    const auto hybrid = vmm->VMM >> 1;
    const auto asic = vmm->VMM & 1;
    const auto channel = vmm->Channel;
    // not stored: printed for inspection with -vv only
    if (fylgje::log::debug()) {
      fmt::print("Ring {}, FEN {}, Hybrid {}, ASIC {}, Channel {}, Time {}:{}, Pulse {}:{}\n",
                 ring, fen, hybrid, asic, channel, vmm->TimeHi, vmm->TimeLo, header->PulseHigh, header->PulseLow);
    }

    BytesLeft -= bytes;
    Readout += bytes;
    ++processed;
  }
  if (BytesLeft) {
    ++bad_message_count;
  }

  good_readout_count += processed;
  return processed;
}

uint32_t ESSConsumer::parseCDTData(const uint8_t * Readout, const int Size, const ess::network::PulseTimes * header) {
  uint32_t processed{0};
  int BytesLeft = Size;
  constexpr auto bytes = sizeof(ess::network::CDTReadout);
  while (BytesLeft >= static_cast<int>(bytes)) {
    auto * cdt = reinterpret_cast<const ess::network::CDTReadout *>(Readout);

    const auto ring = cdt->Fiber/2;
    const auto fen = cdt->FEN;
    const auto cathode = cdt->Cathode;
    const auto anode = cdt->Anode;
    // not stored: printed for inspection with -vv only
    if (fylgje::log::debug()) {
      fmt::print("Ring {}, FEN {}, Cathode {}, Anode {}, Time {}:{}, Pulse {}:{}\n",
                 ring, fen, cathode, anode, cdt->TimeHi, cdt->TimeLo, header->PulseHigh, header->PulseLow);
    }

    BytesLeft -= bytes;
    Readout += bytes;
    ++processed;
  }
  if (BytesLeft) {
    ++bad_message_count;
  }

  good_readout_count += processed;
  return processed;
}
