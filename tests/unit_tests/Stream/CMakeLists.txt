add_executable(StreamTests ReaderTest.cpp)
target_link_libraries(StreamTests PRIVATE GTest::Main GTest::gtest ducta::ducta)
gtest_discover_tests(StreamTests)
