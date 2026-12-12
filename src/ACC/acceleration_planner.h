#pragma once

#include "Controller/acceleration_controller.h"


struct PlannerInput {
    float dt = 0.05f;
    float ego_speed = 0.0f;
    float ego_acceleration = 0.0f;
    float set_speed = 0.0f;
    bool has_lead = false;
    float gap = 0.0f;
    float lead_speed = 0.0f;
    float lead_acceleration = 0.0f;
    VehicleCapability capability;
    // false for a lead that is not trusted yet, so the braking then stays moderate
    bool allow_hard = true;
    // deceleration (positive) that keeps the truck out of the paths of other vehicles, 0 when none
    float conflict_deceleration = 0.0f;
    // the truck has to stand still at a stop line
    bool has_stop = false;
    // distance from the truck to the stop line in meters
    float stop_distance = 0.0f;
};

enum class PlanMode {
    Free,
    Comfort,
    Firm,
    Hard
};

struct PlannerOutput {
    float target_acceleration = 0.0f;
    PlanMode mode = PlanMode::Free;
};


// Plans the acceleration the vehicle should have right now.
class AccelerationPlanner {
public:
    PlannerOutput update(const PlannerInput& input);
    void reset();

private:
    float command_ = 0.0f;
    // the last lead is kept for a short time when the detection drops out
    bool has_held_lead_ = false;
    float held_gap_ = 0.0f;
    float held_speed_ = 0.0f;
    float held_acceleration_ = 0.0f;
    float held_seconds_ = 0.0f;
    // how long a lead has been detected without a gap
    float presence_seconds_ = 0.0f;
    float conflict_seconds_ = 0.0f;
};