#ifndef _UXR_CLIENT_CONFIG_H_
#define _UXR_CLIENT_CONFIG_H_

// ESP-OS fixed build profile for the unmodified upstream 3.0.1 sources.
// ClientImpl supplies instance-local uxrCommunication datagram callbacks.
#define UXR_CLIENT_VERSION_MAJOR 3
#define UXR_CLIENT_VERSION_MINOR 0
#define UXR_CLIENT_VERSION_MICRO 1
#define UXR_CLIENT_VERSION_STR "3.0.1"
#define UXR_CONFIG_MAX_OUTPUT_BEST_EFFORT_STREAMS 1
#define UXR_CONFIG_MAX_OUTPUT_RELIABLE_STREAMS 1
#define UXR_CONFIG_MAX_INPUT_BEST_EFFORT_STREAMS 1
#define UXR_CONFIG_MAX_INPUT_RELIABLE_STREAMS 1
#define UXR_CONFIG_MAX_SESSION_CONNECTION_ATTEMPTS 10
#define UXR_CONFIG_MIN_SESSION_CONNECTION_INTERVAL 1000
#define UXR_CONFIG_MIN_HEARTBEAT_TIME_INTERVAL 100
#define DDS_XRCE_TRANSPORT_MTU 1024
#define UXR_CONFIG_CUSTOM_TRANSPORT_MTU DDS_XRCE_TRANSPORT_MTU

// Discovery, built-in UDP/TCP/serial/custom adapters, stream framing,
// shared memory, matching, multithreading and nonstandard write limits are off.
// Reliable/best-effort session streams and XML/ref/binary entity operations
// remain available in the selected upstream core.
#endif
