#include <string.h>

#include "test.h"
#include "qr.h"

TEST(qr_encode)
{
	uint8_t m[QR_SIZE][QR_SIZE];

	CHECK(qr_encode("WIFI:T:nopass;S:openrinse-804b50;;", m));
	// finder pattern corners
	CHECK(m[0][0] && m[0][6] && m[6][0] && m[3][3]);
	CHECK(!m[0][7] && !m[7][0]);
	// timing pattern alternates from column 8
	CHECK(m[6][8] && !m[6][9] && m[6][10]);
	// format-independent dark module
	CHECK(m[QR_SIZE - 8][8]);
	// too long payload rejected
	CHECK(!qr_encode("123456789012345678901234567890123456789012345678901234", m));
	CHECK(!qr_encode("0123456789012345678901234567890123456789012345678901234", m));
}
