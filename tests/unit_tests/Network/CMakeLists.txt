set(TARGET_NAME NetworkTests)

add_executable(${TARGET_NAME}
    AddressTest.cpp
    UDPSocketTest.cpp
    ReceiverSenderTest.cpp
    ShmTest.cpp
    TCPSocketTest.cpp
    WebSocketTest.cpp
)

target_link_libraries(${TARGET_NAME}
    PUBLIC
        GTest::Main
        GTest::gtest
        ducta::ducta
)

# With the embedded backend and the default profile a Receiver (two outputs and a receive buffer)
# with WebSocket is about 22 KB, more than the default node storage of all nodes
if (NOT DUCTA_NODE_STORAGE_BYTES)
    target_compile_definitions(${TARGET_NAME} PRIVATE DUCTA_NODE_STORAGE_BYTES=65536)
endif()

# A short opening-handshake timeout, so that the test of idle connections is quick
if (NOT DUCTA_WS_HANDSHAKE_TIMEOUT_MS)
    target_compile_definitions(${TARGET_NAME} PRIVATE DUCTA_WS_HANDSHAKE_TIMEOUT_MS=300)
endif()

gtest_discover_tests(${TARGET_NAME})

add_executable(VisualizatorSender VisualizatorSender.cpp)
target_link_libraries(VisualizatorSender PRIVATE ducta::ducta)
