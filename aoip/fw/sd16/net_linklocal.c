/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Link-local address. See net_linklocal.h. */
#include "net_linklocal.h"
#include "crc32.h"
#include "net.h"
#include "net_arp.h"
#include "net_dhcp.h"
#include "util.h"

/* ll_step counts seconds: 1 to 3 the address is tried, 5 nobody has claimed it: taken and announced, 7 announced again. */
enum { LL_IDLE = 0, LL_TRIED = 3, LL_TAKE = 5, LL_AGAIN = 7, LL_HELD = 8 };
#define LL_DEFEND_S    10                /* a second conflict within this time: the address is given up */
#define LL_CONFLICTS   10                /* after so many, one new try a minute only */

static uint32_t ll_ip;
static uint8_t ll_step, ll_conflicts, ll_pause, ll_quiet;

/* The next address to try, 169.254.1.0 to 169.254.254.255. The first one follows from our Ethernet address, so that it is
 * the same at each start: 169.254.<byte 5>.<byte 6>. */
static void ll_choose(void)
{
    uint32_t r = ll_ip ? crc32_eth((const uint8_t *)&ll_ip, 4) : get16(net.dev->mac + 4);
    unsigned c = r & 255;
    ll_ip = 0xfea9u | (c == 0 ? 1 : c == 255 ? 254 : c) << 16 | (r >> 8 & 255) << 24;
}

void linklocal_second(int link)
{
    if (!link || !dhcp_unanswered()) { ll_step = LL_IDLE; return; }
    if (ll_quiet) ll_quiet--;
    if (ll_pause) { ll_pause--; return; }
    if (ll_step == LL_HELD) return;
    if (!ll_ip) ll_choose();
    ll_step++;
    if (ll_step <= LL_TRIED) arp_ask(0, ll_ip);
    else if (ll_step == LL_TAKE) net_set_ip(ll_ip);
    else if (ll_step == LL_AGAIN) arp_ask(ll_ip, ll_ip);
}

int linklocal_conflict(uint32_t sender, uint32_t asked)
{
    if (!dhcp_unanswered()) return 0;                    /* the address in use is a server's: not ours to defend or give up */
    int taken = ll_step >= LL_TAKE;
    if (!ll_step || (sender != ll_ip && (taken || sender || asked != ll_ip))) return 0;
    if (taken && !ll_quiet) {
        ll_quiet = LL_DEFEND_S;
        arp_ask(ll_ip, ll_ip);
        return 1;
    }
    if (taken) net_set_ip(0);
    if (ll_conflicts < LL_CONFLICTS) ll_conflicts++; else ll_pause = 60;
    ll_choose();
    ll_step = LL_IDLE;
    return 1;
}
