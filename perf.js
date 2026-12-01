// perf.js - the in-game performance overlay (fpsfix.md). Off / FPS / Basic / Detailed, picked in
// Settings > Performance or cycled with Ctrl+Shift+F. Kept in this browser (localStorage
// 'pt-perf').
//
// Where the numbers come from:
// - The game: once per frame PtPerf_FrameMark (src\ptplatform\ptperf.h) calls
//   Module.ptPerfFrame(values) with the frame's timings and renderer counters. NAMES below
//   must list them in the same order as the PtPerfSlot enum there.
// - The GPU: WebGL timer queries (EXT_disjoint_timer_query_webgl2, Chrome/Edge desktop), one
//   per game frame, started and ended at the frame mark.
// - The browser: requestAnimationFrame shows the display's refresh rate and how many game
//   frames reach the screen; Module.ptNetStats (pre.js) the network traffic; Compute Pressure
//   (Chrome) how busy the whole CPU is; performance.memory the JS heap.
(function () {
	if (!window.Module) return;

	var NAMES = [
		// times, ms
		'frame', 'yield', 'swap', 'input', 'logic', 'render', 'net', 'limit', 'sleep', 'filewait', 'otherwait',
		'present', 'text', 'shadow', 'upload', 'readback',
		// counts
		'ticks', 'draws', 'verts', 'tris', 'blits', 'fills', 'textcalls', 'texup', 'texupkb', 'bufkb', 'reads', 'readkb',
		'rtsw', 'fbobind', 'prog', 'texbind', 'clears', 'glskip',
		// state
		'texmb', 'texcount', 'rbmb', 'gamew', 'gameh', 'gpuw', 'gpuh', 'shadowmap', 'farmap', 'viewcells', 'gamemode',
		'heapmb', 'heaptopmb'
	];
	var IX = {};
	NAMES.forEach(function (n, i) { IX[n] = i; });

	var KEY = 'pt-perf';
	var MODES = ['off', 'fps', 'basic', 'detailed'];
	var MODE_LABELS = ['Off', 'FPS', 'Basic', 'Detailed'];
	var mode = 0;
	try { mode = Math.max(0, MODES.indexOf((JSON.parse(localStorage.getItem(KEY) || '{}') || {}).mode)); } catch (e) {}

	// ---- frames from the game ----
	var MAX_FRAMES = 3000;					// ~40 s at 70 fps
	var frames = [];						// { t: performance.now(), v: Float64Array, seq, gpu: ms or undefined }
	var badCount = false;
	var gameFramesSinceRaf = 0;
	var seqNext = 0;						// number of the frame in progress

	Module.ptPerfFrame = function (v) {
		if (v.length !== NAMES.length && !badCount) {
			badCount = true;
			console.warn('[perf] the game sent ' + v.length + ' values, perf.js expects ' + NAMES.length + ' (ptperf.h and perf.js out of step)');
		}
		var f = { t: performance.now(), v: v, seq: seqNext++, gpu: undefined };
		frames.push(f);
		if (frames.length > MAX_FRAMES) frames.splice(0, frames.length - MAX_FRAMES);
		gameFramesSinceRaf++;
	};
	Module.ptPerfGpu = function (bEnd) { gpuMark(bEnd); };

	// ---- GPU time: one timer query per game frame, around its GL work (PtPerf_GpuMark) ----
	var gl = null, tq = null, gpuName = '', qActive = null, qPending = [], qPool = [], gpuTried = false;
	function gpuInit() {
		gpuTried = true;
		try {
			var c = Module.canvas || document.getElementById('canvas');
			gl = c && c.getContext('webgl2');			// the game's own context (same canvas, same type)
			if (!gl) return;
			tq = gl.getExtension('EXT_disjoint_timer_query_webgl2');
			var dbg = gl.getExtension('WEBGL_debug_renderer_info');
			gpuName = String(gl.getParameter(dbg ? dbg.UNMASKED_RENDERER_WEBGL : gl.RENDERER) || '');
			gpuName = gpuName.replace(/^ANGLE \((.*)\)$/, '$1').replace(/ Direct3D.*$/, '').replace(/\s*\(0x[0-9A-F]+\)/i, '');
		} catch (e) { tq = null; }
	}
	function gpuMark(bEnd) {
		if (mode < 2 && !qActive) return;
		if (!gpuTried) gpuInit();
		if (!tq) return;
		if (bEnd) {
			if (!qActive) return;
			gl.endQuery(tq.TIME_ELAPSED_EXT);
			qPending.push(qActive);
			qActive = null;
		}
		else if (qActive) {						// the last pass drew nothing (no tick due): restart, its result is dropped
			gl.endQuery(tq.TIME_ELAPSED_EXT);
			qActive.seq = -1;
			qPending.push(qActive);
			qActive = null;
			gpuMark(0);
		}
		else if (mode >= 2 && qPending.length < 12) {
			qActive = qPool.pop() || { q: gl.createQuery() };
			qActive.seq = seqNext;
			gl.beginQuery(tq.TIME_ELAPSED_EXT, qActive.q);
		}
	}
	function gpuPoll() {
		if (!tq || !qPending.length) return;
		var disjoint = gl.getParameter(tq.GPU_DISJOINT_EXT);
		while (qPending.length) {
			var p = qPending[0];
			if (!gl.getQueryParameter(p.q, gl.QUERY_RESULT_AVAILABLE)) break;
			var ns = gl.getQueryParameter(p.q, gl.QUERY_RESULT);
			qPending.shift();
			qPool.push(p);
			if (disjoint) continue;
			for (var i = frames.length - 1; i >= 0 && frames[i].seq >= p.seq; i--)
				if (frames[i].seq === p.seq) { frames[i].gpu = (frames[i].gpu || 0) + ns / 1e6; break; }
		}
	}

	// ---- the display: refresh rate and frames that reach the screen ----
	var rafTimes = [];						// recent rAF timestamps
	var rafLog = [];						// { t, n: game frames since the last refresh }
	function onRaf(t) {
		rafTimes.push(t);
		if (rafTimes.length > 121) rafTimes.shift();
		rafLog.push({ t: t, n: gameFramesSinceRaf });
		gameFramesSinceRaf = 0;
		var cut = t - 10000;
		while (rafLog.length && rafLog[0].t < cut) rafLog.shift();
		gpuPoll();
		if (mode >= 2) drawGraph();
		requestAnimationFrame(onRaf);
	}
	requestAnimationFrame(onRaf);
	function refreshHz() {
		if (rafTimes.length < 10) return 0;
		var d = [];
		for (var i = 1; i < rafTimes.length; i++) d.push(rafTimes[i] - rafTimes[i - 1]);
		d.sort(function (a, b) { return a - b; });
		var med = d[d.length >> 1];
		return med > 0 ? 1000 / med : 0;
	}

	// ---- whole-CPU pressure (Chrome's Compute Pressure API) ----
	var pressure = '', pressureObs = null;
	function pressureStart() {
		if (pressureObs || !window.PressureObserver) return;
		try {
			pressureObs = new PressureObserver(function (recs) { if (recs.length) pressure = recs[recs.length - 1].state; });
			var p = pressureObs.observe('cpu', { sampleInterval: 1000 });
			if (p && p.catch) p.catch(function () { pressureObs = null; pressure = ''; });
		} catch (e) { pressureObs = null; }
	}

	// ---- network rates (pre.js counters) ----
	var netSamples = [];
	function netSample(now) {
		var s = Module.ptNetStats;
		if (!s) return null;
		netSamples.push({ t: now, i: s.inBytes, o: s.outBytes, im: s.inMsgs, om: s.outMsgs, r: s.recvMs });
		while (netSamples.length > 2 && netSamples[1].t < now - 2000) netSamples.shift();
		var a = netSamples[0], b = netSamples[netSamples.length - 1], dt = (b.t - a.t) / 1000;
		if (dt < 0.5) return null;
		return { inB: (b.i - a.i) / dt, outB: (b.o - a.o) / dt, inM: (b.im - a.im) / dt, outM: (b.om - a.om) / dt,
			recvMs: (b.r - a.r) / dt, sockets: s.sockets ? s.sockets() : 0 };
	}

	// ---- statistics over a time window ----
	function windowFrames(ms) {
		var cut = performance.now() - ms, i = frames.length;
		while (i > 0 && frames[i - 1].t >= cut) i--;
		return frames.slice(i);
	}
	function stats(ms) {
		var fr = windowFrames(ms);
		if (!fr.length) return null;
		var n = fr.length, sum = new Float64Array(NAMES.length);
		var gpuSum = 0, gpuN = 0, ft = [];
		fr.forEach(function (f) {
			for (var k = 0; k < IX.texmb && k < f.v.length; k++) sum[k] += f.v[k];
			ft.push(f.v[0]);
			if (f.gpu !== undefined) { gpuSum += f.gpu; gpuN++; }
		});
		var a = {};
		NAMES.forEach(function (name, k) { a[name] = k < IX.texmb ? sum[k] / n : fr[n - 1].v[k]; });
		var span = (fr[n - 1].t - fr[0].t) + a.frame;
		a.fps = span > 0 ? n * 1000 / span : 0;
		a.n = n;
		a.gpu = gpuN ? gpuSum / gpuN : null;
		a.gpuN = gpuN;
		a.sleep = Math.max(0, a.sleep);		// the frame cap's sleep is moved out of it: rounding can leave -0.00
		a.waits = a.sleep + a.filewait + a.otherwait;
		a.busy = Math.max(0, a.frame - a.yield - a.swap - a.limit - a.waits);
		a.other = Math.max(0, a.frame - (a.logic + a.render + a.input + a.net + a.yield + a.swap + a.limit + a.waits));
		ft.sort(function (x, y) { return y - x; });
		a.ftMax = ft[0];
		a.p99 = ft[Math.floor(ft.length * 0.01)];
		a.p999 = ft[Math.floor(ft.length * 0.001)];
		var limit = Math.max(50, 2.5 * (a.frame || 16));
		a.stutters = ft.filter(function (x) { return x > limit; }).length;
		return a;
	}
	function displayStats(ms) {
		var cut = performance.now() - ms, ticks = 0, shown = 0, repeats = 0, game = 0;
		rafLog.forEach(function (r) {
			if (r.t < cut) return;
			ticks++; game += r.n;
			if (r.n > 0) shown++; else repeats++;
		});
		var sec = ms / 1000;
		return { shown: shown / sec, wasted: Math.max(0, game - shown) / sec, repeats: repeats / sec };
	}

	// ---- the overlay ----
	var css = document.createElement('style');
	css.textContent =
		'.pt-perf{position:absolute;left:8px;top:8px;z-index:5;pointer-events:none;color:#ece7da;' +
			'font:12px/1.45 ui-monospace,Consolas,"Cascadia Mono",monospace;font-variant-numeric:tabular-nums;' +
			'background:rgba(8,8,12,.72);border:1px solid rgba(255,255,255,.08);border-radius:6px;padding:6px 9px;' +
			'max-width:min(540px,calc(100% - 16px));box-sizing:border-box;overflow:hidden;text-shadow:0 1px 1px #000}' +
		'.pt-perf .ln{white-space:normal}' +
		'.pt-perf[hidden]{display:none}' +
		'.pt-perf.fps{padding:2px 7px;font-size:15px;font-weight:600}' +
		'.pt-perf .big{font-size:15px;font-weight:600}' +
		'.pt-perf .dim{color:#9a9486}' +
		'.pt-perf .good{color:#8fd16a}.pt-perf .ok{color:#e8cf5e}.pt-perf .bad{color:#ff6b5a}' +
		'.pt-perf .sw{display:inline-block;width:8px;height:8px;border-radius:2px;margin:0 4px 0 2px;vertical-align:0}' +
		'.pt-perf canvas{display:block;margin:4px 0 3px}' +
		'.pt-perf .h{color:#c9b07a}';
	document.head.appendChild(css);

	var box = document.createElement('div');
	box.className = 'pt-perf';
	box.hidden = true;
	box.setAttribute('aria-live', 'off');
	var textTop = document.createElement('div');
	textTop.className = 'ln';
	var graph = document.createElement('canvas');
	var stack = document.createElement('canvas');
	var textBody = document.createElement('div');
	box.appendChild(textTop); box.appendChild(graph); box.appendChild(stack); box.appendChild(textBody);

	function place() {
		var stage = document.querySelector('.pt-stage');
		var canvas = document.getElementById('canvas');
		if (!stage) { if (!box.parentNode) document.body.appendChild(box); return; }
		if (box.parentNode !== stage) {
			if (getComputedStyle(stage).position === 'static') stage.style.position = 'relative';
			stage.appendChild(box);
		}
		if (canvas) {						// top-left corner of the picture (inside any letterbox bars)
			var cr = canvas.getBoundingClientRect(), sr = stage.getBoundingClientRect();
			box.style.left = Math.max(8, Math.round(cr.left - sr.left) + 8) + 'px';
			box.style.top = Math.max(8, Math.round(cr.top - sr.top) + 8) + 'px';
		}
	}

	var GRAPH_W = 300, GRAPH_H = 56, STACK_H = 10;
	function sizeCanvas(c, w, h) {
		var dpr = window.devicePixelRatio || 1;
		if (c.width !== Math.round(w * dpr) || c.height !== Math.round(h * dpr)) {
			c.width = Math.round(w * dpr); c.height = Math.round(h * dpr);
			c.style.width = w + 'px'; c.style.height = h + 'px';
		}
		var x = c.getContext('2d');
		x.setTransform(dpr, 0, 0, dpr, 0, 0);
		return x;
	}
	function frameColor(ms) { return ms <= 17.5 ? '#8fd16a' : ms <= 34 ? '#e8cf5e' : '#ff6b5a'; }

	// frame time graph: one bar per game frame (newest on the right), GPU time as a line
	function drawGraph() {
		if (box.hidden) return;
		var x = sizeCanvas(graph, GRAPH_W, GRAPH_H);
		x.clearRect(0, 0, GRAPH_W, GRAPH_H);
		var maxMs = 50, scale = (GRAPH_H - 2) / maxMs;
		x.fillStyle = 'rgba(255,255,255,.04)';
		x.fillRect(0, 0, GRAPH_W, GRAPH_H);
		[16.7, 33.3].forEach(function (ms) {
			var y = GRAPH_H - ms * scale;
			x.fillStyle = 'rgba(255,255,255,.18)';
			x.fillRect(0, Math.round(y), GRAPH_W, 1);
		});
		x.fillStyle = 'rgba(255,255,255,.45)';
		x.font = '9px ui-monospace,Consolas,monospace';
		x.fillText('60', 2, GRAPH_H - 16.7 * scale - 2);
		x.fillText('30', 2, GRAPH_H - 33.3 * scale - 2);
		var n = Math.min(frames.length, GRAPH_W / 2 | 0);
		for (var i = 0; i < n; i++) {
			var f = frames[frames.length - n + i], ms = f.v[0];
			var h = Math.min(GRAPH_H - 1, Math.max(1, ms * scale));
			x.fillStyle = frameColor(ms);
			x.fillRect(GRAPH_W - (n - i) * 2, GRAPH_H - h, 2, h);
		}
		x.strokeStyle = 'rgba(120,190,255,.95)';
		x.lineWidth = 1;
		x.beginPath();
		var started = false;
		for (var j = 0; j < n; j++) {
			var g = frames[frames.length - n + j].gpu;
			if (g === undefined) { started = false; continue; }
			var px = GRAPH_W - (n - j) * 2 + 1, py = GRAPH_H - Math.min(GRAPH_H - 1, g * scale);
			if (started) x.lineTo(px, py); else { x.moveTo(px, py); started = true; }
		}
		x.stroke();
	}

	// where an average frame's time goes, as one stacked bar
	var PARTS = [
		{ k: 'logic', c: '#6fa8dc', label: 'logic' },
		{ k: 'render', c: '#93c47d', label: 'render' },
		{ k: 'input', c: '#c27ba0', label: 'input' },
		{ k: 'net', c: '#8e7cc3', label: 'net' },
		{ k: 'yield', c: '#e69138', label: 'display wait' },
		{ k: 'swap', c: '#f6b26b', label: 'swap' },
		{ k: 'limit', c: '#4a4a52', label: 'frame cap' },
		{ k: 'waits', c: '#cc4125', label: 'waits' },
		{ k: 'other', c: '#7f7f7f', label: 'other' }
	];
	function drawStack(a) {
		var x = sizeCanvas(stack, GRAPH_W, STACK_H);
		x.clearRect(0, 0, GRAPH_W, STACK_H);
		var total = Math.max(a.frame, 1e-6), px = 0;
		PARTS.forEach(function (p) {
			var w = (a[p.k] || 0) / total * GRAPH_W;
			if (w <= 0) return;
			x.fillStyle = p.c;
			x.fillRect(px, 0, w, STACK_H);
			px += w;
		});
	}
	function sw(k) { for (var i = 0; i < PARTS.length; i++) if (PARTS[i].k === k) return '<span class="sw" style="background:' + PARTS[i].c + '"></span>'; return ''; }

	// ---- formatting ----
	function f1(v) { return (v || 0).toFixed(1); }
	function f0(v) { return Math.round(v || 0).toString(); }
	function big(v) { v = v || 0; return v >= 1e6 ? (v / 1e6).toFixed(2) + 'M' : v >= 1e4 ? (v / 1e3).toFixed(0) + 'k' : v >= 1e3 ? (v / 1e3).toFixed(1) + 'k' : f0(v); }
	function rate(bytesPerSec) {
		var v = bytesPerSec || 0;
		return v >= 1048576 ? (v / 1048576).toFixed(1) + ' MB/s' : v >= 1024 ? (v / 1024).toFixed(1) + ' KB/s' : f0(v) + ' B/s';
	}
	function fpsClass(fps) { return fps >= 55 ? 'good' : fps >= 30 ? 'ok' : 'bad'; }
	function esc(s) { return String(s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }

	function lines(a, d, net, hz, html) {
		var B = html ? function (s, cls) { return '<span class="' + cls + '">' + s + '</span>'; } : function (s) { return s; };
		var S = html ? sw : function () { return ''; };
		var out = [];
		var low1 = a.p99 ? 1000 / a.p99 : 0, low01 = a.p999 ? 1000 / a.p999 : 0;
		out.push((html ? '<span class="big ' + fpsClass(a.fps) + '">' : '') + f0(a.fps) + ' FPS' + (html ? '</span>' : '') +
			'  ' + f1(a.frame) + ' ms  ' + B('1% low ' + f0(low1) + ' · 0.1% low ' + f0(low01) + ' · worst ' + f0(a.ftMax) + ' ms', 'dim'));
		var hzTxt = hz ? f0(hz) + ' Hz' : '?';
		out.push('Display ' + hzTxt + ' · shown ' + f0(d.shown) + '/s · ' +
			B('wasted ' + f0(d.wasted) + '/s · repeats ' + f0(d.repeats) + '/s', 'dim') +
			(a.stutters ? ' · ' + B(a.stutters + ' stutter' + (a.stutters > 1 ? 's' : '') + '/10 s', 'bad') : ''));
		var pct = a.frame ? Math.round(a.busy / a.frame * 100) : 0;
		out.push(B('CPU', 'h') + ' game thread ' + f1(a.busy) + ' ms (' + pct + '%)' +
			(pressure ? ' · system ' + pressure : '') + ' · ' + B((navigator.hardwareConcurrency || '?') + ' threads', 'dim'));
		out.push('  ' + S('logic') + 'logic ' + f1(a.logic) + B(' (' + f1(a.ticks) + ' ticks)', 'dim') +
			'  ' + S('render') + 'render ' + f1(a.render) + '  ' + S('input') + 'input ' + f1(a.input) + '  ' + S('net') + 'net ' + f1(a.net));
		out.push('    ' + B('render: present ' + f1(a.present) + ' · text ' + f1(a.text) + ' · shadows ' + f1(a.shadow) +
			' · uploads ' + f1(a.upload) + ' · read-backs ' + f1(a.readback), 'dim'));
		out.push('  ' + S('yield') + 'display wait ' + f1(a.yield) + '  ' + S('swap') + 'swap ' + f1(a.swap) +
			'  ' + S('limit') + 'frame cap ' + f1(a.limit) + '  ' + S('waits') + 'waits ' + f1(a.waits) +
			(a.waits > 0.05 ? B(' (sleep ' + f1(a.sleep) + ' · files ' + f1(a.filewait) + ' · other ' + f1(a.otherwait) + ')', 'dim') : '') +
			'  ' + S('other') + 'other ' + f1(a.other));
		var gpuTxt = a.gpu !== null ? f1(a.gpu) + ' ms (' + Math.round(a.gpu / Math.max(a.frame, 1e-6) * 100) + '%)'
			: tq ? 'measuring...' : 'n/a (no GPU timing in this browser)';
		out.push(B('GPU', 'h') + ' ' + gpuTxt + (gpuName ? ' · ' + B(esc(gpuName), 'dim') : ''));
		out.push('  draws ' + f0(a.draws) + ' · tris ' + big(a.tris) + ' · tex binds ' + f0(a.texbind) + ' · programs ' + f0(a.prog) +
			B(' · FBO ' + f0(a.fbobind) + ' · clears ' + f0(a.clears) + ' · blits ' + f0(a.blits) + ' · text ' + f0(a.textcalls) +
				' · repeats skipped ' + big(a.glskip), 'dim'));
		var fps = a.fps || 0;
		out.push('  uploads ' + f1(a.texup) + '/frame (' + rate(a.texupkb * 1024 * fps) + ') · vertices ' + rate(a.bufkb * 1024 * fps) +
			' · read-backs ' + (a.reads > 0 ? B(f1(a.reads) + '/frame (' + rate(a.readkb * 1024 * fps) + ')', 'bad') : '0'));
		var mem = performance.memory;
		out.push(B('Memory', 'h') + ' game ' + f0(a.heaptopmb) + ' / ' + f0(a.heapmb) + ' MB' +
			(mem ? ' · JS ' + f0(mem.usedJSHeapSize / 1048576) + ' MB' : '') +
			' · textures ~' + f0(a.texmb) + ' MB (' + big(a.texcount) + ') · depth ' + f0(a.rbmb) + ' MB' +
			(navigator.deviceMemory ? B(' · device ' + navigator.deviceMemory + ' GB+', 'dim') : ''));
		if (net) out.push(B('Net', 'h') + ' in ' + rate(net.inB) + B(' (' + f0(net.inM) + ' msg/s)', 'dim') +
			' · out ' + rate(net.outB) + B(' (' + f0(net.outM) + ' msg/s)', 'dim') +
			' · ' + net.sockets + ' socket' + (net.sockets === 1 ? '' : 's') + B(' · receive ' + f1(net.recvMs) + ' ms/s', 'dim'));
		var canvas = document.getElementById('canvas');
		out.push(B('Screen', 'h') + ' game ' + f0(a.gamew) + '×' + f0(a.gameh) + ' → GPU ' + f0(a.gpuw) + '×' + f0(a.gpuh) +
			(canvas ? B(' · shown ' + canvas.clientWidth + '×' + canvas.clientHeight + ' css · dpr ' + (window.devicePixelRatio || 1).toFixed(2), 'dim') : ''));
		out.push(B('World', 'h') + ' ' + (a.gamemode === 2 ? 'in game' : a.gamemode === 1 ? 'login' : '?') +
			' · shadows ' + (a.shadowmap ? f0(a.shadowmap) + (a.farmap ? ' + far ' + f0(a.farmap) : '') : 'off') +
			' · draw distance ' + (a.viewcells ? f0(a.viewcells) + ' cells' : 'game default'));
		return out;
	}

	var lastText = 0;
	function update() {
		var now = performance.now();
		if (mode === 0) { box.hidden = true; return; }
		place();
		var a = stats(1000), hz = refreshHz();
		box.hidden = false;
		box.className = 'pt-perf' + (mode === 1 ? ' fps' : '');
		graph.style.display = mode >= 2 ? '' : 'none';
		stack.style.display = mode === 3 ? '' : 'none';
		if (!a) {
			textTop.innerHTML = mode === 1 ? '<span class="dim">-- FPS</span>' : '<span class="dim">Waiting for the game...</span>';
			textBody.innerHTML = '';
			return;
		}
		var a10 = stats(10000);
		a.p99 = a10.p99; a.p999 = a10.p999; a.ftMax = a10.ftMax; a.stutters = a10.stutters;
		if (mode === 1) {
			textTop.innerHTML = '<span class="' + fpsClass(a.fps) + '">' + f0(a.fps) + ' FPS</span>';
			textBody.innerHTML = '';
			return;
		}
		var d = displayStats(2000), net = netSample(now);
		var L = lines(a, d, net, hz, true);
		textTop.innerHTML = L[0];
		if (mode === 2) {
			var pct = a.frame ? Math.round(a.busy / a.frame * 100) : 0;
			textBody.innerHTML = [
				'Display ' + (hz ? f0(hz) + ' Hz' : '?') + ' · shown ' + f0(d.shown) + '/s',
				'<span class="h">CPU</span> ' + f1(a.busy) + ' ms (' + pct + '%) · <span class="h">GPU</span> ' +
					(a.gpu !== null ? f1(a.gpu) + ' ms' : tq ? '...' : 'n/a') + ' · draws ' + f0(a.draws)
			].join('<br>');
			return;
		}
		drawStack(a);
		// one block per line (wraps in a narrow window); leading spaces become an indent
		textBody.innerHTML = L.slice(1).map(function (l) {
			var n = l.match(/^ */)[0].length;
			return '<div class="ln" style="padding-left:' + n * 6 + 'px">' + l.slice(n) + '</div>';
		}).join('');
	}
	setInterval(update, 250);

	function setMode(m) {
		mode = Math.max(0, Math.min(3, m | 0));
		try { localStorage.setItem(KEY, JSON.stringify({ mode: MODES[mode] })); } catch (e) {}
		if (mode >= 2) pressureStart();
		update();
		syncSeg();
	}
	if (mode >= 2) pressureStart();

	// a text report of the last 10 seconds (Settings > Copy report, or ptPerf.report() in the console)
	function report() {
		var a = stats(10000);
		if (!a) return 'No frames from the game yet.';
		var L = lines(a, displayStats(10000), netSample(performance.now()), refreshHz(), false);
		var env = [
			'Build ' + (window.PT_BUILD || '?') + ' · ' + new Date().toISOString(),
			'Browser ' + navigator.userAgent,
			'Screen ' + screen.width + '×' + screen.height + ' @' + (window.devicePixelRatio || 1) + ' · window ' + innerWidth + '×' + innerHeight +
				(document.fullscreenElement ? ' (fullscreen)' : ''),
			'Settings ' + (localStorage.getItem('pt-settings') || '{}'),
			'Averages over the last 10 s (' + a.n + ' frames); ms per frame unless marked.'
		];
		return env.concat([''], L).join('\n');
	}

	window.ptPerf = {
		getMode: function () { return mode; },
		setMode: setMode,
		report: report,
		frames: function () { return frames; }
	};

	// Ctrl+Shift+F cycles Off -> FPS -> Basic -> Detailed (before the game sees the keys)
	window.addEventListener('keydown', function (e) {
		if (e.ctrlKey && e.shiftKey && !e.altKey && (e.key == 'F' || e.key == 'f' || e.code == 'KeyF')) {
			e.preventDefault();
			e.stopPropagation();
			if (!e.repeat) setMode((mode + 1) % 4);
		}
	}, true);

	// ---- Settings > Performance ----
	var segEl = null;
	function syncSeg() {
		if (!segEl) return;
		Array.prototype.forEach.call(segEl.querySelectorAll('button'), function (b) { b.setAttribute('aria-pressed', b.dataset.v == String(mode)); });
	}
	function addSettings() {
		var setBox = document.querySelector('.pt-set-box');
		if (!setBox) return;
		var wrap = document.createElement('div');
		wrap.innerHTML =
			'<h3>Performance</h3>' +
			'<div class="pt-row"><label>Overlay</label><div class="ctl"><span class="pt-seg" id="setPerf">' +
				MODE_LABELS.map(function (l, i) { return '<button type="button" data-v="' + i + '">' + l + '</button>'; }).join('') +
			'</span></div></div>' +
			'<p class="note">Frame rate and where each frame\'s time goes, over the top-left of the game. Ctrl+Shift+F switches it ' +
				'in game. Detailed shows the CPU, GPU, memory and network.</p>' +
			'<div class="pt-row"><label>Report</label><div class="ctl"><button type="button" class="act" id="setPerfCopy">Copy report</button>' +
				'<span class="val" id="setPerfCopyV" style="text-align:left"></span></div></div>' +
			'<p class="note">Copies the last 10 seconds of numbers, to paste when reporting slowness.</p>';
		var before = document.getElementById('setRestart');
		while (wrap.firstChild) setBox.insertBefore(wrap.firstChild, before || null);
		segEl = document.getElementById('setPerf');
		segEl.addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v != null) setMode(+v); });
		document.getElementById('setPerfCopy').addEventListener('click', function () {
			var txt = report(), out = document.getElementById('setPerfCopyV');
			var done = function () { out.textContent = 'Copied'; setTimeout(function () { out.textContent = ''; }, 2500); };
			if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(txt).then(done, function () { out.textContent = 'Copy blocked: see the console'; console.log(txt); });
			else { console.log(txt); out.textContent = 'In the console'; }
		});
		syncSeg();
	}
	addSettings();
})();
