#ifndef RADIO_LINK_H
#define RADIO_LINK_H
#include <stdint.h>
/* Bench pair identity: change both values for another pair. Not encryption. */
#define VR_ADDRESS 0x71764129u
#define VR_FREQUENCY 2480000u
extern uint8_t voice_rf_mode;
uint8_t Radio_Init(uint8_t receiver);
void Radio_Poll(void);
void Radio_Set(uint8_t key);
uint8_t Radio_Flags(void);
uint8_t Radio_Status(void);
/* Receiver implements these: no USB calls in the RF callback. */
uint8_t Radio_USBReady(void);
uint8_t Radio_USBGeneration(void);
uint8_t Radio_USBReport(uint8_t key);
#ifdef VOICE_RF_RX_DIAGNOSTICS
typedef struct {
    uint32_t rx_valid, rx_rejected, state_fresh;
    uint32_t ack_queued, ack_finished, ack_failed;
    uint32_t usb_queued, usb_completed, usb_busy;
    uint32_t listen_failed, rx_mailbox_overrun, rf_init_status;
} radio_rx_diagnostics_t;
extern volatile radio_rx_diagnostics_t radio_rx_diagnostics;
#endif
#endif
