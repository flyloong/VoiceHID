#ifndef VOICE_BRIDGE_H
#define VOICE_BRIDGE_H
#include <stdint.h>
void VoiceBridge_Init(void);
void VoiceBridge_Poll(void);
void VoiceBridge_Connection(uint8_t connected);
void VoiceBridge_Notify(uint8_t enabled);
void VoiceBridge_Suspend(uint8_t suspended);
#endif
