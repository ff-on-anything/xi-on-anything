/*
 * mbedtls' and TF-PSA-Crypto's user configuration for the 3DS build
 * (tools/build_3ds.py sets it for mbedtls and for the code that includes
 * its headers). The 3DS is neither Unix nor Windows: the time and the
 * entropy come from tls_3ds.c, and xinet_sock.c has its own socket calls
 * (mbedtls_ssl_set_bio).
 */
#undef MBEDTLS_NET_C
#undef MBEDTLS_PSA_BUILTIN_GET_ENTROPY
#define MBEDTLS_PSA_DRIVER_GET_ENTROPY
#define MBEDTLS_PLATFORM_MS_TIME_ALT
