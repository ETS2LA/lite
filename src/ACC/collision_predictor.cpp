#include "collision_predictor.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace std;

namespace {

// half of the truck width plus half of a vehicle width
constexpr double full_contact_width = 2.3;
constexpr double minimum_contact_width = 1.3;
// the distance between the track center and the point where the truck touches the vehicle (m)
constexpr double contact_length = 3.0;
// the truck starts braking this long after the decision (s)
constexpr float reaction_seconds = 0.4f;
// playroom around the time a vehicle is in the band (s)
constexpr float time_margin_seconds = 0.25f;
constexpr double maximum_range = 90.0;
// a vehicle that brakes at least this hard is assumed to keep braking until it stands (m/s^2)
constexpr float braking_vehicle_deceleration = 0.8f;
constexpr double stop_line_clearance = 0.5;
// the truck stops this far in front of the contact point (m)
constexpr double stop_distance = 5.0;

}


float required_conflict_deceleration(
    const vector<MovingObject>& objects,
    float truck_speed,
    float wait_deceleration,
    float emergency_deceleration
) {
    if (truck_speed < 0.5f || wait_deceleration <= 0.0f) {
        return 0.0f;
    }
    for (const MovingObject& object : objects) {
        const double gap = object.along_position - contact_length;
        if (gap > maximum_range) {
            continue;
        }

        const double width = clamp(full_contact_width - 0.5 * object.position_sigma, minimum_contact_width, full_contact_width);

        // the time window in which the vehicle is inside the band
        const double side = abs(object.side_position);
        const double toward_speed = object.side_position > 0.0 ? -object.side_speed : object.side_speed;
        double window_begin = 0.0;
        double window_end = numeric_limits<double>::infinity();
        if (side > width) {
            if (toward_speed < 0.3) {
                continue;  // stays outside of the band
            }
            // a vehicle that brakes for a stop line stands still before it reaches the path
            if (object.deceleration > braking_vehicle_deceleration) {
                const double stopping_distance = toward_speed * toward_speed / (2.0 * object.deceleration);
                if (stopping_distance + stop_line_clearance < side - width) {
                    continue;
                }
            }
            window_begin = (side - width) / toward_speed;
            window_end = (side + width) / toward_speed;
        } else if (toward_speed > 0.3) {
            window_end = (side + width) / toward_speed;  // moves through the band and leaves on the far side
        } else if (toward_speed < -0.3) {
            window_end = (width - side) / -toward_speed;  // moves out of the band
        }
        window_begin -= time_margin_seconds;
        window_end += time_margin_seconds;

        // the truck reaches the contact point at constant speed after this time
        const double closing_speed = truck_speed - object.along_speed;
        if (closing_speed < 0.5) {
            continue;
        }
        const double arrival_seconds = gap / closing_speed;
        if (arrival_seconds < window_begin || arrival_seconds > window_end) {
            continue;  // the truck passes before the vehicle arrives or after it has left
        }

        // the deceleration that stops the truck stop_distance in front of the contact point (the
        // braking starts after the reaction time). The truck only brakes when this is as much as it
        // can wait with, so the braking starts at the last moment and then holds the stop point.
        const double braking_distance = gap - stop_distance - truck_speed * reaction_seconds;
        const double required = braking_distance > 0.5 ?
            truck_speed * truck_speed / (2.0 * braking_distance) :
            emergency_deceleration;
        if (required >= wait_deceleration) {
            return static_cast<float>(min(required, static_cast<double>(emergency_deceleration)));
        }
    }
    return 0.0f;
}
