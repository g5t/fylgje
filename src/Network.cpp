// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief Network data structures for the ESS readout system and interface details for Kafka service
//===----------------------------------------------------------------------===//
#include "Network.h"
#include "Verbosity.h"
#include <algorithm>
#include <fmt/format.h>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <unistd.h>
#include <vector>
#include <tuple>
#include <sstream>

using namespace ess::network;

namespace {
  // broker round trips during positioning; generous for remote brokers
  constexpr int kafka_timeout_ms{5'000};
}
//
// // Copied from daqlite - modified to not reinstantiate charset 'length' times
// static std::string randomGroupString(const size_t length) {
//   srand(getpid());
//   constexpr char charset[] = "0123456789"
//                          "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
//                          "abcdefghijklmnopqrstuvwxyz";
//   constexpr size_t max_index = (sizeof(charset) - 1);
//   auto a_random_character = []() -> char {
//     return charset[rand() % max_index];
//   };
//   std::string str(length, 0);
//   std::generate_n(str.begin(), length, a_random_character);
//   return str;
// }


RdKafka::KafkaConsumer * ess::network::subscribe_topic(
    const Configuration & Config,
    const std::vector<std::pair<std::string, std::string>> & kafkaConfig
    ){
  const std::unique_ptr<RdKafka::Conf> mConf{RdKafka::Conf::create(RdKafka::Conf::CONF_GLOBAL)};
  if (!mConf) {
    throw std::runtime_error("Unable to create global Kafka Conf object");
  }
  std::string ErrStr;
  // a rejected setting must stop us: ignoring it could, e.g., silently drop
  // security.protocol and connect unauthenticated. Only the name is reported,
  // since values may be secrets (librdkafka's ErrStr may still quote one).
  const auto set = [&](const std::string & name, const std::string & value) {
    if (mConf->set(name, value, ErrStr) != RdKafka::Conf::CONF_OK) {
      throw std::runtime_error(fmt::format("Kafka setting '{}' rejected: {}", name, ErrStr));
    }
  };
  /// \todo figure out good values for these
  /// \todo some may be obsolete
  set("metadata.broker.list", Config.Kafka.Broker);
  set("message.max.bytes", Config.Kafka.MessageMaxBytes);
  set("fetch.message.max.bytes", Config.Kafka.FetchMessagMaxBytes);
  set("group.id", fmt::format("Groupid (pid) {}", getpid()));
  set("enable.auto.commit", Config.Kafka.EnableAutoCommit);
  set("enable.auto.offset.store", Config.Kafka.EnableAutoOffsetStore);
  // without this, ERR__PARTITION_EOF is never delivered and a finite-window
  // consumer has no way to learn that a partition is exhausted
  set("enable.partition.eof", "true");

  for (const auto &[name, value] : kafkaConfig) {
    set(name, value);
  }
  const auto ret = RdKafka::KafkaConsumer::create(mConf.get(), ErrStr);
  if (!ret) {
    throw std::runtime_error(fmt::format("Failed to create Kafka consumer: {}", ErrStr));
  }
  // **DO NOT** subscribe to the topic -- we need to set the offset _before_ *ASSIGNING* the topic.
  return ret;
}

void ess::network::PartitionWindow::reset(RdKafka::KafkaConsumer * consumer) {
  states_.clear();
  std::vector<RdKafka::TopicPartition*> tps;
  consumer->assignment(tps);
  for (const auto tp: tps) {
    states_[tp->partition()] = {};
  }
  RdKafka::TopicPartition::destroy(tps);
}



static void set_topic_partition_offset(
    Configuration & configuration,
    RdKafka::KafkaConsumer * consumer,
    std::vector<RdKafka::TopicPartition *>& tps,
    const Start start,
    const int64_t ms_since_utc_epoch
){
  auto set_offset = [&](RdKafka::TopicPartition* tp) {
    int64_t low{0}, high{0};
    const auto partition = tp->partition();
    // the cached values are absent before any fetch; ask the broker then
    if (consumer->get_watermark_offsets(configuration.Kafka.Topic, partition, &low, &high) != RdKafka::ERR_NO_ERROR
        || low == high) {
      if (const auto resp = consumer->query_watermark_offsets(configuration.Kafka.Topic, partition, &low, &high, kafka_timeout_ms);
          resp != RdKafka::ERR_NO_ERROR) {
        throw std::runtime_error(fmt::format("Failed retrieving watermark offsets for {} (partition {}): {}",
                                             configuration.Kafka.Topic, partition, err2str(resp)));
      }
    }
    tp->set_offset(start == Start::Beginning ? low : start == Start::End ? high : ms_since_utc_epoch);
    return std::make_pair(low, high);
  };

  // purely ascetic sorting
  std::sort(tps.begin(), tps.end(), [](const RdKafka::TopicPartition* a, const RdKafka::TopicPartition* b) {
    return a->partition() < b->partition();
  });

  std::map<int, std::pair<int64_t, int64_t>> low_high;
  for (const auto tp: tps){
    low_high.insert({tp->partition(), set_offset(tp)});
  }

  if (start == Start::Time){
    // now handle converting a time to an offset
    // on failure tp->offset() would still hold the timestamp, which assign()
    // would take as an (out-of-range) offset
    if (const auto resp = consumer->offsetsForTimes(tps, kafka_timeout_ms); resp != RdKafka::ERR_NO_ERROR){
      throw std::runtime_error(fmt::format("Failed retrieving soonest offset after {} for {}: {}",
                                           ms_since_utc_epoch, configuration.Kafka.Topic, err2str(resp)));
    }
    for (const auto tp: tps){
      if (tp->err() != RdKafka::ERR_NO_ERROR) {
        throw std::runtime_error(fmt::format("Failed retrieving soonest offset after {} for {} partition {}: {}",
                                             ms_since_utc_epoch, configuration.Kafka.Topic, tp->partition(), err2str(tp->err())));
      }
      // A negative offset means no message at or after the requested time
      // (always the case for "from now"): start at the high watermark rather
      // than reading and dropping all retained data. A broker without
      // timestamp lookup answers -1 for every time; there start at the low
      // watermark, since handle_message drops out-of-window messages anyway.
      if (tp->offset() < 0) {
        const auto & [low, high] = low_high.at(tp->partition());
        tp->set_offset(configuration.Kafka.TimestampLookup ? high : low);
      }
    }
  }

  if (fylgje::log::debug()) {
    std::stringstream ss;
    ss << "Offsets for " << configuration.Kafka.Topic << " (partition: [min, offset, max]) are [\n";
    for (const auto tp: tps){
      const auto &[low, high] = low_high.at(tp->partition());
      ss << "  " << tp->partition() << ": [" << low << ", " << tp->offset() << ", " << high << "],\n";
    }
    if (!tps.empty()) ss.seekp(-2, ss.cur);
    ss << "\n]\n";
    fmt::print("{}", ss.str()); // a runtime format string would throw on braces
  }
}


void ess::network::set_consumer_offset(
    Configuration & configuration,
    RdKafka::KafkaConsumer * consumer,
    const Start start,
    const int64_t ms_since_utc_epoch
){
  // set the consumer starting point, using the partition's known offsets ...
  const RdKafka::Topic *only_rkt{nullptr};
  RdKafka::Metadata *metadata_ptr{nullptr};
  std::vector<int32_t> partitions;

  if (const auto resp = consumer->metadata(true, only_rkt, &metadata_ptr, kafka_timeout_ms);
      resp != RdKafka::ERR_NO_ERROR || metadata_ptr == nullptr) {
    delete metadata_ptr;
    throw std::runtime_error(fmt::format("Failed retrieving metadata from {}: {}",
                                         configuration.Kafka.Broker, err2str(resp)));
  }
  {
    const auto topic_metadata = metadata_ptr->topics();
    const auto debug = fylgje::log::debug();
    if (debug) {
      fmt::print("Got metadata about on {} topics\n", topic_metadata->size());
    }
    for (const auto &topic_meta: *topic_metadata) {
      if (topic_meta->topic() == configuration.Kafka.Topic) {
        if (debug) {
          fmt::print(" {} has {} partitions [", topic_meta->topic(), topic_meta->partitions()->size());
        }
        const auto &partitions_metadata = topic_meta->partitions();
        for (const auto &partition_metadata: *partitions_metadata) {
          if (debug) {
            fmt::print(" {},", partition_metadata->id());
          }
          // keep track of the partition numbers (in case they're not contiguous)
          partitions.push_back(partition_metadata->id());
        }
        if (debug) {
          fmt::print("]\n");
        }
      }
    }
    delete metadata_ptr;
  }
  if (partitions.empty()) {
    // an unknown topic would otherwise poll forever with nothing assigned
    throw std::runtime_error(fmt::format("Topic {} has no partitions on {}",
                                         configuration.Kafka.Topic, configuration.Kafka.Broker));
  }

  std::vector<RdKafka::TopicPartition*> tps;
  tps.reserve(partitions.size());
  std::transform(
    partitions.cbegin(), partitions.cend(), std::back_inserter(tps),
    [&configuration](const auto& partition) {
      return RdKafka::TopicPartition::create(configuration.Kafka.Topic, partition);
  });
  set_topic_partition_offset(configuration, consumer, tps, start, ms_since_utc_epoch);
  consumer->assign(tps); // since consumption hasn't started, we seek by assigning the (topic, partition, offset)
  RdKafka::TopicPartition::destroy(tps); // assign() copies the list
}


int64_t ess::network::consume_all(
    Configuration & configuration,
    RdKafka::KafkaConsumer * consumer
){
  std::vector<RdKafka::TopicPartition*> tps;
  consumer->assignment(tps);
  if (tps.empty()) {
    set_consumer_offset(configuration, consumer, Beginning, 0);
  } else {
    consumer->resume(tps);
    set_topic_partition_offset(configuration, consumer, tps, Beginning, 0);
    for (const auto & tp: tps){
      if (const auto resp = consumer->seek(*tp, 5000); resp != RdKafka::ERR_NO_ERROR) {
        fmt::print("Failed seeking {} partition {} to offset {}: {}\n",
                   configuration.Kafka.Topic, tp->partition(), tp->offset(), err2str(resp));
      }
    }
  }
  RdKafka::TopicPartition::destroy(tps);
  return 0;
}

int64_t ess::network::consume_from(
    Configuration & configuration,
    RdKafka::KafkaConsumer * consumer,
    const std::optional<kafka::time::milliseconds> since_epoch
){
  const auto earliest_timestamp = since_epoch.has_value() ? since_epoch.value().count() : 0;
  std::vector<RdKafka::TopicPartition*> tps;
  consumer->assignment(tps);
  if (tps.empty()) {
    // first positioning: discover partitions, set offsets, and assign in one go
    set_consumer_offset(configuration, consumer, Time, earliest_timestamp);
  } else {
    // re-windowing an active consumer (GUI): resume anything paused and seek
    consumer->resume(tps);
    set_topic_partition_offset(configuration, consumer, tps, Time, earliest_timestamp);
    for (const auto & tp: tps){
      if (const auto resp = consumer->seek(*tp, 5000); resp != RdKafka::ERR_NO_ERROR) {
        fmt::print("Failed seeking {} partition {} to offset {}: {}\n",
                   configuration.Kafka.Topic, tp->partition(), tp->offset(), err2str(resp));
      }
    }
  }
  RdKafka::TopicPartition::destroy(tps);
  return earliest_timestamp;
}

int64_t ess::network::consume_until(
    Configuration & /*configuration*/,
    RdKafka::KafkaConsumer * /*consumer*/,
    int64_t /*early*/,
    std::optional<kafka::time::milliseconds> since_epoch
){
  // positioning is consume_from's job; this only records the window end
  return since_epoch.has_value() ? since_epoch.value().count() : -1;
}

std::tuple<Status, uint32_t, uint32_t> ess::network::handle_message(
    RdKafka::KafkaConsumer * consumer,
    const int64_t early, const int64_t late,
    const RdKafka::Message * message,
    CallbacksType & callbacks,
    PartitionWindow & window
) {
  switch (message->err()) {
    case RdKafka::ERR__TIMED_OUT:
      return {Continue, 0, 0};

    case RdKafka::ERR_NO_ERROR: {
      const auto partition = message->partition();
      if (window.is_done(partition)) {
        // straggler from a partition already past the window end
        return {Continue, 0, 0};
      }
      window.clear_eof(partition); // new data: no longer caught up
      if (const auto message_timestamp = message->timestamp().timestamp; late >= 0 && message_timestamp >= late) {
        // this partition has passed the window end; others may not have.
        // pause it so we stop fetching its (out-of-window) tail
        window.mark_done(partition);
        std::vector<RdKafka::TopicPartition*> tp{
            RdKafka::TopicPartition::create(message->topic_name(), partition)};
        consumer->pause(tp);
        RdKafka::TopicPartition::destroy(tp);
        return {window.all_done() ? Halt : Continue, 0, 0};
      } else if (message_timestamp < early && early >= 0 && message_timestamp >= 0) {
        // seen when the seek fell back to the low watermark; drop silently
        return {Continue, 0, 0};
      }
      // verifying also checks the identifier and that every offset, and the
      // raw_data vector, lie inside the payload
      flatbuffers::Verifier verifier(static_cast<const uint8_t *>(message->payload()), message->len());
      if (message->payload() == nullptr || !VerifyRawReadoutMessageBuffer(verifier)) {
        if (fylgje::log::debug()) {
          fmt::print("Not a valid ar51 Kafka message\n");
        }
        return {Continue, 0, 1};
      }
      auto [count, bad] = process_AR51_data(message, callbacks);
      // whether or not it had events, this is an AR51 message; bad ones are
      // also counted in the end-of-run bad-message total
      return {count ? Update : Continue, 1, bad};
    }
    case RdKafka::ERR__PARTITION_EOF: {
      if (late < 0) {
        // live mode: the partition may receive more data, keep polling
        return {Continue, 0, 0};
      }
      if (kafka::time::now_milliseconds().count() < late) {
        // the window is still open: this partition is caught up for now, but
        // in-window messages may yet arrive -- keep polling
        window.mark_eof(message->partition());
        return {Continue, 0, 0};
      }
      window.mark_done(message->partition());
      if (fylgje::log::debug()) {
        fmt::print("Reached end of partition {}\n", message->partition());
      }
      return {window.all_done() ? Halt : Continue, 0, 0};
    }
    default:
      fmt::print("Consume failed: {}\n", message->errstr());
      return {Failed, 0, 0};
  }
}


/// Main processing function for AR51 data
std::tuple<uint32_t, uint32_t> ess::network::process_AR51_data(const RdKafka::Message *Msg, CallbacksType & callbacks) {
  // First check header
  const auto & RawReadoutMsg = GetRawReadoutMessage(Msg->payload());
  const auto * raw_data = RawReadoutMsg->raw_data();
  // the header is read in place: it must fit before it is looked at
  if (raw_data == nullptr || raw_data->size() < sizeof(struct PacketHeaderV0)) {
    if (fylgje::log::debug()) {
      printf("Readout shorter than its header\n");
    }
    return {0, 1};
  }
  const auto MsgSize = static_cast<int>(raw_data->size());
  auto * Header = reinterpret_cast<const struct PacketHeaderV0 *>(RawReadoutMsg->raw_data()->Data());
  if ((Header->CookieAndType & 0xffffff) != 0x535345) {
    // per-message: gated so a stream of foreign packets cannot flood stdout
    // (still counted in the end-of-run bad-message total)
    if (fylgje::log::debug()) {
      printf("Non-ESS readout (cookie 0x%08x)\n", Header->CookieAndType);
    }
    return {0, 1};
  }
  if (Header->TotalLength !=  MsgSize) {
    if (fylgje::log::debug()) {
      printf("Readout size mismatch\n");
    }
    return {0, 1};
  }
  size_t common_header_length{0};
  if (Header->Version == 1) {
    common_header_length = sizeof(struct PacketHeaderV1);
  } else {
    common_header_length = sizeof(struct PacketHeaderV0);
  }
  if (MsgSize <= static_cast<int>(common_header_length)) {
    return {0, 1};
  }

  auto * DataPtr = reinterpret_cast<const uint8_t *>(Header) + common_header_length;
  const auto DataLength = Header->TotalLength - common_header_length;
  auto Type = Header->CookieAndType >> 28;

  // extract the pulse time information from the header to pass to the technology specific callback
  const PulseTimes times{Header->PulseHigh, Header->PulseLow, Header->PrevPulseHigh, Header->PrevPulseLow};
  // Dispatch technology specific
  if (callbacks.find(Type) != callbacks.end()){
    return {callbacks[Type](DataPtr, static_cast<int>(DataLength), &times), 0};
  }
  if (fylgje::log::debug()) {
    fmt::print("Unregistered readout Type {}\n", Type);
  }
  return {0, 1};
}

