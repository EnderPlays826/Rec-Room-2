-- RR2 (Rec Room 2) — Lua host
-- Minimal standalone host that loads room.lua + a room script and runs the
-- room loop, useful for testing without the gateway running.

local Room = require("room")

local room = Room.new("dance-party-1")

-- Load the Dance Party room script and register its handlers.
local dance_party = dofile("games/dance_party.lua")
dance_party(room)

room:add_player("player_abc", "Alice", "robot")
room:add_player("player_def", "Bob", "classic")

-- Simulate a few frames.
for i = 1, 60 do
  room:update(1 / 30)
end

-- Players start emoting.
room:set_emote("player_abc", "floss")
room:set_emote("player_def", "robot")

for i = 1, 60 do
  room:update(1 / 30)
end

room:chat("player_def", "!dance")
room:chat("player_def", "!players")
room:remove_player("player_def")

print(("[host] done, %d players remain"):format(room:player_count()))
