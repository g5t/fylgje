include(CTest)  # Enable testing

#=============================================================================
# Serverless consumer tests: in-process mock Kafka cluster, synthetic ar51
# data. Run with `ctest -L mock`.
#=============================================================================

find_package(GTest REQUIRED)

add_executable(fylgje_mock_tests
        fylgje/SyntheticData.cpp
        fylgje/SyntheticData.h
        fylgje/MockKafkaCluster.h
        fylgje/TestAsyncWriter.cpp
        fylgje/TestBytes.cpp
        fylgje/TestConsumerMockCluster.cpp
        fylgje/TestEventManagerWriter.cpp
        fylgje/TestKafkaConfig.cpp
        fylgje/TestTime.cpp
)
target_link_libraries(fylgje_mock_tests
        PRIVATE fylgje_writer
        PRIVATE GTest::GTest
)

add_test(NAME fylgje_consumer_mock COMMAND fylgje_mock_tests)
set_tests_properties(fylgje_consumer_mock PROPERTIES
        LABELS "mock"
        TIMEOUT 300
)

# serves a synthetic stream to other processes, for the fylgje.Stream tests
add_executable(fylgje_mock_broker fylgje/MockBroker.cpp fylgje/SyntheticData.cpp fylgje/MockKafkaCluster.h)
target_link_libraries(fylgje_mock_broker PRIVATE fylgje_capture)

if(FYLGJE_BUILD_PYTHON)
  add_test(NAME fylgje_python_stream
           COMMAND ${Python_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/python/test_stream.py)
  set_tests_properties(fylgje_python_stream PROPERTIES
          LABELS "mock"
          TIMEOUT 300
          ENVIRONMENT "PYTHONPATH=${PROJECT_BINARY_DIR}/python;FYLGJE_MOCK_BROKER=$<TARGET_FILE:fylgje_mock_broker>"
  )
endif()

# the integration tests are driven from Python; without it, only the mock suite
find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_FOUND)
  message(STATUS "fylgje: no Python 3 interpreter, integration tests skipped")
  return()
endif()

#=============================================================================
# Ephemeral-broker integration test: podman Kafka + synthetic stream replay,
# exercising the fylgje-cli binary end-to-end. Run with `ctest -L integration`
# (needs podman and the python packages listed in test_fylgje_consumer_integration.py).
# For a full-size replay, invoke the python script manually with
# --stream-file <extracted 3GB dump>.
#=============================================================================

set(synthetic_stream ${CMAKE_CURRENT_BINARY_DIR}/synthetic_ar51_stream.jsonl)

add_test(
        NAME fylgje_generate_synthetic_stream
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_synthetic_stream.py
        --messages 300
        --partitions 3
        --readouts 10
        --start-time 2026-01-01T00:00:00Z
        --interval-ms 1000
        --output ${synthetic_stream}
)
set_tests_properties(fylgje_generate_synthetic_stream PROPERTIES
        FIXTURES_SETUP synthetic_stream
        LABELS "integration;podman"
        TIMEOUT 60
)

add_test(
        NAME fylgje_consumer_integration
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_fylgje_consumer_integration.py
        --consumer-exe $<TARGET_FILE:fylgje-cli>
        --stream-file ${synthetic_stream}
        --topic itest-topic
        --expected-count 300
        --partitions 3
        --consumer-arg=--from=2025-12-31T23:59:00Z
        --consumer-arg=--to=2026-01-01T00:10:00Z
        --consumer-arg=-e
)
set_tests_properties(fylgje_consumer_integration PROPERTIES
        FIXTURES_REQUIRED synthetic_stream
        LABELS "integration;podman"
        TIMEOUT 300
        # the script imports scripts.kafka_uploader relative to the tests dir
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        # one podman Kafka broker at a time, even under ctest -j
        RESOURCE_LOCK "podman-kafka"
)

# open-ended consumption stopped by SIGINT: the consumer must exit cleanly,
# report its counts, and still write the HDF5 file (with periodic writes on)
add_test(
        NAME fylgje_consumer_interrupt
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_fylgje_consumer_integration.py
        --consumer-exe $<TARGET_FILE:fylgje-cli>
        --stream-file ${synthetic_stream}
        --topic itest-interrupt
        --expected-count 300
        --partitions 3
        --interrupt-after 10
        --consumer-arg=--from=2025-12-31T23:59:00Z
        --consumer-arg=-e
        --consumer-arg=--write-every=2s
)
set_tests_properties(fylgje_consumer_interrupt PROPERTIES
        FIXTURES_REQUIRED synthetic_stream
        LABELS "integration;podman"
        TIMEOUT 300
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        # one podman Kafka broker at a time, even under ctest -j
        RESOURCE_LOCK "podman-kafka"
)

# a tiny --write-buffer forces many size-triggered flushes through the
# background AsyncWriter; every message must still land exactly once
add_test(
        NAME fylgje_consumer_buffer_flush
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_fylgje_consumer_integration.py
        --consumer-exe $<TARGET_FILE:fylgje-cli>
        --stream-file ${synthetic_stream}
        --topic itest-buffer
        --expected-count 300
        --partitions 3
        --consumer-arg=--from=2025-12-31T23:59:00Z
        --consumer-arg=--to=2026-01-01T00:10:00Z
        --consumer-arg=-e
        --consumer-arg=--write-buffer=64K
        --consumer-arg=--write-every=0
)
set_tests_properties(fylgje_consumer_buffer_flush PROPERTIES
        FIXTURES_REQUIRED synthetic_stream
        LABELS "integration;podman"
        TIMEOUT 300
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        # one podman Kafka broker at a time, even under ctest -j
        RESOURCE_LOCK "podman-kafka"
)
