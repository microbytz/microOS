#ifndef HTTP_H
#define HTTP_H

#include <stdint.h>

#define HTTP_MAX_BODY 4194304

typedef void (*http_callback_t)(const uint8_t* data, uint32_t length, uint32_t status_code, void* user_data);

typedef enum {
    HTTP_IDLE,
    HTTP_DNS,
    HTTP_CONNECTING,
    HTTP_TLS,
    HTTP_SENDING,
    HTTP_RECEIVING,
    HTTP_DONE,
    HTTP_ERROR
} http_state_t;

void http_init(void);
void http_poll(void);

int http_fetch(const char* url, http_callback_t callback, void* user_data);
http_state_t http_get_state(void);
const char* http_get_status_message(void);

int http_parse_url(const char* url, char* host, int host_len, char* path, int path_len,
                   uint16_t* port, uint8_t* use_tls);

#endif
