#pragma once

#include "utils.h"

#include <unordered_map>
#include <vector>


/**
 * One position measurement of a vehicle in world coordinates.
 * @param distance Distance between the camera and the vehicle, the measurement noise grows with it.
 */
struct VehicleMeasurement {
    int id = -1;
    utils::Coordinates position{0.0, 0.0, 0.0};
    // the ends of the line that stands for the width of the vehicle
    utils::Coordinates left{0.0, 0.0, 0.0};
    utils::Coordinates right{0.0, 0.0, 0.0};
    float distance = 0.0f;
};

/**
 * What is known about one vehicle. Speed and acceleration are along the driving direction of the
 * truck, a vehicle that drives backwards or towards the truck counts as standing still.
 * @param confirmed True when the vehicle was seen often enough and its speed is known well enough
 *                  to be trusted for braking decisions.
 */
struct VehicleTrack {
    int id = -1;
    utils::Coordinates position{0.0, 0.0, 0.0};
    float velocity_x = 0.0f;
    float velocity_z = 0.0f;
    float speed_uncertainty = 0.0f;
    // the ends of the width line relative to the position (smoothed over the measurements)
    float left_offset_x = 0.0f;
    float left_offset_z = 0.0f;
    float right_offset_x = 0.0f;
    float right_offset_z = 0.0f;
    // time since the last measurement, the position can be extrapolated with the velocity
    float seconds_since_update = 0.0f;
    float forward_speed = 0.0f;
    float forward_acceleration = 0.0f;
    // change of the speed along the own movement direction (negative while braking, filtered)
    float motion_acceleration = 0.0f;
    float age_seconds = 0.0f;
    int hits = 0;
    bool confirmed = false;
};


/**
 * Tracks the movement of every vehicle with one Kalman filter each (constant velocity model).
 *
 * The filter is what gives both a low latency and a good accuracy:
 *   - the measurement noise grows with the distance, far objects are trusted less
 *   - the process noise adapts, while the measurements keep disagreeing with the prediction
 *     (a vehicle brakes or accelerates) the filter follows faster, while they agree it smooths strongly
 *   - a measurement that is far away from the prediction is an outlier and ignored, only when
 *     several in a row disagree the track is restarted at the new position (id swap, wrong detection)
 *   - a new vehicle starts without a speed. A standing vehicle is therefore seen as standing after
 *     a few measurements, there is no slow smoothing of an assumed start speed.
 */
class VehicleTracker {
public:
    /**
     * @param forward_x X of the driving direction of the truck (unit vector, horizontal).
     * @param forward_z Z of the driving direction of the truck.
     */
    void update(
        const std::vector<VehicleMeasurement>& measurements,
        double time_seconds,
        float forward_x,
        float forward_z
    );
    std::vector<const VehicleTrack*> tracks() const;

private:
    struct Axis {
        double position = 0.0;
        double velocity = 0.0;
        double covariance_position = 0.0;
        double covariance_cross = 0.0;
        double covariance_velocity = 0.0;
    };
    struct Entry {
        VehicleTrack track;
        Axis axis_x;
        Axis axis_z;
        double last_time = 0.0;
        double step_seconds = 0.05;
        double drift[2] = {0.0, 0.0};
        int outliers = 0;
        double last_outlier_time = -1e9;
        float previous_forward_speed = 0.0f;
        float previous_motion_speed = 0.0f;
    };

    static void start(Entry& entry, const VehicleMeasurement& measurement, double time_seconds);

    std::unordered_map<int, Entry> entries_;
};