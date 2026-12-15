// Copyright (C) 2026 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief Tests for EventManager incremental HDF5 writing (open_file/flush/
///        close_file) and its SWMR readability
//===----------------------------------------------------------------------===//
#include <filesystem>
#include <gtest/gtest.h>
#include <highfive/highfive.hpp>

#include "EventManager.h"
#include "Version.h"

namespace {

using bifrost::data::EventManager;

class EventManagerWriterTest : public ::testing::Test {
protected:
  std::unique_ptr<EventManager> data;
  std::filesystem::path path;

  void SetUp() override {
    data = std::make_unique<EventManager>();
    const auto * info = ::testing::UnitTest::GetInstance()->current_test_info();
    path = std::filesystem::path(::testing::TempDir()) /
           (std::string{"fylgje-writer-"} + info->name() + ".h5");
    std::filesystem::remove(path);
  }

  void TearDown() override { std::filesystem::remove(path); }

  /// messages with recognizable per-index fields
  static std::vector<bifrost::message_t> make_messages(const int count, const int first_index) {
    std::vector<bifrost::message_t> batch;
    for (int i = 0; i < count; ++i) {
      const auto n = static_cast<uint32_t>(first_index + i);
      batch.push_back({n, n + 1, n + 2, n + 3, n + 4, n + 5, static_cast<int16_t>(100 + n),
                       static_cast<int16_t>(200 + n), static_cast<uint8_t>(n % 6), static_cast<uint8_t>(n % 15)});
    }
    return batch;
  }

  void add_messages(const int count, const int first_index) const {
    data->add(make_messages(count, first_index));
  }

  [[nodiscard]] static HighFive::DataSet messages_dataset(const HighFive::File & file) {
    return file.getGroup("fylgje").getGroup("events").getDataSet("messages");
  }

  [[nodiscard]] static size_t extent(const HighFive::DataSet & dataset) {
    return dataset.getDimensions().at(0);
  }
};

TEST_F(EventManagerWriterTest, AppendsAcrossFlushes) {
  constexpr int first{100}, second{50};
  add_messages(first, 0);
  data->open_file(path, std::nullopt, true);
  data->flush();
  add_messages(second, first);
  data->close_file(); // final flush included

  const HighFive::File file(path, HighFive::File::ReadOnly);
  auto dataset = messages_dataset(file);
  ASSERT_EQ(extent(dataset), first + second);

  // field values survive the append boundary intact
  std::vector<bifrost::message_t> readback(first + second);
  dataset.read(readback);
  for (int n: {0, first - 1, first, first + second - 1}) {
    const auto u = static_cast<uint32_t>(n);
    EXPECT_EQ(readback[n].event_high, u) << "message " << n;
    EXPECT_EQ(readback[n].event_low, u + 1) << "message " << n;
    EXPECT_EQ(readback[n].pulse_high, u + 2) << "message " << n;
    EXPECT_EQ(readback[n].pulse_low, u + 3) << "message " << n;
    EXPECT_EQ(readback[n].prev_pulse_high, u + 4) << "message " << n;
    EXPECT_EQ(readback[n].prev_pulse_low, u + 5) << "message " << n;
    EXPECT_EQ(readback[n].a, 100 + n) << "message " << n;
    EXPECT_EQ(readback[n].b, 200 + n) << "message " << n;
    EXPECT_EQ(readback[n].fiber, n % 6) << "message " << n;
    EXPECT_EQ(readback[n].group, n % 15) << "message " << n;
  }

  // the version attribute comes from the shared Version.h definition
  auto events = file.getGroup("fylgje").getGroup("events");
  EXPECT_EQ(events.getAttribute("version").read<std::string>(), fylgje::version);
  EXPECT_EQ(dataset.getAttribute("tick_frequency").read<uint32_t>(), bifrost::tick_frequency);
}

/// The stored record is packed (no padding bytes) and the dataset is
/// shuffled and deflated
TEST_F(EventManagerWriterTest, StoresPackedCompressedRecords) {
  add_messages(10, 0);
  data->open_file(path);
  data->close_file();

  const HighFive::File file(path, HighFive::File::ReadOnly);
  const auto dataset = messages_dataset(file);
  EXPECT_EQ(dataset.getDataType().getSize(), 30u);
  EXPECT_LT(dataset.getDataType().getSize(), sizeof(bifrost::message_t));
  const hid_t dcpl = H5Dget_create_plist(dataset.getId());
  ASSERT_GE(dcpl, 0);
  EXPECT_EQ(H5Pget_nfilters(dcpl), 2);
  const auto filter = [dcpl](const unsigned index) {
    unsigned flags{0};
    size_t elements{0}; // in/out: no space for the filter's parameters
    return H5Pget_filter2(dcpl, index, &flags, &elements, nullptr, 0, nullptr, nullptr);
  };
  EXPECT_EQ(filter(0), H5Z_FILTER_SHUFFLE);
  EXPECT_EQ(filter(1), H5Z_FILTER_DEFLATE);
  H5Pclose(dcpl);
}

TEST_F(EventManagerWriterTest, SwmrReaderFollowsGrowth) {
  add_messages(10, 0);
  data->open_file(path, std::nullopt, true);
  data->flush();

  // a second handle (stand-in for another process) reads while we write
  {
    // the reader's handles close at the end of this scope
    const HighFive::File reader(path, HighFive::File::ReadOnly | HighFive::File::ReadSWMR);
    auto dataset = messages_dataset(reader);
    EXPECT_EQ(extent(dataset), 10u);

    add_messages(10, 10);
    data->flush();
    dataset.refresh();
    EXPECT_EQ(extent(dataset), 20u);
  }
  data->close_file();
}

TEST_F(EventManagerWriterTest, RefusesExistingGroup) {
  data->open_file(path);
  data->close_file();
  // the file now holds /fylgje: the writer must refuse it
  EXPECT_THROW(data->open_file(path), std::runtime_error);
}

}
