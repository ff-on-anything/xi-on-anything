/*
 * What mbedtls needs from the 3DS (mbedtls_config.h): a millisecond clock,
 * and entropy from the system's random service (ps:ps, psInit first).
 */
#include <3ds.h>

#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"

mbedtls_ms_time_t mbedtls_ms_time(void)
{
	return (mbedtls_ms_time_t)osGetTime();
}

int mbedtls_platform_get_entropy(psa_driver_get_entropy_flags_t flags,
				 size_t *estimate_bits, unsigned char *output,
				 size_t output_size)
{
	(void)flags;
	if (R_FAILED(PS_GenerateRandomBytes(output, output_size)))
		return -1;
	*estimate_bits = 8 * output_size;
	return 0;
}
