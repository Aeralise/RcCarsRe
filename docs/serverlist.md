# The internet list of games

<https://frankhun88453.github.io/RcCarsRe/> lists the network games that are open now. From 0.4.2 on, Join game shows them by
itself next to the games of your own network. There is no server behind it: everything runs on GitHub.

## Showing your game

1. Create a game and stay in its lobby.
2. Type `/list` in the chat. Your address (for example `1.2.3.4:2302`) is copied and the page opens in your browser. When
   the router has no UPnP the game does not know your public address: put it in yourself and forward the UDP port.
3. Open **Post my game on GitHub** and send the address as a comment. A free GitHub account is needed.

About a minute later the game is on the list. It is asked again about every 15 minutes (GitHub may take longer) and leaves the
list when it no longer answers.

**Your IP address becomes public** when you post it. The comment is deleted once it has been read, but people who follow the
project on GitHub may have received it by e-mail. For a game with friends only, give them the address yourself.

## What the game does

- Join game downloads one small text file, `servers.txt`, at most once a minute while the screen is open, and sends each address in it
  the same question it sends to the local network. Only a game that answers gets a row. Nothing about you is sent.
- `NetServerList=0` in `RcCarsRe.ini` switches it off.
- On Linux the file is fetched with the `curl` program.

## How it works

- `.github/workflows/servers.yml` runs when a comment is written in the issue with the label `server-list`, and every 15 minutes.
- `tools/serverlist/update.py` takes the addresses from the comments, deletes those comments, asks every game and writes the
  ones that answered. Only public IPv4 addresses with a port from 1024 on are asked, and only an address that answers as an
  RcCarsRe host is published.
- The page in `tools/serverlist/site` is published with GitHub Pages, together with `servers.txt` (for the game) and
  `servers.json` (for the page).

Test aids: `update.py --probe IP:PORT` asks one game; `RCCARSRE_SERVERLIST=<file>` lets the game read a local list.
