#ifndef TLS_H
#define TLS_H

#include <stdint.h>

typedef void (*tls_data_callback_t)(const uint8_t* data, uint16_t length, void* user_data);
typedef void (*tls_event_callback_t)(int event, void* user_data);

#define TLS_EVENT_ESTABLISHED 1
#define TLS_EVENT_ERROR       2
#define TLS_EVENT_CLOSED      3

void tls_init(void);
int tls_connect(const char* hostname, uint32_t ip, uint16_t port, int tcp_conn_id,
                tls_data_callback_t on_data, tls_event_callback_t on_event, void* user_data);
int tls_send(const uint8_t* data, uint16_t length);
void tls_receive(const uint8_t* data, uint16_t length);
void tls_poll(void);
void tls_disconnect(void);
int tls_is_active(void);
int tls_is_established(void);
const char* tls_get_status_message(void);
int tls_last_error(void);

#endif
