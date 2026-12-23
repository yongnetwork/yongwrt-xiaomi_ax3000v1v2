/* SPDX-License-Identifier: GPL-2.0-only
 * wifi-ai-guard v2: Spectral Overlap Matrix + Contextual Thompson Sampling
 * Zero-trial clean channel selection with strict US non-DFS compliance for RA80V2.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <net/if.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NUM_CONTEXTS    4   /* 0:LateNight 1:Morning 2:Afternoon 3:EveningPeak */
#define CH24_COUNT      11  /* Channels 1..11 */
/* Strictly US Legal Non-DFS 5 GHz Channels (UNII-1 + UNII-3/4 160 MHz block) */
#define CH5_COUNT       12
#define MAX_NEIGHBORS   128

static const int k_ch24[CH24_COUNT] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const int k_ch5[CH5_COUNT]   = { 36, 40, 44, 48, 149, 153, 157, 161, 165, 169, 173, 177 };

/* IEEE 802.11 2.4 GHz spectral mask overlap for |delta_ch| = 0..4 */
static const double k_overlap24[5] = { 1.00, 0.78, 0.55, 0.33, 0.11 };

struct neighbor_bss {
	int freq;
	int ch;
	int bw;         /* 20, 40, 80, 160 */
	int center_ch;
	double rssi_dbm;
};

struct beta_arm {
	double alpha;
	double beta;
};

struct radio_state {
	bool present;
	bool is_5g;
	char iface[IF_NAMESIZE];
	int cur_ch;
	int cur_freq;
	int cur_bw;
	double busy_pct;
	double retry_pct;
	int noise_dbm;
	int neighbor_count;

	int cand_count;
	const int *cands;
	double overlap_score[16];     /* Lower = cleaner */
	double prior_quality[16];     /* exp(-lambda * overlap) in (0,1] */
	double ts_mean[16];           /* Posterior mean in [0,1] */
	double combined_score[16];    /* Final decision score */
	struct beta_arm bandit[NUM_CONTEXTS][16];

	int best_ch;
	double best_score;
	double cur_score;
	time_t last_switch_ts;
	char last_action[96];
};

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_force_eval = 0;
static volatile sig_atomic_t g_force_apply = 0;

static struct radio_state g_r24;
static struct radio_state g_r5;

/* Tunables */
static char g_status_path[256] = "/var/run/ai-guard/wifi-ai-guard.json";
static char g_state_path[256]  = "/etc/ai-guard/wifi_bandit_state.dat";
static int g_eval_interval = 300;       /* 5 minutes */
static int g_switch_cooldown = 3600;    /* 1 hour */
static double g_min_gain = 0.18;        /* Require >=18% gain to switch */
static bool g_auto_switch = false;      /* Safe default: recommend unless enabled */
static int g_band_mode = 3;             /* 1=2.4G, 2=5G, 3=both */
static char g_reg_country[8] = "US";
static time_t g_last_persist_ts = 0;

static void detect_reg_country(void)
{
	FILE *fp = popen("iw reg get 2>/dev/null", "r");
	if (fp) {
		char line[128];
		while (fgets(line, sizeof(line), fp)) {
			char cc[8];
			if (sscanf(line, "country %2[A-Z]:", cc) == 1) {
				snprintf(g_reg_country, sizeof(g_reg_country), "%s", cc);
				pclose(fp);
				return;
			}
		}
		pclose(fp);
	}
	fp = popen("uci -q get wireless.radio1.country 2>/dev/null", "r");
	if (fp) {
		char cc[8];
		if (fscanf(fp, "%2[A-Z]", cc) == 1)
			snprintf(g_reg_country, sizeof(g_reg_country), "%s", cc);
		pclose(fp);
	}
}

static bool is_5g_chan_allowed(int ch, int cur_bw, const char *country)
{
	bool is_us = (strcmp(country, "US") == 0);
	if (cur_bw >= 160) {
		/* Hard-lock 160 MHz to prevent ever downgrading to 80 MHz */
		if (is_us)
			return (ch >= 149 && ch <= 177); /* US UNII-3/4 non-DFS 160 MHz block */
		return (ch >= 36 && ch <= 48);           /* Non-US (e.g. CN) 160 MHz block */
	}
	if (!is_us && ch > 165)
		return false; /* UNII-4 (169-177) is US-specific */
	return true;
}

static void handle_sig(int sig)
{
	if (sig == SIGUSR1)
		g_force_eval = 1;
	else if (sig == SIGUSR2) {
		g_force_eval = 1;
		g_force_apply = 1;
	} else
		g_running = 0;
}

static int current_context(void)
{
	time_t now = time(NULL);
	struct tm tm_now;
	localtime_r(&now, &tm_now);
	int h = tm_now.tm_hour;
	if (h < 7)  return 0; /* 深夜 00-06 */
	if (h < 12) return 1; /* 早间 07-11 */
	if (h < 18) return 2; /* 午后 12-17 */
	return 3;             /* 晚高峰 18-23 */
}

static const char *context_name(int ctx)
{
	switch (ctx) {
	case 0: return "深夜低谷 (00:00-06:59)";
	case 1: return "早间时段 (07:00-11:59)";
	case 2: return "午后时段 (12:00-17:59)";
	default: return "晚高峰 (18:00-23:59)";
	}
}

static int freq_to_ch(int freq)
{
	if (freq >= 2412 && freq <= 2472)
		return (freq - 2407) / 5;
	if (freq == 2484)
		return 14;
	if (freq >= 5180 && freq <= 5885)
		return (freq - 5000) / 5;
	return 0;
}

static int ch_to_freq(int ch)
{
	if (ch >= 1 && ch <= 13)
		return 2407 + ch * 5;
	if (ch >= 36 && ch <= 177)
		return 5000 + ch * 5;
	return 0;
}

/* Fast deterministic-quality PRNG + Marsaglia-Tsang Gamma for exact Beta Thompson Sampling */
static uint64_t g_rng_state = 0x9e3779b97f4a7c15ULL;

static double rand_uniform(void)
{
	uint64_t x = g_rng_state;
	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	g_rng_state = x;
	return ((double)((x * 0x2545F4914F6CDD1DULL) >> 11) + 0.5) * (1.0 / 9007199254740992.0);
}

static double rand_normal(void)
{
	double u1 = rand_uniform();
	double u2 = rand_uniform();
	return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

static double sample_gamma(double shape)
{
	if (shape < 1.0) {
		double u = rand_uniform();
		return sample_gamma(shape + 1.0) * pow(u, 1.0 / shape);
	}
	double d = shape - 1.0 / 3.0;
	double c = 1.0 / sqrt(9.0 * d);
	for (int iter = 0; iter < 64; iter++) {
		double x, v;
		do {
			x = rand_normal();
			v = 1.0 + c * x;
		} while (v <= 0.0);
		v = v * v * v;
		double u = rand_uniform();
		if (u < 1.0 - 0.0331 * (x * x) * (x * x))
			return d * v;
		if (log(u) < 0.5 * x * x + d * (1.0 - v + log(v)))
			return d * v;
	}
	return shape;
}

static double sample_beta(double a, double b)
{
	if (a < 0.1) a = 0.1;
	if (b < 0.1) b = 0.1;
	double x = sample_gamma(a);
	double y = sample_gamma(b);
	if (x + y <= 0.0)
		return 0.5;
	return x / (x + y);
}

static void init_radio(struct radio_state *r, bool is_5g)
{
	memset(r, 0, sizeof(*r));
	r->is_5g = is_5g;
	r->cand_count = is_5g ? CH5_COUNT : CH24_COUNT;
	r->cands = is_5g ? k_ch5 : k_ch24;
	r->noise_dbm = -95;
	snprintf(r->last_action, sizeof(r->last_action), "等待首次频谱评估");
	for (int c = 0; c < NUM_CONTEXTS; c++) {
		for (int i = 0; i < r->cand_count; i++) {
			r->bandit[c][i].alpha = 2.0;
			r->bandit[c][i].beta = 2.0;
		}
	}
}

static void load_bandit_state(void)
{
	FILE *fp = fopen(g_state_path, "r");
	if (!fp)
		return;
	char band[8];
	int ctx, idx;
	double a, b;
	while (fscanf(fp, "%7s %d %d %lf %lf", band, &ctx, &idx, &a, &b) == 5) {
		if (ctx < 0 || ctx >= NUM_CONTEXTS || idx < 0 || idx >= 16)
			continue;
		if (a < 0.2 || b < 0.2 || a > 500.0 || b > 500.0)
			continue;
		if (strcmp(band, "2g") == 0 && idx < CH24_COUNT) {
			g_r24.bandit[ctx][idx].alpha = a;
			g_r24.bandit[ctx][idx].beta = b;
		} else if (strcmp(band, "5g") == 0 && idx < CH5_COUNT) {
			g_r5.bandit[ctx][idx].alpha = a;
			g_r5.bandit[ctx][idx].beta = b;
		}
	}
	fclose(fp);
}

static void save_bandit_state(bool force)
{
	time_t now = time(NULL);
	if (!force && (now - g_last_persist_ts) < 1800)
		return;
	mkdir("/etc/ai-guard", 0755);
	char tmp[280];
	snprintf(tmp, sizeof(tmp), "%s.tmp", g_state_path);
	FILE *fp = fopen(tmp, "w");
	if (!fp)
		return;
	for (int c = 0; c < NUM_CONTEXTS; c++) {
		for (int i = 0; i < CH24_COUNT; i++)
			fprintf(fp, "2g %d %d %.4f %.4f\n", c, i, g_r24.bandit[c][i].alpha, g_r24.bandit[c][i].beta);
		for (int i = 0; i < CH5_COUNT; i++)
			fprintf(fp, "5g %d %d %.4f %.4f\n", c, i, g_r5.bandit[c][i].alpha, g_r5.bandit[c][i].beta);
	}
	fclose(fp);
	rename(tmp, g_state_path);
	g_last_persist_ts = now;
}

static void discover_radios(void)
{
	g_r24.present = false;
	g_r5.present = false;

	FILE *fp = popen("iw dev 2>/dev/null", "r");
	if (!fp)
		return;

	char line[256];
	char cur_if[IF_NAMESIZE] = "";
	bool is_ap = false;
	int ch = 0, freq = 0, bw = 20;

	while (fgets(line, sizeof(line), fp)) {
		char tok[IF_NAMESIZE];
		if (sscanf(line, " Interface %15s", tok) == 1) {
			if (cur_if[0] && is_ap && freq > 0) {
				struct radio_state *dst = (freq >= 5000) ? &g_r5 : &g_r24;
				if (!dst->present) {
					dst->present = true;
					snprintf(dst->iface, sizeof(dst->iface), "%s", cur_if);
					dst->cur_ch = ch;
					dst->cur_freq = freq;
					dst->cur_bw = bw;
				}
			}
			snprintf(cur_if, sizeof(cur_if), "%s", tok);
			is_ap = false;
			ch = freq = 0;
			bw = 20;
		} else if (strstr(line, "type AP")) {
			is_ap = true;
		} else if (strstr(line, "channel ")) {
			int c = 0, f = 0, w = 20;
			if (sscanf(line, " channel %d (%d MHz), width: %d MHz", &c, &f, &w) >= 2) {
				ch = c;
				freq = f;
				bw = w;
			}
		}
	}
	if (cur_if[0] && is_ap && freq > 0) {
		struct radio_state *dst = (freq >= 5000) ? &g_r5 : &g_r24;
		if (!dst->present) {
			dst->present = true;
			snprintf(dst->iface, sizeof(dst->iface), "%s", cur_if);
			dst->cur_ch = ch;
			dst->cur_freq = freq;
			dst->cur_bw = bw;
		}
	}
	pclose(fp);
}

static void collect_survey_and_stations(struct radio_state *r)
{
	char cmd[128];
	snprintf(cmd, sizeof(cmd), "iw dev %s survey dump 2>/dev/null", r->iface);
	FILE *fp = popen(cmd, "r");
	if (fp) {
		char line[256];
		bool in_use = false;
		unsigned long long active = 0, busy = 0;
		int noise = r->noise_dbm;
		while (fgets(line, sizeof(line), fp)) {
			if (strstr(line, "frequency:")) {
				in_use = (strstr(line, "[in use]") != NULL);
			} else if (in_use) {
				unsigned long long v = 0;
				int nval = 0;
				if (sscanf(line, " noise: %d dBm", &nval) == 1)
					noise = nval;
				else if (sscanf(line, " channel active time: %llu ms", &v) == 1)
					active = v;
				else if (sscanf(line, " channel busy time: %llu ms", &v) == 1)
					busy = v;
			}
		}
		pclose(fp);
		r->noise_dbm = noise;
		if (active > 0)
			r->busy_pct = (double)busy * 100.0 / (double)active;
	}

	snprintf(cmd, sizeof(cmd), "iw dev %s station dump 2>/dev/null", r->iface);
	fp = popen(cmd, "r");
	if (fp) {
		char line[256];
		unsigned long long tx_pkts = 0, tx_ret = 0;
		while (fgets(line, sizeof(line), fp)) {
			unsigned long long v = 0;
			if (sscanf(line, " tx packets: %llu", &v) == 1)
				tx_pkts += v;
			else if (sscanf(line, " tx retries: %llu", &v) == 1)
				tx_ret += v;
		}
		pclose(fp);
		r->retry_pct = (tx_pkts > 20) ? ((double)tx_ret * 100.0 / (double)tx_pkts) : 0.0;
	}
}

static int scan_neighbors(struct radio_state *r, struct neighbor_bss *out, int max_n)
{
	char cmd[160];
	/* Passive AP-force scan (zero active probe flood) with fallback to cached scan dump */
	snprintf(cmd, sizeof(cmd),
		 "(iw dev %s scan ap-force passive 2>/dev/null || iw dev %s scan dump 2>/dev/null)",
		 r->iface, r->iface);
	FILE *fp = popen(cmd, "r");
	if (!fp)
		return 0;

	int n = 0;
	struct neighbor_bss cur;
	memset(&cur, 0, sizeof(cur));
	cur.bw = 20;
	cur.rssi_dbm = -90.0;
	bool active = false;

	char line[256];
	while (fgets(line, sizeof(line), fp)) {
		if (strncmp(line, "BSS ", 4) == 0) {
			if (active && cur.ch > 0 && n < max_n) {
				bool match_band = r->is_5g ? (cur.freq >= 5000) : (cur.freq < 3000);
				if (match_band)
					out[n++] = cur;
			}
			memset(&cur, 0, sizeof(cur));
			cur.bw = 20;
			cur.rssi_dbm = -90.0;
			active = true;
		} else if (active) {
			double dval = 0.0;
			int ival = 0;
			if (sscanf(line, " freq: %lf", &dval) == 1) {
				cur.freq = (int)dval;
				cur.ch = freq_to_ch(cur.freq);
				cur.center_ch = cur.ch;
			} else if (sscanf(line, " signal: %lf dBm", &dval) == 1) {
				cur.rssi_dbm = dval;
			} else if (strstr(line, "channel width: 160 MHz") || strstr(line, "160 MHz")) {
				cur.bw = 160;
			} else if (strstr(line, "channel width: 80 MHz") || strstr(line, "80 MHz")) {
				if (cur.bw < 80) cur.bw = 80;
			} else if (strstr(line, "secondary channel offset: above") ||
				   strstr(line, "secondary channel offset: below")) {
				if (cur.bw < 40) cur.bw = 40;
			} else if (sscanf(line, " * center freq segment 1: %d", &ival) == 1 && ival > 0) {
				cur.center_ch = ival;
			}
		}
	}
	if (active && cur.ch > 0 && n < max_n) {
		bool match_band = r->is_5g ? (cur.freq >= 5000) : (cur.freq < 3000);
		if (match_band)
			out[n++] = cur;
	}
	pclose(fp);
	return n;
}

/* Spectral Overlap Matrix Kernel O(c_cand, c_bss, bw_bss) */
static double spectral_overlap_24g(int cand_ch, int cand_bw, const struct neighbor_bss *b)
{
	int dc = abs(cand_ch - b->ch);
	double ov = (dc < 5) ? k_overlap24[dc] : 0.0;
	if (b->bw >= 40) {
		/* Neighbor occupies an additional 20 MHz secondary channel (+/- 4 channels) */
		int sec = (b->ch <= 7) ? (b->ch + 4) : (b->ch - 4);
		int dc2 = abs(cand_ch - sec);
		if (dc2 < 5)
			ov += 0.65 * k_overlap24[dc2];
	}
	if (cand_bw >= 40) {
		int csec = (cand_ch <= 7) ? (cand_ch + 4) : (cand_ch - 4);
		int dc3 = abs(csec - b->ch);
		if (dc3 < 5)
			ov += 0.55 * k_overlap24[dc3];
	}
	return ov;
}

static double spectral_overlap_5g(int cand_ch, int cand_bw, const struct neighbor_bss *b)
{
	/* Compute 20 MHz channel span [lo, hi] for candidate and neighbor */
	int cand_half = (cand_bw >= 160) ? 14 : (cand_bw >= 80 ? 6 : (cand_bw >= 40 ? 2 : 0));
	int cand_center = cand_ch;
	if (cand_bw >= 160 && cand_ch >= 149 && cand_ch <= 177)
		cand_center = 163;
	else if (cand_bw >= 80) {
		if (cand_ch <= 48) cand_center = 42;
		else if (cand_ch <= 161) cand_center = 155;
		else cand_center = 171;
	}
	int c_lo = cand_center - cand_half;
	int c_hi = cand_center + cand_half;

	int b_half = (b->bw >= 160) ? 14 : (b->bw >= 80 ? 6 : (b->bw >= 40 ? 2 : 0));
	int b_lo = b->center_ch - b_half;
	int b_hi = b->center_ch + b_half;

	int ov_lo = (c_lo > b_lo) ? c_lo : b_lo;
	int ov_hi = (c_hi < b_hi) ? c_hi : b_hi;
	if (ov_lo > ov_hi)
		return 0.0;

	double span_ov = (double)(ov_hi - ov_lo + 4);
	double span_cand = (double)(c_hi - c_lo + 4);
	double frac = span_ov / span_cand;
	/* Primary channel co-channel collision carries extra penalty */
	if (cand_ch == b->ch)
		frac += 0.5;
	return frac;
}

static void apply_csa_switch(struct radio_state *r, int target_ch)
{
	int freq = ch_to_freq(target_ch);
	if (freq <= 0)
		return;

	char cmd[320];
	if (r->is_5g) {
		if (!is_5g_chan_allowed(target_ch, r->cur_bw, g_reg_country)) {
			snprintf(r->last_action, sizeof(r->last_action),
				 "已拦截信道 %d（%s %dMHz 硬约束保护）",
				 target_ch, g_reg_country, r->cur_bw);
			return;
		}
		int bw = r->cur_bw;
		int cf1 = freq;
		if (bw >= 160) {
			/* Strictly preserve 160 MHz: US 149-177 -> 5815 MHz (0s DFS); non-US 36-48 -> 5250 MHz */
			cf1 = (target_ch >= 149) ? 5815 : 5250;
		} else if (bw >= 80) {
			if (target_ch <= 48) cf1 = 5210;
			else if (target_ch <= 161) cf1 = 5775;
			else cf1 = 5855;
		}
		snprintf(cmd, sizeof(cmd),
			 "ubus call hostapd.%s switch_chan '{\"freq\":%d,\"bcn_count\":5,"
			 "\"bandwidth\":%d,\"center_freq1\":%d,\"ht\":true,\"vht\":true,\"he\":true}' >/dev/null 2>&1",
			 r->iface, freq, bw, cf1);
	} else {
		int bw = (r->cur_bw >= 40) ? 40 : 20;
		int sec_off = (bw == 40) ? ((target_ch <= 7) ? 1 : -1) : 0;
		snprintf(cmd, sizeof(cmd),
			 "ubus call hostapd.%s switch_chan '{\"freq\":%d,\"bcn_count\":5,"
			 "\"bandwidth\":%d,\"sec_channel_offset\":%d,\"ht\":true,\"he\":true}' >/dev/null 2>&1",
			 r->iface, freq, bw, sec_off);
	}

	int rc = system(cmd);
	if (rc == 0) {
		r->last_switch_ts = time(NULL);
		snprintf(r->last_action, sizeof(r->last_action),
			 "已通过 CSA 无感切换至信道 %d", target_ch);
	} else {
		snprintf(r->last_action, sizeof(r->last_action),
			 "推荐信道 %d (CSA 未执行，可手动应用)", target_ch);
	}
}

static void evaluate_radio(struct radio_state *r, int ctx, bool allow_apply)
{
	if (!r->present)
		return;

	collect_survey_and_stations(r);

	struct neighbor_bss bss[MAX_NEIGHBORS];
	int nb = scan_neighbors(r, bss, MAX_NEIGHBORS);
	r->neighbor_count = nb;

	/* 1. Compute Spectral Overlap Matrix Interference Score I(c) */
	for (int i = 0; i < r->cand_count; i++) {
		int c = r->cands[i];
		double interference = 0.0;
		for (int j = 0; j < nb; j++) {
			double ov = r->is_5g ?
				spectral_overlap_5g(c, r->cur_bw, &bss[j]) :
				spectral_overlap_24g(c, r->cur_bw, &bss[j]);
			if (ov <= 0.0)
				continue;
			/* Linear power weight normalized around -70 dBm */
			double w_rssi = pow(10.0, (bss[j].rssi_dbm + 85.0) / 20.0);
			if (w_rssi > 10.0) w_rssi = 10.0;
			interference += ov * w_rssi;
		}
		/* Slight preference on 2.4G for non-overlapping 1/6/11 when interference ties */
		if (!r->is_5g && c != 1 && c != 6 && c != 11)
			interference += 0.15;

		r->overlap_score[i] = interference;
		r->prior_quality[i] = exp(-0.35 * interference);
	}

	/* 2. Online Contextual Beta Posterior Update on active channel */
	int cur_idx = -1;
	for (int i = 0; i < r->cand_count; i++) {
		if (r->cands[i] == r->cur_ch) {
			cur_idx = i;
			break;
		}
	}

	if (cur_idx >= 0) {
		/* Reward in [0,1]: combines hardware channel idle ratio + TX success ratio */
		double idle_q = 1.0 - (r->busy_pct / 100.0);
		double tx_q   = 1.0 - fmin(1.0, r->retry_pct / 45.0);
		if (idle_q < 0.0) idle_q = 0.0;
		if (idle_q > 1.0) idle_q = 1.0;
		double reward = 0.65 * idle_q + 0.35 * tx_q;

		struct beta_arm *arm = &r->bandit[ctx][cur_idx];
		const double gamma = 0.96;
		arm->alpha = gamma * arm->alpha + reward;
		arm->beta  = gamma * arm->beta  + (1.0 - reward);
		if (arm->alpha < 1.0) arm->alpha = 1.0;
		if (arm->beta < 1.0)  arm->beta = 1.0;
	}

	/* 3. Contextual Thompson Sampling modulated by Spectral Overlap Prior (zero-trial!) */
	int best_i = -1;
	double best_s = -1.0;

	for (int i = 0; i < r->cand_count; i++) {
		/* Combine learned contextual Beta posterior with live overlap prior */
		double a_eff = r->bandit[ctx][i].alpha + 3.0 * r->prior_quality[i];
		double b_eff = r->bandit[ctx][i].beta  + 3.0 * (1.0 - r->prior_quality[i]);
		r->ts_mean[i] = a_eff / (a_eff + b_eff);

		double theta = sample_beta(a_eff, b_eff);
		/* Blend 55% live spectral-overlap physics + 45% contextual Thompson sample */
		double score = 0.55 * r->prior_quality[i] + 0.45 * theta;
		r->combined_score[i] = score;

		/* Enforce strict 160 MHz / regional channel hard-lock on 5 GHz */
		if (r->is_5g && !is_5g_chan_allowed(r->cands[i], r->cur_bw, g_reg_country))
			continue;

		if (score > best_s) {
			best_s = score;
			best_i = i;
		}
	}
	if (best_i < 0)
		best_i = (cur_idx >= 0) ? cur_idx : 0;

	r->best_ch = r->cands[best_i];
	r->best_score = r->combined_score[best_i];
	r->cur_score = (cur_idx >= 0) ? r->combined_score[cur_idx] : r->best_score;

	time_t now = time(NULL);
	double gain = r->best_score - r->cur_score;
	bool cooled = (now - r->last_switch_ts) >= g_switch_cooldown;

	if (r->best_ch == r->cur_ch) {
		snprintf(r->last_action, sizeof(r->last_action),
			 "当前信道 %d 已是本时段最净信道", r->cur_ch);
	} else if (allow_apply && (g_force_apply || (gain >= g_min_gain && cooled))) {
		apply_csa_switch(r, r->best_ch);
		save_bandit_state(true);
	} else if (!allow_apply) {
		snprintf(r->last_action, sizeof(r->last_action),
			 "建议切换至信道 %d (净度提升 +%.0f%%，自动切换未开启)",
			 r->best_ch, gain * 100.0);
	} else {
		snprintf(r->last_action, sizeof(r->last_action),
			 "保持信道 %d (候选 %d 提升 +%.0f%%，冷却/防抖保护中)",
			 r->cur_ch, r->best_ch, gain * 100.0);
	}
}

static void write_radio_json(FILE *fp, const char *name, const struct radio_state *r, bool comma)
{
	fprintf(fp,
		"  \"%s\": {\n"
		"    \"present\": %s,\n"
		"    \"iface\": \"%s\",\n"
		"    \"cur_ch\": %d,\n"
		"    \"cur_bw\": %d,\n"
		"    \"busy_pct\": %.1f,\n"
		"    \"retry_pct\": %.1f,\n"
		"    \"noise_dbm\": %d,\n"
		"    \"neighbors\": %d,\n"
		"    \"best_ch\": %d,\n"
		"    \"cur_score\": %.3f,\n"
		"    \"best_score\": %.3f,\n"
		"    \"last_switch_ts\": %lld,\n"
		"    \"last_action\": \"%s\",\n"
		"    \"channels\": [\n",
		name, r->present ? "true" : "false", r->iface,
		r->cur_ch, r->cur_bw, r->busy_pct, r->retry_pct, r->noise_dbm,
		r->neighbor_count, r->best_ch, r->cur_score, r->best_score,
		(long long)r->last_switch_ts, r->last_action);

	for (int i = 0; i < r->cand_count; i++) {
		fprintf(fp,
			"      {\"ch\":%d,\"overlap\":%.2f,\"prior\":%.3f,\"ts_mean\":%.3f,\"score\":%.3f}%s\n",
			r->cands[i], r->overlap_score[i], r->prior_quality[i],
			r->ts_mean[i], r->combined_score[i],
			(i + 1 < r->cand_count) ? "," : "");
	}
	fprintf(fp, "    ]\n  }%s\n", comma ? "," : "");
}

static void write_status_json(int ctx)
{
	char tmp[280];
	snprintf(tmp, sizeof(tmp), "%s.tmp", g_status_path);
	FILE *fp = fopen(tmp, "w");
	if (!fp)
		return;

	fprintf(fp,
		"{\n"
		"  \"running\": true,\n"
		"  \"version\": \"v2\",\n"
		"  \"timestamp\": %lld,\n"
		"  \"context_id\": %d,\n"
		"  \"context_name\": \"%s\",\n"
		"  \"reg_country\": \"%s\",\n"
		"  \"auto_switch\": %s,\n"
		"  \"eval_interval\": %d,\n"
		"  \"cooldown\": %d,\n",
		(long long)time(NULL), ctx, context_name(ctx), g_reg_country,
		g_auto_switch ? "true" : "false",
		g_eval_interval, g_switch_cooldown);

	write_radio_json(fp, "radio2g", &g_r24, true);
	write_radio_json(fp, "radio5g", &g_r5, false);
	fprintf(fp, "}\n");
	fclose(fp);
	rename(tmp, g_status_path);
}

int main(int argc, char **argv)
{
	int opt;
	while ((opt = getopt(argc, argv, "i:c:g:a:b:s:p:")) != -1) {
		switch (opt) {
		case 'i': g_eval_interval = atoi(optarg); break;
		case 'c': g_switch_cooldown = atoi(optarg); break;
		case 'g': g_min_gain = atof(optarg); break;
		case 'a': g_auto_switch = (atoi(optarg) != 0); break;
		case 'b': g_band_mode = atoi(optarg); break;
		case 's': snprintf(g_status_path, sizeof(g_status_path), "%s", optarg); break;
		case 'p': snprintf(g_state_path, sizeof(g_state_path), "%s", optarg); break;
		default: break;
		}
	}

	if (g_eval_interval < 30) g_eval_interval = 30;
	if (g_switch_cooldown < 60) g_switch_cooldown = 60;

	g_rng_state ^= (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 16);

	signal(SIGTERM, handle_sig);
	signal(SIGINT, handle_sig);
	signal(SIGUSR1, handle_sig);
	signal(SIGUSR2, handle_sig);
	signal(SIGPIPE, SIG_IGN);

	mkdir("/var/run/ai-guard", 0755);
	init_radio(&g_r24, false);
	init_radio(&g_r5, true);
	load_bandit_state();

	time_t last_eval = 0;

	while (g_running) {
		time_t now = time(NULL);
		if (last_eval == 0 || (now - last_eval) >= g_eval_interval || g_force_eval) {
			bool apply_now = g_auto_switch || (g_force_apply != 0);
			g_force_eval = 0;
			int ctx = current_context();

			detect_reg_country();
			discover_radios();
			if (g_band_mode & 1)
				evaluate_radio(&g_r24, ctx, apply_now);
			if (g_band_mode & 2)
				evaluate_radio(&g_r5, ctx, apply_now);

			g_force_apply = 0;
			write_status_json(ctx);
			save_bandit_state(false);
			last_eval = now;
		}
		sleep(1);
	}

	save_bandit_state(true);
	unlink(g_status_path);
	return 0;
}
