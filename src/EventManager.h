// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief fylgje interface to handle events from AR51 format messages
//===----------------------------------------------------------------------===//
#pragma once
#include "HistogramManager.h"
#include "MessageType.h"
#include "PixelManager.h"

#include <fmt/format.h>
#include <highfive/highfive.hpp>

#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

namespace bifrost::data {
  class EventManager {
  public:
    using message_t = bifrost::message_t;
  protected:
    std::vector<message_t> messages;
    PixelManager pixel_manager;
    std::optional<HistogramManager> histogram_manager;
    bool store_pixels{false};
    bool store_events{false};
    // incremental-writing state (see open_file/flush/close_file)
    std::optional<HighFive::File> out_file;
    std::optional<HighFive::Group> out_group;
    std::optional<HighFive::DataSet> out_messages;
    size_t messages_written{0};

  public:
    EventManager(PixelManager && pixelManager, HistogramManager && histogramManager)
      : pixel_manager{std::move(pixelManager)}, histogram_manager{std::move(histogramManager)} {}
    EventManager(const PixelManager & pixelManager, const HistogramManager & histogramManager)
      : pixel_manager{pixelManager}, histogram_manager{histogramManager} {}

    explicit EventManager(PixelManager && pixelManager) : pixel_manager{std::move(pixelManager)} {}
    explicit EventManager(const PixelManager & pixelManager) : pixel_manager{pixelManager} {}

    /// \brief Add a message to the event manager from a message_t
    bool add(const message_t & message);
    /// \brief Add a batch of messages, e.g. from ESSConsumer::next_batch
    /// \return false if any message fell outside the histograms
    bool add(std::vector<message_t> && batch);
    /// \brief Add a message to the event manager from its components
    bool add(int fiber, int group, int a, int b, double time, uint32_t high, uint32_t low);

    EventManager & storePixels(const bool store=true) {
      store_pixels = store;
      return *this;
    }
    EventManager & storeEvents(const bool store=true) {
      store_events = store;
      return *this;
    }

    void clear() {
      pixel_manager.clear();
      if (histogram_manager.has_value()){
        histogram_manager->clear();
      }
    }

    const HistogramManager & histograms() const {
      if (histogram_manager.has_value()){
        return *histogram_manager;
      }
      throw std::runtime_error("No histogram manager available");
    }
    HistogramManager & histograms() {
      if (histogram_manager.has_value()){
        return *histogram_manager;
      }
      throw std::runtime_error("No histogram manager available");
    }

    const PixelManager & pixels() const { return pixel_manager; }


    // Incremental writing: open_file creates the complete file structure up
    // front (events dataset chunked and unlimited), flush appends collected
    // events (clearing them from memory) and rewrites histograms/pixels in
    // place, close_file flushes and releases the file. With swmr=true the
    // file is reopened in HDF5 Single-Writer/Multiple-Reader mode after
    // creation, so other processes can read it (ReadSWMR + refresh) while it
    // is written; this requires the HDF5 1.10-1.14 file format. Not thread-safe:
    // call add/flush/close_file from one thread.
    void open_file(const std::filesystem::path & file, const std::optional<std::string> & group = std::nullopt, bool swmr = false);
    void flush();
    void close_file();

    // Async-writing support (see AsyncWriter). take_messages, buffered_bytes,
    // and pixel_snapshot belong to the thread that calls add(); write_events,
    // write_pixels, and file_flush touch only the HDF5 handles and must all
    // run on a single writer thread, never concurrently with open_file,
    // flush, or close_file (the HDF5 build is not thread-safe).
    [[nodiscard]] std::vector<message_t> take_messages();
    [[nodiscard]] size_t buffered_bytes() const { return messages.size() * sizeof(message_t); }
    [[nodiscard]] PixelManager::data_t pixel_snapshot() const { return pixel_manager.counts(); }
    void write_events(const std::vector<message_t> & batch);
    void write_pixels(const PixelManager::data_t & snapshot) const;
    void file_flush();

  private:
    /// \brief count a message into the pixels and any histograms
    bool tally(const message_t & message);
  };
}