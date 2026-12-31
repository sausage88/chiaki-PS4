// Consoles added by hand: an IPv4 address a line in /data/chiakips4/manual.txt. They are asked for by
// address, so they may be on another network.
#ifndef CHIAKIPS4_MANUAL_H
#define CHIAKIPS4_MANUAL_H

#include <stdbool.h>

#define MANUAL_MAX 8
#define ADDR_LEN 16 // "255.255.255.255"

int manual_list(char out[MANUAL_MAX][ADDR_LEN]);
bool manual_has(const char *addr);
bool manual_add(const char *addr); // false: the list is full or the file cannot be written
bool manual_remove(const char *addr);

// The editor's text always has 3 digits a number ("192.168.001.060"), so the d-pad can change one at a time.
void addr_to_edit(const char *addr, char edit[ADDR_LEN]);
bool addr_from_edit(const char *edit, char addr[ADDR_LEN]); // false: not the address of a console
int addr_edit_move(int pos, int dir);                       // the next digit, over the dots
void addr_edit_change(char edit[ADDR_LEN], int pos, int dir);

#endif
