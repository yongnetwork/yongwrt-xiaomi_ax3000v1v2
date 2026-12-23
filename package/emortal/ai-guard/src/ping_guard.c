/* SPDX-License-Identifier: GPL-2.0-only
 * ping-guard: 1D Kalman Filter + Page's CUSUM Closed-Loop Latency Guard
 * Keeps full line rate (e.g. 70 MB/s) when uncongested and instantly throttles
 * Qualcomm NSS hardware SQM (nsstbl) / CAKE when bufferbloat spikes occur.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_TARGETS  4
#define HIST_LEN     24

struct qdisc_handle {
	bool found;
	char dev[IF_NAMESIZE];
	char kind[16];    /* nsstbl or cake */
	char parent[24];  /* root or parent X:Y */
	char handle[16];  /* e.g. 1: */
};

struct hist_point {
	double rtt_ms;
	double base_ms;
	double cusum;
	int dl_kbps;
};

static volatile sig_atomic_t g_running = 1;

/* Config tunables */
static char g_targets[MAX_TARGETS][64];
static int g_target_count = 0;
static char g_wan_iface[IF_NAMESIZE] = "";
static char g_status_path[256] = "/var/run/ai-guard/ping-guard.json";
static int g_interval_ms = 250;
static double g_k_slack = 4.0;      /* CUSUM drift allowance (ms) */
static double g_h_thresh = 15.0;    /* CUSUM congestion alarm threshold (ms) */
static int g_max_dl_kbps = 560000;  /* 560 Mbps = 70 MB/s */
static int g_min_dl_kbps = 120000;  /* 120 Mbps = 15 MB/s floor */
static int g_max_ul_kbps = 100000;  /* 100 Mbps */
static int g_min_ul_kbps = 25000;   /* 25 Mbps */
static bool g_control_sqm = true;

/* Kalman + CUSUM state */
static bool g_kf_init = false;
static double g_x_hat = 15.0;  /* Estimated unloaded baseline RTT (ms) */
static double g_P = 4.0;       /* Estimation covariance */
static double g_Q = 0.02;      /* Process noise */
static double g_R = 2.5;       /* Measurement noise */
static double g_cusum = 0.0;
static double g_last_rtt = 0.0;
static uint64_t g_probes_sent = 0;
static uint64_t g_probes_recv = 0;
static uint64_t g_congestion_events = 0;
static int g_clean_streak = 0;

/* Shaper state */
static int g_cur_dl_kbps = 560000;
static int g_cur_ul_kbps = 100000;
static double g_wan_rx_mbps = 0.0;
static double g_wan_tx_mbps = 0.0;
static char g_state[24] = "INIT";
static struct qdisc_handle g_egress_q;
static struct qdisc_handle g_ingress_q;

static struct hist_point g_hist[HIST_LEN];
static int g_hist_head = 0;
static int g_hist_count = 0;

static void handle_sig(int sig)
{
	(void)sig;
	g_running = 0;
}

static uint64_t now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000ULL);
}

static uint16_t icmp_cksum(const void *data, size_t len)
{
	const uint16_t *p = (const uint16_t *)data;
	uint32_t sum = 0;
	while (len > 1) {
		sum += *p++;
		len -= 2;
	}
	if (len == 1)
		sum += *(const uint8_t *)p;
	while (sum >> 16)
		sum = (sum & 0xffffU) + (sum >> 16);
	return (uint16_t)(~sum);
}

static void detect_wan_iface(void)
{
	if (g_wan_iface[0] != '\0')
		return;
	FILE *fp = fopen("/proc/net/route", "r");
	if (!fp) {
		snprintf(g_wan_iface, sizeof(g_wan_iface), "wan");
		return;
	}
	char line[256];
	if (fgets(line, sizeof(line), fp)) {
		while (fgets(line, sizeof(line), fp)) {
			char iface[IF_NAMESIZE];
			unsigned long dest = 1;
			if (sscanf(line, "%15s %lx", iface, &dest) == 2 && dest == 0) {
				snprintf(g_wan_iface, sizeof(g_wan_iface), "%s", iface);
				break;
			}
		}
	}
	fclose(fp);
	if (g_wan_iface[0] == '\0')
		snprintf(g_wan_iface, sizeof(g_wan_iface), "wan");
}

static bool read_netdev_bytes(const char *dev, uint64_t *rx, uint64_t *tx)
{
	char p1[128], p2[128];
	snprintf(p1, sizeof(p1), "/sys/class/net/%s/statistics/rx_bytes", dev);
	snprintf(p2, sizeof(p2), "/sys/class/net/%s/statistics/tx_bytes", dev);
	FILE *f1 = fopen(p1, "r");
	FILE *f2 = fopen(p2, "r");
	bool ok = false;
	if (f1 && f2) {
		unsigned long long r = 0, t = 0;
		if (fscanf(f1, "%llu", &r) == 1 && fscanf(f2, "%llu", &t) == 1) {
			*rx = r;
			*tx = t;
			ok = true;
		}
	}
	if (f1) fclose(f1);
	if (f2) fclose(f2);
	return ok;
}

static void scan_qdisc_on_dev(const char *dev, struct qdisc_handle *out)
{
	memset(out, 0, sizeof(*out));
	char cmd[128];
	snprintf(cmd, sizeof(cmd), "tc qdisc show dev %s 2>/dev/null", dev);
	FILE *fp = popen(cmd, "r");
	if (!fp)
		return;

	char line[256];
	while (fgets(line, sizeof(line), fp)) {
		char kind[16], handle[16], tok3[16], tok4[16];
		if (sscanf(line, "qdisc %15s %15s %15s %15s", kind, handle, tok3, tok4) >= 3) {
			if (strcmp(kind, "nsstbl") == 0 || strcmp(kind, "cake") == 0) {
				out->found = true;
				snprintf(out->dev, sizeof(out->dev), "%s", dev);
				snprintf(out->kind, sizeof(out->kind), "%s", kind);
				snprintf(out->handle, sizeof(out->handle), "%s", handle);
				if (strcmp(tok3, "root") == 0)
					snprintf(out->parent, sizeof(out->parent), "root");
				else if (strcmp(tok3, "parent") == 0)
					snprintf(out->parent, sizeof(out->parent), "parent %s", tok4);
				else
					snprintf(out->parent, sizeof(out->parent), "root");
				break;
			}
		}
	}
	pclose(fp);
}

static void discover_sqm_qdiscs(void)
{
	scan_qdisc_on_dev(g_wan_iface, &g_egress_q);

	/* Ingress shaper can be nssifb (NSS hardware IGS) or ifb4<wan> (standard SQM) */
	scan_qdisc_on_dev("nssifb", &g_ingress_q);
	if (!g_ingress_q.found) {
		char ifb[IF_NAMESIZE];
		snprintf(ifb, sizeof(ifb), "ifb4%.10s", g_wan_iface);
		scan_qdisc_on_dev(ifb, &g_ingress_q);
	}
}

static void apply_shaper_rate(const struct qdisc_handle *q, int kbps)
{
	if (!g_control_sqm || !q->found)
		return;
	char cmd[256];
	if (strcmp(q->kind, "nsstbl") == 0) {
		/* burst ~ 2ms of line rate, min 16KB, max 1MB */
		int burst = (kbps / 8) * 2;
		if (burst < 16384) burst = 16384;
		if (burst > 1048576) burst = 1048576;
		snprintf(cmd, sizeof(cmd),
			 "tc qdisc change dev %s %s handle %s nsstbl rate %dkbit burst %db >/dev/null 2>&1",
			 q->dev, q->parent, q->handle, kbps, burst);
	} else {
		snprintf(cmd, sizeof(cmd),
			 "tc qdisc change dev %s %s handle %s cake bandwidth %dkbit >/dev/null 2>&1",
			 q->dev, q->parent, q->handle, kbps);
	}
	int rc = system(cmd);
	(void)rc;
}

static double probe_min_rtt(int sock, uint16_t id, uint16_t seq)
{
	struct {
		struct icmphdr hdr;
		uint64_t ts_us;
		uint32_t magic;
	} pkt;

	uint64_t t_send = now_us();
	int sent = 0;

	for (int i = 0; i < g_target_count; i++) {
		struct sockaddr_in dst;
		memset(&dst, 0, sizeof(dst));
		dst.sin_family = AF_INET;
		if (inet_pton(AF_INET, g_targets[i], &dst.sin_addr) != 1)
			continue;

		memset(&pkt, 0, sizeof(pkt));
		pkt.hdr.type = ICMP_ECHO;
		pkt.hdr.code = 0;
		pkt.hdr.un.echo.id = htons(id);
		pkt.hdr.un.echo.sequence = htons((uint16_t)(seq + i));
		pkt.ts_us = t_send;
		pkt.magic = 0x41494755U; /* "AIGU" */
		pkt.hdr.checksum = icmp_cksum(&pkt, sizeof(pkt));

		if (sendto(sock, &pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst)) > 0) {
			sent++;
			g_probes_sent++;
		}
	}

	if (sent == 0)
		return -1.0;

	double min_rtt = -1.0;
	int got = 0;
	int wait_ms = g_interval_ms - 30;
	if (wait_ms < 80) wait_ms = 80;
	if (wait_ms > 220) wait_ms = 220;
	uint64_t deadline = now_us() + (uint64_t)wait_ms * 1000ULL;

	uint8_t rbuf[512];
	while (got < sent) {
		uint64_t t = now_us();
		if (t >= deadline)
			break;
		struct pollfd pfd = { .fd = sock, .events = POLLIN };
		int rem = (int)((deadline - t) / 1000ULL) + 1;
		int r = poll(&pfd, 1, rem);
		if (r <= 0)
			break;
		ssize_t n = recv(sock, rbuf, sizeof(rbuf), 0);
		if (n < 28)
			continue;
		const struct iphdr *iph = (const struct iphdr *)rbuf;
		size_t ihl = (size_t)iph->ihl * 4;
		if ((size_t)n < ihl + sizeof(pkt))
			continue;
		const struct icmphdr *ih = (const struct icmphdr *)(rbuf + ihl);
		if (ih->type != ICMP_ECHOREPLY || ntohs(ih->un.echo.id) != id)
			continue;
		uint16_t rseq = ntohs(ih->un.echo.sequence);
		if (rseq < seq || rseq >= (uint16_t)(seq + g_target_count))
			continue;

		uint64_t orig_ts = 0;
		memcpy(&orig_ts, rbuf + ihl + sizeof(struct icmphdr), sizeof(orig_ts));
		double rtt = (double)(now_us() - orig_ts) / 1000.0;
		if (rtt > 0.05 && rtt < 5000.0) {
			g_probes_recv++;
			got++;
			if (min_rtt < 0.0 || rtt < min_rtt)
				min_rtt = rtt;
		}
	}
	return min_rtt;
}

static void step_kalman_cusum(double rtt_ms)
{
	if (rtt_ms < 0.0) {
		/* Packet loss injects latency penalty into CUSUM */
		g_cusum += g_h_thresh * 0.6;
	} else {
		g_last_rtt = rtt_ms;
		if (!g_kf_init) {
			g_x_hat = rtt_ms;
			g_P = 2.0;
			g_kf_init = true;
		} else {
			/* 1D Kalman Predict */
			double P_pred = g_P + g_Q;
			double innov = rtt_ms - g_x_hat;

			/* Asymmetric measurement noise: freeze baseline upward drift during spikes */
			double R_eff = (innov > g_k_slack) ? (g_R * 25.0) : g_R;
			double K = P_pred / (P_pred + R_eff);
			g_x_hat = g_x_hat + K * innov;
			g_P = (1.0 - K) * P_pred;
			if (g_P < 0.05) g_P = 0.05;

			/* One-sided Page's CUSUM */
			double next_s = g_cusum + (rtt_ms - g_x_hat) - g_k_slack;
			g_cusum = (next_s > 0.0) ? next_s : 0.0;
			if (g_cusum > g_h_thresh * 4.0)
				g_cusum = g_h_thresh * 4.0;
		}
	}

	int prev_dl = g_cur_dl_kbps;
	int prev_ul = g_cur_ul_kbps;

	if (g_cusum >= g_h_thresh) {
		/* Congestion / Bufferbloat detected! Instantly clamp background downloads */
		g_congestion_events++;
		g_clean_streak = 0;

		double load_dl_kbps = g_wan_rx_mbps * 1000.0;
		int target_dl = (int)((double)g_cur_dl_kbps * 0.78);
		if (load_dl_kbps > (double)g_min_dl_kbps && load_dl_kbps < (double)g_cur_dl_kbps)
			target_dl = (int)(load_dl_kbps * 0.85);
		if (target_dl < g_min_dl_kbps)
			target_dl = g_min_dl_kbps;

		int target_ul = (int)((double)g_cur_ul_kbps * 0.82);
		if (target_ul < g_min_ul_kbps)
			target_ul = g_min_ul_kbps;

		g_cur_dl_kbps = target_dl;
		g_cur_ul_kbps = target_ul;
		/* Reset partial CUSUM after taking control action so we track fresh excess */
		g_cusum *= 0.4;
		snprintf(g_state, sizeof(g_state), "THROTTLING");
	} else if (g_cusum <= 0.5) {
		g_clean_streak++;
		if (g_cur_dl_kbps < g_max_dl_kbps || g_cur_ul_kbps < g_max_ul_kbps) {
			/* Smooth recovery back to full line rate (e.g. 70 MB/s) */
			if (g_clean_streak >= 6) {
				int step_dl = (g_max_dl_kbps - g_min_dl_kbps) / 14;
				if (step_dl < 8000) step_dl = 8000;
				g_cur_dl_kbps += step_dl;
				if (g_cur_dl_kbps > g_max_dl_kbps)
					g_cur_dl_kbps = g_max_dl_kbps;

				int step_ul = (g_max_ul_kbps - g_min_ul_kbps) / 14;
				if (step_ul < 2000) step_ul = 2000;
				g_cur_ul_kbps += step_ul;
				if (g_cur_ul_kbps > g_max_ul_kbps)
					g_cur_ul_kbps = g_max_ul_kbps;

				g_clean_streak = 0;
			}
			snprintf(g_state, sizeof(g_state), "RECOVERING");
		} else {
			snprintf(g_state, sizeof(g_state),
				 (g_wan_rx_mbps > 5.0 || g_wan_tx_mbps > 2.0) ? "FULL_SPEED" : "IDLE");
		}
	}

	if (g_cur_dl_kbps != prev_dl)
		apply_shaper_rate(&g_ingress_q, g_cur_dl_kbps);
	if (g_cur_ul_kbps != prev_ul)
		apply_shaper_rate(&g_egress_q, g_cur_ul_kbps);

	/* Push to rolling history */
	g_hist[g_hist_head].rtt_ms = g_last_rtt;
	g_hist[g_hist_head].base_ms = g_x_hat;
	g_hist[g_hist_head].cusum = g_cusum;
	g_hist[g_hist_head].dl_kbps = g_cur_dl_kbps;
	g_hist_head = (g_hist_head + 1) % HIST_LEN;
	if (g_hist_count < HIST_LEN)
		g_hist_count++;
}

static void write_status_json(void)
{
	char tmp_path[280];
	snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_status_path);
	FILE *fp = fopen(tmp_path, "w");
	if (!fp)
		return;

	fprintf(fp,
		"{\n"
		"  \"running\": true,\n"
		"  \"timestamp\": %lld,\n"
		"  \"wan_iface\": \"%s\",\n"
		"  \"state\": \"%s\",\n"
		"  \"rtt_ms\": %.2f,\n"
		"  \"kalman_base_ms\": %.2f,\n"
		"  \"cusum_ms\": %.2f,\n"
		"  \"cusum_thresh_ms\": %.1f,\n"
		"  \"k_slack_ms\": %.1f,\n"
		"  \"cur_dl_kbps\": %d,\n"
		"  \"cur_ul_kbps\": %d,\n"
		"  \"max_dl_kbps\": %d,\n"
		"  \"min_dl_kbps\": %d,\n"
		"  \"wan_rx_mbps\": %.2f,\n"
		"  \"wan_tx_mbps\": %.2f,\n"
		"  \"ingress_qdisc\": \"%s\",\n"
		"  \"egress_qdisc\": \"%s\",\n"
		"  \"sqm_linked\": %s,\n"
		"  \"probes_sent\": %llu,\n"
		"  \"probes_recv\": %llu,\n"
		"  \"congestion_events\": %llu,\n"
		"  \"history\": [\n",
		(long long)time(NULL),
		g_wan_iface, g_state,
		g_last_rtt, g_x_hat, g_cusum, g_h_thresh, g_k_slack,
		g_cur_dl_kbps, g_cur_ul_kbps, g_max_dl_kbps, g_min_dl_kbps,
		g_wan_rx_mbps, g_wan_tx_mbps,
		g_ingress_q.found ? g_ingress_q.kind : "monitor_only",
		g_egress_q.found ? g_egress_q.kind : "monitor_only",
		(g_ingress_q.found || g_egress_q.found) ? "true" : "false",
		(unsigned long long)g_probes_sent,
		(unsigned long long)g_probes_recv,
		(unsigned long long)g_congestion_events);

	for (int i = 0; i < g_hist_count; i++) {
		int idx = (g_hist_head - g_hist_count + i + HIST_LEN) % HIST_LEN;
		fprintf(fp, "    {\"rtt\":%.1f,\"base\":%.1f,\"cusum\":%.1f,\"dl\":%d}%s\n",
			g_hist[idx].rtt_ms, g_hist[idx].base_ms, g_hist[idx].cusum,
			g_hist[idx].dl_kbps, (i + 1 < g_hist_count) ? "," : "");
	}
	fprintf(fp, "  ]\n}\n");
	fclose(fp);
	rename(tmp_path, g_status_path);
}

static void parse_targets(const char *csv)
{
	g_target_count = 0;
	char buf[256];
	snprintf(buf, sizeof(buf), "%s", csv);
	char *save = NULL;
	char *tok = strtok_r(buf, ", ", &save);
	while (tok && g_target_count < MAX_TARGETS) {
		snprintf(g_targets[g_target_count++], 64, "%s", tok);
		tok = strtok_r(NULL, ", ", &save);
	}
}

int main(int argc, char **argv)
{
	parse_targets("1.1.1.1,8.8.8.8,9.9.9.9");

	int opt;
	while ((opt = getopt(argc, argv, "t:w:i:k:h:D:d:U:u:c:s:")) != -1) {
		switch (opt) {
		case 't': parse_targets(optarg); break;
		case 'w': snprintf(g_wan_iface, sizeof(g_wan_iface), "%s", optarg); break;
		case 'i': g_interval_ms = atoi(optarg); break;
		case 'k': g_k_slack = atof(optarg); break;
		case 'h': g_h_thresh = atof(optarg); break;
		case 'D': g_max_dl_kbps = atoi(optarg); break;
		case 'd': g_min_dl_kbps = atoi(optarg); break;
		case 'U': g_max_ul_kbps = atoi(optarg); break;
		case 'u': g_min_ul_kbps = atoi(optarg); break;
		case 'c': g_control_sqm = (atoi(optarg) != 0); break;
		case 's': snprintf(g_status_path, sizeof(g_status_path), "%s", optarg); break;
		default: break;
		}
	}

	if (g_interval_ms < 200) g_interval_ms = 200;
	if (g_min_dl_kbps > g_max_dl_kbps) g_min_dl_kbps = g_max_dl_kbps / 2;
	if (g_min_ul_kbps > g_max_ul_kbps) g_min_ul_kbps = g_max_ul_kbps / 2;
	g_cur_dl_kbps = g_max_dl_kbps;
	g_cur_ul_kbps = g_max_ul_kbps;

	signal(SIGTERM, handle_sig);
	signal(SIGINT, handle_sig);
	signal(SIGPIPE, SIG_IGN);

	mkdir("/var/run/ai-guard", 0755);
	detect_wan_iface();
	discover_sqm_qdiscs();

	int sock = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_ICMP);
	uint16_t id = (uint16_t)(getpid() & 0xffff);
	uint16_t seq = 1;

	uint64_t prev_rx = 0, prev_tx = 0, prev_stat_us = now_us();
	read_netdev_bytes(g_wan_iface, &prev_rx, &prev_tx);

	int ticks = 0;
	write_status_json();

	while (g_running) {
		uint64_t loop_start = now_us();

		if (ticks % 40 == 0) {
			detect_wan_iface();
			discover_sqm_qdiscs();
		}

		/* Compute instantaneous WAN throughput */
		uint64_t cur_rx = 0, cur_tx = 0, t_now = now_us();
		if (read_netdev_bytes(g_wan_iface, &cur_rx, &cur_tx)) {
			double dt = (double)(t_now - prev_stat_us) / 1000000.0;
			if (dt >= 0.1) {
				if (cur_rx >= prev_rx)
					g_wan_rx_mbps = ((double)(cur_rx - prev_rx) * 8.0) / (dt * 1000000.0);
				if (cur_tx >= prev_tx)
					g_wan_tx_mbps = ((double)(cur_tx - prev_tx) * 8.0) / (dt * 1000000.0);
				prev_rx = cur_rx;
				prev_tx = cur_tx;
				prev_stat_us = t_now;
			}
		}

		if (sock >= 0) {
			double rtt = probe_min_rtt(sock, id, seq);
			seq = (uint16_t)(seq + MAX_TARGETS);
			step_kalman_cusum(rtt);
		}

		if (ticks % 4 == 0)
			write_status_json();
		ticks++;

		uint64_t elapsed_us = now_us() - loop_start;
		uint64_t target_us = (uint64_t)g_interval_ms * 1000ULL;
		if (elapsed_us < target_us)
			usleep((useconds_t)(target_us - elapsed_us));
	}

	/* Restore full line rate on clean shutdown */
	apply_shaper_rate(&g_ingress_q, g_max_dl_kbps);
	apply_shaper_rate(&g_egress_q, g_max_ul_kbps);
	if (sock >= 0) close(sock);
	unlink(g_status_path);
	return 0;
}
