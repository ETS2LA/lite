#pragma once



#include <vector>


struct PathPoint {
    double x = 0.0;
    double z = 0.0;
    float distance = 0.0f;
};

struct MovingObject {
    // sideways distance to the path (m), left/right does not matter
    double side_position = 0.0;
    // distance along the path from the front of the truck (m)
    double along_position = 0.0;
    float side_speed = 0.0f;
    // negative for an oncoming vehicle
    float along_speed = 0.0f;
    // how far the position can be off (m), the contact width shrinks with it
    float position_sigma = 0.0f;
    // how hard the vehicle brakes right now (m/s^2, 0 when it does not)
    float deceleration = 0.0f;
};

float required_conflict_deceleration(
    const std::vector<MovingObject>& objects,
    float truck_speed,
    float wait_deceleration,
    float emergency_deceleration
);
