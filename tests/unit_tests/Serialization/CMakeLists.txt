set(TARGET_NAME SerializationTests)

add_executable(${TARGET_NAME}
    CdrWriterTest.cpp
    McapPackerTest.cpp
    McapUnpackerTest.cpp
    SerializerNodeTest.cpp
)

target_compile_definitions(${TARGET_NAME} PRIVATE
    DUCTA_MCAP_GOLDEN_FILE="${CMAKE_CURRENT_SOURCE_DIR}/../../data/mcap_stream.bin")

target_link_libraries(${TARGET_NAME}
    PUBLIC
        GTest::Main
        GTest::gtest
        ducta::ducta
)

gtest_discover_tests(${TARGET_NAME})
