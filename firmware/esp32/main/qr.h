// QR Code encoder for byte-mode payloads up to 53 bytes (version 3, ECC level L).
// Used for the setup access point and web UI QR codes on the device screen.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define QR_VERSION	3
#define QR_SIZE		29
#define QR_MAX_BYTES	53

// Encodes text as a 29x29 QR matrix (true = dark module). False if the text is too long.
bool qr_encode(const char *text, uint8_t modules[QR_SIZE][QR_SIZE]);
