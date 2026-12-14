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
