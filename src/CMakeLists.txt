find_package(fmt REQUIRED)
find_package(HighFive REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(flatbuffers REQUIRED)
find_package(Threads REQUIRED)
# Conan provides a CMake config for librdkafka; conda-forge only pkg-config
find_package(RdKafka CONFIG QUIET)
if(RdKafka_FOUND)
  set(rdkafka_targets RdKafka::rdkafka++ RdKafka::rdkafka)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(RdKafka REQUIRED IMPORTED_TARGET rdkafka++ rdkafka)
  set(rdkafka_targets PkgConfig::RdKafka)
endif()

#=============================================================================
# ar51 flatbuffer header, generated from the vendored schema
#=============================================================================

set(ar51_schema ${PROJECT_SOURCE_DIR}/schemas/ar51_readout_data.fbs)
set(generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(
  OUTPUT ${generated_dir}/ar51_readout_data_generated.h
  COMMAND flatbuffers::flatc --cpp -o ${generated_dir} ${ar51_schema}
  DEPENDS ${ar51_schema}
  COMMENT "Generating ar51 flatbuffer header"
)

#=============================================================================
# fylgje_capture: Kafka consumption and ar51 decoding into events. No HDF5:
# anything else that takes events (e.g. Python bindings) links only this.
#=============================================================================

add_library(fylgje_capture STATIC
  Bytes.cpp
  Configuration.cpp
  ESSConsumer.cpp
  KafkaConfig.cpp
  KafkaTime.cpp
  Network.cpp
  Verbosity.cpp
  ${generated_dir}/ar51_readout_data_generated.h
)

target_include_directories(fylgje_capture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${generated_dir})

target_link_libraries(fylgje_capture
  PUBLIC fmt::fmt
  PUBLIC ${rdkafka_targets}
  PUBLIC nlohmann_json::nlohmann_json
  PUBLIC flatbuffers::flatbuffers
)

#=============================================================================
# fylgje_writer: events into a compressed HDF5 dataset
#=============================================================================

add_library(fylgje_writer STATIC
  AsyncWriter.cpp
  EventManager.cpp
  MessageType.cpp
)

target_link_libraries(fylgje_writer
  PUBLIC fylgje_capture
  PUBLIC HighFive::HighFive
  PUBLIC Threads::Threads
)

#=============================================================================
# fylgje-cli: headless consumer
#=============================================================================

add_executable(fylgje-cli CLI.cpp CLI.h Main.cpp)
target_link_libraries(fylgje-cli PRIVATE fylgje_writer)

if(SKBUILD)
  install(TARGETS fylgje-cli DESTINATION ${SKBUILD_SCRIPTS_DIR})
else()
  include(GNUInstallDirs)
  install(TARGETS fylgje-cli DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

#=============================================================================
# fylgje._capture: Python access to fylgje_capture, for fylgje.Stream
#=============================================================================

if(FYLGJE_BUILD_PYTHON)
  nanobind_add_module(_capture STABLE_ABI NB_STATIC PythonCapture.cpp)
  target_link_libraries(_capture PRIVATE fylgje_capture)
  if(SKBUILD)
    install(TARGETS _capture LIBRARY DESTINATION fylgje)
  else()
    # beside the build tree's python/fylgje, which fylgje/__init__.py adds to the package
    set_target_properties(_capture PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/python/fylgje)
  endif()
endif()
