'use strict';
'require view';
'require form';
'require rpc';
'require poll';
'require ui';
'require uci';

var callAiGuardStatus = rpc.declare({
	object: 'ai_guard',
	method: 'status',
	expect: {}
});

var callTriggerWifi = rpc.declare({
	object: 'ai_guard',
	method: 'trigger_wifi',
	params: [ 'apply' ],
	expect: {}
});

function badge(running, labelOn, labelOff) {
	return E('span', {
		'style': 'display:inline-block;padding:2px 8px;border-radius:10px;font-size:12px;font-weight:600;' +
			(running
				? 'background:#e6f4ea;color:#137333;border:1px solid #a8dab5;'
				: 'background:#f1f3f4;color:#5f6368;border:1px solid #dadce0;')
	}, running ? (labelOn || '运行中') : (labelOff || '已关闭'));
}

function stateBadge(state) {
	var map = {
		'IDLE':       ['空闲待命', '#e8f0fe', '#1967d2'],
		'FULL_SPEED': ['满速放行', '#e6f4ea', '#137333'],
		'THROTTLING': ['拥塞压制中', '#fce8e6', '#c5221f'],
		'RECOVERING': ['平滑回升中', '#fef7e0', '#b06000']
	};
	var cfg = map[state] || [state || '初始化', '#f1f3f4', '#5f6368'];
	return E('span', {
		'style': 'display:inline-block;padding:2px 8px;border-radius:10px;font-size:12px;font-weight:600;' +
			'background:' + cfg[1] + ';color:' + cfg[2] + ';'
	}, cfg[0]);
}

function fmtMBs(kbps) {
	if (!kbps || kbps <= 0) return '0.0 MB/s';
	return (kbps / 8000.0).toFixed(1) + ' MB/s';
}

function renderStatusGrid(data) {
	var ml = (data && data.ml_qosd) || {};
	var pg = (data && data.ping_guard) || {};
	var wf = (data && data.wifi_ai_guard) || {};

	var cardStyle = 'flex:1 1 280px;border:1px solid #d9dee3;border-radius:8px;padding:12px 14px;background:#fff;box-shadow:0 1px 2px rgba(0,0,0,0.04);';
	var rowStyle = 'display:flex;justify-content:space-between;margin:5px 0;font-size:13px;';
	var mutedStyle = 'color:#5f6368;';

	/* Card 1: ml-qosd v2 */
	var cls = ml.classes || {};
	var c1 = E('div', { 'style': cardStyle }, [
		E('div', { 'style': 'display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;' }, [
			E('strong', { 'style': 'font-size:14px;' }, '1. ml-qosd v2（JA3 + 动态重分类）'),
			badge(ml.running)
		]),
		ml.running ? E('div', {}, [
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '跟踪活跃流 / 疑似代理流'), E('span', {}, String(ml.active_flows || 0) + ' / ' + String(ml.proxy_flows || 0)) ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, 'JA3 解析 / 规则命中'), E('span', {}, String(ml.ja3_parsed || 0) + ' / ' + String(ml.ja3_matched || 0)) ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '滑动窗口动态重分类'), E('strong', { 'style': 'color:#1967d2;' }, String(ml.reclassified || 0) + ' 次') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '队列分布 (EF/AF41/CS1)'), E('span', {}, String(cls.realtime || 0) + ' / ' + String(cls.interactive || 0) + ' / ' + String(cls.bulk || 0)) ])
		]) : E('div', { 'style': 'font-size:12px;color:#5f6368;padding:8px 0;' }, '未启动。在下方打开「JA3 指纹 + 滑动窗口动态重分类」开关并保存应用即可启用。')
	]);

	/* Card 2: ping-guard */
	var c2 = E('div', { 'style': cardStyle }, [
		E('div', { 'style': 'display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;' }, [
			E('strong', { 'style': 'font-size:14px;' }, '2. ping-guard（卡尔曼 + CUSUM）'),
			pg.running ? stateBadge(pg.state) : badge(false)
		]),
		pg.running ? E('div', {}, [
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '当前 RTT / 卡尔曼基线'), E('span', {}, (pg.rtt_ms || 0).toFixed(1) + ' ms / ' + (pg.kalman_base_ms || 0).toFixed(1) + ' ms') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, 'CUSUM 累积 / 触发阈值'), E('span', {}, (pg.cusum_ms || 0).toFixed(1) + ' / ' + (pg.cusum_thresh_ms || 15).toFixed(0) + ' ms') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '当前下行限速上限'), E('strong', { 'style': 'color:#137333;' }, fmtMBs(pg.cur_dl_kbps) + ' (' + Math.round((pg.cur_dl_kbps || 0) / 1000) + ' Mbps)') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, 'SQM 联动 / 压制触发'), E('span', {}, (pg.sqm_linked ? (pg.ingress_qdisc + '/' + pg.egress_qdisc) : '仅监测(未开SQM)') + ' · ' + String(pg.congestion_events || 0) + ' 次') ])
		]) : E('div', { 'style': 'font-size:12px;color:#5f6368;padding:8px 0;' }, '未启动。在下方打开「卡尔曼滤波 + CUSUM 延迟闭环护航」开关并保存应用即可启用。')
	]);

	/* Card 3: wifi-ai-guard v2 */
	var r2 = wf.radio2g || {};
	var r5 = wf.radio5g || {};
	var c3 = E('div', { 'style': cardStyle }, [
		E('div', { 'style': 'display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;' }, [
			E('strong', { 'style': 'font-size:14px;' }, '3. wifi-ai-guard v2（频谱矩阵 + 汤普森）'),
			badge(wf.running)
		]),
		wf.running ? E('div', {}, [
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '当前时段上下文'), E('strong', { 'style': 'color:#7b1fa2;' }, wf.context_name || '-') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '2.4G 当前/优选 (繁忙)'), E('span', {}, r2.present ? ('CH ' + r2.cur_ch + ' → CH ' + r2.best_ch + ' (' + (r2.busy_pct || 0).toFixed(0) + '%)') : '未就绪') ]),
			E('div', { 'style': rowStyle }, [ E('span', { 'style': mutedStyle }, '5G 当前/优选 (繁忙)'), E('span', {}, r5.present ? ('CH ' + r5.cur_ch + ' → CH ' + r5.best_ch + ' (' + (r5.busy_pct || 0).toFixed(0) + '%)') : '未就绪') ]),
			E('div', { 'style': 'font-size:12px;color:#3c4043;margin-top:6px;line-height:1.4;' },
				(r5.present && r5.last_action ? ('5G：' + r5.last_action) : '') +
				(r2.present && r2.last_action ? (' ｜ 2.4G：' + r2.last_action) : ''))
		]) : E('div', { 'style': 'font-size:12px;color:#5f6368;padding:8px 0;' }, '未启动。在下方打开「频谱重叠矩阵 + 上下文汤普森采样」开关并保存应用即可启用。')
	]);

	return E('div', { 'style': 'display:flex;flex-wrap:wrap;gap:12px;margin:10px 0 18px 0;' }, [ c1, c2, c3 ]);
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('ai_guard'),
			callAiGuardStatus().catch(function() { return {}; })
		]);
	},

	render: function(results) {
		var statusData = results[1] || {};
		var statusContainer = E('div', { 'id': 'ai-guard-status-grid' }, [ renderStatusGrid(statusData) ]);

		poll.add(L.bind(function() {
			return callAiGuardStatus().then(function(res) {
				var el = document.getElementById('ai-guard-status-grid');
				if (el) {
					el.innerHTML = '';
					el.appendChild(renderStatusGrid(res || {}));
				}
			}).catch(function() {});
		}, this), 3);

		var m = new form.Map('ai_guard', 'AI 智能护航中心（RA80V2 NSS 专用版）',
			'三大轻量级原生 C 语言智能引擎独立运行、独立开关控制，专为高通 IPQ5018 + QCN6122（NSS 12.5 硬件加速 + 256 MiB 内存）深度适配，零 Python 依赖，不破坏高通有线/无线硬件转发。');

		/* =========================================================
		 * Module 1: ml-qosd v2 (JA3 + Sliding-Window Reclassification)
		 * ========================================================= */
		var s1 = m.section(form.NamedSection, 'ml_qosd', 'ml_qosd',
			'模块一：JA3 指纹 + 滑动窗口动态重分类（ml-qosd v2）',
			'【解决痛点】解决加密代理 / 长连接中途变身大流量下载或游戏时的误判问题。首包阶段在慢路径提取 TLS ClientHello 的标准 JA3 MD5 指纹识别客户端类型；进入高通 NSS 硬件转发后，持续通过 conntrack 硬件同步计数器按滑动时间窗口统计速率、平均包长与方向不对称度：当浏览器/加密隧道突发满速下载时立即动态降级为 CS1（低优先级），回落为小包交互或游戏流量时自动回升至 EF/AF41，并由 NSS 硬件队列直接调度，全程不打断 NSS 硬件加速。');

		var o = s1.option(form.Flag, 'enabled', '启用 ml-qosd v2 独立开关',
			'解决加密代理/长连接变身下载或游戏的误判。开启后自动启用 conntrack 流量计数并加载轻量 DSCP 映射表；关闭后立即停止进程并清空规则。');
		o.rmempty = false;

		o = s1.option(form.Value, 'lan_iface', '监听局域网桥接接口',
			'默认 br-lan，仅通过 BPF 过滤抓首包 TLS ClientHello，不抓取已进入 NSS 硬件转发的大流量包。');
		o.default = 'br-lan';
		o.depends('enabled', '1');

		o = s1.option(form.Value, 'window_sec', '滑动窗口时长（秒）',
			'用于动态重分类的统计时间窗口（范围 3–16 秒，默认 8 秒）。越小响应越快，越大抗抖动越稳。');
		o.datatype = 'range(3,16)';
		o.default = '8';
		o.depends('enabled', '1');

		o = s1.option(form.Value, 'bulk_mbps', '大流量降级阈值（Mbps）',
			'单条连接（含加密代理长连接）滑动窗口均值超过此速率且包长较大时，动态重分类为 Bulk (CS1)。默认 12 Mbps。');
		o.datatype = 'ufloat';
		o.default = '12';
		o.depends('enabled', '1');

		o = s1.option(form.Value, 'game_pkt_bytes', '小包实时流包长上限（Bytes）',
			'平均包长低于此值且低速率稳定双向通信的流优先识别为 Realtime (EF)。默认 380 Bytes。');
		o.datatype = 'range(120,800)';
		o.default = '380';
		o.depends('enabled', '1');

		/* =========================================================
		 * Module 2: ping-guard (Kalman Filter + CUSUM Latency Guard)
		 * ========================================================= */
		var s2 = m.section(form.NamedSection, 'ping_guard', 'ping_guard',
			'模块二：卡尔曼滤波 + CUSUM 延迟闭环护航（ping-guard）',
			'【功能说明】平时宽带全速放行（例如跑满 70 MB/s），一旦网络堵车跳 Ping 瞬间压住后台下载。引擎以高频低负载向多个公网参考节点发 ICMP 探测，先经 1D 卡尔曼滤波去除单次抖动并精准锁定空载基准延迟（拥塞尖峰自动冻结基线上漂），再通过单边 Page CUSUM 累积和突变检测在数百毫秒内捕获 Bufferbloat 队列堆积，立即动态下调高通 NSS 硬件 SQM（nsstbl）带宽上限压住下载；延迟恢复平稳后平滑抬升回满速。');

		o = s2.option(form.Flag, 'enabled', '启用 ping-guard 独立开关',
			'平时跑满 70 MB/s，堵车跳 Ping 瞬间压住后台下载。开启后实时卡尔曼滤波+CUSUM 延迟护航；关闭时自动恢复最大满速带宽。');
		o.rmempty = false;

		o = s2.option(form.Flag, 'control_sqm', '联动 NSS 硬件 SQM 动态调速',
			'开启后检测到跳 Ping 自动调用 tc 调整 nsstbl/cake 实时速率；关闭则仅做延迟与拥塞监测不修改限速。');
		o.default = '1';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'targets', '多目标延迟探测节点',
			'逗号分隔的公网 IP（默认 1.1.1.1,8.8.8.8,9.9.9.9），每轮取最小健康 RTT，防止单一节点波动误触发。');
		o.default = '1.1.1.1,8.8.8.8,9.9.9.9';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'max_dl_kbps', '满速下行上限（kbps）',
			'无拥塞时放行的最大下载带宽。默认 560000 kbps（约 70 MB/s），请按你的宽带峰值微调。');
		o.datatype = 'range(10000,2000000)';
		o.default = '560000';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'min_dl_kbps', '拥塞保底下行带宽（kbps）',
			'跳 Ping 压制时允许下探的最低下载带宽（默认 120000 kbps ≈ 15 MB/s），避免压得过死。');
		o.datatype = 'range(5000,1000000)';
		o.default = '120000';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'max_ul_kbps', '满速上行上限（kbps）',
			'无拥塞时放行的最大上传带宽（默认 100000 kbps）。');
		o.datatype = 'range(2000,1000000)';
		o.default = '100000';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'min_ul_kbps', '拥塞保底上行带宽（kbps）',
			'跳 Ping 压制时允许下探的最低上传带宽（默认 25000 kbps）。');
		o.datatype = 'range(1000,500000)';
		o.default = '25000';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'h_thresh', 'CUSUM 拥塞触发阈值（ms）',
			'累计超额延迟达到此值立即压制后台下载（默认 15 ms，越低越敏感，电竞玩家可设为 10–12 ms）。');
		o.datatype = 'range(5,100)';
		o.default = '15';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'k_slack', 'CUSUM 容忍抖动裕度（ms）',
			'忽略小于此值的正常网络微抖动（默认 4 ms）。');
		o.datatype = 'range(1,30)';
		o.default = '4';
		o.depends('enabled', '1');

		o = s2.option(form.Value, 'interval_ms', '探测间隔（毫秒）',
			'默认 250 ms（每秒 4 次，CPU 占用极低）。');
		o.datatype = 'range(200,2000)';
		o.default = '250';
		o.depends('enabled', '1');

		/* =========================================================
		 * Module 3: wifi-ai-guard v2 (Spectral Overlap + Contextual TS)
		 * ========================================================= */
		var s3 = m.section(form.NamedSection, 'wifi_ai_guard', 'wifi_ai_guard',
			'模块三：频谱重叠矩阵 + 上下文汤普森采样（wifi-ai-guard v2）',
			'【功能说明】解决晚高峰邻居家 Wi-Fi 扎堆干扰，无需逐个信道试错直接选中最干净信道。通过被动扫描邻居 AP 的信道、频宽（20/40/80/160 MHz）与信号强度构建真实 IEEE 802.11 频谱重叠干扰矩阵作为先验，再按「深夜 / 早间 / 午后 / 晚高峰」四个时段上下文运行 Beta-Bernoulli 汤普森采样并结合硬件繁忙度与重传率持续学习；当检测到 5 GHz 开启 160 MHz 且国家码为 US 时，硬锁定仅在 {149, 153, 157, 161, 165, 169, 173, 177} 内优选主信道，绝不跳去 36–48、绝不掉回 80 MHz，且 0 秒 DFS 雷达等待。');

		o = s3.option(form.Flag, 'enabled', '启用 wifi-ai-guard v2 独立开关',
			'解决晚高峰 Wi-Fi 干扰，不用试错直接选最净信道。开启后持续构建频谱重叠矩阵并按时段上下文汤普森采样。');
		o.rmempty = false;

		o = s3.option(form.Flag, 'auto_switch', '允许自动 CSA 无感切换信道',
			'安全子开关：关闭时仅扫描评估与推荐（可点击顶部按钮手动一键应用）；开启后仅当新信道净度增益达标且满足冷却时间时，通过 hostapd CSA 无感通知客户端平滑切换。');
		o.default = '0';
		o.depends('enabled', '1');

		o = s3.option(form.ListValue, 'band_mode', '守护频段范围',
			'选择参与频谱重叠评估与优选的无线频段。');
		o.value('3', '2.4 GHz + 5 GHz 双频同时护航（推荐）');
		o.value('2', '仅 5 GHz（US 非 DFS 160MHz 频段）');
		o.value('1', '仅 2.4 GHz（1–11 信道重叠矩阵）');
		o.default = '3';
		o.depends('enabled', '1');

		o = s3.option(form.Value, 'eval_interval', '频谱评估周期（秒）',
			'定期被动采样邻近 AP 与硬件信道繁忙度的间隔（默认 300 秒 = 5 分钟）。');
		o.datatype = 'range(60,3600)';
		o.default = '300';
		o.depends('enabled', '1');

		o = s3.option(form.Value, 'switch_cooldown', '最小切信道冷却时间（秒）',
			'防止频繁抖动切换（默认 3600 秒 = 1 小时）。');
		o.datatype = 'range(300,86400)';
		o.default = '3600';
		o.depends('enabled', '1');

		o = s3.option(form.Value, 'min_gain', '触发切换最小净度增益（0.05–0.50）',
			'候选信道综合得分必须超过当前信道此比例才允许自动切换（默认 0.18 即 +18%）。');
		o.datatype = 'range(0.05,0.50)';
		o.default = '0.18';
		o.depends('enabled', '1');

		return m.render().then(function(mapEl) {
			var statusBox = E('div', { 'class': 'cbi-section', 'style': 'margin-bottom:16px;' }, [
				E('div', { 'style': 'display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;' }, [
					E('h3', { 'style': 'margin:0;' }, '实时运行状态总览（每 3 秒自动刷新）'),
					E('div', { 'style': 'display:flex;gap:8px;flex-wrap:wrap;' }, [
						E('button', {
							'class': 'btn cbi-button cbi-button-action',
							'click': ui.createHandlerFn(this, function() {
								return callTriggerWifi(false).then(function(r) {
									ui.addNotification(null, E('p', r && r.ok
										? '已触发 wifi-ai-guard v2 立即执行一次频谱扫描与汤普森评估。'
										: 'wifi-ai-guard 未运行，请先开启下方开关并保存应用。'), 'info');
								});
							})
						}, '立即扫描评估 Wi-Fi 信道'),
						E('button', {
							'class': 'btn cbi-button cbi-button-apply',
							'click': ui.createHandlerFn(this, function() {
								return callTriggerWifi(true).then(function(r) {
									ui.addNotification(null, E('p', r && r.ok
										? '已下发优选信道 CSA 无感切换指令（仅限 US 合规非 DFS 信道）。'
										: 'wifi-ai-guard 未运行，请先开启下方开关并保存应用。'), 'info');
								});
							})
						}, '一键应用最优 Wi-Fi 信道')
					])
				]),
				statusContainer
			]);

			var firstSection = mapEl.querySelector('.cbi-section');
			if (firstSection && firstSection.parentNode)
				firstSection.parentNode.insertBefore(statusBox, firstSection);
			else
				mapEl.appendChild(statusBox);

			return mapEl;
		});
	}
});
