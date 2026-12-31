-- RR2 (Rec Room 2) — Example room script: "Dance Party" hangout room
-- Shows how RR2 room scripts respond to players joining, emotes, and chat.

return function(room)
  local DANCE_EMOTES = { "wave", "floss", "robot", "shimmy", "backflip" }

  room:on("on_player_join", function(r, player_id, player_name)
    print(("[dance_party] %s entered %s"):format(player_name, r.name))
    -- Greet new players like a good host would.
    r:chat(player_id, "Welcome to the Dance Party room, " .. player_name .. "!")
  end)

  room:on("on_player_leave", function(r, player_id)
    print(("[dance_party] player %s left %s"):format(player_id, r.name))
  end)

  room:on("on_emote", function(r, player_id, emote)
    print(("[dance_party] %s is doing the %s!"):format(player_id, emote))
    -- If two or more players are dancing, hype the room up.
    local dancers = 0
    for _, p in pairs(r.players) do
      for _, e in ipairs(DANCE_EMOTES) do
        if p.emote == e then dancers = dancers + 1 break end
      end
    end
    if dancers >= 2 then
      print(("[dance_party] %d players dancing — the room is LIT 🔥"):format(dancers))
    end
  end)

  room:on("on_chat", function(r, from, text)
    -- Chat commands for the hangout room.
    if text == "!dance" then
      local pick = DANCE_EMOTES[math.random(#DANCE_EMOTES)]
      print(("[dance_party] %s starts doing the %s"):format(from, pick))
    elseif text == "!players" then
      print(("[dance_party] %s asks: %d players in room"):format(from, r:player_count()))
    end
  end)

  room:on("on_tick", function(r, dt)
    -- Every 30 seconds (~900 ticks at 30 Hz) the lights change color.
    if r.tick % 900 == 0 then
      print(("[dance_party] room lights shift color in %s"):format(r.name))
    end
  end)
end
