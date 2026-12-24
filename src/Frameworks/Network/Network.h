// Network.h - connections, endpoints and TLS options of the Network framework
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PD_NETWORK_H
#define PD_NETWORK_H

#include <dispatch/dispatch.h>
#include <Security/SecProtocolOptions.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>

#ifdef __OBJC__
@class PDNetworkConnection, PDNetworkContentContext, PDNetworkEndpoint, PDNetworkError, PDNetworkPath, NWPathMonitor;
@class PDNetworkParameters, PDNetworkProtocolOptions;
@class PDNetworkProtocolDefinition, PDNetworkProtocolMetadata;
@class PDNetworkListener;
@class NWInterface;
typedef PDNetworkListener *nw_listener_t;
typedef PDNetworkContentContext *nw_content_context_t;
typedef PDNetworkConnection *nw_connection_t;
typedef PDNetworkError *nw_error_t;
typedef PDNetworkEndpoint *nw_endpoint_t;
typedef PDNetworkPath *nw_path_t;
typedef NWPathMonitor *nw_path_monitor_t;
typedef NWInterface *nw_interface_t;
typedef PDNetworkParameters *nw_parameters_t;
typedef PDNetworkProtocolOptions *nw_protocol_options_t;
typedef PDNetworkProtocolDefinition *nw_protocol_definition_t;
typedef PDNetworkProtocolMetadata *nw_protocol_metadata_t;
#else
typedef struct PDNetworkListener *nw_listener_t;
typedef struct PDNetworkContentContext *nw_content_context_t;
typedef struct PDNetworkConnection *nw_connection_t;
typedef struct PDNetworkError *nw_error_t;
typedef struct PDNetworkEndpoint *nw_endpoint_t;
typedef struct PDNetworkPath *nw_path_t;
typedef struct NWPathMonitor *nw_path_monitor_t;
typedef struct NWInterface *nw_interface_t;
typedef struct PDNetworkParameters *nw_parameters_t;
typedef struct PDNetworkProtocolOptions *nw_protocol_options_t;
typedef struct PDNetworkProtocolDefinition *nw_protocol_definition_t;
typedef struct PDNetworkProtocolMetadata *nw_protocol_metadata_t;
#endif

typedef enum {
    nw_endpoint_type_invalid = 0,
    nw_endpoint_type_address = 1,
    nw_endpoint_type_host = 2,
} nw_endpoint_type_t;

// Public API reference: https://developer.apple.com/documentation/network
typedef enum {
    nw_path_status_invalid = 0,
    nw_path_status_satisfied = 1,
    nw_path_status_unsatisfied = 2,
    nw_path_status_satisfiable = 3,
} nw_path_status_t;

typedef void (^nw_path_monitor_update_handler_t)(nw_path_t path);
typedef void (^nw_parameters_configure_protocol_block_t)(nw_protocol_options_t options);

typedef enum {
    nw_connection_state_invalid = 0,
    nw_connection_state_waiting = 1,
    nw_connection_state_preparing = 2,
    nw_connection_state_ready = 3,
    nw_connection_state_failed = 4,
    nw_connection_state_cancelled = 5,
} nw_connection_state_t;

typedef void (^nw_connection_state_changed_handler_t)(nw_connection_state_t state, nw_error_t error);
typedef void (^nw_connection_receive_completion_t)(dispatch_data_t content, nw_content_context_t context, bool complete, nw_error_t error);
typedef void (^nw_connection_send_completion_t)(nw_error_t error);

typedef enum {
    nw_listener_state_invalid = 0,
    nw_listener_state_waiting = 1,
    nw_listener_state_ready = 2,
    nw_listener_state_failed = 3,
    nw_listener_state_cancelled = 4,
} nw_listener_state_t;

typedef void (^nw_listener_state_changed_handler_t)(nw_listener_state_t state, nw_error_t error);
typedef void (^nw_listener_new_connection_handler_t)(nw_connection_t connection);

#ifdef __cplusplus
extern "C" {
#endif
void *nw_retain(void *object);
void nw_release(void *object);
nw_endpoint_t nw_endpoint_create_address(const struct sockaddr *address) __attribute__((ns_returns_retained));
nw_endpoint_t nw_endpoint_create_host(const char *hostname, const char *port) __attribute__((ns_returns_retained));
nw_endpoint_type_t nw_endpoint_get_type(nw_endpoint_t endpoint);
const struct sockaddr *nw_endpoint_get_address(nw_endpoint_t endpoint);
const char *nw_endpoint_get_hostname(nw_endpoint_t endpoint);
uint16_t nw_endpoint_get_port(nw_endpoint_t endpoint);
char *nw_endpoint_copy_port_string(nw_endpoint_t endpoint);

extern nw_content_context_t _nw_content_context_default_message;
extern nw_content_context_t _nw_content_context_default_stream;
extern nw_content_context_t _nw_content_context_final_message;
#define NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT (_nw_content_context_default_message)
#define NW_CONNECTION_DEFAULT_STREAM_CONTEXT (_nw_content_context_default_stream)
#define NW_CONNECTION_FINAL_MESSAGE_CONTEXT (_nw_content_context_final_message)

nw_content_context_t nw_content_context_create(const char *identifier) __attribute__((ns_returns_retained));
const char *nw_content_context_get_identifier(nw_content_context_t context);
bool nw_content_context_get_is_final(nw_content_context_t context);
void nw_content_context_set_is_final(nw_content_context_t context, bool final);

extern const nw_parameters_configure_protocol_block_t _nw_parameters_configure_protocol_default_configuration;
extern const nw_parameters_configure_protocol_block_t _nw_parameters_configure_protocol_disable;
#define NW_PARAMETERS_DEFAULT_CONFIGURATION (_nw_parameters_configure_protocol_default_configuration)
#define NW_PARAMETERS_DISABLE_PROTOCOL (_nw_parameters_configure_protocol_disable)

nw_parameters_t nw_parameters_create_secure_tcp(nw_parameters_configure_protocol_block_t tls,
                                                nw_parameters_configure_protocol_block_t tcp) __attribute__((ns_returns_retained));
nw_parameters_t nw_parameters_create_secure_udp(nw_parameters_configure_protocol_block_t dtls,
                                                nw_parameters_configure_protocol_block_t udp) __attribute__((ns_returns_retained));
nw_parameters_t nw_parameters_copy(nw_parameters_t parameters) __attribute__((ns_returns_retained));
void nw_parameters_set_local_endpoint(nw_parameters_t parameters, nw_endpoint_t endpoint);
nw_endpoint_t nw_parameters_copy_local_endpoint(nw_parameters_t parameters) __attribute__((ns_returns_retained));
void nw_parameters_set_reuse_local_address(nw_parameters_t parameters, bool enabled);
bool nw_parameters_get_reuse_local_address(nw_parameters_t parameters);

nw_protocol_options_t nw_tcp_create_options(void) __attribute__((ns_returns_retained));
nw_protocol_options_t nw_udp_create_options(void) __attribute__((ns_returns_retained));
nw_protocol_options_t nw_tls_create_options(void) __attribute__((ns_returns_retained));
sec_protocol_options_t nw_tls_copy_sec_protocol_options(nw_protocol_options_t options) __attribute__((ns_returns_retained));
sec_protocol_metadata_t nw_tls_copy_sec_protocol_metadata(nw_protocol_metadata_t metadata) __attribute__((ns_returns_retained));
nw_protocol_definition_t nw_protocol_copy_tcp_definition(void) __attribute__((ns_returns_retained));
nw_protocol_definition_t nw_protocol_copy_udp_definition(void) __attribute__((ns_returns_retained));
nw_protocol_definition_t nw_protocol_copy_tls_definition(void) __attribute__((ns_returns_retained));
nw_protocol_definition_t nw_protocol_metadata_copy_definition(nw_protocol_metadata_t metadata) __attribute__((ns_returns_retained));
void nw_tcp_options_set_connection_timeout(nw_protocol_options_t options, uint32_t seconds);
void nw_tcp_options_set_enable_keepalive(nw_protocol_options_t options, bool enabled);
void nw_tcp_options_set_keepalive_count(nw_protocol_options_t options, uint32_t count);
void nw_tcp_options_set_keepalive_idle_time(nw_protocol_options_t options, uint32_t seconds);
void nw_tcp_options_set_keepalive_interval(nw_protocol_options_t options, uint32_t seconds);
void nw_tcp_options_set_maximum_segment_size(nw_protocol_options_t options, uint32_t bytes);
void nw_tcp_options_set_no_delay(nw_protocol_options_t options, bool enabled);

nw_connection_t nw_connection_create(nw_endpoint_t endpoint, nw_parameters_t parameters) __attribute__((ns_returns_retained));
void nw_connection_set_queue(nw_connection_t connection, dispatch_queue_t queue);
void nw_connection_set_state_changed_handler(nw_connection_t connection, nw_connection_state_changed_handler_t handler);
void nw_connection_start(nw_connection_t connection);
void nw_connection_cancel(nw_connection_t connection);
void nw_connection_receive(nw_connection_t connection, uint32_t minimum, uint32_t maximum, nw_connection_receive_completion_t completion);
void nw_connection_send(nw_connection_t connection, dispatch_data_t content, nw_content_context_t context, bool complete, nw_connection_send_completion_t completion);
nw_endpoint_t nw_connection_copy_endpoint(nw_connection_t connection) __attribute__((ns_returns_retained));
nw_path_t nw_connection_copy_current_path(nw_connection_t connection) __attribute__((ns_returns_retained));
nw_protocol_metadata_t nw_connection_copy_protocol_metadata(nw_connection_t connection, nw_protocol_definition_t definition) __attribute__((ns_returns_retained));
nw_endpoint_t nw_path_copy_effective_local_endpoint(nw_path_t path) __attribute__((ns_returns_retained));
int nw_error_get_error_code(nw_error_t error);

nw_listener_t nw_listener_create(nw_parameters_t parameters) __attribute__((ns_returns_retained));
void nw_listener_set_queue(nw_listener_t listener, dispatch_queue_t queue);
void nw_listener_set_state_changed_handler(nw_listener_t listener, nw_listener_state_changed_handler_t handler);
void nw_listener_set_new_connection_handler(nw_listener_t listener, nw_listener_new_connection_handler_t handler);
void nw_listener_start(nw_listener_t listener);
void nw_listener_cancel(nw_listener_t listener);
uint16_t nw_listener_get_port(nw_listener_t listener);

nw_path_monitor_t nw_path_monitor_create(void) __attribute__((ns_returns_retained));
void nw_path_monitor_set_queue(nw_path_monitor_t monitor, dispatch_queue_t queue);
void nw_path_monitor_set_update_handler(nw_path_monitor_t monitor, nw_path_monitor_update_handler_t handler);
void nw_path_monitor_start(nw_path_monitor_t monitor);
void nw_path_monitor_set_cancel_handler(nw_path_monitor_t monitor, void (^handler)(void));
void nw_path_monitor_cancel(nw_path_monitor_t monitor);
nw_path_status_t nw_path_get_status(nw_path_t path);
bool nw_path_enumerate_interfaces(nw_path_t path, bool (^handler)(nw_interface_t interface));
bool nw_path_uses_interface_type(nw_path_t path, int type);
int nw_interface_get_type(nw_interface_t interface);
const char *nw_interface_get_name(nw_interface_t interface);
#ifdef __cplusplus
}
#endif
#endif
