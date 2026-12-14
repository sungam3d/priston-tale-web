// settings.js - the "Settings" panel under the game: image quality, shadows, draw
// distance, weather, music and sound effects. Loaded by the page (web\shell.html) after
// Module is defined and before admin.js; copied next to it by web\make_site.py.
// Kept in this browser (localStorage 'pt-settings').
//
// Live settings go through Module.ptOpts, which the game reads once per frame when
// its version (v) changes (Winmain.cpp PtWeb_PollOptions): music / effects volume
// (ptsound master volumes), view (draw distance in map cells), weather (0 = the
// server's, 1 + weather.h PTWX_* = your own) and lang (lang\pt_lang.h PT_LANG_*,
// the game's built-in text). Shadow strength
// is Module.ptShadowDark and shadow quality Module.ptShadowQuality (the shadow map's
// size, 1024..8192), both read every frame by ptgfx_shadow.cpp.
// Image quality (color16), shadows, camera invert and admin mode (admin, from admin.js)
// go through Module.ptOpts too, applied by Winmain.cpp PtWeb_ApplyOptions - no setting
// needs a restart (fpsfix.md "Settings without a restart"). Read once at start-up as well:
// the game size (hotuk.ini *SCREENSIZE) and GPU size (Module.ptRenderSize) from Resolution +
// UI size (widescreen.md; these then change live through Module.ptDisplayReq),
// Module.ptShadows, and ptReg.rgx ("ColorBPP" 32 and "Graphic" 0: the game always runs at
// 32-bit colour with full-size textures; Standard's 16-bit colour is made on the GPU).
//
// Module.ptFilePatches: functions that change game files after the start-up pack
// is unpacked and before the game reads them (also used by admin.js).
(function () {
	if (!window.Module) return;
	var KEY = 'pt-settings';
	var DEF = { quality: 'max', shadows: true, shadowDark: 0.6, shadowQuality: 4096, view: 38, music: 70, musicOn: true, effects: 80, effectsOn: true,
		wxOwn: false, wxKind: 2, flakes: true, lang: 0, resolution: 'auto', uiLines: 768, cameraInvert: false };
	// weather.h PTWX_* order
	var WEATHER = ['Clear', 'Cloudy', 'Rain', 'Storm', 'Fog', 'Snow', 'Blizzard', 'Dust haze', 'Melted snow', 'Snow cover'];
	// lang\pt_lang.h PT_LANG_* order, each in its own language
	var LANGS = ['English', '한국어 (Korean)', '日本語 (Japanese)', '简体中文 (Chinese, simplified)', '繁體中文 (Chinese, traditional)',
		'ไทย (Thai)', 'Tiếng Việt (Vietnamese)', 'Português (Brazil)', 'Español (Argentina)'];
	var VIEW_MIN = 16, VIEW_GAME = 38, VIEW_MAX = 110;		// map cells (64 world units); 110 = unlimited
	// Widescreen (see widescreen.md in the site root). Two separate sizes:
	//  - Resolution = the size the GPU draws at (Module.ptRenderSize, read by ptgfx when the
	//    back buffer is made). "Auto" = this monitor's own pixels (screen size x devicePixelRatio).
	//  - UI size = the size the GAME runs at (hotuk.ini *SCREENSIZE): its layout, HUD and mouse
	//    coordinates. uiLines is its height; its width follows the resolution's shape. The GPU
	//    then scales the whole picture - 3D, HUD, text - up to the resolution, so the HUD keeps
	//    the same share of the screen at any resolution instead of shrinking.
	// uiLines 0 = "Native": game size = resolution (no scaling: the HUD is tiny at high res).
	var UI_SIZES = [
		{ v: 600, label: 'Largest' }, { v: 720, label: 'Large' }, { v: 768, label: 'Normal' },
		{ v: 900, label: 'Small' }, { v: 1080, label: 'Smaller' }, { v: 0, label: 'Native' }
	];
	var GAME_MIN_W = 800, GAME_MIN_H = 600;		// the HUD is laid out on an 800x600 design
	var AUTO_MAX_PIXELS = 3840 * 2160;			// "Auto" never asks the GPU for more than 4K
	// Resolutions to pick from instead of Auto (any w/h works; these are the common ones).
	var RES_LIST = [
		{ w: 800, h: 600, note: 'legacy' }, { w: 1024, h: 768 },
		{ w: 1280, h: 720 }, { w: 1366, h: 768 }, { w: 1600, h: 900 }, { w: 1920, h: 1080 }, { w: 2560, h: 1440 }, { w: 3840, h: 2160, note: '4K' },
		{ w: 1280, h: 800 }, { w: 1440, h: 900 }, { w: 1680, h: 1050 }, { w: 1920, h: 1200 },
		{ w: 2560, h: 1080 }, { w: 3440, h: 1440 }, { w: 3840, h: 1600 }
	];
	function aspectLabel(w, h) {
		var r = w / h;
		if (Math.abs(r - 4 / 3) < 0.02) return '4:3';
		if (Math.abs(r - 16 / 10) < 0.02) return '16:10';
		if (Math.abs(r - 16 / 9) < 0.02) return '16:9';
		if (r > 2) return '21:9 ultrawide';
		return r.toFixed(2) + ':1';
	}
	// "Auto": the monitor the page is on, in real pixels, so fullscreen is drawn 1:1
	function pickAutoRes() {
		var dpr = window.devicePixelRatio || 1;
		var w = Math.round((screen.width || 1024) * dpr), h = Math.round((screen.height || 768) * dpr);
		if (w * h > AUTO_MAX_PIXELS) { var k = Math.sqrt(AUTO_MAX_PIXELS / (w * h)); w = Math.round(w * k); h = Math.round(h * k); }
		if (w < GAME_MIN_W || h < GAME_MIN_H) { w = Math.max(w, GAME_MIN_W); h = Math.max(h, GAME_MIN_H); }
		return { w: w, h: h };
	}
	function resolveRes(value) {
		var m = /^(\d+)x(\d+)$/.exec(value || '');
		return m ? { w: +m[1], h: +m[2] } : pickAutoRes();
	}
	// the game size for a resolution and a UI size: uiLines tall (never below 800x600,
	// never above the resolution itself), as wide as the resolution's shape; even sizes
	function gameSize(res, uiLines) {
		if (!uiLines || uiLines >= res.h) return { w: res.w, h: res.h };
		var h = Math.max(GAME_MIN_H, uiLines);
		var w = Math.round(res.w * h / res.h);
		if (w < GAME_MIN_W) { w = GAME_MIN_W; h = Math.round(res.h * w / res.w); }
		w += w & 1; h += h & 1;
		if (w >= res.w || h >= res.h) return { w: res.w, h: res.h };
		return { w: w, h: h };
	}
	var s = {};
	try { s = JSON.parse(localStorage.getItem(KEY) || '{}') || {}; } catch (e) {}
	for (var k in DEF) if (!(k in s)) s[k] = DEF[k];
	function save() { try { localStorage.setItem(KEY, JSON.stringify(s)); } catch (e) {} }

	// ---- to the game ----
	var version = 1;
	function vol(v, on) { return on ? Math.pow(v/100, 2) : 0; }		// slider 0-100, felt as linear
	function pushLive() {
		Module.ptOpts = { v: ++version, music: vol(s.music, s.musicOn), effects: vol(s.effects, s.effectsOn),
			view: s.view==VIEW_GAME ? 0 : s.view, weather: s.wxOwn ? 1 + (s.wxKind|0) : 0, flakes: s.flakes !== false, lang: s.lang|0,
			smooth: s.smooth !== false,			// fpsfix.md: draw between game ticks (default on)
			// these used to need a restart (fpsfix.md "Settings without a restart")
			color16: s.quality == 'standard', shadows: !!s.shadows, cameraInvert: !!s.cameraInvert };
		if (typeof Module.ptAdmin == 'boolean') Module.ptOpts.admin = Module.ptAdmin;	// admin.js
		Module.ptShadowDark = s.shadowDark;
		Module.ptShadowQuality = s.shadowQuality;
	}
	Module.ptPushOptions = pushLive;		// admin.js sends admin mode the same way
	Module.ptShadows = !!s.shadows;
	pushLive();
	// Resolution / UI size changed while the game runs: the game polls this once per frame
	// (Winmain.cpp PtWeb_PollDisplay) and resizes on the spot - no restart (widescreen.md).
	// At start-up the same sizes come from the hotuk.ini patch below instead.
	var displayV = 0;
	function pushDisplay() {
		var res = resolveRes(s.resolution == 'auto' ? null : s.resolution);
		var game = gameSize(res, s.uiLines|0);
		Module.ptRenderSize = (game.w != res.w || game.h != res.h) ? { w: res.w, h: res.h } : null;
		Module.ptDisplayReq = { v: ++displayV, gw: game.w, gh: game.h, pw: res.w, ph: res.h };
	}

	// ---- game file patches (before the game reads them) ----
	Module.ptFilePatches = Module.ptFilePatches || [];
	function readText(path) {			// bytes as characters 0-255 (the game's files are cp949)
		var b;
		try { b = FS.readFile(path); } catch (e) { return ''; }
		var t = '';
		for (var i = 0; i < b.length; i += 4096) t += String.fromCharCode.apply(null, b.subarray(i, i + 4096));
		return t;
	}
	function writeText(path, text) {
		var b = new Uint8Array(text.length);
		for (var i = 0; i < text.length; i++) b[i] = text.charCodeAt(i) & 0xFF;
		FS.writeFile(path, b);
	}
	Module.ptFilePatches.push(function () {
		// colour depth and camera invert in ptReg.rgx (the game may have saved its own
		// copy: rewrite our lines each start so this browser's choice always wins). The
		// game always runs at 32-bit colour with full-size textures; Standard's 16-bit
		// colour is made on the GPU (Module.ptOpts.color16), so it can change any time.
		var path = '/game/ptReg.rgx';
		var lines = readText(path).split(/\r?\n/).filter(function (l) { return l && !/^"(ColorBPP|Graphic|CameraInvert)"/i.test(l); });
		lines.push('"ColorBPP" "32"', '"Graphic" "0"');
		lines.push('"CameraInvert" "' + (s.cameraInvert ? 'true' : 'false') + '"');
		writeText(path, lines.join('\r\n') + '\r\n');
	});
	Module.ptFilePatches.push(function () {
		// the game size (hotuk.ini *SCREENSIZE) and the GPU size (Module.ptRenderSize), read once
		// at start-up; "Auto" is resolved fresh every start, so it follows the screen the game is
		// on now. How the canvas is then shown (windowed/fullscreen, fit/fill/...): web\display.js.
		var path = '/game/hotuk.ini';
		var res = resolveRes(s.resolution == 'auto' ? null : s.resolution);
		var game = gameSize(res, s.uiLines|0);
		Module.ptRenderSize = (game.w != res.w || game.h != res.h) ? { w: res.w, h: res.h } : null;
		Module.print('[web] game size ' + game.w + 'x' + game.h + (Module.ptRenderSize ? ', drawn at ' + res.w + 'x' + res.h : ' (not scaled)'));
		var found = false;
		var lines = readText(path).split(/\r?\n/).map(function (l) {
			if (!/^\s*\*SCREENSIZE\b/i.test(l)) return l;
			found = true;
			return '*SCREENSIZE\t' + game.w + '\t' + game.h;
		});
		if (!found) lines.push('*SCREENSIZE\t' + game.w + '\t' + game.h);
		writeText(path, lines.join('\r\n') + '\r\n');
	});
	// hotuk.ini and ptReg.rgx arrive in the start-up pack, which web\pre.js unpacks in
	// its own preRun; when done it writes /game_saves_restored.txt. Hold the start
	// until then (only this dependency left), patch, and let the game start.
	Module.preRun = Module.preRun || [];
	Module.preRun.unshift(function () {
		var done = false;
		var orig = Module.monitorRunDependencies;
		Module.monitorRunDependencies = function (left) {
			if (orig) orig.call(Module, left);
			if (left != 1 || done) return;
			try { if (!FS.analyzePath('/game_saves_restored.txt').exists) return; } catch (e) { return; }
			done = true;
			Module.ptFilePatches.forEach(function (f) {
				try { f(); } catch (e) { Module.printErr('[web] setting not applied: ' + e); }
			});
			removeRunDependency('pt-files');
		};
		addRunDependency('pt-files');
	});

	// ---- the panel ----
	var css = document.createElement('style');
	css.textContent =
		'.pt-set{position:fixed;inset:0;background:rgba(5,5,8,.6);display:flex;align-items:flex-start;justify-content:center;z-index:50;overflow:auto;padding:24px 16px}' +
		'.pt-set[hidden]{display:none}' +
		'.pt-set-box{background:#15151c;border:1px solid #3a3426;border-radius:8px;color:#d8d4c8;max-width:520px;width:100%;padding:18px 22px 20px;font:13.5px/1.5 system-ui,sans-serif;box-sizing:border-box}' +
		'.pt-set-head{display:flex;justify-content:space-between;align-items:center;gap:12px;margin-bottom:4px}' +
		'.pt-set-box h2{font:600 19px/1.3 Georgia,"Times New Roman",serif;color:#e8cf8e;margin:0}' +
		'.pt-set-box h3{font:600 12px/1.3 system-ui,sans-serif;letter-spacing:.08em;text-transform:uppercase;color:#a8915c;margin:18px 0 8px}' +
		'.pt-row{display:grid;grid-template-columns:150px 1fr;align-items:center;gap:6px 14px;padding:6px 0;border-top:1px solid #23222b}' +
		'.pt-row label{color:#d8d4c8}' +
		'.pt-row .ctl{display:flex;align-items:center;gap:10px;min-width:0}' +
		'.pt-row input[type=range]{flex:1;min-width:0;accent-color:#c9a14d}' +
		'.pt-row select{background:#1d1c24;color:#d8d4c8;border:1px solid #34323c;border-radius:5px;padding:4px 8px;font:inherit}' +
		'.pt-row .val{color:#a8a294;font-variant-numeric:tabular-nums;min-width:72px;text-align:right;font-size:12.5px}' +
		'.pt-seg{display:inline-flex;border:1px solid #34323c;border-radius:5px;overflow:hidden}' +
		'.pt-seg button{background:#1d1c24;color:#b8b2a4;border:0;padding:4px 12px;font:inherit;cursor:pointer}' +
		'.pt-seg button+button{border-left:1px solid #34323c}' +
		'.pt-seg button[aria-pressed=true]{background:#3a3020;color:#f0d896}' +
		'.pt-set-box .note{color:#8a8476;font-size:12px;margin:2px 0 0}' +
		'.pt-set-box .restart{margin-top:14px;display:flex;align-items:center;gap:12px;color:#e8cf8e}' +
		'.pt-set-box .restart[hidden]{display:none}' +
		'.pt-set-box button.act{background:#22212a;color:#d8d4c8;border:1px solid #34323c;border-radius:4px;padding:4px 12px;font:inherit;cursor:pointer}' +
		'.pt-set-box button.act:hover{border-color:#5a5566}' +
		'.pt-set-box button.primary{background:#3a3020;border-color:#7a6230;color:#f0d896}' +
		'@media (max-width:480px){.pt-row{grid-template-columns:1fr}}';
	document.head.appendChild(css);

	var bar = document.getElementById('bar');
	if (!bar) return;
	var btn = document.createElement('button');
	btn.type = 'button';
	btn.id = 'btnSettings';
	btn.textContent = 'Settings';
	btn.title = 'Graphics, draw distance and sound';
	bar.insertBefore(btn, document.getElementById('saveInfo'));

	var panel = document.createElement('div');
	panel.className = 'pt-set';
	panel.hidden = true;
	panel.setAttribute('role', 'dialog');
	panel.setAttribute('aria-label', 'Settings');
	panel.innerHTML =
		'<div class="pt-set-box">' +
		'<div class="pt-set-head"><h2>Settings</h2><button type="button" class="act" id="setClose">Close</button></div>' +

		'<h3>Language</h3>' +
		'<div class="pt-row"><label for="setLang">Game text</label><div class="ctl"><select id="setLang">' +
			LANGS.map(function (l, i) { return '<option value="' + i + '">' + l + '</option>'; }).join('') + '</select></div></div>' +
		'<p class="note">Menus, messages, skills and quests change straight away. Names of monsters and items, NPC chat and server messages stay in English. ' +
			'Text the game already put on screen changes when it is shown again.</p>' +

		'<h3>Display</h3>' +
		'<div class="pt-row"><label for="setResolution">Resolution</label><div class="ctl"><select id="setResolution">' +
			buildResOptions() + '</select></div></div>' +
		'<p class="note" id="setResolutionN"></p>' +
		'<div class="pt-row"><label>UI size</label><div class="ctl"><span class="pt-seg" id="setUiLines">' +
			UI_SIZES.map(function (u) { return '<button type="button" data-v="' + u.v + '">' + u.label + '</button>'; }).join('') + '</span></div></div>' +
		'<p class="note" id="setUiLinesN"></p>' +
		'<div class="pt-row"><label>Scaling</label><div class="ctl"><span class="pt-seg" id="setScaleMode">' +
			'<button type="button" data-v="fit">Fit</button><button type="button" data-v="fill">Fill</button>' +
			'<button type="button" data-v="stretch">Stretch</button><button type="button" data-v="integer">Integer</button></span></div></div>' +
		'<p class="note">How the picture fits the browser window. Fit (the default) shows all of it, with black bars if the window is a different ' +
			'shape from the resolution. Fill covers the window but cuts off edges - it can hide part of the HUD or chat. Stretch fills it exactly but can ' +
			'distort it. Integer keeps whole-number sizes, with bigger bars. Changes straight away. The Fullscreen button under the game toggles ' +
			'fullscreen (also F11 in some browsers).</p>' +

		'<h3>Graphics</h3>' +
		'<div class="pt-row"><label>Image quality</label><div class="ctl"><span class="pt-seg" id="setQuality">' +
			'<button type="button" data-v="standard">Standard</button><button type="button" data-v="max">Max</button></span></div></div>' +
		'<p class="note">Max: 32-bit colour (no banding). Standard: the original 16-bit colour. Changes straight away.</p>' +
		'<div class="pt-row"><label>Shadows</label><div class="ctl"><span class="pt-seg" id="setShadows">' +
			'<button type="button" data-v="0">Round</button><button type="button" data-v="1">Real-time</button></span></div></div>' +
		'<div class="pt-row"><label for="setShadowDark">Shadow darkness</label><div class="ctl">' +
			'<input type="range" id="setShadowDark" min="20" max="90" step="5"><span class="val" id="setShadowDarkV"></span></div></div>' +
		'<div class="pt-row"><label>Shadow quality</label><div class="ctl"><span class="pt-seg" id="setShadowQ">' +
			'<button type="button" data-v="1024">Low</button><button type="button" data-v="2048">Medium</button>' +
			'<button type="button" data-v="4096">High</button><button type="button" data-v="8192">Ultra</button></span></div></div>' +
		'<p class="note">Round: the original blob under each character. Real-time: cast by the sun or moon. ' +
			'Sharper shadows need more graphics memory (Ultra about 256 MB). All change straight away.</p>' +
		'<div class="pt-row"><label for="setView">Draw distance</label><div class="ctl">' +
			'<input type="range" id="setView" min="' + VIEW_MIN + '" max="' + VIEW_MAX + '" step="2"><span class="val" id="setViewV"></span></div></div>' +
		'<p class="note">Further is slower: the game draws everything on the CPU. Changes as you drag.</p>' +
		'<div class="pt-row"><label>Smooth motion</label><div class="ctl"><span class="pt-seg" id="setSmooth">' +
			'<button type="button" data-v="0">Off</button><button type="button" data-v="1">On</button></span></div></div>' +
		'<p class="note">On: a new picture every screen refresh (120 Hz and up), with characters and the camera placed between ' +
			'the game\'s 70 steps a second. Off: at most 70 frames a second, as the original. Changes straight away.</p>' +
		'<div class="pt-row"><label>Invert camera</label><div class="ctl"><span class="pt-seg" id="setCameraInvert">' +
			'<button type="button" data-v="0">Off</button><button type="button" data-v="1">On</button></span></div></div>' +
		'<p class="note">Reverses the left/right camera rotation (arrow keys and drag). Changes straight away.</p>' +

		'<h3>Weather</h3>' +
		'<div class="pt-row"><label>Weather</label><div class="ctl"><span class="pt-seg" id="setWxMode">' +
			'<button type="button" data-v="0">Server</button><button type="button" data-v="1">My own</button></span></div></div>' +
		'<div class="pt-row"><label for="setWeather">My weather</label><div class="ctl"><select id="setWeather">' +
			WEATHER.map(function (w, i) { return '<option value="' + i + '">' + w + '</option>'; }).join('') + '</select></div></div>' +
		'<p class="note" id="setWeatherN"></p>' +
		'<div class="pt-row"><label>Falling snow</label><div class="ctl"><span class="pt-seg" id="setFlakes">' +
			'<button type="button" data-v="0">Off</button><button type="button" data-v="1">On</button></span></div></div>' +
		'<p class="note">Off: no snowflakes in the air (the snow on the ground stays). For players who find them distracting. Changes straight away.</p>' +

		'<h3>Sound</h3>' +
		'<div class="pt-row"><label for="setMusic">Music</label><div class="ctl">' +
			'<input type="checkbox" id="setMusicOn" aria-label="Music on"><input type="range" id="setMusic" min="0" max="100" step="5"><span class="val" id="setMusicV"></span></div></div>' +
		'<div class="pt-row"><label for="setEffects">Sound effects</label><div class="ctl">' +
			'<input type="checkbox" id="setEffectsOn" aria-label="Sound effects on"><input type="range" id="setEffects" min="0" max="100" step="5"><span class="val" id="setEffectsV"></span></div></div>' +
		'</div>';
	document.body.appendChild(panel);

	function $(id) { return document.getElementById(id); }
	function buildResOptions() {
		var groups = {}, order = [];
		RES_LIST.forEach(function (r) {
			var g = aspectLabel(r.w, r.h);
			if (!groups[g]) { groups[g] = []; order.push(g); }
			groups[g].push(r);
		});
		var a = pickAutoRes();
		var html = '<option value="auto">Auto (this screen: ' + a.w + '×' + a.h + ')</option>';
		order.forEach(function (g) {
			html += '<optgroup label="' + g + '">';
			groups[g].forEach(function (r) {
				html += '<option value="' + r.w + 'x' + r.h + '">' + r.w + '×' + r.h + (r.note ? ' (' + r.note + ')' : '') + '</option>';
			});
			html += '</optgroup>';
		});
		return html;
	}
	function viewText(v) {
		if (v >= VIEW_MAX) return 'Unlimited';
		if (v == VIEW_GAME) return 'Normal';
		return (v < VIEW_GAME ? (v <= 24 ? 'Close' : 'Near') : (v < 70 ? 'Far' : 'Very far'));
	}
	function seg(id, val) {
		Array.prototype.forEach.call($(id).querySelectorAll('button'), function (b) { b.setAttribute('aria-pressed', b.dataset.v == String(val)); });
	}
	function render() {
		$('setLang').value = s.lang|0;
		$('setResolution').value = s.resolution;
		var res = resolveRes(s.resolution == 'auto' ? null : s.resolution);
		var game = gameSize(res, s.uiLines|0);
		$('setResolutionN').textContent = 'How sharp the picture is: the size the graphics card draws at (' + res.w + '×' + res.h + ', ' +
			aspectLabel(res.w, res.h) + '). Auto matches your monitor, so fullscreen is pixel-perfect. Higher uses more graphics memory. Changes straight away.';
		seg('setUiLines', s.uiLines|0);
		$('setUiLinesN').textContent = 'How big the HUD, menus and text are. The game is laid out at ' + game.w + '×' + game.h +
			((game.w != res.w || game.h != res.h) ? ' and scaled up ×' + (res.h / game.h).toFixed(2) + ' to the resolution, so the HUD stays the same size on any monitor.' :
				' with no scaling, so on a big monitor the HUD is small.') + ' Changes straight away.';
		seg('setScaleMode', window.ptDisplay ? window.ptDisplay.getScaleMode() : 'fit');
		seg('setQuality', s.quality);
		seg('setShadows', s.shadows ? 1 : 0);
		$('setShadowDark').value = Math.round(s.shadowDark*100);
		$('setShadowDarkV').textContent = Math.round(s.shadowDark*100) + '%';
		$('setShadowDark').disabled = !s.shadows;
		seg('setShadowQ', s.shadowQuality);
		Array.prototype.forEach.call($('setShadowQ').querySelectorAll('button'), function (b) { b.disabled = !s.shadows; });
		$('setView').value = s.view;
		$('setViewV').textContent = viewText(s.view);
		seg('setCameraInvert', s.cameraInvert ? 1 : 0);
		seg('setSmooth', s.smooth !== false ? 1 : 0);
		seg('setWxMode', s.wxOwn ? 1 : 0);
		seg('setFlakes', s.flakes !== false ? 1 : 0);
		$('setWeather').value = s.wxKind;
		$('setWeather').disabled = !s.wxOwn;
		weatherNote();
		$('setMusicOn').checked = s.musicOn;
		$('setMusic').value = s.music; $('setMusic').disabled = !s.musicOn;
		$('setMusicV').textContent = s.musicOn ? s.music + '%' : 'Off';
		$('setEffectsOn').checked = s.effectsOn;
		$('setEffects').value = s.effects; $('setEffects').disabled = !s.effectsOn;
		$('setEffectsV').textContent = s.effectsOn ? s.effects + '%' : 'Off';
	}
	function change() { save(); pushLive(); render(); }
	// the server's weather where you are now (weather.cpp writes Module.ptWeatherNow)
	function weatherNote() {
		var w = Module.ptWeatherNow, now = '';
		if (w && w.name) {
			var left = Math.max(0, Math.round(w.secs - (Date.now() - w.at)/1000));
			now = 'Server weather here now: ' + w.name + (w.secs ? ' (changes in ' + (left >= 60 ? Math.ceil(left/60) + ' min' : left + ' s') + ')' : '') + '. ';
		}
		$('setWeatherN').textContent = s.wxOwn
			? now + 'Only you see your own weather. It shows behind the login screen too; dungeons stay dry.'
			: (now || 'Log in to see the server weather. ') + 'Changes every few minutes, the same for everyone online. Snow in the ice fields, dust in the desert.';
	}
	setInterval(function () { if (!panel.hidden) weatherNote(); }, 1000);

	$('setQuality').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.quality = v; change(); } });
	$('setShadows').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.shadows = v == '1'; change(); } });
	$('setSmooth').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.smooth = v == '1'; change(); } });
	$('setShadowQ').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.shadowQuality = +v; change(); } });
	// sliders: while dragging (input) and when let go (change)
	function slider(id, set) {
		['input', 'change'].forEach(function (t) { $(id).addEventListener(t, function () { set(+this.value); change(); }); });
	}
	slider('setShadowDark', function (v) { s.shadowDark = v/100; });
	slider('setView', function (v) { s.view = v; });
	$('setCameraInvert').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.cameraInvert = v == '1'; change(); } });
	slider('setMusic', function (v) { s.music = v; });
	slider('setEffects', function (v) { s.effects = v; });
	$('setFlakes').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.flakes = v == '1'; change(); } });
	$('setWxMode').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v) { s.wxOwn = v == '1'; change(); } });
	$('setWeather').addEventListener('change', function () { s.wxKind = +this.value; change(); });
	$('setLang').addEventListener('change', function () { s.lang = +this.value; change(); });
	$('setResolution').addEventListener('change', function () { s.resolution = this.value; change(); pushDisplay(); });
	$('setUiLines').addEventListener('click', function (e) { var v = e.target.dataset && e.target.dataset.v; if (v != null) { s.uiLines = +v; change(); pushDisplay(); } });
	$('setScaleMode').addEventListener('click', function (e) {
		var v = e.target.dataset && e.target.dataset.v;
		if (v && window.ptDisplay) { window.ptDisplay.setScaleMode(v); render(); }
	});
	$('setMusicOn').addEventListener('change', function () { s.musicOn = this.checked; change(); });
	$('setEffectsOn').addEventListener('change', function () { s.effectsOn = this.checked; change(); });

	function show(v) { panel.hidden = !v; if (v) { render(); $('setClose').focus(); } else btn.focus(); }
	btn.addEventListener('click', function () { show(true); });
	panel.addEventListener('click', function (e) { if (e.target === panel || e.target.id == 'setClose') show(false); });
	document.addEventListener('keydown', function (e) { if (e.key == 'Escape' && !panel.hidden) { e.stopPropagation(); show(false); } }, true);
	// Mouse, touch and keys in the panel are for the panel, not the game: SDL listens
	// on the whole page (mouse-up on the document) and blocks the browser's own
	// handling of what it takes, which fought the sliders.
	['keydown', 'keyup', 'keypress', 'mousedown', 'mouseup', 'mousemove', 'click', 'dblclick', 'wheel', 'contextmenu',
	 'pointerdown', 'pointerup', 'pointermove', 'touchstart', 'touchmove', 'touchend'].forEach(function (t) {
		panel.addEventListener(t, function (e) { e.stopPropagation(); });
	});
})();
