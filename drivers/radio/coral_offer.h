/*
 * What becomes of an answer to a request for an address (run 169: offers arrive, whole and for this phone, and iOS
 * goes on asking). The network code's own counters before and after, and who listens. Counts only.
 */
#include <sys/codesign.h>
#include <sys/domain.h>
#include <sys/proc_internal.h>
#include <sys/protosw.h>
#include <sys/socketvar.h>
#include <net/if_var_private.h>
#include <net/necp.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/in_pcb.h>
#include <netinet/ip_var.h>
#include <netinet/udp.h>
#include <netinet/udp_var.h>

static struct {
	uint64_t due;
	uint32_t said, to_all;
	struct in_addr from, to;
	struct ipstat ip;
	struct udpstat udp;
} coral_offer;

/* Before the frame goes to the network code. */
static void
coral_offer_before(const uint8_t *f, size_t length)
{
	if (length < 14 + 20 + 8 + 240 || f[12] != 8 || f[13] != 0 || f[14] != 0x45 || f[14 + 9] != IPPROTO_UDP ||
	    f[14 + 20 + 2] != 0 || f[14 + 20 + 3] != 68 || coral_offer.due != 0 || coral_offer.said >= 8) {
		return;
	}
	memcpy(&coral_offer.from, f + 14 + 12, 4);
	memcpy(&coral_offer.to, f + 14 + 16, 4);
	coral_offer.to_all = coral_offer.to.s_addr == INADDR_BROADCAST;
	coral_offer.ip = ipstat;
	coral_offer.udp = udpstat;
	clock_interval_to_deadline(200, NSEC_PER_MSEC, &coral_offer.due);
}

/* Whether programs of Apple's count as such: some with a library of ours beside them, some without. */
static int
coral_offer_trust_one(proc_t p, __unused void *arg)
{
	static const char *const names[] = { "configd", "mDNSResponder", "nehelper", "SpringBoard", "MobileSafari", "wifid" };
	char who[MAXCOMLEN + 1] = "";

	proc_name(proc_getpid(p), who, sizeof(who));
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strcmp(who, names[i]) == 0) {
			printf("net: %s: Apple's %d, intact %d, signature flags %#llx\n", who, csproc_get_platform_binary(p),
			    cs_valid(p), proc_getcsflags(p));
		}
	}
	return PROC_RETURNED;
}

static void
coral_offer_trust(void)
{
	extern u_int32_t necp_drop_all_order, necp_drop_unentitled_order, necp_drop_management_order;

	printf("net: NECP drops all from %u, the unentitled from %u, management from %u\n", necp_drop_all_order,
	    necp_drop_unentitled_order, necp_drop_management_order);
	proc_iterate(PROC_ALLPROCLIST, coral_offer_trust_one, NULL, NULL, NULL);
}

/* From the interface's thread. */
static void
coral_offer_after(ifnet_t ifp)
{
	struct inpcb *inp;
	unsigned listeners = 0;

	if (coral_offer.due == 0 || mach_absolute_time() < coral_offer.due) {
		return;
	}
	const struct ipstat *const i = &coral_offer.ip;
	const struct udpstat *const u = &coral_offer.udp;

	coral_offer.said++;
	printf("net: offer, IP to %s, autoconfiguring %u: IP +%u, delivered +%u, no interface +%u, not for here +%u, "
	    "bad %u, NECP +%u, filters +%u; UDP +%u, bad %u, nobody listens +%u and +%u, full +%u\n",
	    coral_offer.to_all ? "all" : "one", (ifp->if_eflags & IFEF_AUTOCONFIGURING) != 0, ipstat.ips_total - i->ips_total,
	    ipstat.ips_delivered - i->ips_delivered, ipstat.ips_rcv_if_no_match - i->ips_rcv_if_no_match,
	    ipstat.ips_cantforward - i->ips_cantforward, ipstat.ips_badsum + ipstat.ips_tooshort + ipstat.ips_toosmall +
	    ipstat.ips_badlen + ipstat.ips_badaddr - i->ips_badsum - i->ips_tooshort - i->ips_toosmall - i->ips_badlen -
	    i->ips_badaddr, ipstat.ips_necp_policy_drop - i->ips_necp_policy_drop, ipstat.ips_input_ipf_drop - i->ips_input_ipf_drop,
	    udpstat.udps_ipackets - u->udps_ipackets, udpstat.udps_badsum + udpstat.udps_badlen + udpstat.udps_hdrops -
	    u->udps_badsum - u->udps_badlen - u->udps_hdrops, udpstat.udps_noport - u->udps_noport,
	    udpstat.udps_noportbcast - u->udps_noportbcast, udpstat.udps_fullsock - u->udps_fullsock);

	lck_rw_lock_shared(&udbinfo.ipi_lock);
	LIST_FOREACH(inp, &udb, inp_list) {
		struct socket *so = inp->inp_socket;
		char who[MAXCOMLEN + 1] = "?";

		if (so == NULL || inp->inp_lport != htons(68) || listeners++ >= 4 ||
		    in_pcb_checkstate(inp, WNT_ACQUIRE, 0) == WNT_STOPUSING) {
			continue;
		}
		udp_lock(so, 1, 0);
		if (in_pcb_checkstate(inp, WNT_RELEASE, 1) != WNT_STOPUSING) {
			const bool allowed = necp_socket_is_allowed_to_send_recv_v4(inp, htons(68), htons(67), &coral_offer.to,
			    &coral_offer.from, ifp, 0, NULL, NULL, NULL, NULL);

			const struct necp_inpcb_result *const r = &inp->inp_policyresult;

			proc_name(so->last_pid, who, sizeof(who));
			printf("net: NECP says: rule %u (skipped %u), result %d with %#x, route rule %u\n", r->policy_id,
			    r->skip_policy_id, r->results.result, r->results.result_parameter.drop_flags, r->results.route_rule_id);
			printf("net: port 68: %s (%d), %u bytes unread, any address %u, bound to interface %u (en0 is %u), kept from en0 %u, "
			    "NECP %s, flags %#x %#x, state %#x, options %#x\n", who, so->last_pid, so->so_rcv.sb_cc,
			    inp->inp_laddr.s_addr == INADDR_ANY, inp->inp_boundifp != NULL ? inp->inp_boundifp->if_index : 0,
			    ifp->if_index, inp_restricted_recv(inp, ifp), allowed ? "lets it in" : "REFUSES", inp->inp_flags,
			    inp->inp_flags2, so->so_state, so->so_options);
		}
		udp_unlock(so, 1, 0);
	}
	lck_rw_done(&udbinfo.ipi_lock);
	if (listeners == 0) {
		printf("net: port 68: nobody has it\n");
	}
	coral_offer_trust();
	coral_offer.due = 0;
}
