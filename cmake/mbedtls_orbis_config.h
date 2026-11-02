// MBEDTLS_USER_CONFIG_FILE for Orbis: no /dev/urandom, entropy from libSceRandom (src/chiaki/entropy_orbis.c).
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#undef MBEDTLS_TIMING_C
