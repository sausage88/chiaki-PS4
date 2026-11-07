// Our own DNS client (06.01): A records from public resolvers, past the console's blocking DNS. See dns.c.
#ifndef CHIAKIPS4_DNS_H
#define CHIAKIPS4_DNS_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>

bool chiakips4_dns_resolve(const char *name, struct in_addr *out);

#endif
