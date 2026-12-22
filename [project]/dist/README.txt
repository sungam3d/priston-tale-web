Priston Tale in the browser - shared server
===========================================

Full instructions are in README.md in the top folder of the repo:
  https://github.com/sungam3d/priston-tale-web#readme

They cover setting up IIS, starting the server, HTTPS for friends, and compiling
the game. This file only sums up how the parts fit together.


How it works
------------
Everyone who opens the website plays in one world. The game runs in the browser; the
world runs in server.exe on your Windows PC. IIS passes the game's connection on:

  browser <-WebSocket-> IIS (/ws.ashx) <-127.0.0.1:10017-> server.exe

server.exe answers WebSockets itself, on its game port + 10. The forwarding rule is in the
site's web.config.

IIS needs: WebSocket Protocol, URL Rewrite 2.1 and Application Request Routing 3.0 with its
proxy turned on. setup.ps1 in the repo's top folder installs all of it.
ASP.NET is NOT needed. (Older versions used an ASP.NET bridge, the file ws.ashx.)

HTTPS is required for other PCs: browsers only run the game on https:// pages, or on
http://localhost on the server itself.


The game server
---------------
- Run server.exe in the server folder and give it 1-2 minutes. It is a 64-bit program, and
  the SDL2.dll next to it must be the 64-bit one too.
- To stop it, run server_stop.bat or use the window's menu Quit: both save everyone first.
  Closing the window does not stop it; it only hides it to the tray icon.
- Ports 10007 and 10017 are only used inside the computer. Do not open them in the firewall.
- Accounts: the first login to an ID creates it and sets its password. To reset a password,
  delete DataServer\password\<ID>.pw in the server folder.
- Back up the DataServer folder (accounts and characters) now and then.
- Settings: server.ini, then restart server.exe.


Check it works
--------------
- https://your-site/ws.ashx in a browser should show "Bad Request": that is the normal answer
  to a plain visit. 404 means URL Rewrite is missing. 502 means server.exe is not running, or
  ARR's proxy is off.
- https://your-site/ should show the intro and the login screen.
