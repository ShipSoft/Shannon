# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

include(Catch)

add_executable(gaussian_smearer_test gaussian_smearer_test.cpp)
target_link_libraries(
    gaussian_smearer_test
    PRIVATE shannon_core Catch2::Catch2WithMain
)
catch_discover_tests(gaussian_smearer_test)

add_executable(spill_test spill_test.cpp)
target_link_libraries(spill_test PRIVATE shannon_core Catch2::Catch2WithMain)
catch_discover_tests(spill_test)

add_executable(global_event_rank_test global_event_rank_test.cpp)
target_include_directories(
    global_event_rank_test
    PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(global_event_rank_test PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(global_event_rank_test)

add_executable(test_digitise test_digitise.cpp)
target_link_libraries(test_digitise PRIVATE shannon_core Catch2::Catch2WithMain)
catch_discover_tests(test_digitise)

add_executable(test_validation_histograms test_validation_histograms.cpp)
target_link_libraries(
    test_validation_histograms
    PRIVATE shannon_validation ROOT::RIO Catch2::Catch2WithMain
)
catch_discover_tests(test_validation_histograms)

# Runs the workflow on an input with hits of an unknown detector id.
add_test(
    NAME unknown_detector
    COMMAND
        "${PROJECT_SOURCE_DIR}/scripts/unknown_detector.sh"
        "${PROJECT_BINARY_DIR}"
)

add_executable(sorted_random_test sorted_random_test.cpp)
target_include_directories(
    sorted_random_test
    PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
    sorted_random_test
    PRIVATE SHiP::Random Catch2::Catch2WithMain
)
catch_discover_tests(sorted_random_test)
