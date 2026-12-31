#include "manual.h"

#include <stdio.h>
#include <string.h>

#ifndef MANUAL_FILE
#define MANUAL_FILE "/data/chiakips4/manual.txt"
#endif

int manual_list(char out[MANUAL_MAX][ADDR_LEN])
{
	FILE *f = fopen(MANUAL_FILE, "r");
	if(!f)
		return 0;
	int n = 0;
	char line[64], edit[ADDR_LEN];
	while(n < MANUAL_MAX && fgets(line, sizeof(line), f))
	{
		addr_to_edit(line, edit);
		if(addr_from_edit(edit, out[n]))
			n++;
	}
	fclose(f);
	return n;
}

static bool save(char list[MANUAL_MAX][ADDR_LEN], int n)
{
	FILE *f = fopen(MANUAL_FILE, "w");
	if(!f)
		return false;
	bool ok = true;
	for(int i = 0; i < n; i++)
		ok &= fprintf(f, "%s\n", list[i]) > 0;
	return fclose(f) == 0 && ok;
}

static int find(char list[MANUAL_MAX][ADDR_LEN], int n, const char *addr)
{
	for(int i = 0; i < n; i++)
		if(!strcmp(list[i], addr))
			return i;
	return -1;
}

bool manual_has(const char *addr)
{
	char list[MANUAL_MAX][ADDR_LEN];
	return find(list, manual_list(list), addr) >= 0;
}

bool manual_add(const char *addr)
{
	char list[MANUAL_MAX][ADDR_LEN];
	int n = manual_list(list);
	if(find(list, n, addr) >= 0)
		return true;
	if(n == MANUAL_MAX)
		return false;
	snprintf(list[n], ADDR_LEN, "%s", addr);
	return save(list, n + 1);
}

bool manual_remove(const char *addr)
{
	char list[MANUAL_MAX][ADDR_LEN];
	int n = manual_list(list), i = find(list, n, addr);
	if(i < 0)
		return false;
	memmove(list[i], list[i + 1], (size_t)(n - i - 1) * ADDR_LEN);
	return save(list, n - 1);
}

void addr_to_edit(const char *addr, char edit[ADDR_LEN])
{
	unsigned a, b, c, d;
	if(sscanf(addr, "%3u.%3u.%3u.%3u", &a, &b, &c, &d) != 4)
		a = b = c = d = 0;
	snprintf(edit, ADDR_LEN, "%03u.%03u.%03u.%03u", a % 1000, b % 1000, c % 1000, d % 1000);
}

bool addr_from_edit(const char *edit, char addr[ADDR_LEN])
{
	unsigned a, b, c, d;
	if(sscanf(edit, "%3u.%3u.%3u.%3u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
		return false;
	if(a == 0 || a == 127 || a >= 224 || d == 0 || d == 255)
		return false;
	snprintf(addr, ADDR_LEN, "%u.%u.%u.%u", a, b, c, d);
	return true;
}

int addr_edit_move(int pos, int dir)
{
	pos = (pos + dir + ADDR_LEN - 1) % (ADDR_LEN - 1);
	return pos % 4 == 3 ? pos + dir : pos;
}

void addr_edit_change(char edit[ADDR_LEN], int pos, int dir)
{
	int top = pos % 4 == 0 ? 3 : 10; // the first digit of a number is 0-2
	edit[pos] = (char)('0' + (edit[pos] - '0' + dir + top) % top);
}

// clang -DMANUAL_TEST -DMANUAL_FILE='"manual.test"' src/manual.c -o manual_test && ./manual_test
#ifdef MANUAL_TEST
#include <assert.h>
int main(void)
{
	char e[ADDR_LEN], a[ADDR_LEN], l[MANUAL_MAX][ADDR_LEN];
	remove(MANUAL_FILE);
	assert(manual_list(l) == 0 && !manual_remove("10.0.0.1"));
	addr_to_edit("192.168.1.60", e);
	assert(!strcmp(e, "192.168.001.060") && addr_from_edit(e, a) && !strcmp(a, "192.168.1.60"));
	addr_edit_change(e, 0, -1);
	assert(e[0] == '0');
	addr_edit_change(e, 0, -1);
	assert(e[0] == '2');
	assert(!addr_from_edit("292.168.001.148", a) && !addr_from_edit("127.000.000.001", a) && !addr_from_edit("010.000.000.255", a));
	int p = 0, n = 0;
	do { assert(e[p] != '.'); p = addr_edit_move(p, 1); n++; } while(p);
	assert(n == 12);
	do { assert(e[p] != '.'); p = addr_edit_move(p, -1); n--; } while(p);
	assert(n == 0);
	for(int i = 1; i <= MANUAL_MAX; i++)
	{
		snprintf(a, sizeof(a), "10.0.0.%d", i);
		assert(manual_add(a) && manual_add(a) && manual_has(a));
	}
	assert(!manual_add("10.0.0.99") && manual_list(l) == MANUAL_MAX);
	assert(manual_remove("10.0.0.1") && manual_remove("10.0.0.8") && manual_remove("10.0.0.4"));
	assert(manual_list(l) == 5 && !strcmp(l[0], "10.0.0.2") && !strcmp(l[4], "10.0.0.7") && !manual_has("10.0.0.4"));
	remove(MANUAL_FILE);
	puts("manual: ok");
}
#endif
