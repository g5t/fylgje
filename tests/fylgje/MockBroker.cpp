// Copyright (C) 2026 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief A mock Kafka cluster serving a synthetic ar51 stream to other
///        processes, for the Python tests of fylgje.Stream
///
/// Topic "mocktopic" holds SyntheticStream{n_messages = 300, dt_ms = 100},
/// timestamped from a minute ago. Prints "<bootstrap servers> <t0 ms> <end ms>"
/// once it is ready, then serves until its standard input closes.
//===----------------------------------------------------------------------===//
#include <cstdio>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <librdkafka/rdkafkacpp.h>
#include "KafkaTime.h"
#include "MockKafkaCluster.h"
#include "SyntheticData.h"

int main() {
  fylgje::test::MockKafkaCluster cluster;
  fylgje::test::SyntheticStream stream;
  stream.n_messages = 300;
  stream.dt_ms = 100;
  stream.t0_ms = kafka::time::now_milliseconds().count() - 60'000;
  cluster.create_topic("mocktopic", stream.n_partitions);

  std::string err;
  std::unique_ptr<RdKafka::Conf> conf{RdKafka::Conf::create(RdKafka::Conf::CONF_GLOBAL)};
  conf->set("bootstrap.servers", cluster.bootstraps(), err);
  std::unique_ptr<RdKafka::Producer> producer{RdKafka::Producer::create(conf.get(), err)};
  if (!producer) {
    throw std::runtime_error("producer: " + err);
  }
  for (const auto & m: stream.messages()) {
    producer->produce("mocktopic", m.partition, RdKafka::Producer::RK_MSG_COPY,
                      const_cast<uint8_t *>(m.payload.data()), m.payload.size(), nullptr, 0, m.timestamp_ms, nullptr);
  }
  if (producer->flush(10'000) != RdKafka::ERR_NO_ERROR) {
    throw std::runtime_error("producer flush timed out");
  }
  std::printf("%s %lld %lld\n", cluster.bootstraps().c_str(), static_cast<long long>(stream.t0_ms),
              static_cast<long long>(stream.end_ms()));
  std::fflush(stdout);
  // serve until the parent closes our standard input
  std::cin.ignore(std::numeric_limits<std::streamsize>::max());
}
