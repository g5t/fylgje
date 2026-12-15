// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief CLI application entrypoint for fylgje
//===----------------------------------------------------------------------===//
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <memory>
#include <string>
#include <unistd.h>

#include "CLI.h"

#include "AsyncWriter.h"
#include "Bytes.h"
#include "ESSConsumer.h"
#include "EventManager.h"
#include "HistogramManager.h"
#include "PixelManager.h"

namespace {
  std::atomic<bool> cli_interrupted{false};
  /// events asked of each next_batch: 2 MiB of message_t, so a batch is
  /// handed on well before any sensible --write-buffer fills
  constexpr std::size_t batch_events{1 << 16};
  /// how long each next_batch may wait for events: the latency of Ctrl-C,
  /// of the write triggers, and of the progress line
  constexpr std::chrono::milliseconds batch_timeout{100};
}

/// \brief SIGINT/SIGTERM: request a graceful stop (save and close the file);
///        a second signal of the same kind terminates immediately
extern "C" void fylgje_cli_on_signal(int sig) {
  cli_interrupted.store(true);
  std::signal(sig, SIG_DFL);
}

int fylgjeAppCli(
    Configuration & configuration,
    Calibration & calibration,
    kafka::time::milliseconds from,
    std::optional<kafka::time::milliseconds> to,
    const std::optional<std::string> & output_file,
    const bool store_events,
    bool store_pixels,
    const bool store_histograms,
    kafka::time::milliseconds write_every,
    const bool verbose,
    int64_t write_buffer
  ) {
  using namespace bifrost::data;
  const auto tubes = configuration.Instrument.units_per_group;
  const auto pixelation = configuration.Instrument.pixels_per_unit;
  using bifrost::arcs;
  using bifrost::triplets;

  std::shared_ptr<EventManager> data;
  if (store_histograms) {
    data = std::make_shared<EventManager>(
        PixelManager(arcs, triplets, tubes, pixelation, calibration),
        HistogramManager(arcs ,triplets, calibration)
        );
  } else {
    data = std::make_shared<EventManager>(PixelManager(arcs, triplets, tubes, pixelation, calibration));
  }
  data->storePixels(store_pixels);
  data->storeEvents(store_events);

  if (!to.has_value()){
    fmt::print("No end time provided; consuming until interrupted (Ctrl-C to stop and save)\n");
  }
  ESSConsumer consumer(configuration, from, to);

  // open (and structure) the output file once Kafka is positioned, so a
  // failed connection leaves no half-made file behind, but before consuming:
  // a path problem surfaces now instead of after the consumption has finished
  const bool periodic = write_every.count() > 0 || write_buffer > 0;
  data->open_file(output_file.value_or("fylgje.h5"), std::nullopt, periodic);
  std::optional<bifrost::data::AsyncWriter> writer;
  if (periodic) {
    if (write_buffer > 0 && write_every.count() > 0) {
      fmt::print("Writing to file when buffered events exceed {} or every {}\n",
                 fylgje::bytes_to_size_string(write_buffer),
                 kafka::time::milliseconds_to_duration_string(write_every));
    } else if (write_buffer > 0) {
      fmt::print("Writing to file when buffered events exceed {}\n",
                 fylgje::bytes_to_size_string(write_buffer));
    } else {
      fmt::print("Writing to file every {}\n",
                 kafka::time::milliseconds_to_duration_string(write_every));
    }
    if (store_histograms) {
      fmt::print("Histogram data is written once at exit\n");
    }
    // writes happen on the AsyncWriter's thread, overlapping consumption; the
    // loop below only checks the triggers and hands batches over. Until
    // finish(), the writer thread is the only one allowed to touch the open
    // HDF5 file. A failed write raises cli_interrupted, ending the loop.
    writer.emplace(*data, &cli_interrupted);
  } else {
    fmt::print("Periodic writing disabled; the file is written once at exit\n");
  }

  // live progress feedback on stderr (stdout stays machine-readable): a
  // single '\r'-rewritten line on a terminal, an occasional plain line when
  // redirected.
  const auto duration_string = [](const std::chrono::steady_clock::duration d) -> std::string {
    const auto ms = std::chrono::duration_cast<kafka::time::milliseconds>(d);
    if (ms.count() == 0 && d > std::chrono::steady_clock::duration::zero()) {
      return "<1ms";
    }
    return kafka::time::milliseconds_to_duration_string(ms);
  };
  const bool tty = isatty(fileno(stderr)) != 0;
  const auto progress_interval = tty ? std::chrono::seconds{1} : std::chrono::seconds{10};
  bool progress_line_open{false};
  std::size_t progress_length{0};
  const auto run_start = std::chrono::steady_clock::now();
  const auto progress = [&] {
    auto line = fmt::format("consuming...  elapsed {} | {} messages | {} readouts",
                            duration_string(std::chrono::steady_clock::now() - run_start),
                            consumer.message_count(), consumer.event_count());
    if (writer.has_value()) {
      if (const auto since = writer->since_last_write(); since.has_value()) {
        line += fmt::format(" | last write {} ago", duration_string(since.value()));
      }
    }
    if (tty) {
      // pad over any leftover tail of a previously longer line
      const auto pad = line.size() < progress_length ? std::string(progress_length - line.size(), ' ') : std::string{};
      fmt::print(stderr, "\r{}{}", line, pad);
      std::fflush(stderr);
      progress_length = line.size();
      progress_line_open = true;
    } else {
      fmt::print(stderr, "{}\n", line);
    }
  };
  // terminate the progress line before printing anything else
  const auto break_progress_line = [&progress_line_open] {
    if (progress_line_open) {
      std::fputc('\n', stderr);
      progress_line_open = false;
    }
  };

  cli_interrupted.store(false);
  // SIGTERM too: timeout, kill and systemd would otherwise skip the save and
  // leave an SWMR file unclosed
  const auto previous_int = std::signal(SIGINT, fylgje_cli_on_signal);
  const auto previous_term = std::signal(SIGTERM, fylgje_cli_on_signal);
  auto last_handoff = std::chrono::steady_clock::now();
  auto last_progress = last_handoff;
  while (!cli_interrupted.load()) {
    auto batch = consumer.next_batch(batch_events, batch_timeout);
    if (!batch.has_value()) {
      break; // the window is done, or Kafka failed
    }
    data->add(std::move(batch.value()));
    const auto now = std::chrono::steady_clock::now();
    if (writer.has_value()) {
      const bool by_size = write_buffer > 0
          && data->buffered_bytes() >= static_cast<size_t>(write_buffer);
      const bool by_time = write_every.count() > 0 && now - last_handoff >= write_every;
      if (by_size || by_time) {
        writer->enqueue({data->take_messages(),
                         store_pixels ? data->pixel_snapshot() : bifrost::data::PixelManager::data_t{}});
        last_handoff = std::chrono::steady_clock::now();
      }
    }
    if (verbose && now - last_progress >= progress_interval) {
      progress();
      last_progress = now;
    }
  }
  std::signal(SIGINT, previous_int == SIG_ERR ? SIG_DFL : previous_int);
  std::signal(SIGTERM, previous_term == SIG_ERR ? SIG_DFL : previous_term);
  break_progress_line();
  // a failed write also raises the flag, to stop consumption promptly
  if (writer.has_value() && writer->failed()) {
    fmt::print("Writing failed; stopped consuming\n");
  } else if (cli_interrupted.load()) {
    fmt::print("Interrupted; saving collected data\n");
  }
  if (consumer.error().has_value()) {
    fmt::print("{}; stopped consuming\n", consumer.error().value());
  }
  fmt::print("Processed {} AR51 messages ({} bad) and {} CAEN readouts ({} bad)\n",
             consumer.message_count(), consumer.bad_messages(), consumer.event_count(), consumer.bad_readouts());

  // machine-readable summary, relied upon by the integration test harness;
  // printed before the writer drains so the counts appear promptly
  fmt::print("messages_consumed={}\n", consumer.message_count());
  fmt::print("readouts_processed={}\n", consumer.event_count());

  int exit_code{consumer.failed() ? 1 : 0};
  if (writer.has_value()) {
    // say how much output work remains when it will take noticeable time:
    // with large --write-buffer values the drain plus the final tail write
    // can run for a while after consumption ends
    if (const auto queued = writer->pending_batches();
        queued > 0 || data->buffered_bytes() >= (size_t{64} << 20)) {
      fmt::print("Writing remaining data to file ({} queued batch(es) and {} buffered)...\n",
                 queued, fylgje::bytes_to_size_string(static_cast<int64_t>(data->buffered_bytes())));
    }
    try {
      // drain queued batches and stop the thread; the EventManager is ours
      // again afterward (close_file below writes the tail + histograms)
      writer->finish();
    } catch (const std::exception & e) {
      fmt::print("Writing failed: {}\n", e.what());
      exit_code = 1;
    }
  }
  const auto close_start = std::chrono::steady_clock::now();
  try {
    data->close_file();
  } catch (const std::exception & e) {
    fmt::print("Failed to finalise the output file: {}\n", e.what());
    exit_code = 1;
  }
  if (verbose) {
    const auto close_time = std::chrono::steady_clock::now() - close_start;
    const auto write_time = (writer.has_value() ? writer->write_duration()
                                                : std::chrono::steady_clock::duration{0}) + close_time;
    const auto flushes = (writer.has_value() ? writer->flushes() : 0) + 1; // + the final write during close
    auto line = fmt::format("timing: consuming {}, writing {} ({} flushes)",
                            duration_string(consumer.consume_duration()),
                            duration_string(write_time), flushes);
    if (writer.has_value() && writer->stall_duration() >= std::chrono::milliseconds{1}) {
      line += fmt::format(", consumer stalled {}", duration_string(writer->stall_duration()));
    }
    fmt::print(stderr, "{}\n", line);
  }
  return exit_code;
}