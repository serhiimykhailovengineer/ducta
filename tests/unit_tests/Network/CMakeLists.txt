set(TARGET_NAME NetworkTests)

add_executable(${TARGET_NAME}
    AddressTest.cpp
    UDPSocketTest.cpp
    NetworkNodesTest.cpp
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

# Give the embedded WebSocket tests room for all nodes.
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
