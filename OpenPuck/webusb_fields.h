// WebUSB op 0x02 field setter (webusb_fields.cpp).
#pragma once
#include <stdint.h>

// what the dispatcher has to send back
#define WB_REPLY_BLOB 1u // 0xA5 status blob
#define WB_REPLY_SW 2u // 0xAE frame
#define WB_REPLY_RF 4u // 0xAD RF status, page *rfPage

// Applies one field write (an unknown field or a refused value changes nothing but is still answered).
// Field 20 (reboot with the serial console) is not here: the dispatcher handles it.
uint8_t webusbSetField(uint8_t field, uint8_t value, uint8_t *rfPage);
