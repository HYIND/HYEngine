-- Periodic train pass for an elevated rail.
-- Attach this script to the train entity after placing it at the center of its rail segment.
-- The train travels along the entity's local -Z axis, transformed by its world rotation.

local TRAVEL_DISTANCE = 50.0
local TRAVEL_SECONDS = 8.0
local WAIT_AFTER_PASS_SECONDS = 5.0

local center_position = nil
local travel_direction = nil
local start_position = nil
local end_position = nil

local elapsed = 0.0
local wait_elapsed = 0.0
local is_travelling = true

local function SetTrainPosition(position)
    self:set_position(position)
end

function OnCreate()
    local position_ok, position = Transform.get_position(self)
    local direction_ok, local_forward_world = Transform.get_direction(self)

    if not position_ok or not direction_ok then
        is_travelling = false
        print("PeriodicRailTrain: unable to read the train Transform")
        return
    end

    center_position = position

    -- Transform.get_direction returns the entity's rotated local +Z direction.
    -- The rail's requested baseline is local -Z, so invert it after rotation.
    travel_direction = -local_forward_world

    local direction_length = travel_direction:length()
    if direction_length <= 0.0001 then
        is_travelling = false
        print("PeriodicRailTrain: invalid travel direction")
        return
    end
    travel_direction = travel_direction / direction_length

    start_position = center_position - travel_direction * TRAVEL_DISTANCE
    end_position = center_position + travel_direction * TRAVEL_DISTANCE

    -- Start the first pass immediately from 50 m behind the placement point.
    SetTrainPosition(start_position)
    elapsed = 0.0
    wait_elapsed = 0.0
    is_travelling = true
end

function OnUpdate(delta_seconds)
    if not is_travelling then
        return
    end

    if TRAVEL_SECONDS <= 0.0 then
        SetTrainPosition(end_position)
        is_travelling = false
        return
    end

    if elapsed < TRAVEL_SECONDS then
        elapsed = math.min(elapsed + delta_seconds, TRAVEL_SECONDS)
        local t = elapsed / TRAVEL_SECONDS
        SetTrainPosition(start_position + (end_position - start_position) * t)

        if elapsed >= TRAVEL_SECONDS then
            -- The full 10 second pause begins after the train reaches the far end.
            wait_elapsed = 0.0
        end
        return
    end

    wait_elapsed = wait_elapsed + delta_seconds
    if wait_elapsed >= WAIT_AFTER_PASS_SECONDS then
        SetTrainPosition(start_position)
        elapsed = 0.0
        wait_elapsed = 0.0
    end
end
