set(TARGET_NAME NetworkTests)

add_executable(${TARGET_NAME}
    AddressTest.cpp
    UDPSocketTest.cpp
    UDPSenderReceiverTest.cpp
)

target_link_libraries(${TARGET_NAME}
    PUBLIC
        GTest::Main
        GTest::gtest
        ducta::ducta
)

gtest_discover_tests(${TARGET_NAME})
