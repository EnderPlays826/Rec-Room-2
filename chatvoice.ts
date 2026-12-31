/**
 * RR2 (Rec Room 2) — Custom chat & voice networking layer
 *
 * Everything runs over the gateway's existing WebSocket connection — no
 * external services. Text chat has channels and per-room history; voice is
 * built as "voice rooms" with presence, speaking indicators, mute and kick.
 *
 * The client captures mic audio itself (e.g. web audio / opus chunks) and
 * sends binary frames; the gateway relays them to other players in the same
 * voice room. Binary frame layout (WebSocket binary message):
 *
 *   byte 0     : version (1)
 *   byte 1     : frame type (1 = voice opus chunk)
 *   bytes 2-3  : sequence number (uint16 BE)
 *   bytes 4-5  : payload length (uint16 BE)
 *   bytes 6..  : payload (opus-encoded audio chunk)
 *
 * The gateway prefixes each relayed frame with the sender's actor id
 * (uint32 BE inserted after byte 5, so relayed frames are 4 bytes longer)
 * and sends it to all other players in the voice room.
 *
 * JSON message shapes (client -> server):
 *   { type: "chat.send", channel: "room"|"global"|"whisper", text, to? }
 *   { type: "chat.history", channel }
 *   { type: "voice.join", room }            // join/switch voice room
 *   { type: "voice.leave" }
 *   { type: "voice.mute", muted: true|false } // mute own mic (relayed as state)
 *   { type: "voice.kick", target }          // remove target from voice room
 *
 * Server -> client (JSON):
 *   { type: "chat.message", channel, from, text [, to] }
 *   { type: "chat.history", channel, messages }
 *   { type: "voice.joined", room, members: [names] }
 *   { type: "voice.left", room }
 *   { type: "voice.member_joined", name }
 *   { type: "voice.member_left", name }
 *   { type: "voice.muted", name, muted }
 *   { type: "voice.kicked" }
 */

import type { WebSocket } from "ws";
import type { Player } from "./types.js";

const MAX_CHAT_HISTORY = 50;
const VOICE_FRAME_HEADER = 6;

type ChatMessage = { from: string; text: string; at: number };

export class ChatVoiceNetwork {
  // channel key -> history ("global", "room:<name>")
  private chatHistory = new Map<string, ChatMessage[]>();
  // voice room name -> member player ids
  private voiceRooms = new Map<string, Set<string>>();

  // Gateway injects these so this class stays decoupled from connection state.
  sendTo: (playerId: string, payload: object) => void = () => {};
  allPlayers: () => Iterable<Player> = function* () {};

  // ------------------------------------------------------------------ chat --

  chat(player: Player, channel: string, text: string, to?: string): void {
    const clean = String(text).slice(0, 280).trim();
    if (!clean) return;

    if (channel === "room") {
      if (!player.room) return;
      this.pushHistory(`room:${player.room}`, player.name, clean);
      this.broadcastRoom(player.room, {
        type: "chat.message",
        channel: "room",
        from: player.name,
        text: clean,
      });
    } else if (channel === "global") {
      this.pushHistory("global", player.name, clean);
      for (const p of this.allPlayers()) {
        this.sendTo(p.id, { type: "chat.message", channel: "global", from: player.name, text: clean });
      }
    } else if (channel === "whisper" && to) {
      this.sendTo(to, {
        type: "chat.message",
        channel: "whisper",
        from: player.name,
        to,
        text: clean,
      });
    }
  }

  history(player: Player, channel: string): void {
    const key = channel === "room" && player.room ? `room:${player.room}` : channel;
    player.socket.send(JSON.stringify({
      type: "chat.history",
      channel,
      messages: this.chatHistory.get(key) ?? [],
    }));
  }

  private pushHistory(key: string, from: string, text: string): void {
    let hist = this.chatHistory.get(key);
    if (!hist) { hist = []; this.chatHistory.set(key, hist); }
    hist.push({ from, text, at: Date.now() });
    if (hist.length > MAX_CHAT_HISTORY) hist.shift();
  }

  // ----------------------------------------------------------------- voice --

  voiceJoin(player: Player, roomName: string): void {
    this.voiceLeave(player);
    let room = this.voiceRooms.get(roomName);
    if (!room) { room = new Set(); this.voiceRooms.set(roomName, room); }
    room.add(player.id);
    player.voiceRoom = roomName;

    for (const memberId of room) {
      if (memberId === player.id) continue;
      const member = this.findPlayer(memberId);
      if (member) this.sendTo(member.id, { type: "voice.member_joined", name: player.name });
    }
    this.sendTo(player.id, {
      type: "voice.joined",
      room: roomName,
      members: [...room].map((id) => this.findPlayer(id)?.name ?? id),
    });
  }

  voiceLeave(player: Player): void {
    if (!player.voiceRoom) return;
    const room = this.voiceRooms.get(player.voiceRoom);
    if (room) {
      room.delete(player.id);
      for (const memberId of room) {
        const member = this.findPlayer(memberId);
        if (member) this.sendTo(member.id, { type: "voice.member_left", name: player.name });
      }
      if (room.size === 0) this.voiceRooms.delete(player.voiceRoom);
    }
    player.voiceRoom = null;
  }

  voiceMute(player: Player, muted: boolean): void {
    if (!player.voiceRoom) return;
    const room = this.voiceRooms.get(player.voiceRoom);
    for (const memberId of room ?? []) {
      if (memberId === player.id) continue;
      const member = this.findPlayer(memberId);
      if (member) this.sendTo(member.id, { type: "voice.muted", name: player.name, muted });
    }
  }

  voiceKick(player: Player, targetName: string): void {
    if (!player.voiceRoom) return;
    const room = this.voiceRooms.get(player.voiceRoom);
    for (const memberId of room ?? []) {
      const member = this.findPlayer(memberId);
      if (member && member.name === targetName && member.id !== player.id) {
        this.sendTo(member.id, { type: "voice.kicked" });
        this.voiceLeave(member);
        return;
      }
    }
  }

  /**
   * Relay a binary voice frame from one player to the rest of their voice room.
   * Frame layout is documented at the top of this file.
   */
  relayVoiceFrame(sender: Player, frame: Buffer): void {
    if (!sender.voiceRoom || frame.length < VOICE_FRAME_HEADER) return;
    if (frame[0] !== 1) return; // version
    if (frame[1] !== 1) return; // frame type: voice chunk

    const room = this.voiceRooms.get(sender.voiceRoom);
    if (!room) return;

    // Prefix sender name length + name so receivers know who is talking.
    const nameBytes = Buffer.from(sender.name, "utf8");
    const out = Buffer.alloc(2 + nameBytes.length + frame.length);
    out.writeUInt16BE(nameBytes.length, 0);
    nameBytes.copy(out, 2);
    frame.copy(out, 2 + nameBytes.length);

    for (const memberId of room) {
      if (memberId === sender.id) continue;
      const member = this.findPlayer(memberId);
      if (member) member.socket.send(out, { binary: true });
    }
  }

  // ---------------------------------------------------------------- helpers --

  private findPlayer(playerId: string): Player | null {
    for (const p of this.allPlayers()) if (p.id === playerId) return p;
    return null;
  }

  private broadcastRoom(roomName: string, payload: object): void {
    for (const p of this.allPlayers()) {
      if (p.room === roomName) this.sendTo(p.id, payload);
    }
  }

  broadcastSystem(payload: object): void {
    for (const p of this.allPlayers()) this.sendTo(p.id, payload);
  }
}
