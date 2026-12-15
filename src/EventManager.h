// Copyright (C) 2025 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief fylgje interface to buffer events and write them to HDF5
//===----------------------------------------------------------------------===//
#pragma once
#include "MessageType.h"

#include <highfive/highfive.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace bifrost::data {
  class EventManager {
  public:
    using message_t = bifrost::message_t;
    /// \brief events per HDF5 chunk: 2 MiB before compression
    static constexpr hsize_t chunk_events{1 << 16};
  protected:
    std::vector<message_t> messages;
    // incremental-writing state (see open_file/flush/close_file)
    std::optional<HighFive::File> out_file;
    std::optional<HighFive::Group> out_group;
    std::optional<HighFive::DataSet> out_messages;
    size_t messages_written{0};

  public:
    /// \brief Buffer a batch of events, e.g. from ESSConsumer::next_batch
    void add(std::vector<message_t> && batch);

    // Incremental writing: open_file creates the complete file structure up
    // front (events dataset chunked, compressed and unlimited), flush appends
    // buffered events (clearing them from memory), close_file flushes and
    // releases the file. With swmr=true the file is reopened in HDF5
    // Single-Writer/Multiple-Reader mode after creation, so other processes
    // can read it (ReadSWMR + refresh) while it is written; this requires the
    // HDF5 1.10-1.14 file format. Not thread-safe: call add/flush/close_file
    // from one thread.
    void open_file(const std::filesystem::path & file, const std::optional<std::string> & group = std::nullopt, bool swmr = false);
    void flush();
    void close_file();

    // Async-writing support (see AsyncWriter). take_messages and
    // buffered_bytes belong to the thread that calls add(); write_events and
    // file_flush touch only the HDF5 handles and must run on a single writer
    // thread, never concurrently with open_file, flush, or close_file (the
    // HDF5 build is not thread-safe).
    [[nodiscard]] std::vector<message_t> take_messages();
    [[nodiscard]] size_t buffered_bytes() const { return messages.size() * sizeof(message_t); }
    void write_events(const std::vector<message_t> & batch);
    void file_flush();
  };
}
