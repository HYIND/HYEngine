-- TestScript.lua
-- 绕实体初始位置做圆周运动

require_components = {
    "Transform",
    "PlayerInput",
    "Controller"
}

local elapsedTime = 0.0
local fixedUpdateCount = 0

local initialPosition = vec3.new(0.0, 0.0, 0.0)

local radius = 3.0              -- 圆周半径
local angularSpeed = math.pi    -- 角速度：每秒半圈，单位 rad/s

function OnCreate()
    print("[Lua] OnCreate called")

    if not self:is_valid() then
        print("[Lua] ERROR: Entity is invalid")
        return
    end

    local success, pos = self:get_position()

    if success then
        initialPosition = pos
        print(string.format(
            "[Lua] Initial Position: (%.2f, %.2f, %.2f)",
            initialPosition.x, initialPosition.y, initialPosition.z
        ))
    else
        print("[Lua] ERROR: Entity has no Transform component")
    end
end

function OnUpdate(deltaTime)
    if not self:is_valid() then
        return
    end

    if self:is_key_down("W") then
        local success, dir = self:get_direction()
        if success then
            initialPosition = initialPosition + dir:normalize() * deltaTime;         
        end
    end


    elapsedTime = elapsedTime + deltaTime

    -- 根据经过的时间计算圆周位置
    local angle = angularSpeed * elapsedTime

    local pos = initialPosition + vec3.new(radius * math.cos(angle), 0, radius * math.sin(angle));

    local success = self:set_position(pos)

    if not success then
        print("[Lua] ERROR: Failed to set position")
        return
    end

    -- 每隔约 2 秒输出一次日志
    if elapsedTime >= 2.0 then
        elapsedTime = elapsedTime - 2.0
        print(string.format(
            "[Lua] Circular Motion: Position=(%.2f, %.2f, %.2f)",
            pos.x, pos.y, pos.z
        ))
    end
end

function OnFixedUpdate(fixedDeltaTime)
    fixedUpdateCount = fixedUpdateCount + 1

    if fixedUpdateCount % 60 == 0 then
        print(string.format(
            "[Lua] OnFixedUpdate: count=%d, dt=%.4f",
            fixedUpdateCount,
            fixedDeltaTime
        ))
    end
end

function OnDestroy()
    print("[Lua] OnDestroy called")
end