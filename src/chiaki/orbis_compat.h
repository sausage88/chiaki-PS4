// Force-included into every chiaki-lib TU (chiaki.mk: -include). Fills what OpenOrbis' headers lack
// on the FreeBSD paths chiaki-lib takes for Orbis.
#ifndef CHIAKIPS4_ORBIS_COMPAT_H
#define CHIAKIPS4_ORBIS_COMPAT_H

// 03.02: OpenOrbis' musl headers give pthread_mutexattr_t / pthread_condattr_t 4 bytes, but libkernel
// (FreeBSD libthr) stores a pointer there: pthread_condattr_init(&attr) wrote 8 bytes into a 4-byte stack
// slot, and chiaki_session_init (chiaki_cond_init) died in __stack_chk_fail with no signal. Define them
// pointer-sized before musl's bits/alltypes.h does (it skips a type whose __DEFINED_ guard is set);
// this header is force-included first into every chiaki TU, so it must stay above all includes.
typedef struct { void *__p; } pthread_mutexattr_t;
#define __DEFINED_pthread_mutexattr_t
typedef struct { void *__p; } pthread_condattr_t;
#define __DEFINED_pthread_condattr_t

#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <time.h>

_Static_assert(sizeof(pthread_condattr_t) == 8 && sizeof(pthread_mutexattr_t) == 8, "musl attr types won");

// 06.15: musl's CLOCK_MONOTONIC is Linux's 1, which the FreeBSD kernel reads as CLOCK_VIRTUAL: the process's
// CPU time. Every chiaki "monotonic" clock and timed wait ran on it, so a 10 s wait for Ctrl took 30+ s of
// real time (and the decode timings were CPU time). FreeBSD's CLOCK_MONOTONIC is 4.
#undef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 4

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


// 02.02: regist died right after chiaki_regist_start with no signal logged. libc getaddrinfo on Orbis is
// a suspect (getifaddrs already failed there); chiaki only ever passes numeric hosts on the LAN, so
// parse those with inet_pton and fall back to libc for names. See orbis_compat.c.
int chiakips4_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);
void chiakips4_freeaddrinfo(struct addrinfo *ai);
#define getaddrinfo chiakips4_getaddrinfo
#define freeaddrinfo chiakips4_freeaddrinfo

// 02.02: libkernel's default pthread stack is small; chiaki threads (regist, session, takion) keep
// kilobytes of buffers on the stack. Every chiaki thread gets CHIAKIPS4_THREAD_STACK.
#define CHIAKIPS4_THREAD_STACK (1024 * 1024)
int chiakips4_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg);
#define pthread_create chiakips4_pthread_create


// 02.06: fcntl(F_SETFL, O_NONBLOCK) fails on Orbis sockets ("Regist failed to set request socket
// non-blocking", 02.05). sock.c's chiaki_socket_set_nonblock calls this instead
// (patches/chiaki-ng/sock-nonblock.patch): fcntl, then SCE_NET_SO_NBIO, then FIONBIO.
int chiakips4_socket_set_nonblock(int sock, int nonblock);



// 06.03: fcntl(F_SETFL, O_NONBLOCK) fails on Orbis sockets (errno 13, 02.05): curl's connect failed at once
// ("after 0 ms"). Every TU that includes this header (chiaki-lib, curl) gets an fcntl that falls back to
// SO_NBIO for that case. See orbis_compat.c.
#include <fcntl.h>
int chiakips4_fcntl(int fd, int cmd, ...);
#define fcntl chiakips4_fcntl


// 06.04: musl's sys/socket.h defines Linux's SOCK_NONBLOCK (04000) / SOCK_CLOEXEC; curl ORs SOCK_NONBLOCK into
// socket()'s type when it exists, and the PS4's FreeBSD kernel refuses that type: every connect "failed after
// 0 ms". Without them curl makes the socket and then sets O_NONBLOCK (chiakips4_fcntl).
#include <sys/socket.h>
#undef SOCK_NONBLOCK
#undef SOCK_CLOEXEC

#endif
