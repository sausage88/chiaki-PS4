// The phone page (06.01): a small HTTP server on the PS4. The TV shows a QR code with its address; the page
// signs in to PSN (psn.c) and takes the PS5's PIN, then hands both to regist.c as regist.txt.
#ifndef CHIAKIPS4_WEB_H
#define CHIAKIPS4_WEB_H

#include <stdbool.h>

#define WEB_PORT 8899

typedef struct
{
	char ps5_name[64];   // "" until discovery finds one
	char ps5_addr[64];
	bool ps5_linked;     // in hosts.txt
	int regist;          // RegistState
	bool streaming;
} WebStatus;

// 06.07: up only while the link screen is shown
// 06.13: signin_only: the page only signs in to PSN (play over the internet), no PIN / link
bool web_start(bool signin_only);
void web_stop(void);
void web_set_status(const WebStatus *st); // main loop, once a second
const char *web_url(void);                 // http://<ps4 ip>:WEB_PORT/ (after web_start)

#endif
