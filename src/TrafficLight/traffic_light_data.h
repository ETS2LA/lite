#pragma once

#include "utils.h"


enum class TrafficLightState {
    Unknown,
    Red,
    Yellow,
    Green
};

/**
 * The traffic light that belongs to the truck, published by the position estimation.
 * All stop points are world coordinates on the wheel trajectory (reference: the start of the wheel trajectory).
 * @param valid True if a traffic light that belongs to the truck is known.
 * @param state State of that traffic light.
 * @param light_id Tracker id of the traffic light (-1 when the light is only remembered).
 * @param light_position World position of the traffic light.
 * @param normal_stop_* Where the truck would normally stop (point on the path, left and right end of the line).
 * @param real_stop_* Where the truck has to stop to keep the traffic light in view.
 * @param timestamp_seconds Time of the estimation (utils::get_time_seconds()).
 */
struct TrafficLightData {
    bool valid = false;
    TrafficLightState state = TrafficLightState::Unknown;
    int light_id = -1;
    utils::Coordinates light_position{0.0, 0.0, 0.0};
    utils::Coordinates normal_stop_point{0.0, 0.0, 0.0};
    utils::Coordinates normal_stop_left{0.0, 0.0, 0.0};
    utils::Coordinates normal_stop_right{0.0, 0.0, 0.0};
    utils::Coordinates real_stop_point{0.0, 0.0, 0.0};
    utils::Coordinates real_stop_left{0.0, 0.0, 0.0};
    utils::Coordinates real_stop_right{0.0, 0.0, 0.0};
    double timestamp_seconds = 0.0;
};