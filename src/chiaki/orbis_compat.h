// Force-included into every chiaki-lib TU (chiaki.mk: -include). Fills what OpenOrbis' headers lack
// on the FreeBSD paths chiaki-lib takes for Orbis.
#ifndef CHIAKIPS4_ORBIS_COMPAT_H
#define CHIAKIPS4_ORBIS_COMPAT_H

#include <ifaddrs.h>
#include <netinet/in.h>
#include <pthread.h>
#include <time.h>

// libc getifaddrs fails on Orbis ("Protocol not supported"), and utils.h's FreeBSD broadcast path needs
// it (01.03). One interface from sceNetCtlGetInfo instead; see orbis_compat.c.
int chiakips4_getifaddrs(struct ifaddrs **ifap);
void chiakips4_freeifaddrs(struct ifaddrs *ifa);
#define getifaddrs chiakips4_getifaddrs
#define freeifaddrs chiakips4_freeifaddrs

// FreeBSD value (netinet/in.h). takion.c sets it on the stream socket and fails the session if the
// kernel refuses: check the log on the first session (rung 03).
#ifndef IP_DONTFRAG
#define IP_DONTFRAG 67
#endif

// thread.c's generic timed join uses glibc's pthread_clockjoin_np (monotonic deadline);
// libkernel only has pthread_timedjoin_np (realtime deadline). See orbis_compat.c.
int chiakips4_pthread_clockjoin_np(pthread_t thread, void **retval, clockid_t clock, const struct timespec *abstime);
#define pthread_clockjoin_np chiakips4_pthread_clockjoin_np

#endif
