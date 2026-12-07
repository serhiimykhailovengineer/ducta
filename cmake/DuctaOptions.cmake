# Compile-time capacities and features of Ducta (see include/ducta/Core/Capacity.hpp for their
# meaning and default values).
#
# Every option is a cache variable, so it can be set per preset or on the command line:
#   cmake --preset etl -DDUCTA_MAX_NODES=16 -DDUCTA_NODE_STORAGE_BYTES=2048
# An empty option (the default) keeps the value of the selected profile:
#   cmake --preset etl -DDUCTA_CAPACITY_PROFILE=mcu        # small capacities, no trace
# The values are compile definitions of the target ducta::ducta, so every target linking it uses
# the same ones. An application can set them in ducta_config.hpp instead (see
# include/ducta/Core/Config.hpp); set each value in one place only. The embedded backend sizes
# its fixed containers with them; the standard backend grows dynamically and ignores most of them.

set(DUCTA_CAPACITY_PROFILE "default" CACHE STRING
    "Defaults of the capacities: 'default', or 'mcu' (small capacities, no execution trace)")
set_property(CACHE DUCTA_CAPACITY_PROFILE PROPERTY STRINGS default mcu)
if (NOT DUCTA_CAPACITY_PROFILE MATCHES "^(default|mcu)$")
    message(FATAL_ERROR "DUCTA_CAPACITY_PROFILE must be 'default' or 'mcu', got '${DUCTA_CAPACITY_PROFILE}'")
endif()

set(DUCTA_ENABLE_TRACING "" CACHE STRING
    "Execution trace: ON, OFF, or empty for the profile's default (ON, OFF for mcu)")
set_property(CACHE DUCTA_ENABLE_TRACING PROPERTY STRINGS "" ON OFF)

option(DUCTA_ENABLE_LOGGING "Logging: OFF compiles the DUCTA_LOG_* calls to nothing" ON)

set(DUCTA_LOG_LEVEL "" CACHE STRING
    "Least important log level compiled in: debug, info, warning, error, off, or empty for the profile's default (debug, info for mcu)")
set_property(CACHE DUCTA_LOG_LEVEL PROPERTY STRINGS "" debug info warning error off)
set(DUCTA_LOG_LEVEL_VALUES debug info warning error off)
if (NOT "${DUCTA_LOG_LEVEL}" STREQUAL "")
    list(FIND DUCTA_LOG_LEVEL_VALUES "${DUCTA_LOG_LEVEL}" DUCTA_LOG_LEVEL_NUMBER)
    if (DUCTA_LOG_LEVEL_NUMBER EQUAL -1)
        message(FATAL_ERROR "DUCTA_LOG_LEVEL must be one of ${DUCTA_LOG_LEVEL_VALUES} or empty, got '${DUCTA_LOG_LEVEL}'")
    endif()
endif()

set(DUCTA_NETWORK_WEBSOCKET "" CACHE STRING
    "WebSocket in the Receiver and Sender nodes: 1, 0 (the nodes are smaller), or empty for the default (1)")
set_property(CACHE DUCTA_NETWORK_WEBSOCKET PROPERTY STRINGS "" 0 1)
if (NOT "${DUCTA_NETWORK_WEBSOCKET}" STREQUAL "" AND NOT "${DUCTA_NETWORK_WEBSOCKET}" MATCHES "^[01]$")
    message(FATAL_ERROR "DUCTA_NETWORK_WEBSOCKET must be 0, 1 or empty, got '${DUCTA_NETWORK_WEBSOCKET}'")
endif()

set(DUCTA_NETWORK_SHM "" CACHE STRING
    "Shared memory in the Receiver and Sender nodes: 1, 0, or empty for the platform default")
set_property(CACHE DUCTA_NETWORK_SHM PROPERTY STRINGS "" 0 1)
if (NOT "${DUCTA_NETWORK_SHM}" STREQUAL "" AND NOT "${DUCTA_NETWORK_SHM}" MATCHES "^[01]$")
    message(FATAL_ERROR "DUCTA_NETWORK_SHM must be 0, 1 or empty, got '${DUCTA_NETWORK_SHM}'")
endif()

# ducta_capacity_option(<NAME> <DESCRIPTION>): empty keeps the profile's value
macro(ducta_capacity_option NAME DESCRIPTION)
    set(${NAME} "" CACHE STRING "${DESCRIPTION} (empty: the profile's value)")
    if (NOT "${${NAME}}" STREQUAL "")
        if (NOT "${${NAME}}" MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR "${NAME} must be empty or a positive integer, got '${${NAME}}'")
        endif()
        list(APPEND DUCTA_CAPACITY_OPTIONS ${NAME})
    endif()
endmacro()

set(DUCTA_CAPACITY_OPTIONS)

# Pipeline
ducta_capacity_option(DUCTA_MAX_NODE_NAME_LENGTH "Maximum length of a node name (characters)")
ducta_capacity_option(DUCTA_MAX_NODES "Maximum number of nodes in a pipeline")
ducta_capacity_option(DUCTA_MAX_NODE_TYPES "Maximum number of node types registered with DECLARE_NODE")
ducta_capacity_option(DUCTA_NODE_STORAGE_BYTES "Size in bytes of the default static node storage (embedded backend)")
ducta_capacity_option(DUCTA_MAX_NODE_PORTS "Maximum number of inputs, outputs and events of one node (each)")
ducta_capacity_option(DUCTA_MAX_PORT_NAME_LENGTH "Maximum length of an input / output / event name (characters)")
ducta_capacity_option(DUCTA_MAX_CONNECTIONS "Maximum number of output -> input connections of a pipeline")
ducta_capacity_option(DUCTA_MAX_OUTPUT_CONNECTIONS "Maximum number of inputs connected to one output")
ducta_capacity_option(DUCTA_MAX_EVENT_CONNECTIONS "Maximum number of wired event emitters, and of receivers of one emitter")
ducta_capacity_option(DUCTA_MAX_EVENT_TYPES "Maximum number of distinct event types")
ducta_capacity_option(DUCTA_MAX_TRACED_FRAMES "Traced frames kept before flushing")
ducta_capacity_option(DUCTA_MAX_TRACED_EVENTS_PER_FRAME "Traced events recorded per frame")

# Configuration
ducta_capacity_option(DUCTA_CONFIG_MAX_NODES "Values and keys of one configuration tree")
ducta_capacity_option(DUCTA_CONFIG_MAX_KEY_LENGTH "Maximum length of a configuration key (node names used as keys too)")
ducta_capacity_option(DUCTA_CONFIG_MAX_STRING_LENGTH "Maximum length of a configuration string value")
ducta_capacity_option(DUCTA_CONFIG_MAX_PATH_LENGTH "Maximum length of a configuration path in diagnostics")
ducta_capacity_option(DUCTA_CONFIG_MAX_SOURCE_NAME_LENGTH "Maximum length of a configuration source (file) name")
ducta_capacity_option(DUCTA_CONFIG_MAX_DIAGNOSTICS "Diagnostics kept by one Diagnostics object")
ducta_capacity_option(DUCTA_CONFIG_MAX_JSON_TOKENS "JSON tokens of one document (values and keys); default 2 x DUCTA_CONFIG_MAX_NODES")

# Logging
ducta_capacity_option(DUCTA_MAX_LOG_SINKS "Sinks attached to the logger at the same time")
ducta_capacity_option(DUCTA_LOG_MESSAGE_LENGTH "Maximum length of a log message (characters)")

# Network
ducta_capacity_option(DUCTA_MAX_DATAGRAM_BYTES "Bytes of one received UDP datagram (embedded backend)")
ducta_capacity_option(DUCTA_TCP_BUFFER_BYTES "Bytes that a TCP socket of a Receiver or Sender keeps to send")
ducta_capacity_option(DUCTA_RECEIVE_BUFFER_BYTES "Bytes that a Receiver gets in one frame (embedded backend)")
ducta_capacity_option(DUCTA_MAX_RECEIVED_PER_FRAME "Items (datagrams) that a Receiver gets in one frame")
ducta_capacity_option(DUCTA_WS_BUFFER_BYTES "Bytes of each buffer of one WebSocket connection (embedded backend)")
ducta_capacity_option(DUCTA_MAX_WS_CLIENTS "Clients of a WebSocket server at the same time")
ducta_capacity_option(DUCTA_WS_HANDSHAKE_TIMEOUT_MS "Milliseconds that a WebSocket client has to finish the opening handshake")

# Serialization
ducta_capacity_option(DUCTA_MAX_SERIALIZED_BYTES "Bytes of one serialized message of a serializer node (embedded backend)")
ducta_capacity_option(DUCTA_MCAP_MAX_CHANNELS "Channels in an MCAP stream (embedded backend)")
ducta_capacity_option(DUCTA_MCAP_FRAME_BYTES "Bytes of MCAP records in one frame (embedded backend)")

# Compile definitions of the options, added to ducta::ducta
set(DUCTA_OPTION_DEFINITIONS)
if (DUCTA_CAPACITY_PROFILE STREQUAL "mcu")
    list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_CAPACITY_PROFILE_MCU)
endif()
if (NOT "${DUCTA_ENABLE_TRACING}" STREQUAL "")
    if (DUCTA_ENABLE_TRACING)
        list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_ENABLE_TRACING=1)
    else()
        list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_ENABLE_TRACING=0)
    endif()
endif()
if (NOT DUCTA_ENABLE_LOGGING)
    list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_ENABLE_LOGGING=0)
endif()
if (NOT "${DUCTA_LOG_LEVEL}" STREQUAL "")
    list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_LOG_LEVEL=${DUCTA_LOG_LEVEL_NUMBER})
endif()
if (NOT "${DUCTA_NETWORK_WEBSOCKET}" STREQUAL "")
    list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_NETWORK_WEBSOCKET=${DUCTA_NETWORK_WEBSOCKET})
endif()
if (NOT "${DUCTA_NETWORK_SHM}" STREQUAL "")
    list(APPEND DUCTA_OPTION_DEFINITIONS DUCTA_NETWORK_SHM=${DUCTA_NETWORK_SHM})
endif()
foreach(option IN LISTS DUCTA_CAPACITY_OPTIONS)
    list(APPEND DUCTA_OPTION_DEFINITIONS ${option}=${${option}})
endforeach()

message(STATUS "Ducta capacity profile: ${DUCTA_CAPACITY_PROFILE}")
if (NOT "${DUCTA_ENABLE_TRACING}" STREQUAL "")
    message(STATUS "  DUCTA_ENABLE_TRACING = ${DUCTA_ENABLE_TRACING}")
endif()
if (NOT DUCTA_ENABLE_LOGGING)
    message(STATUS "  DUCTA_ENABLE_LOGGING = OFF")
endif()
if (NOT "${DUCTA_LOG_LEVEL}" STREQUAL "")
    message(STATUS "  DUCTA_LOG_LEVEL = ${DUCTA_LOG_LEVEL}")
endif()
if (NOT "${DUCTA_NETWORK_WEBSOCKET}" STREQUAL "")
    message(STATUS "  DUCTA_NETWORK_WEBSOCKET = ${DUCTA_NETWORK_WEBSOCKET}")
endif()
if (NOT "${DUCTA_NETWORK_SHM}" STREQUAL "")
    message(STATUS "  DUCTA_NETWORK_SHM = ${DUCTA_NETWORK_SHM}")
endif()
foreach(option IN LISTS DUCTA_CAPACITY_OPTIONS)
    message(STATUS "  ${option} = ${${option}}")
endforeach()
