// Site settings for the browser game (copied next to game.html).
//
// serverUrl: where the game server is.
//   ''          - solo: every player runs their own offline server inside the browser,
//                 progress is kept in the browser (Export/Import saves buttons).
//   'ws.ashx'   - shared: everyone plays on the server.exe you run; IIS forwards the
//                 WebSocket at ws.ashx to server.exe (web.config rewrite rule, no ASP.NET),
//                 or web\serve.py bridges it when testing locally.
// This copy is the solo default for web\out. Don't copy it over the site's config.js, which
// uses 'ws.ashx'.
window.PT_CONFIG = {
	serverUrl: ''
};
