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
 * @param road_stop_line_* The marked stop line at the selected traffic light.
 * @param front_axle_stop_line_* Where the front axle should stop, to preserve visibility.
 * @param timestamp_seconds Time of the estimation (utils::get_time_seconds()).
 */
struct TrafficLightData {
    bool valid = false;
    TrafficLightState state = TrafficLightState::Unknown;
    int light_id = -1;
    utils::Coordinates light_position{0.0, 0.0, 0.0};
    utils::Coordinates road_stop_line_point{0.0, 0.0, 0.0};
    utils::Coordinates road_stop_line_left{0.0, 0.0, 0.0};
    utils::Coordinates road_stop_line_right{0.0, 0.0, 0.0};
    utils::Coordinates front_axle_stop_line_point{0.0, 0.0, 0.0};
    utils::Coordinates front_axle_stop_line_left{0.0, 0.0, 0.0};
    utils::Coordinates front_axle_stop_line_right{0.0, 0.0, 0.0};
    double timestamp_seconds = 0.0;
};