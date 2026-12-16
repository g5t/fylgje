cmake_minimum_required(VERSION 3.20)
project(fylgje LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -pedantic)
endif()

# wheels only need the executable; elsewhere build the tests when GTest is
# available, so a plain build without it still configures
if(SKBUILD)
  set(fylgje_tests_default OFF)
else()
  find_package(GTest QUIET)
  set(fylgje_tests_default ${GTest_FOUND})
endif()
option(FYLGJE_BUILD_TESTS "Build the test suite" ${fylgje_tests_default})

# the fylgje._capture Python module: always in wheels, elsewhere when nanobind is found
find_package(Python 3.12 COMPONENTS Interpreter Development.Module OPTIONAL_COMPONENTS Development.SABIModule)
if(Python_FOUND)
  execute_process(COMMAND "${Python_EXECUTABLE}" -m nanobind --cmake_dir
                  OUTPUT_STRIP_TRAILING_WHITESPACE OUTPUT_VARIABLE nanobind_ROOT ERROR_QUIET)
  find_package(nanobind CONFIG QUIET)
endif()
option(FYLGJE_BUILD_PYTHON "Build the fylgje._capture Python module" ${nanobind_FOUND})
if(NOT FYLGJE_BUILD_PYTHON)
  message(STATUS "fylgje: no nanobind for ${Python_EXECUTABLE}, fylgje._capture skipped")
endif()
if(SKBUILD AND NOT nanobind_FOUND)
  message(FATAL_ERROR "fylgje: wheels need nanobind and Python >= 3.12 development files")
endif()
# the capture library is linked into the Python module, a shared library
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_subdirectory(src)

if(FYLGJE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
