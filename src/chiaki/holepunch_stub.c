// LAN-only stand-in for chiaki-lib's remote/holepunch.c (PSN holepunch, rung 06 brings the real one back).
// session.c / ctrl.c / regist.c only reach these when session->holepunch_session is set, which never
// happens on the LAN: the stubs fail loudly instead of linking curl, json-c, libevent and miniupnpc.
#include <chiaki/remote/holepunch.h>

#include <stdio.h>
#include <string.h>

static void stub_called(const char *fn)
{
	printf("[chiakips4] holepunch stub: %s called without PSN support\n", fn);
}

// aia.c (TLS issuer recovery for the PSN HTTPS calls) needs curl; common.c only inits and finis it.
ChiakiErrorCode chiaki_aia_init(void) { return CHIAKI_ERR_SUCCESS; }
void chiaki_aia_fini(void) {}

CHIAKI_EXPORT ChiakiHolepunchRegistInfo chiaki_get_regist_info(ChiakiHolepunchSession session)
{
	(void)session;
	stub_called(__func__);
	ChiakiHolepunchRegistInfo info;
	memset(&info, 0, sizeof(info));
	return info;
}

CHIAKI_EXPORT chiaki_socket_t *chiaki_get_holepunch_sock(ChiakiHolepunchSession session, ChiakiHolepunchPortType type)
{
	(void)session; (void)type;
	stub_called(__func__);
	return NULL;
}

CHIAKI_EXPORT void chiaki_get_ps_selected_addr(ChiakiHolepunchSession session, char *ps_ip)
{
	(void)session;
	stub_called(__func__);
	ps_ip[0] = '\0';
}

CHIAKI_EXPORT uint16_t chiaki_get_ps_ctrl_port(ChiakiHolepunchSession session)
{
	(void)session;
	stub_called(__func__);
	return 0;
}

CHIAKI_EXPORT ChiakiErrorCode holepunch_session_create_offer(ChiakiHolepunchSession session)
{
	(void)session;
	stub_called(__func__);
	return CHIAKI_ERR_UNKNOWN;
}

CHIAKI_EXPORT ChiakiErrorCode chiaki_holepunch_session_punch_hole(ChiakiHolepunchSession session, ChiakiHolepunchPortType port_type)
{
	(void)session; (void)port_type;
	stub_called(__func__);
	return CHIAKI_ERR_UNKNOWN;
}

CHIAKI_EXPORT void chiaki_holepunch_session_fini(ChiakiHolepunchSession session)
{
	(void)session;
	stub_called(__func__);
}
