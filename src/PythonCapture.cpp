// Copyright (C) 2026 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file PythonCapture.cpp
///
/// \brief fylgje._capture: pull decoded events from Kafka into Python
///
/// Batches cross as raw message_t bytes, without copying; fylgje.stream views
/// them as numpy records using the layout given here. No HDF5: h5py brings
/// its own, and two copies in one process would clash.
//===----------------------------------------------------------------------===//

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nanobind/nanobind.h>
#include <nanobind/ndarray.h>
#include <nanobind/stl/map.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>

#include "ESSConsumer.h"

namespace nb = nanobind;
using bifrost::message_t;

namespace {

using bytes_t = nb::ndarray<nb::numpy, uint8_t, nb::ndim<1>>;

/// \brief A Configuration and the ESSConsumer that refers to it, kept together
class Consumer {
public:
  Consumer(const std::string & broker, const std::string & topic, const int64_t from_ms,
           const std::optional<int64_t> to_ms, const std::map<std::string, std::string> & kafka,
           const bool timestamp_lookup) {
    config.Kafka.Broker = broker;
    config.Kafka.Topic = topic;
    config.Kafka.TimestampLookup = timestamp_lookup;
    config.KafkaConfig.assign(kafka.begin(), kafka.end());
    std::optional<kafka::time::milliseconds> to;
    if (to_ms.has_value()) {
      to = kafka::time::milliseconds{*to_ms};
    }
    consumer = std::make_unique<ESSConsumer>(config, kafka::time::milliseconds{from_ms}, to);
  }

  std::optional<bytes_t> next_batch(const std::size_t max_events, const double timeout_s) {
    std::optional<std::vector<message_t>> batch;
    {
      // Kafka polling and decoding need no Python objects
      nb::gil_scoped_release release;
      batch = live().next_batch(max_events, std::chrono::milliseconds{static_cast<int64_t>(timeout_s * 1000)});
    }
    if (!batch.has_value()) {
      return std::nullopt;
    }
    // the array owns the vector: no copy of the events
    auto * events = new std::vector<message_t>(std::move(*batch));
    nb::capsule owner(events, [](void * p) noexcept { delete static_cast<std::vector<message_t> *>(p); });
    const std::size_t shape[1]{events->size() * sizeof(message_t)};
    return bytes_t(reinterpret_cast<uint8_t *>(events->data()), 1, shape, owner);
  }

  /// \brief close the Kafka consumer now, rather than when Python collects this
  void close() { consumer.reset(); }

  ESSConsumer & live() const {
    if (!consumer) {
      throw std::runtime_error("the consumer is closed");
    }
    return *consumer;
  }

private:
  Configuration config;  // before consumer, which refers to it
  std::unique_ptr<ESSConsumer> consumer;
};

}

NB_MODULE(_capture, m) {
  m.doc() = "Pull decoded ar51 CAEN events from Kafka; use fylgje.Stream rather than this";

  // message_t as laid out in memory, for numpy: (name, offset, numpy type)
  nb::list fields;
  auto field = [&](const char * name, const std::size_t offset, const char * type) {
    fields.append(nb::make_tuple(name, offset, type));
  };
  field("event_high", offsetof(message_t, event_high), "<u4");
  field("event_low", offsetof(message_t, event_low), "<u4");
  field("pulse_high", offsetof(message_t, pulse_high), "<u4");
  field("pulse_low", offsetof(message_t, pulse_low), "<u4");
  field("prev_pulse_high", offsetof(message_t, prev_pulse_high), "<u4");
  field("prev_pulse_low", offsetof(message_t, prev_pulse_low), "<u4");
  field("a", offsetof(message_t, a), "<i2");
  field("b", offsetof(message_t, b), "<i2");
  field("fiber", offsetof(message_t, fiber), "u1");
  field("group", offsetof(message_t, group), "u1");
  m.attr("fields") = fields;
  m.attr("itemsize") = sizeof(message_t);

  nb::class_<Consumer>(m, "Consumer")
      .def(nb::init<const std::string &, const std::string &, int64_t, std::optional<int64_t>,
                    const std::map<std::string, std::string> &, bool>(),
           nb::arg("broker"), nb::arg("topic"), nb::arg("from_ms"), nb::arg("to_ms").none(),
           nb::arg("kafka"), nb::arg("timestamp_lookup"))
      .def("next_batch", &Consumer::next_batch, nb::arg("max_events"), nb::arg("timeout"),
           "Raw message_t bytes of at least max_events events, fewer (maybe none) after timeout "
           "seconds, or None once consumption has finished")
      .def("close", &Consumer::close)
      .def("set_maximum_idle", [](Consumer & c, const double s) {
             c.live().setMaximumIdle(std::chrono::milliseconds{static_cast<int64_t>(s * 1000)});
           })
      .def_prop_ro("error", [](const Consumer & c) { return c.live().error(); })
      .def_prop_ro("messages", [](const Consumer & c) { return c.live().message_count(); })
      .def_prop_ro("bad_messages", [](const Consumer & c) { return c.live().bad_messages(); })
      .def_prop_ro("events", [](const Consumer & c) { return c.live().event_count(); })
      .def_prop_ro("bad_readouts", [](const Consumer & c) { return c.live().bad_readouts(); });
}
