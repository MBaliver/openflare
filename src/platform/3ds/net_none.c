/* The game's network side (net_io.h) on the 3DS: not there yet. */
#include "net_io.h"

#include <stdio.h>

static sf_netio *none(char *err, size_t n) {
    snprintf(err, n, "no network play on the 3DS yet");
    return NULL;
}
sf_netio *netio_host_start(const char *ip, int port, const sf_np_player *p, char *err, size_t n) { return none(err, n); }
sf_netio *netio_join(const char *ip, int port, const sf_np_player *p, char *err, size_t n) { return none(err, n); }
void netio_stop(sf_netio *io) {}
int netio_mode(const sf_netio *io) { return 0; }
void netio_tick(sf_netio *io) {}
int netio_event(sf_netio *io, sf_nsev *ev) { return 0; }
void netio_local_tick(sf_netio *io, unsigned tick, int32_t map, int32_t x, int32_t y, int facing, int move, int32_t tx, int32_t ty) {}
void netio_send_chat(sf_netio *io, int channel, const char *text) {}
sf_nsess *netio_lock(sf_netio *io) { return NULL; }
void netio_my_ip(sf_netio *io, uint8_t ip[4]) { ip[0] = ip[1] = ip[2] = ip[3] = 0; }
void netio_unlock(sf_netio *io) {}
int netio_players(sf_netio *io, sf_ns_player out[SF_NET_MAX_PLAYERS], int *running) { if (running) *running = 0; return -1; }
