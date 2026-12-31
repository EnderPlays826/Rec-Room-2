import type { WebSocket } from "ws";

export type Player = {
  id: string;
  name: string;
  /** Game room the player is in ("" = lobby). */
  room: string;
  socket: WebSocket;
  /** Voice room the player is in, if any. */
  voiceRoom: string | null;
  /** Auth token from matchmaking (null = guest). */
  token: string | null;
};
