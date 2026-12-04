set(TARGET_NAME SerializationTests)

add_executable(${TARGET_NAME}
    CdrWriterTest.cpp
    SerializerNodeTest.cpp
)

target_link_libraries(${TARGET_NAME}
    PUBLIC
        GTest::Main
        GTest::gtest
        ducta::ducta
)

gtest_discover_tests(${TARGET_NAME})
