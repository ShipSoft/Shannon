cmake_minimum_required(VERSION 3.21)
project(shannon VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Ensure plugin modules retain DT_NEEDED entries for all linked libraries,
# even if no symbols are directly referenced at link time (e.g. ROOT
# dictionary-only dependencies like SHiPDataModel's collection proxies).
# Apple's linker has no --no-as-needed; its counterpart of --as-needed is
# -dead_strip_dylibs (in conda-forge's LDFLAGS), so drop that instead.
if(APPLE)
    foreach(flags CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS)
        string(REPLACE "-Wl,-dead_strip_dylibs" "" ${flags} "${${flags}}")
    endforeach()
else()
    set(CMAKE_SHARED_LINKER_FLAGS
        "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--no-as-needed"
    )
    set(CMAKE_MODULE_LINKER_FLAGS
        "${CMAKE_MODULE_LINKER_FLAGS} -Wl,--no-as-needed"
    )
endif()

# Dependencies
find_package(SHiPDataModel 0.7 REQUIRED)
find_package(SHiPRandom 0.4 REQUIRED)

if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW) # use BoostConfig.cmake, not the removed FindBoost
endif()
find_package(spdlog REQUIRED)
find_package(phlex 0.4.1 REQUIRED)
# 6.42: RNTupleReader::Open loads the class layouts stored in a file, which
# data-model's I/O rules need to read older class versions.
find_package(
    ROOT
    6.42
    REQUIRED
    COMPONENTS Core RIO Hist MathCore ROOTNTuple
)

# Testing
include(CTest)
if(BUILD_TESTING)
    find_package(Catch2 3 REQUIRED)
endif()

# The config file with versions etc
configure_file(ShannonConfig.h.in ShannonConfig.h)

# Core library: the digitisation itself, without Phlex. Linked statically into
# the plugins and the unit tests, so it is built position independent and not
# installed.
add_library(shannon_core STATIC src/core/digitise.cpp)
set_target_properties(shannon_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(
    shannon_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(shannon_core PUBLIC SHiP::DataModel SHiP::Random)

# Validation histograms: a value that is filled per event and written once.
# Kept apart from shannon_core so that the digitisation does not link ROOT's
# histogram libraries.
add_library(shannon_validation STATIC src/core/validation_histograms.cpp)
set_target_properties(
    shannon_validation
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)
target_include_directories(
    shannon_validation
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(
    shannon_validation
    PUBLIC SHiP::DataModel ROOT::Hist
    PRIVATE ROOT::RIO ROOT::ROOTHistUtil
)

# Sim file reader plugin
add_library(read_sim_file MODULE src/read_sim_file.cpp)
target_include_directories(
    read_sim_file
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(
    read_sim_file
    PRIVATE
        phlex::module
        SHiP::DataModel
        SHiP::DataModelIO
        SHiP::Random
        ROOT::RIO
        ROOT::ROOTNTuple
)

# Digitisation plugin
add_library(digitise_hits MODULE src/digitise_hits.cpp)
target_include_directories(digitise_hits PUBLIC "${PROJECT_BINARY_DIR}")
target_link_libraries(
    digitise_hits
    PRIVATE phlex::module shannon_core spdlog::spdlog
)

# Digitised output module plugin
add_library(digitised_output_module MODULE src/digitised_output_module.cpp)
target_link_libraries(
    digitised_output_module
    PRIVATE
        phlex::module
        SHiP::DataModel
        SHiP::DataModelIO
        shannon_validation
        ROOT::RIO
        ROOT::ROOTNTuple
        spdlog::spdlog
)
target_compile_definitions(
    digitised_output_module
    PRIVATE SHANNON_VERSION="${PROJECT_VERSION}"
)

# Driver plugin: one "spill" data cell per entry of the input RNTuple
add_library(rntuple_entries_driver MODULE src/rntuple_entries_driver.cpp)
target_link_libraries(
    rntuple_entries_driver
    PRIVATE phlex::module ROOT::ROOTNTuple spdlog::spdlog
)

# Smoke-test input generator (build-only, not installed)
add_executable(make_test_input tools/make_test_input.cpp)
target_link_libraries(
    make_test_input
    PRIVATE
        SHiP::DataModel
        SHiP::DataModelIO
        ROOT::RIO
        ROOT::ROOTNTuple
        SHiP::Random
)

# Unit tests (build-only, not installed)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

# Install
include(GNUInstallDirs)

set(PLUGIN_TARGETS
    read_sim_file
    digitise_hits
    digitised_output_module
    rntuple_entries_driver
)

install(TARGETS ${PLUGIN_TARGETS} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY workflows/ DESTINATION share/shannon/workflows)
