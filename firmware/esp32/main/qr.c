#include <string.h>

#include "qr.h"
#include "qrcodegen.h"

bool qr_encode(const char *text, uint8_t modules[QR_SIZE][QR_SIZE])
{
	uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION)];
	uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION)];

	if (!text || strlen(text) > QR_MAX_BYTES)
		return false;
	if (!qrcodegen_encodeText(text, temp, code, qrcodegen_Ecc_LOW, QR_VERSION, QR_VERSION,
				  qrcodegen_Mask_AUTO, false))
		return false;
	if (qrcodegen_getSize(code) != QR_SIZE)
		return false;
	for (unsigned y = 0; y < QR_SIZE; y++)
		for (unsigned x = 0; x < QR_SIZE; x++)
			modules[y][x] = qrcodegen_getModule(code, (int)x, (int)y);
	return true;
}
