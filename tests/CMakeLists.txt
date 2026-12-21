include(Catch)

add_executable(gaussian_smearer_test gaussian_smearer_test.cpp)
target_include_directories(
    gaussian_smearer_test
    PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
    gaussian_smearer_test
    PRIVATE SHiP::DataModel SHiP::Random Catch2::Catch2WithMain
)
catch_discover_tests(gaussian_smearer_test)

add_executable(spill_test spill_test.cpp)
target_include_directories(spill_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(spill_test PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(spill_test)

add_executable(global_event_rank_test global_event_rank_test.cpp)
target_include_directories(
    global_event_rank_test
    PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(global_event_rank_test PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(global_event_rank_test)
