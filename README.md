# RR2 Servers — Rec Room 2

Server components for **Rec Room 2 (RR2)**, written across multiple languages.

## Components

| Folder | Language | Role |
|---|---|---|
| `gateway-server/` | TypeScript | Main game/lobby WebSocket gateway: rooms, chat, presence |
| `physics-server/` | C++ | Authoritative physics & player movement simulation |
| `scripting/` | Lua | Gameplay scripts & room logic plugins |
| `matchmaking/` | Python | Matchmaking, authentication, session tokens |
| `heartbeat/` | C | Tiny heartbeat/watchdog daemon |
| `stats-service/` | C# | Player stats & leaderboard API |

## Architecture

```
Client ──► gateway-server (TS, ws :8080)
              │
              ├──► physics-server (C++, TCP :9000)
              ├──► scripting (Lua, embedded / loaded per room)
              │
              ├──► matchmaking (Python, HTTP :5000)
              ├──► stats-service (C#, HTTP :6000)
              └──► heartbeat (C, UDP :9500)
```

## Quick start (Windows)

Double-click **`start_rr2_servers.bat`** — it checks for Node.js, Python, .NET,
g++ and gcc, compiles the C/C++ servers on first run, and launches every
available service in its own window on localhost.

## Running individually

Each component is standalone. See the README inside each folder.

- TypeScript: `npm install && npm start` (Node 18+)
- C++: `g++ -std=c++17 -O2 -o rr2-physics physics_server.cpp` (or use CMake)
- Python: `python matchmaking.py`
- C: `gcc -O2 -o rr2-heartbeat heartbeat_server.c -lws2_32` (Windows) / `-o rr2-heartbeat heartbeat_server.c` (Linux)
- C#: `dotnet run --project stats-service`
- Lua: scripts in `scripting/` are loaded by the gateway or run standalone via `lua host.lua`
