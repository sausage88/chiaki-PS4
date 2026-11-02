// mbedtls entropy source for Orbis (MBEDTLS_ENTROPY_HARDWARE_ALT): libSceRandom, at most 64 bytes per call.
#include <stddef.h>
#include <string.h>

int sceRandomGetRandomNumber(void *buf, size_t size);

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
	(void)data;
	size_t done = 0;
	while(done < len)
	{
		size_t n = len - done > 64 ? 64 : len - done;
		if(sceRandomGetRandomNumber(output + done, n) != 0)
			break;
		done += n;
	}
	*olen = done;
	return 0;
}
