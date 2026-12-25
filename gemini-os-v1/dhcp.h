#ifndef GEMINI_DHCP_H
#define GEMINI_DHCP_H
#include <stdint.h>

enum { DHCP_OFF, DHCP_SELECTING, DHCP_REQUESTING, DHCP_BOUND };
int dhcp_start(void);
void dhcp_stop(void);
void dhcp_poll(void);
int dhcp_state(void);
void dhcp_load_persistent(void);
int dhcp_set_persistent(int enabled);
int dhcp_persistent_enabled(void);
void dhcp_receive(const uint8_t *data, uint16_t length, uint32_t source,
                  uint16_t source_port, uint16_t dest_port);
#endif
