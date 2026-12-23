'use strict';

import { readfile } from 'fs';

function read_json_file(path) {
	let raw = readfile(path);
	if (!raw)
		return { running: false };
	try {
		return json(raw);
	} catch (e) {
		return { running: false };
	}
}

return {
	ai_guard: {
		status: {
			call: function() {
				return {
					ml_qosd: read_json_file('/var/run/ai-guard/ml-qosd.json'),
					ping_guard: read_json_file('/var/run/ai-guard/ping-guard.json'),
					wifi_ai_guard: read_json_file('/var/run/ai-guard/wifi-ai-guard.json')
				};
			}
		},
		trigger_wifi: {
			args: { apply: true },
			call: function(req) {
				let sig = (req.args && req.args.apply) ? '-USR2' : '-USR1';
				let rc = system(['killall', sig, 'wifi-ai-guard']);
				return { ok: (rc == 0), signal: sig };
			}
		}
	}
};
