-- RR2 (Rec Room 2) — Gameplay scripting / room logic plugins
--
-- These scripts are loaded per-room by the gateway (or a standalone Lua host).
-- Each Rec Room 2 room gets its own sandbox environment.

local Room = {}
Room.__index = Room

function Room.new(name)
  local self = setmetatable({}, Room)
  self.name = name
  self.players = {}          -- id -> { id, name, avatar, emote, seated }
  self.tick = 0
  self.hooks = {
    on_player_join = {},
    on_player_leave = {},
    on_emote = {},
    on_chat = {},
    on_tick = {},
  }
  return self
end

function Room:on(event, fn)
  assert(self.hooks[event], "unknown event: " .. tostring(event))
  table.insert(self.hooks[event], fn)
end

function Room:emit(event, ...)
  for _, fn in ipairs(self.hooks[event]) do
    local ok, err = pcall(fn, self, ...)
    if not ok then
      print(("[lua] script error in %s/%s: %s"):format(self.name, event, err))
    end
  end
end

function Room:add_player(player_id, player_name, avatar)
  self.players[player_id] = {
    id = player_id,
    name = player_name,
    avatar = avatar or "default",
    emote = nil,
    seated = false,
  }
  self:emit("on_player_join", player_id, player_name)
end

function Room:remove_player(player_id)
  if self.players[player_id] then
    self.players[player_id] = nil
    self:emit("on_player_leave", player_id)
  end
end

function Room:set_emote(player_id, emote)
  local p = self.players[player_id]
  if p then
    p.emote = emote
    self:emit("on_emote", player_id, emote)
  end
end

function Room:chat(player_id, text)
  local p = self.players[player_id]
  local from = p and p.name or player_id
  self:emit("on_chat", from, text)
end

function Room:update(dt)
  self.tick = self.tick + 1
  self:emit("on_tick", dt)
end

function Room:player_count()
  local n = 0
  for _ in pairs(self.players) do n = n + 1 end
  return n
end

return Room
