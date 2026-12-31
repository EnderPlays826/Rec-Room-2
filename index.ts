/**
 * RR2 (Rec Room 2) — Gateway Server
 *
 * Custom multiplayer networking over plain WebSockets — no external services:
 *   - Rooms: join/leave, presence, movement relay
 *   - Text chat: room / global / whisper channels with history
 *   - Voice chat: custom voice rooms with binary audio relay, mute & kick
 *
 * See chatvoice.ts for the message protocol and binary voice frame layout.
 */
import { WebSocketServer, WebSocket } from "ws";
import { ChatVoiceNetwork } from "./chatvoice.js";
import type { Player } from "./types.js";

const PORT = Number(process.env.RR2_PORT ?? 8080);

// Matchmaking issues session tokens; the gateway verifies them so only
// players with a real session get their account name (guests keep their name).
const MATCHMAKING_URL = process.env.RR2_MATCHMAKING_URL ?? "http://localhost:5000";

const players = new Map<string, Player>();
const net = new ChatVoiceNetwork();

net.sendTo = (playerId, payload) => {
  const p = players.get(playerId);
  if (p) p.socket.send(JSON.stringify(payload));
};
net.allPlayers = () => players.values();

function makeId(prefix: string): string {
  return `${prefix}_${Math.random().toString(36).slice(2, 10)}`;
}

function sendTo(socket: WebSocket, type: string, payload: object = {}) {
  socket.send(JSON.stringify({ type, ...payload }));
}

async function resolvePlayer(token: string | null, name: string): Promise<{ ok: boolean; user?: string; error?: string }> {
  if (!token) return { ok: true, user: name }; // guest mode
  try {
    const res = await fetch(`${MATCHMAKING_URL}/verify`, {
      method: "POST",
      headers: { Authorization: `Bearer ${token}` },
    });
    if (!res.ok) return { ok: false, error: "invalid or expired token" };
    const data = await res.json();
    return { ok: true, user: data.user };
  } catch {
    // matchmaking not running: allow guest play rather than hard-failing
    return { ok: true, user: name };
  }
}

const wss = new WebSocketServer({ port: PORT });

wss.on("connection", (socket) => {
  let playerId: string | null = null;
  let player: Player | null = null;

  socket.on("message", (raw, isBinary) => {
    // ---- binary voice frames are relayed without JSON parsing ----
    if (isBinary) {
      if (player) net.relayVoiceFrame(player, raw as Buffer);
      return;
    }

    let msg: any;
    try {
      msg = JSON.parse(raw.toString());
    } catch {
      sendTo(socket, "error", { message: "invalid JSON" });
      return;
    }

    switch (msg.type) {
      // ---------- session ----------
      case "join": {
        if (playerId) return;
        const name = String(msg.name ?? "Guest").slice(0, 24);
        resolvePlayer(msg.token ?? null, name).then((v) => {
          if (!v.ok) {
            sendTo(socket, "error", { message: v.error });
            socket.close();
            return;
          }
          playerId = makeId("player");
          player = {
            id: playerId,
            name: v.user ?? name,
            room: "",
            socket,
            voiceRoom: null,
            token: msg.token ?? null,
          };
          players.set(playerId, player);
          sendTo(socket, "welcome", { playerId, name: player.name });
          console.log(`[join] ${player.name} (${playerId})`);
        });
        return;
      }

      // ---------- rooms ----------
      case "join_room": {
        if (!player) return;
        const roomName = String(msg.room ?? "lobby").slice(0, 64).toLowerCase();
        if (player.room) net.voiceLeave(player);
        player.room = roomName;
        // Auto-join the voice room matching the game room (Rec Room style:
        // entering a room puts you in its voice channel).
        net.voiceJoin(player, roomName);
        sendTo(socket, "room_joined", { room: roomName });
        for (const p of players.values()) {
          if (p !== player && p.room === roomName) {
            p.socket.send(JSON.stringify({ type: "player_joined_room", name: player.name }));
            sendTo(socket, "player_in_room", { name: p.name });
          }
        }
        console.log(`[room] ${player.name} -> ${roomName}`);
        return;
      }

      case "leave_room": {
        if (!player) return;
        net.voiceLeave(player);
        const old = player.room;
        player.room = "";
        for (const p of players.values()) {
          if (p.room === old && p !== player) {
            p.socket.send(JSON.stringify({ type: "player_left_room", name: player.name }));
          }
        }
        return;
      }

      case "move": {
        if (!player) return;
        // Relay movement to others in the same room.
        for (const p of players.values()) {
          if (p !== player && p.room === player.room) {
            p.socket.send(JSON.stringify({
              type: "player_moved",
              name: player.name,
              position: msg.position ?? null,
              rotation: msg.rotation ?? null,
            }));
          }
        }
        return;
      }

      // ---------- text chat ----------
      case "chat.send": {
        if (!player) return;
        net.chat(player, String(msg.channel ?? "room"), String(msg.text ?? ""), msg.to);
        return;
      }

      case "chat.history": {
        if (!player) return;
        net.history(player, String(msg.channel ?? "room"));
        return;
      }

      // ---------- voice chat ----------
      case "voice.join": {
        if (!player) return;
        net.voiceJoin(player, String(msg.room ?? player.room ?? "lobby").slice(0, 64));
        return;
      }

      case "voice.leave": {
        if (!player) return;
        net.voiceLeave(player);
        return;
      }

      case "voice.mute": {
        if (!player) return;
        net.voiceMute(player, Boolean(msg.muted));
        return;
      }

      case "voice.kick": {
        if (!player) return;
        net.voiceKick(player, String(msg.target ?? ""));
        return;
      }

      case "list_rooms": {
        if (!playerId) return;
        const counts = new Map<string, number>();
        for (const p of players.values()) {
          if (p.room) counts.set(p.room, (counts.get(p.room) ?? 0) + 1);
        }
        sendTo(socket, "room_list", {
          rooms: [...counts.entries()].map(([name, players]) => ({ name, players })),
        });
        return;
      }

      default:
        sendTo(socket, "error", { message: `unknown type: ${msg.type}` });
    }
  });

  socket.on("close", () => {
    if (!player) return;
    net.voiceLeave(player);
    players.delete(player.id);
    console.log(`[leave] ${player.name} (${player.id})`);
  });
});

wss.on("listening", () => {
  console.log(`RR2 Gateway Server listening on ws://localhost:${PORT}`);
  console.log(`  rooms + movement + text chat + voice chat all on ws://localhost:${PORT}`);
});
