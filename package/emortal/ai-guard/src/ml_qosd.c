/* SPDX-License-Identifier: GPL-2.0-only
 * ml-qosd v2: JA3 TLS Fingerprinting + Sliding-Window Dynamic Reclassification
 * Designed for Qualcomm IPQ5018/NSS 12.5 (zero impact on NSS fast-path offload).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <linux/netfilter/nfnetlink.h>
#include <linux/netfilter/nfnetlink_conntrack.h>
#include <linux/netlink.h>
#include <math.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/ip6.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "md5.h"

#define FLOW_BUCKETS      2048
#define FLOW_MASK         (FLOW_BUCKETS - 1)
#define MAX_WINDOW_SLOTS  16
#define MAX_JA3_RULES     128
#define MAX_RECENT_EVENTS 12

/* Conntrack mark bits [7:4] reserved for ai-guard QoS classes */
#define QOS_MARK_MASK     0x000000F0U
#define QOS_MARK_NONE     0x00000000U
#define QOS_MARK_REALTIME 0x00000010U /* EF  (46) - Gaming / Voice / Realtime */
#define QOS_MARK_INTERACT 0x00000020U /* AF41(34) - Web / Interactive / Proxy-Light */
#define QOS_MARK_BULK     0x00000030U /* CS1 ( 8) - Download / Backup / Proxy-Bulk */

enum qos_class {
	CLS_UNKNOWN = 0,
	CLS_REALTIME = 1,
	CLS_INTERACTIVE = 2,
	CLS_BULK = 3
};

struct flow_key {
	uint8_t family; /* AF_INET or AF_INET6 */
	uint8_t proto;  /* IPPROTO_TCP or IPPROTO_UDP */
	uint16_t sport;
	uint16_t dport;
	uint8_t src[16];
	uint8_t dst[16];
};

struct win_sample {
	uint64_t orig_bytes;
	uint64_t repl_bytes;
	uint64_t orig_pkts;
	uint64_t repl_pkts;
};

struct flow_entry {
	bool in_use;
	struct flow_key key;
	uint64_t last_seen_ms;
	uint64_t prev_orig_bytes;
	uint64_t prev_repl_bytes;
	uint64_t prev_orig_pkts;
	uint64_t prev_repl_pkts;
	bool has_prev;

	struct win_sample win[MAX_WINDOW_SLOTS];
	int win_idx;
	int win_count;

	char ja3_hash[33];
	char ja3_label[32];
	bool is_proxy_like;
	enum qos_class initial_cls;
	enum qos_class cur_cls;
	enum qos_class pending_cls;
	int pending_streak;
	uint32_t cur_mark;
	uint32_t reclass_count;
	double last_mbps;
	double last_avg_pkt;
};

struct ja3_rule {
	char hash[33];
	char label[32];
	enum qos_class cls;
	bool proxy_like;
};

struct recent_event {
	time_t ts;
	char src_ip[INET6_ADDRSTRLEN];
	uint16_t dport;
	char ja3[33];
	char label[32];
	const char *from_cls;
	const char *to_cls;
	double mbps;
	double avg_pkt;
};

static volatile sig_atomic_t g_running = 1;
static struct flow_entry g_flows[FLOW_BUCKETS];
static struct ja3_rule g_rules[MAX_JA3_RULES];
static int g_rule_count = 0;

static struct recent_event g_events[MAX_RECENT_EVENTS];
static int g_event_head = 0;
static int g_event_count = 0;

static uint64_t g_total_ja3_parsed = 0;
static uint64_t g_total_ja3_matched = 0;
static uint64_t g_total_reclassified = 0;
static uint64_t g_total_marks_updated = 0;

/* Tunables */
static char g_lan_iface[IF_NAMESIZE] = "br-lan";
static char g_rules_path[256] = "/etc/ai-guard/ja3_rules.conf";
static char g_status_path[256] = "/var/run/ai-guard/ml-qosd.json";
static int g_window_sec = 8;
static double g_bulk_mbps = 12.0;
static double g_game_pkt_bytes = 380.0;

static void handle_sig(int sig)
{
	(void)sig;
	g_running = 0;
}

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static const char *cls_name(enum qos_class c)
{
	switch (c) {
	case CLS_REALTIME:    return "realtime";
	case CLS_INTERACTIVE: return "interactive";
	case CLS_BULK:        return "bulk";
	default:              return "unknown";
	}
}

static uint32_t cls_to_mark(enum qos_class c)
{
	switch (c) {
	case CLS_REALTIME:    return QOS_MARK_REALTIME;
	case CLS_INTERACTIVE: return QOS_MARK_INTERACT;
	case CLS_BULK:        return QOS_MARK_BULK;
	default:              return QOS_MARK_NONE;
	}
}

static bool is_grease(uint16_t v)
{
	return ((v & 0x0f0fU) == 0x0a0aU) && ((v >> 8) == (v & 0xffU));
}

static uint32_t hash_key(const struct flow_key *k)
{
	const uint8_t *p = (const uint8_t *)k;
	uint32_t h = 2166136261U;
	for (size_t i = 0; i < sizeof(*k); i++) {
		h ^= p[i];
		h *= 16777619U;
	}
	return h;
}

static struct flow_entry *flow_lookup_or_create(const struct flow_key *k, uint64_t t_ms, bool create)
{
	uint32_t idx = hash_key(k) & FLOW_MASK;
	int free_slot = -1;
	int oldest_slot = -1;
	uint64_t oldest_ts = UINT64_MAX;

	for (int probe = 0; probe < 32; probe++) {
		uint32_t slot = (idx + (uint32_t)probe) & FLOW_MASK;
		struct flow_entry *e = &g_flows[slot];
		if (e->in_use) {
			if (memcmp(&e->key, k, sizeof(*k)) == 0) {
				e->last_seen_ms = t_ms;
				return e;
			}
			if (e->last_seen_ms < oldest_ts) {
				oldest_ts = e->last_seen_ms;
				oldest_slot = (int)slot;
			}
		} else if (free_slot < 0) {
			free_slot = (int)slot;
		}
	}

	if (!create)
		return NULL;

	int target = (free_slot >= 0) ? free_slot : oldest_slot;
	if (target < 0)
		return NULL;

	struct flow_entry *e = &g_flows[target];
	memset(e, 0, sizeof(*e));
	e->in_use = true;
	e->key = *k;
	e->last_seen_ms = t_ms;
	return e;
}

static void add_builtin_rule(const char *hash, const char *label, enum qos_class cls, bool proxy_like)
{
	if (g_rule_count >= MAX_JA3_RULES)
		return;
	struct ja3_rule *r = &g_rules[g_rule_count++];
	snprintf(r->hash, sizeof(r->hash), "%.32s", hash);
	snprintf(r->label, sizeof(r->label), "%.31s", label);
	r->cls = cls;
	r->proxy_like = proxy_like;
}

static void load_ja3_rules(void)
{
	g_rule_count = 0;
	/* Built-in curated baseline fingerprints (browsers, Go/uTLS proxies, bulk downloaders) */
	add_builtin_rule("cd08e31494f9531f560d64c695473da9", "Chrome/Chromium",   CLS_INTERACTIVE, false);
	add_builtin_rule("b32309a26951912be7dba376398abc3b", "Chrome-TLS13",      CLS_INTERACTIVE, false);
	add_builtin_rule("773906b0efdefa24a7f2b8eb6985bf37", "Safari/iOS",        CLS_INTERACTIVE, false);
	add_builtin_rule("e7d705a3286e19ea42f587b344ee6865", "Firefox",           CLS_INTERACTIVE, false);
	add_builtin_rule("473cd7cb9faa642487833865d516e578", "Go-TLS/Proxy",      CLS_INTERACTIVE, true);
	add_builtin_rule("19e29534fd49dd27d09234e639c4057e", "uTLS-Proxy",        CLS_INTERACTIVE, true);
	add_builtin_rule("28a2c9bd18a11de089ef85a160da29e4", "curl/CLI-DL",       CLS_BULK,        false);
	add_builtin_rule("3b5074b1b5d032e5620f69f9f700ff0e", "Python/Downloader", CLS_BULK,        false);

	FILE *fp = fopen(g_rules_path, "r");
	if (!fp)
		return;
	char line[256];
	while (fgets(line, sizeof(line), fp) && g_rule_count < MAX_JA3_RULES) {
		if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
			continue;
		char h[33], lbl[32], cls_s[32];
		int proxy_flag = 0;
		if (sscanf(line, "%32s %31s %31s %d", h, lbl, cls_s, &proxy_flag) >= 3) {
			enum qos_class cls = CLS_INTERACTIVE;
			if (strcmp(cls_s, "realtime") == 0)
				cls = CLS_REALTIME;
			else if (strcmp(cls_s, "bulk") == 0)
				cls = CLS_BULK;
			add_builtin_rule(h, lbl, cls, proxy_flag != 0);
		}
	}
	fclose(fp);
}

static void record_event(const struct flow_entry *e, enum qos_class old_cls, enum qos_class new_cls)
{
	struct recent_event *ev = &g_events[g_event_head];
	g_event_head = (g_event_head + 1) % MAX_RECENT_EVENTS;
	if (g_event_count < MAX_RECENT_EVENTS)
		g_event_count++;

	ev->ts = time(NULL);
	inet_ntop(e->key.family, e->key.src, ev->src_ip, sizeof(ev->src_ip));
	ev->dport = ntohs(e->key.dport);
	snprintf(ev->ja3, sizeof(ev->ja3), "%s", e->ja3_hash[0] ? e->ja3_hash : "-");
	snprintf(ev->label, sizeof(ev->label), "%s", e->ja3_label[0] ? e->ja3_label : "flow");
	ev->from_cls = cls_name(old_cls);
	ev->to_cls = cls_name(new_cls);
	ev->mbps = e->last_mbps;
	ev->avg_pkt = e->last_avg_pkt;
}

static int append_u16_list(char *dst, size_t dst_sz, size_t pos, const uint16_t *arr, int n)
{
	bool first = true;
	for (int i = 0; i < n; i++) {
		if (is_grease(arr[i]))
			continue;
		int w = snprintf(dst + pos, dst_sz - pos, "%s%u", first ? "" : "-", arr[i]);
		if (w < 0 || pos + (size_t)w >= dst_sz)
			return -1;
		pos += (size_t)w;
		first = false;
	}
	return (int)pos;
}

static bool parse_tls_ja3(const uint8_t *p, size_t len, char out_ja3[33], bool *out_proxy_heuristic)
{
	/* TLS Record Header (5 bytes): 0x16 Handshake, version 0x03xx */
	if (len < 48 || p[0] != 0x16 || p[1] != 0x03)
		return false;
	uint16_t rec_len = (uint16_t)((p[3] << 8) | p[4]);
	if (rec_len < 42)
		return false;
	size_t avail = len - 5;
	if (avail > rec_len)
		avail = rec_len;

	const uint8_t *hs = p + 5;
	/* Handshake type 0x01 = ClientHello */
	if (avail < 39 || hs[0] != 0x01)
		return false;

	size_t off = 4; /* type(1) + length(3) */
	uint16_t client_ver = (uint16_t)((hs[off] << 8) | hs[off + 1]);
	off += 2 + 32; /* version + random */
	if (off >= avail)
		return false;

	uint8_t sid_len = hs[off++];
	if (off + sid_len + 2 > avail)
		return false;
	off += sid_len;

	uint16_t cs_len = (uint16_t)((hs[off] << 8) | hs[off + 1]);
	off += 2;
	if (cs_len == 0 || (cs_len & 1) || off + cs_len + 1 > avail)
		return false;

	uint16_t ciphers[128];
	int n_ciphers = 0;
	for (size_t i = 0; i < cs_len && n_ciphers < 128; i += 2) {
		ciphers[n_ciphers++] = (uint16_t)((hs[off + i] << 8) | hs[off + i + 1]);
	}
	off += cs_len;

	uint8_t comp_len = hs[off++];
	if (off + comp_len > avail)
		return false;
	off += comp_len;

	uint16_t exts[128];
	int n_exts = 0;
	uint16_t curves[64];
	int n_curves = 0;
	uint16_t ec_fmts[16];
	int n_ec_fmts = 0;
	bool has_sni = false;
	bool has_alpn = false;

	if (off + 2 <= avail) {
		uint16_t ext_total = (uint16_t)((hs[off] << 8) | hs[off + 1]);
		off += 2;
		size_t ext_end = off + ext_total;
		if (ext_end > avail)
			ext_end = avail;

		while (off + 4 <= ext_end && n_exts < 128) {
			uint16_t etype = (uint16_t)((hs[off] << 8) | hs[off + 1]);
			uint16_t elen = (uint16_t)((hs[off + 2] << 8) | hs[off + 3]);
			off += 4;
			if (off + elen > ext_end)
				break;
			exts[n_exts++] = etype;

			if (etype == 0x0000) {
				has_sni = true;
			} else if (etype == 0x0010) {
				has_alpn = true;
			} else if (etype == 0x000a && elen >= 2) {
				uint16_t glist = (uint16_t)((hs[off] << 8) | hs[off + 1]);
				for (size_t j = 2; j + 1 < elen && j < (size_t)glist + 2 && n_curves < 64; j += 2) {
					curves[n_curves++] = (uint16_t)((hs[off + j] << 8) | hs[off + j + 1]);
				}
			} else if (etype == 0x000b && elen >= 1) {
				uint8_t flen = hs[off];
				for (size_t j = 1; j < elen && j <= flen && n_ec_fmts < 16; j++) {
					ec_fmts[n_ec_fmts++] = hs[off + j];
				}
			}
			off += elen;
		}
	}

	char ja3_str[1024];
	int pos = snprintf(ja3_str, sizeof(ja3_str), "%u,", client_ver);
	if (pos < 0)
		return false;
	pos = append_u16_list(ja3_str, sizeof(ja3_str), (size_t)pos, ciphers, n_ciphers);
	if (pos < 0 || (size_t)pos + 2 >= sizeof(ja3_str))
		return false;
	ja3_str[pos++] = ',';
	pos = append_u16_list(ja3_str, sizeof(ja3_str), (size_t)pos, exts, n_exts);
	if (pos < 0 || (size_t)pos + 2 >= sizeof(ja3_str))
		return false;
	ja3_str[pos++] = ',';
	pos = append_u16_list(ja3_str, sizeof(ja3_str), (size_t)pos, curves, n_curves);
	if (pos < 0 || (size_t)pos + 2 >= sizeof(ja3_str))
		return false;
	ja3_str[pos++] = ',';
	pos = append_u16_list(ja3_str, sizeof(ja3_str), (size_t)pos, ec_fmts, n_ec_fmts);
	if (pos < 0)
		return false;

	md5_hex((const uint8_t *)ja3_str, (size_t)pos, out_ja3);

	/* Heuristic: non-browser TLS (no ALPN or minimal extensions, or custom TLS tunnel) */
	*out_proxy_heuristic = (!has_alpn || !has_sni || n_exts <= 6);
	return true;
}

static void process_packet(const uint8_t *buf, ssize_t n, uint64_t t_ms)
{
	if (n < 54)
		return;
	size_t off = 14;
	uint16_t eth_type = (uint16_t)((buf[12] << 8) | buf[13]);
	if (eth_type == ETH_P_8021Q || eth_type == ETH_P_8021AD) {
		if (n < 58)
			return;
		eth_type = (uint16_t)((buf[16] << 8) | buf[17]);
		off = 18;
	}

	struct flow_key key;
	memset(&key, 0, sizeof(key));
	key.proto = IPPROTO_TCP;

	if (eth_type == ETH_P_IP) {
		if ((size_t)n < off + 20)
			return;
		const struct iphdr *iph = (const struct iphdr *)(buf + off);
		if (iph->version != 4 || iph->protocol != IPPROTO_TCP)
			return;
		size_t ihl = (size_t)iph->ihl * 4;
		if (ihl < 20 || (size_t)n < off + ihl + 20)
			return;
		key.family = AF_INET;
		memcpy(key.src, &iph->saddr, 4);
		memcpy(key.dst, &iph->daddr, 4);
		off += ihl;
	} else if (eth_type == ETH_P_IPV6) {
		if ((size_t)n < off + 40)
			return;
		const struct ip6_hdr *ip6 = (const struct ip6_hdr *)(buf + off);
		if (ip6->ip6_nxt != IPPROTO_TCP)
			return;
		key.family = AF_INET6;
		memcpy(key.src, &ip6->ip6_src, 16);
		memcpy(key.dst, &ip6->ip6_dst, 16);
		off += 40;
	} else {
		return;
	}

	const struct tcphdr *th = (const struct tcphdr *)(buf + off);
	size_t th_len = (size_t)th->doff * 4;
	if (th_len < 20 || (size_t)n <= off + th_len + 48)
		return;

	const uint8_t *payload = buf + off + th_len;
	size_t plen = (size_t)n - (off + th_len);
	if (payload[0] != 0x16 || payload[5] != 0x01)
		return;

	char ja3[33];
	bool proxy_heur = false;
	if (!parse_tls_ja3(payload, plen, ja3, &proxy_heur))
		return;

	g_total_ja3_parsed++;
	key.sport = th->source;
	key.dport = th->dest;

	struct flow_entry *e = flow_lookup_or_create(&key, t_ms, true);
	if (!e)
		return;

	snprintf(e->ja3_hash, sizeof(e->ja3_hash), "%s", ja3);
	e->is_proxy_like = proxy_heur;
	e->initial_cls = CLS_INTERACTIVE;
	snprintf(e->ja3_label, sizeof(e->ja3_label), "%s", proxy_heur ? "TLS-Tunnel/Custom" : "TLS-Browser");

	for (int i = 0; i < g_rule_count; i++) {
		if (strcmp(g_rules[i].hash, ja3) == 0) {
			g_total_ja3_matched++;
			snprintf(e->ja3_label, sizeof(e->ja3_label), "%s", g_rules[i].label);
			e->initial_cls = g_rules[i].cls;
			e->is_proxy_like = g_rules[i].proxy_like;
			break;
		}
	}

	if (e->cur_cls == CLS_UNKNOWN)
		e->cur_cls = e->initial_cls;
}

static int open_ja3_packet_socket(const char *iface)
{
	int fd = socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, htons(ETH_P_ALL));
	if (fd < 0)
		return -1;

	/* Classic BPF: accept IPv4/IPv6 TCP packets with length >= 96 bytes only */
	static struct sock_filter bpf_code[] = {
		/* [0] Load EtherType */
		BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 12),
		/* [1] IPv4? */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_IP, 0, 3),
		/* [2] IPv4 protocol == TCP (6)? */
		BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 23),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, IPPROTO_TCP, 4, 5),
		/* [4] IPv6? */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_IPV6, 0, 4),
		/* [5] IPv6 next header == TCP (6)? */
		BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 20),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, IPPROTO_TCP, 1, 2),
		/* [7] Check packet length >= 96 (ClientHello minimum) */
		BPF_STMT(BPF_LD | BPF_W | BPF_LEN, 0),
		BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 96, 1, 0),
		/* [9] Drop */
		BPF_STMT(BPF_RET | BPF_K, 0),
		/* [10] Accept first 512 bytes */
		BPF_STMT(BPF_RET | BPF_K, 512),
	};
	struct sock_fprog prog = {
		.len = (unsigned short)(sizeof(bpf_code) / sizeof(bpf_code[0])),
		.filter = bpf_code,
	};
	setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof(prog));

	int rcvbuf = 256 * 1024;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

	unsigned int ifidx = if_nametoindex(iface);
	if (ifidx > 0) {
		struct sockaddr_ll sll;
		memset(&sll, 0, sizeof(sll));
		sll.sll_family = AF_PACKET;
		sll.sll_protocol = htons(ETH_P_ALL);
		sll.sll_ifindex = (int)ifidx;
		bind(fd, (struct sockaddr *)&sll, sizeof(sll));
	}
	return fd;
}

/* --- Minimal Netfilter Conntrack Netlink (zero external library dependency) --- */

static int open_ct_netlink(void)
{
	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_NETFILTER);
	if (fd < 0)
		return -1;
	int rcvbuf = 512 * 1024;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
	struct timeval tv = { .tv_sec = 0, .tv_usec = 300000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	struct sockaddr_nl sa;
	memset(&sa, 0, sizeof(sa));
	sa.nl_family = AF_NETLINK;
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static uint64_t be64_to_cpu(uint64_t v)
{
	uint32_t hi = ntohl((uint32_t)(v & 0xffffffffULL));
	uint32_t lo = ntohl((uint32_t)(v >> 32));
	return ((uint64_t)hi << 32) | lo;
}

static size_t nla_put_attr(uint8_t *buf, size_t off, uint16_t type, const void *data, size_t len)
{
	struct nlattr *nla = (struct nlattr *)(buf + off);
	nla->nla_type = type;
	nla->nla_len = (uint16_t)(NLA_HDRLEN + len);
	if (len > 0 && data)
		memcpy(buf + off + NLA_HDRLEN, data, len);
	size_t aligned = NLA_ALIGN(nla->nla_len);
	if (aligned > nla->nla_len)
		memset(buf + off + nla->nla_len, 0, aligned - nla->nla_len);
	return off + aligned;
}

static void ct_update_mark(int nlfd, const struct flow_key *k, uint32_t new_mark)
{
	uint8_t req[512];
	memset(req, 0, sizeof(req));

	struct nlmsghdr *nlh = (struct nlmsghdr *)req;
	nlh->nlmsg_type = (NFNL_SUBSYS_CTNETLINK << 8) | IPCTNL_MSG_CT_NEW;
	nlh->nlmsg_flags = NLM_F_REQUEST;
	nlh->nlmsg_seq = 2;

	struct nfgenmsg *nfg = (struct nfgenmsg *)(req + NLMSG_HDRLEN);
	nfg->nfgen_family = k->family;
	nfg->version = NFNETLINK_V0;
	nfg->res_id = 0;

	size_t off = NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*nfg));

	/* Nested CTA_TUPLE_ORIG */
	size_t tuple_start = off;
	off += NLA_HDRLEN;

	/* Nested CTA_TUPLE_IP */
	size_t ip_start = off;
	off += NLA_HDRLEN;
	if (k->family == AF_INET) {
		off = nla_put_attr(req, off, CTA_IP_V4_SRC, k->src, 4);
		off = nla_put_attr(req, off, CTA_IP_V4_DST, k->dst, 4);
	} else {
		off = nla_put_attr(req, off, CTA_IP_V6_SRC, k->src, 16);
		off = nla_put_attr(req, off, CTA_IP_V6_DST, k->dst, 16);
	}
	struct nlattr *ip_nla = (struct nlattr *)(req + ip_start);
	ip_nla->nla_type = CTA_TUPLE_IP | NLA_F_NESTED;
	ip_nla->nla_len = (uint16_t)(off - ip_start);

	/* Nested CTA_TUPLE_PROTO */
	size_t proto_start = off;
	off += NLA_HDRLEN;
	off = nla_put_attr(req, off, CTA_PROTO_NUM, &k->proto, 1);
	off = nla_put_attr(req, off, CTA_PROTO_SRC_PORT, &k->sport, 2);
	off = nla_put_attr(req, off, CTA_PROTO_DST_PORT, &k->dport, 2);
	struct nlattr *proto_nla = (struct nlattr *)(req + proto_start);
	proto_nla->nla_type = CTA_TUPLE_PROTO | NLA_F_NESTED;
	proto_nla->nla_len = (uint16_t)(off - proto_start);

	struct nlattr *tuple_nla = (struct nlattr *)(req + tuple_start);
	tuple_nla->nla_type = CTA_TUPLE_ORIG | NLA_F_NESTED;
	tuple_nla->nla_len = (uint16_t)(off - tuple_start);

	uint32_t mark_be = htonl(new_mark);
	uint32_t mask_be = htonl(QOS_MARK_MASK);
	off = nla_put_attr(req, off, CTA_MARK, &mark_be, 4);
	off = nla_put_attr(req, off, CTA_MARK_MASK, &mask_be, 4);

	nlh->nlmsg_len = (uint32_t)off;

	struct sockaddr_nl dst;
	memset(&dst, 0, sizeof(dst));
	dst.nl_family = AF_NETLINK;
	if (sendto(nlfd, req, off, 0, (struct sockaddr *)&dst, sizeof(dst)) > 0)
		g_total_marks_updated++;
}

static bool parse_ct_tuple(const uint8_t *data, size_t len, struct flow_key *k)
{
	bool got_ip = false, got_proto = false;
	size_t off = 0;
	while (off + NLA_HDRLEN <= len) {
		const struct nlattr *nla = (const struct nlattr *)(data + off);
		if (nla->nla_len < NLA_HDRLEN || off + nla->nla_len > len)
			break;
		uint16_t type = nla->nla_type & NLA_TYPE_MASK;
		const uint8_t *sub = data + off + NLA_HDRLEN;
		size_t sub_len = nla->nla_len - NLA_HDRLEN;

		if (type == CTA_TUPLE_IP) {
			size_t soff = 0;
			while (soff + NLA_HDRLEN <= sub_len) {
				const struct nlattr *sn = (const struct nlattr *)(sub + soff);
				if (sn->nla_len < NLA_HDRLEN || soff + sn->nla_len > sub_len)
					break;
				uint16_t st = sn->nla_type & NLA_TYPE_MASK;
				const uint8_t *sv = sub + soff + NLA_HDRLEN;
				size_t sl = sn->nla_len - NLA_HDRLEN;
				if (st == CTA_IP_V4_SRC && sl == 4) { memcpy(k->src, sv, 4); got_ip = true; }
				else if (st == CTA_IP_V4_DST && sl == 4) { memcpy(k->dst, sv, 4); }
				else if (st == CTA_IP_V6_SRC && sl == 16) { memcpy(k->src, sv, 16); got_ip = true; }
				else if (st == CTA_IP_V6_DST && sl == 16) { memcpy(k->dst, sv, 16); }
				soff += NLA_ALIGN(sn->nla_len);
			}
		} else if (type == CTA_TUPLE_PROTO) {
			size_t soff = 0;
			while (soff + NLA_HDRLEN <= sub_len) {
				const struct nlattr *sn = (const struct nlattr *)(sub + soff);
				if (sn->nla_len < NLA_HDRLEN || soff + sn->nla_len > sub_len)
					break;
				uint16_t st = sn->nla_type & NLA_TYPE_MASK;
				const uint8_t *sv = sub + soff + NLA_HDRLEN;
				size_t sl = sn->nla_len - NLA_HDRLEN;
				if (st == CTA_PROTO_NUM && sl == 1) { k->proto = sv[0]; got_proto = true; }
				else if (st == CTA_PROTO_SRC_PORT && sl == 2) { memcpy(&k->sport, sv, 2); }
				else if (st == CTA_PROTO_DST_PORT && sl == 2) { memcpy(&k->dport, sv, 2); }
				soff += NLA_ALIGN(sn->nla_len);
			}
		}
		off += NLA_ALIGN(nla->nla_len);
	}
	return got_ip && got_proto && (k->proto == IPPROTO_TCP || k->proto == IPPROTO_UDP);
}

static void parse_ct_counters(const uint8_t *data, size_t len, uint64_t *pkts, uint64_t *bytes)
{
	size_t off = 0;
	while (off + NLA_HDRLEN <= len) {
		const struct nlattr *nla = (const struct nlattr *)(data + off);
		if (nla->nla_len < NLA_HDRLEN || off + nla->nla_len > len)
			break;
		uint16_t type = nla->nla_type & NLA_TYPE_MASK;
		const uint8_t *val = data + off + NLA_HDRLEN;
		size_t vlen = nla->nla_len - NLA_HDRLEN;
		if (type == CTA_COUNTERS_PACKETS && vlen == 8) {
			uint64_t v;
			memcpy(&v, val, 8);
			*pkts = be64_to_cpu(v);
		} else if (type == CTA_COUNTERS_BYTES && vlen == 8) {
			uint64_t v;
			memcpy(&v, val, 8);
			*bytes = be64_to_cpu(v);
		}
		off += NLA_ALIGN(nla->nla_len);
	}
}

/* Sliding-window classifier with hysteresis: catches proxy/long-lived flow phase changes */
static void evaluate_flow_window(int nlfd, struct flow_entry *e,
				 uint64_t ob, uint64_t rb, uint64_t op, uint64_t rp)
{
	if (!e->has_prev) {
		e->prev_orig_bytes = ob;
		e->prev_repl_bytes = rb;
		e->prev_orig_pkts = op;
		e->prev_repl_pkts = rp;
		e->has_prev = true;
		return;
	}

	uint64_t dob = (ob >= e->prev_orig_bytes) ? (ob - e->prev_orig_bytes) : 0;
	uint64_t drb = (rb >= e->prev_repl_bytes) ? (rb - e->prev_repl_bytes) : 0;
	uint64_t dop = (op >= e->prev_orig_pkts)  ? (op - e->prev_orig_pkts)  : 0;
	uint64_t drp = (rp >= e->prev_repl_pkts)  ? (rp - e->prev_repl_pkts)  : 0;

	e->prev_orig_bytes = ob;
	e->prev_repl_bytes = rb;
	e->prev_orig_pkts = op;
	e->prev_repl_pkts = rp;

	int wcap = g_window_sec;
	if (wcap < 3) wcap = 3;
	if (wcap > MAX_WINDOW_SLOTS) wcap = MAX_WINDOW_SLOTS;

	e->win[e->win_idx].orig_bytes = dob;
	e->win[e->win_idx].repl_bytes = drb;
	e->win[e->win_idx].orig_pkts = dop;
	e->win[e->win_idx].repl_pkts = drp;
	e->win_idx = (e->win_idx + 1) % wcap;
	if (e->win_count < wcap)
		e->win_count++;

	uint64_t sum_ob = 0, sum_rb = 0, sum_op = 0, sum_rp = 0;
	int active_slots = 0;
	for (int i = 0; i < e->win_count; i++) {
		uint64_t sb = e->win[i].orig_bytes + e->win[i].repl_bytes;
		sum_ob += e->win[i].orig_bytes;
		sum_rb += e->win[i].repl_bytes;
		sum_op += e->win[i].orig_pkts;
		sum_rp += e->win[i].repl_pkts;
		if (sb > 0)
			active_slots++;
	}

	uint64_t total_b = sum_ob + sum_rb;
	uint64_t total_p = sum_op + sum_rp;
	if (total_p == 0 || e->win_count < 2)
		return;

	double mbps = ((double)total_b * 8.0) / ((double)e->win_count * 1000000.0);
	double avg_pkt = (double)total_b / (double)total_p;
	double max_dir = (double)(sum_ob > sum_rb ? sum_ob : sum_rb);
	double asym = (total_b > 0) ? (max_dir / (double)total_b) : 0.5;
	double pps = (double)total_p / (double)e->win_count;

	e->last_mbps = mbps;
	e->last_avg_pkt = avg_pkt;

	enum qos_class candidate = e->cur_cls;
	if (candidate == CLS_UNKNOWN)
		candidate = (e->initial_cls != CLS_UNKNOWN) ? e->initial_cls : CLS_INTERACTIVE;

	/*
	 * v2 Dynamic Reclassification rules:
	 * 1. Sustained high-rate large-packet asymmetric transfer => BULK (CS1),
	 *    even if JA3 looked like Chrome/Safari/Proxy on port 443!
	 * 2. Steady small-packet low-rate bidirectional stream (e.g. game inside
	 *    UDP or encrypted proxy tunnel) => REALTIME (EF).
	 * 3. Moderate bursty traffic => INTERACTIVE (AF41).
	 */
	if (mbps >= g_bulk_mbps && avg_pkt >= 900.0 && asym >= 0.78 && active_slots >= 2) {
		candidate = CLS_BULK;
	} else if (avg_pkt <= g_game_pkt_bytes && mbps <= 2.5 && pps >= 8.0 && active_slots >= 3 &&
		   (e->key.proto == IPPROTO_UDP || e->is_proxy_like || asym <= 0.80)) {
		candidate = CLS_REALTIME;
	} else if (e->cur_cls == CLS_BULK && mbps < (g_bulk_mbps * 0.25) && avg_pkt < 750.0) {
		/* Proxy tunnel dropped back from download to interactive/web */
		candidate = CLS_INTERACTIVE;
	} else if (e->cur_cls == CLS_UNKNOWN) {
		candidate = CLS_INTERACTIVE;
	}

	if (candidate != e->cur_cls) {
		if (candidate == e->pending_cls) {
			e->pending_streak++;
		} else {
			e->pending_cls = candidate;
			e->pending_streak = 1;
		}
		/* Hysteresis: 2s to demote bulk quickly, 3s to promote */
		int need = (candidate == CLS_BULK) ? 2 : 3;
		if (e->pending_streak >= need) {
			enum qos_class old = e->cur_cls;
			e->cur_cls = candidate;
			e->pending_streak = 0;
			if (old != CLS_UNKNOWN) {
				e->reclass_count++;
				g_total_reclassified++;
				record_event(e, old, candidate);
			}
		}
	} else {
		e->pending_streak = 0;
	}

	uint32_t target_mark = cls_to_mark(e->cur_cls);
	if (target_mark != QOS_MARK_NONE && (e->cur_mark & QOS_MARK_MASK) != target_mark) {
		ct_update_mark(nlfd, &e->key, target_mark);
		e->cur_mark = (e->cur_mark & ~QOS_MARK_MASK) | target_mark;
	}
}

static void poll_conntrack_family(int nlfd, uint8_t family, uint64_t t_ms)
{
	struct {
		struct nlmsghdr nlh;
		struct nfgenmsg nfg;
	} req;
	memset(&req, 0, sizeof(req));
	req.nlh.nlmsg_len = sizeof(req);
	req.nlh.nlmsg_type = (NFNL_SUBSYS_CTNETLINK << 8) | IPCTNL_MSG_CT_GET;
	req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
	req.nlh.nlmsg_seq = (family == AF_INET) ? 10 : 11;
	req.nfg.nfgen_family = family;
	req.nfg.version = NFNETLINK_V0;

	struct sockaddr_nl dst;
	memset(&dst, 0, sizeof(dst));
	dst.nl_family = AF_NETLINK;
	if (sendto(nlfd, &req, sizeof(req), 0, (struct sockaddr *)&dst, sizeof(dst)) < 0)
		return;

	static uint8_t rbuf[65536];
	for (;;) {
		ssize_t n = recv(nlfd, rbuf, sizeof(rbuf), 0);
		if (n <= 0)
			break;
		struct nlmsghdr *nlh = (struct nlmsghdr *)rbuf;
		for (; NLMSG_OK(nlh, (unsigned int)n); nlh = NLMSG_NEXT(nlh, n)) {
			if (nlh->nlmsg_type == NLMSG_DONE || nlh->nlmsg_type == NLMSG_ERROR)
				return;

			size_t hdr_sz = NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(struct nfgenmsg));
			if (nlh->nlmsg_len <= hdr_sz)
				continue;

			const uint8_t *attrs = (const uint8_t *)nlh + hdr_sz;
			size_t alen = nlh->nlmsg_len - hdr_sz;

			struct flow_key key;
			memset(&key, 0, sizeof(key));
			key.family = family;
			bool got_tuple = false;
			uint64_t ob = 0, rb = 0, op = 0, rp = 0;
			uint32_t mark = 0;

			size_t off = 0;
			while (off + NLA_HDRLEN <= alen) {
				const struct nlattr *nla = (const struct nlattr *)(attrs + off);
				if (nla->nla_len < NLA_HDRLEN || off + nla->nla_len > alen)
					break;
				uint16_t type = nla->nla_type & NLA_TYPE_MASK;
				const uint8_t *val = attrs + off + NLA_HDRLEN;
				size_t vlen = nla->nla_len - NLA_HDRLEN;

				if (type == CTA_TUPLE_ORIG) {
					got_tuple = parse_ct_tuple(val, vlen, &key);
				} else if (type == CTA_COUNTERS_ORIG) {
					parse_ct_counters(val, vlen, &op, &ob);
				} else if (type == CTA_COUNTERS_REPLY) {
					parse_ct_counters(val, vlen, &rp, &rb);
				} else if (type == CTA_MARK && vlen == 4) {
					uint32_t m;
					memcpy(&m, val, 4);
					mark = ntohl(m);
				}
				off += NLA_ALIGN(nla->nla_len);
			}

			if (!got_tuple || (ob + rb) < 1024)
				continue;

			struct flow_entry *e = flow_lookup_or_create(&key, t_ms, true);
			if (e) {
				e->cur_mark = mark;
				evaluate_flow_window(nlfd, e, ob, rb, op, rp);
			}
		}
	}
}

static void gc_stale_flows(uint64_t t_ms)
{
	for (int i = 0; i < FLOW_BUCKETS; i++) {
		if (g_flows[i].in_use && (t_ms - g_flows[i].last_seen_ms) > 30000ULL) {
			g_flows[i].in_use = false;
		}
	}
}

static void write_status_json(void)
{
	int active = 0, n_rt = 0, n_int = 0, n_bulk = 0, n_proxy = 0;
	for (int i = 0; i < FLOW_BUCKETS; i++) {
		if (!g_flows[i].in_use)
			continue;
		active++;
		if (g_flows[i].is_proxy_like) n_proxy++;
		if (g_flows[i].cur_cls == CLS_REALTIME) n_rt++;
		else if (g_flows[i].cur_cls == CLS_INTERACTIVE) n_int++;
		else if (g_flows[i].cur_cls == CLS_BULK) n_bulk++;
	}

	char tmp_path[280];
	snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_status_path);
	FILE *fp = fopen(tmp_path, "w");
	if (!fp)
		return;

	fprintf(fp,
		"{\n"
		"  \"running\": true,\n"
		"  \"version\": \"v2\",\n"
		"  \"timestamp\": %lld,\n"
		"  \"lan_iface\": \"%s\",\n"
		"  \"window_sec\": %d,\n"
		"  \"bulk_mbps\": %.1f,\n"
		"  \"game_pkt_bytes\": %.0f,\n"
		"  \"active_flows\": %d,\n"
		"  \"proxy_flows\": %d,\n"
		"  \"classes\": {\"realtime\": %d, \"interactive\": %d, \"bulk\": %d},\n"
		"  \"ja3_parsed\": %llu,\n"
		"  \"ja3_matched\": %llu,\n"
		"  \"reclassified\": %llu,\n"
		"  \"marks_updated\": %llu,\n"
		"  \"recent\": [\n",
		(long long)time(NULL),
		g_lan_iface, g_window_sec, g_bulk_mbps, g_game_pkt_bytes,
		active, n_proxy, n_rt, n_int, n_bulk,
		(unsigned long long)g_total_ja3_parsed,
		(unsigned long long)g_total_ja3_matched,
		(unsigned long long)g_total_reclassified,
		(unsigned long long)g_total_marks_updated);

	for (int i = 0; i < g_event_count; i++) {
		int idx = (g_event_head - 1 - i + MAX_RECENT_EVENTS) % MAX_RECENT_EVENTS;
		const struct recent_event *ev = &g_events[idx];
		fprintf(fp,
			"    {\"ts\":%lld,\"src\":\"%s\",\"dport\":%u,\"ja3\":\"%s\","
			"\"label\":\"%s\",\"from\":\"%s\",\"to\":\"%s\","
			"\"mbps\":%.2f,\"avg_pkt\":%.0f}%s\n",
			(long long)ev->ts, ev->src_ip, ev->dport, ev->ja3,
			ev->label, ev->from_cls, ev->to_cls,
			ev->mbps, ev->avg_pkt,
			(i + 1 < g_event_count) ? "," : "");
	}
	fprintf(fp, "  ]\n}\n");
	fclose(fp);
	rename(tmp_path, g_status_path);
}

int main(int argc, char **argv)
{
	int opt;
	while ((opt = getopt(argc, argv, "i:w:b:g:r:s:")) != -1) {
		switch (opt) {
		case 'i': snprintf(g_lan_iface, sizeof(g_lan_iface), "%s", optarg); break;
		case 'w': g_window_sec = atoi(optarg); break;
		case 'b': g_bulk_mbps = atof(optarg); break;
		case 'g': g_game_pkt_bytes = atof(optarg); break;
		case 'r': snprintf(g_rules_path, sizeof(g_rules_path), "%s", optarg); break;
		case 's': snprintf(g_status_path, sizeof(g_status_path), "%s", optarg); break;
		default: break;
		}
	}

	signal(SIGTERM, handle_sig);
	signal(SIGINT, handle_sig);
	signal(SIGPIPE, SIG_IGN);

	mkdir("/var/run/ai-guard", 0755);
	load_ja3_rules();

	int pkt_fd = open_ja3_packet_socket(g_lan_iface);
	int ct_fd = open_ct_netlink();
	uint64_t last_ct_ms = 0;
	uint8_t pbuf[600];

	write_status_json();

	while (g_running) {
		struct pollfd pfd;
		pfd.fd = pkt_fd;
		pfd.events = POLLIN;
		pfd.revents = 0;

		if (pkt_fd >= 0) {
			int r = poll(&pfd, 1, 200);
			if (r > 0 && (pfd.revents & POLLIN)) {
				for (int burst = 0; burst < 64; burst++) {
					ssize_t n = recv(pkt_fd, pbuf, sizeof(pbuf), 0);
					if (n <= 0)
						break;
					process_packet(pbuf, n, now_ms());
				}
			}
		} else {
			usleep(200000);
		}

		uint64_t t = now_ms();
		if (t - last_ct_ms >= 1000ULL) {
			last_ct_ms = t;
			if (ct_fd < 0)
				ct_fd = open_ct_netlink();
			if (ct_fd >= 0) {
				poll_conntrack_family(ct_fd, AF_INET, t);
				poll_conntrack_family(ct_fd, AF_INET6, t);
			}
			gc_stale_flows(t);
			write_status_json();
		}
	}

	if (pkt_fd >= 0) close(pkt_fd);
	if (ct_fd >= 0) close(ct_fd);
	unlink(g_status_path);
	return 0;
}
