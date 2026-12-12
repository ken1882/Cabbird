-- EasyRotation game-side module. The EasyRotation plugin installs this chunk into the game's
-- xLua VM and calls CabbirdEasyRotation.tick once per Game frame while it is active.
-- Every name below is a public C# member read through xLua (generated wrapper or reflection),
-- not layout data. A member that cannot be read is reported once and treated as nil.
local M = {}

local BigWorld = CS.Lens.Gameplay.Modules.BigWorld
local Time = CS.UnityEngine.Time

-- Compared between frames and printed in this order; the per-frame skill frame is printed
-- with each change but never triggers one by itself.
local FIELDS = {
  "hero", "entity", "attackSkill", "lastNormal", "nextSlot",
  "slotSkill", "slotIndex", "slotSub",
  "cur", "curSlot", "curSub", "last", "state",
  "cont", "contGroup", "contIndex", "nextId", "nextIndex",
}
local PENDING_FRAMES = 30

local lines = {}
local reported = {}
local previous = nil
local normal = {}           -- [hero] = { [skillId] = true }: Attack-slot skill and its combo continuations
local pending = nil
local attackSlot = nil
local slotResolved = false
local trace = false         -- verbose: state changes and replacements are logged only then

local function log(format, ...)
  lines[#lines + 1] = string.format(format, ...)
end

local function note(format, ...)
  if trace then log(format, ...) end
end

local function report(name, err)
  if not reported[name] then
    reported[name] = true
    log("read failed: %s: %s", name, tostring(err))
  end
end

local function get(object, name)
  if object == nil then return nil end
  local ok, value = pcall(function() return object[name] end)
  if ok then return value end
  report(name, value)
  return nil
end

local function invoke(object, name, ...)
  if object == nil then return nil end
  local count, args = select("#", ...), { ... }
  local ok, value = pcall(function() return object[name](object, table.unpack(args, 1, count)) end)
  if ok then return value end
  report(name, value)
  return nil
end

-- xLua hands enums over as userdata unless the enum is GC-optimised to a number.
local function number(value)
  if value == nil or type(value) == "number" then return value end
  local ok, result = pcall(function() return CS.System.Convert.ToInt32(value) end)
  if ok and type(result) == "number" then return result end
  ok, result = pcall(function() return value:GetHashCode() end)
  if ok and type(result) == "number" then return result end
  return nil
end

local function text(value)
  if value == nil then return nil end
  return tostring(value)
end

local function resolveAttackSlot()
  if not slotResolved then
    slotResolved = true
    attackSlot = number(get(BigWorld.ESkillSlotType, "Attack"))
    note("ESkillSlotType.Attack = %s", tostring(attackSlot))
  end
  return attackSlot
end

local function controlledHero()
  local handle = get(BigWorld.EntityManager, "ControllingHeroEntity")
  if handle == nil or not invoke(handle, "IsValid") then return nil end
  local data = get(get(handle, "entity"), "data")
  if data == nil then return nil end
  return handle, data
end

local function snapshot(data)
  local s = {}
  s.hero = get(data, "configId")
  s.entity = get(data, "entityId")
  local property = get(data, "skillProperty")
  s.attackSkill = get(property, "attackSkillId")
  s.lastNormal = get(property, "lastCastNormalAttackId")
  s.nextSlot = get(property, "nextSkillSlot")
  if attackSlot ~= nil then
    local skill = invoke(property, "GetSkillBySlot", attackSlot)
    s.slotSkill = get(skill, "id")
    local player = get(skill, "skillPlayer")
    s.slotIndex = get(player, "skillIndex")
    s.slotSub = get(player, "currentSubSkillIndex")
  end
  local sync = get(data, "skillSyncInfo")
  s.cur = get(sync, "curSkillId")
  s.curSlot = get(sync, "curSkillSlot")
  s.last = get(sync, "lastSkillId")
  s.state = text(get(sync, "skillState"))
  s.cont = get(sync, "inContinuousAttack")
  s.contGroup = get(sync, "nextContinuousAttackGroupId")
  s.contIndex = get(sync, "nextContinuousAttackGroupIndex")
  s.nextId = get(sync, "nextSkillId")
  s.nextIndex = get(sync, "nextSkillIndex")
  s.frame = get(sync, "curFrame")
  if s.cur ~= nil and s.cur ~= 0 then
    local current = invoke(property, "GetSkill", s.cur, false)
    s.curSub = get(get(current, "skillPlayer"), "currentSubSkillIndex")
  end
  return s
end

local function stamp(frame, now, s)
  return string.format("f=%s t=%s skillFrame=%s", tostring(frame),
    type(now) == "number" and string.format("%.3f", now) or tostring(now), tostring(s.frame))
end

local function logChanges(before, s, frame, now)
  local parts = {}
  if before == nil or before.entity ~= s.entity then
    for _, key in ipairs(FIELDS) do parts[#parts + 1] = key .. "=" .. tostring(s[key]) end
    log("%s hero %s", stamp(frame, now, s), table.concat(parts, " "))
    return
  end
  for _, key in ipairs(FIELDS) do
    if before[key] ~= s[key] then
      parts[#parts + 1] = key .. " " .. tostring(before[key]) .. "->" .. tostring(s[key])
    end
  end
  if #parts > 0 then log("%s %s", stamp(frame, now, s), table.concat(parts, " ")) end
end

-- enabled: replace the normal attack a click asks for with the chosen follow-up hit;
-- verbose: log every state change and replacement (read failures are always reported, once each);
-- targets: [heroConfigId] = { entry = { skillId, index }, ["skillId#index"] = true, ... };
-- fresh: the last frame was not ticked, so the remembered state is stale.
-- Returns status and newline-separated log lines.
function M.tick(enabled, verbose, targets, fresh)
  lines = {}
  trace = verbose
  if fresh then previous, pending = nil, nil end
  local frame = get(Time, "frameCount")
  local now = get(Time, "time")
  local handle, data = controlledHero()
  if data == nil then
    if previous ~= nil then note("controlled hero lost") end
    previous, pending = nil, nil
    return "nohero", table.concat(lines, "\n")
  end
  resolveAttackSlot()
  local s = snapshot(data)
  local before = previous
  if before ~= nil and before.entity ~= s.entity then
    before, pending = nil, nil
  end
  if verbose then logChanges(before, s, frame, now) end

  -- A click queues the next skill (nextSkillId/Index) and the game starts it on the next frame,
  -- or starts a fresh normal attack directly. Inside the short ContinuousAttack window a click
  -- queues the next normal attack; a later click queues the follow-up instead.
  local queued = before ~= nil and s.nextId ~= nil and s.nextId > 0 and
    (s.nextId ~= before.nextId or s.nextIndex ~= before.nextIndex)
  local known = normal[s.hero]
  if known == nil then
    known = {}
    normal[s.hero] = known
  end
  if s.attackSkill ~= nil and s.attackSkill > 0 then known[s.attackSkill] = true end
  -- A buffered click can consume the window in the frame it opens, so cont=true is not always seen.
  if s.contGroup ~= nil and s.contGroup > 0 then known[s.contGroup] = true end

  if pending ~= nil then
    if s.cur == pending.id and s.curSub == pending.index then
      note("%s follow-up started: skill %s index %s after %s frames", stamp(frame, now, s),
        tostring(s.cur), tostring(s.curSub), tostring(frame - pending.frame))
      pending = nil
    elseif type(frame) ~= "number" or frame - pending.frame > PENDING_FRAMES then
      note("%s follow-up did not start within %d frames: skill %s index %s state %s", stamp(frame, now, s),
        PENDING_FRAMES, tostring(s.cur), tostring(s.curSub), tostring(s.state))
      pending = nil
    end
  end

  -- chosen = { entry = { id, index }, ["id#index"] = true, ... } for the current hero.
  local chosen = targets and s.hero ~= nil and targets[s.hero] or nil
  local into = nil  -- the normal attack the click asked for: queued, or started directly
  if before ~= nil then
    if queued and known[s.nextId] then
      into = { s.nextId, s.nextIndex, "queued" }
    elseif s.cur ~= nil and s.cur ~= before.cur and known[s.cur] then
      into = { s.cur, s.curSub, "started" }
    end
  end
  local replacement = nil
  -- A click that already leads into the follow-up skill is the game's own follow-up, e.g. the
  -- hits it grants after the hero's skill; those are never replaced.
  if enabled and chosen ~= nil and chosen.entry ~= nil and into ~= nil and into[1] ~= chosen.entry[1] and
     pending == nil and before.cur ~= nil and before.cur > 0 then
    local nextHit = before.curSub ~= nil and (tostring(before.cur) .. "#" .. tostring(before.curSub + 1)) or nil
    if before.cur == before.attackSkill and into[3] == "queued" then
      replacement = chosen.entry
    elseif chosen[tostring(before.cur) .. "#" .. tostring(before.curSub)] and nextHit ~= nil and chosen[nextHit] then
      replacement = { before.cur, before.curSub + 1 }
    end
  end
  if replacement ~= nil and not (into[1] == replacement[1] and into[2] == replacement[2]) then
    local ok, err = pcall(function() BigWorld.SkillUtility.CastNextSkill(handle, replacement[1], replacement[2]) end)
    if not ok then report("CastNextSkill", err) end
    note("%s replace %s normal attack %s index %s after skill %s index %s -> follow-up %s index %s: %s",
      stamp(frame, now, s), into[3], tostring(into[1]), tostring(into[2]), tostring(before.cur),
      tostring(before.curSub), tostring(replacement[1]), tostring(replacement[2]),
      ok and "requested" or ("failed " .. tostring(err)))
    if ok and type(frame) == "number" then pending = { id = replacement[1], index = replacement[2], frame = frame } end
  end

  previous = s
  return "ok", table.concat(lines, "\n")
end

rawset(_G, "CabbirdEasyRotation", M)
return "installed"
