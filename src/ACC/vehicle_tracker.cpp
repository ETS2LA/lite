#include "ACC/vehicle_tracker.h"

#include <algorithm>
#include <cmath>

using namespace std;


namespace {

// assumed unknown speed of a new vehicle (standard deviation, m/s)
constexpr double start_speed_deviation = 10.0;
// normal acceleration changes of traffic (standard deviation, m/s^2)
constexpr double base_acceleration_noise = 1.5;
constexpr double maximum_noise_scale = 30.0;
// filter of the signed innovations
constexpr double drift_rate = 0.25;
constexpr double drift_variance = drift_rate / (2.0 - drift_rate);
constexpr double drift_scale_factor = 0.3;
// position measurement noise (standard deviation, m)
constexpr double measurement_noise_fixed = 0.3;
constexpr double measurement_noise_per_meter = 0.01;
// the error of a distance from a camera image grows with the square of the distance
constexpr double measurement_noise_per_square_meter = 1.0 / 6000.0;
// squared normalised innovation (two axes) above which a measurement is an outlier
constexpr double outlier_threshold = 20.0;
constexpr int outliers_until_restart = 3;
constexpr double forget_seconds = 1.0;
constexpr double maximum_step_seconds = 0.5;
constexpr double forward_acceleration_filter_seconds = 0.5;

// confirmation means enough measurements over enough time with a known speed
constexpr int confirm_hits = 3;
constexpr double offset_filter_rate = 0.3;
// a track that made an unrealistic jump is not trusted for this long
constexpr double outlier_distrust_seconds = 0.5;
constexpr float maximum_plausible_speed = 60.0f;

}


void VehicleTracker::start(Entry& entry, const VehicleMeasurement& measurement, const double time_seconds) {
    const double start_variance = start_speed_deviation * start_speed_deviation;
    const double noise = measurement_noise_fixed + measurement_noise_per_meter * measurement.distance +
        measurement_noise_per_square_meter * measurement.distance * measurement.distance;
    entry.axis_x = {measurement.position.x, 0.0, noise * noise, 0.0, start_variance};
    entry.axis_z = {measurement.position.z, 0.0, noise * noise, 0.0, start_variance};
    entry.last_time = time_seconds;
    entry.drift[0] = 0.0;
    entry.drift[1] = 0.0;
    entry.outliers = 0;
    entry.track.hits = 1;
    entry.track.age_seconds = 0.0f;
    entry.track.left_offset_x = static_cast<float>(measurement.left.x - measurement.position.x);
    entry.track.left_offset_z = static_cast<float>(measurement.left.z - measurement.position.z);
    entry.track.right_offset_x = static_cast<float>(measurement.right.x - measurement.position.x);
    entry.track.right_offset_z = static_cast<float>(measurement.right.z - measurement.position.z);
    entry.track.confirmed = false;
    entry.track.forward_speed = 0.0f;
    entry.track.forward_acceleration = 0.0f;
    entry.track.motion_acceleration = 0.0f;
    entry.previous_forward_speed = 0.0f;
    entry.previous_motion_speed = 0.0f;
}


void VehicleTracker::update(
    const vector<VehicleMeasurement>& measurements,
    const double time_seconds,
    const float forward_x,
    const float forward_z
) {
    for (auto iterator = entries_.begin(); iterator != entries_.end();) {
        if (time_seconds - iterator->second.last_time > forget_seconds) {
            iterator = entries_.erase(iterator);
        } else {
            ++iterator;
        }
    }

    for (const VehicleMeasurement& measurement : measurements) {
        auto found = entries_.find(measurement.id);
        if (found == entries_.end()) {
            Entry entry;
            entry.track.id = measurement.id;
            start(entry, measurement, time_seconds);
            entry.track.position = measurement.position;
            entries_[measurement.id] = entry;
            continue;
        }

        Entry& entry = found->second;
        const double dt = time_seconds - entry.last_time;
        if (dt <= 0.0) {
            continue;
        }
        if (dt > maximum_step_seconds) {
            start(entry, measurement, time_seconds);
            entry.track.position = measurement.position;
            continue;
        }

        const double drift_score = (entry.drift[0] * entry.drift[0] + entry.drift[1] * entry.drift[1]) / drift_variance;
        const double noise_scale = clamp(drift_score * drift_scale_factor, 1.0, maximum_noise_scale);
        const double process_variance = base_acceleration_noise * base_acceleration_noise * noise_scale;
        const double noise = measurement_noise_fixed + measurement_noise_per_meter * measurement.distance +
        measurement_noise_per_square_meter * measurement.distance * measurement.distance;
        const double measurement_variance = noise * noise;

        // predict both axes, then compare with the measurement
        Axis predicted[2] = {entry.axis_x, entry.axis_z};
        const double measured[2] = {measurement.position.x, measurement.position.z};
        double innovation[2];
        double innovation_variance[2];
        for (int index = 0; index < 2; ++index) {
            Axis& axis = predicted[index];
            axis.position += axis.velocity * dt;
            axis.covariance_position += 2.0 * dt * axis.covariance_cross + dt * dt * axis.covariance_velocity +
                process_variance * dt * dt * dt * dt / 4.0;
            axis.covariance_cross += dt * axis.covariance_velocity + process_variance * dt * dt * dt / 2.0;
            axis.covariance_velocity += process_variance * dt * dt;
            innovation[index] = measured[index] - axis.position;
            innovation_variance[index] = axis.covariance_position + measurement_variance;
        }
        const double normalised =
            innovation[0] * innovation[0] / innovation_variance[0] +
            innovation[1] * innovation[1] / innovation_variance[1];

        entry.last_time = time_seconds;
        entry.step_seconds = dt;
        entry.track.age_seconds += static_cast<float>(dt);

        if (normalised > outlier_threshold) {
            entry.last_outlier_time = time_seconds;
            // the prediction is kept, only a series of outliers restarts the track
            entry.axis_x = predicted[0];
            entry.axis_z = predicted[1];
            if (++entry.outliers >= outliers_until_restart) {
                start(entry, measurement, time_seconds);
                entry.track.position = measurement.position;
            }
            continue;
        }
        entry.outliers = 0;
        entry.drift[0] += drift_rate * (innovation[0] / sqrt(innovation_variance[0]) - entry.drift[0]);
        entry.drift[1] += drift_rate * (innovation[1] / sqrt(innovation_variance[1]) - entry.drift[1]);

        for (int index = 0; index < 2; ++index) {
            Axis& axis = predicted[index];
            const double gain_position = axis.covariance_position / innovation_variance[index];
            const double gain_velocity = axis.covariance_cross / innovation_variance[index];
            axis.position += gain_position * innovation[index];
            axis.velocity += gain_velocity * innovation[index];
            const double old_position = axis.covariance_position;
            const double old_cross = axis.covariance_cross;
            axis.covariance_position = old_position - gain_position * old_position;
            axis.covariance_cross = old_cross - gain_position * old_cross;
            axis.covariance_velocity -= gain_velocity * old_cross;
        }
        entry.axis_x = predicted[0];
        entry.axis_z = predicted[1];
        ++entry.track.hits;

        VehicleTrack& track = entry.track;
        const float rate = static_cast<float>(offset_filter_rate);
        track.left_offset_x += rate * (static_cast<float>(measurement.left.x - measurement.position.x) - track.left_offset_x);
        track.left_offset_z += rate * (static_cast<float>(measurement.left.z - measurement.position.z) - track.left_offset_z);
        track.right_offset_x += rate * (static_cast<float>(measurement.right.x - measurement.position.x) - track.right_offset_x);
        track.right_offset_z += rate * (static_cast<float>(measurement.right.z - measurement.position.z) - track.right_offset_z);
        track.position = {entry.axis_x.position, measurement.position.y, entry.axis_z.position};
        track.velocity_x = static_cast<float>(entry.axis_x.velocity);
        track.velocity_z = static_cast<float>(entry.axis_z.velocity);
        track.speed_uncertainty = static_cast<float>(sqrt(max(
            0.0, 0.5 * (entry.axis_x.covariance_velocity + entry.axis_z.covariance_velocity)
        )));
    }

    // speeds along the driving direction, and their change
    for (auto& [id, entry] : entries_) {
        VehicleTrack& track = entry.track;
        if (entry.last_time != time_seconds) {
            continue;
        }
        const float forward = max(0.0f, track.velocity_x * forward_x + track.velocity_z * forward_z);
        const float speed = min(forward, maximum_plausible_speed);
        if (track.hits <= 2) {
            track.forward_speed = speed;
            track.forward_acceleration = 0.0f;
        } else {
            const double step = max(0.001, entry.step_seconds);
            const float rate = static_cast<float>(1.0 - exp(-step / forward_acceleration_filter_seconds));
            const float raw = (speed - track.forward_speed) / static_cast<float>(step);
            track.forward_acceleration += rate * (raw - track.forward_acceleration);
            track.forward_speed = speed;
        }
        const float motion_speed = hypot(track.velocity_x, track.velocity_z);
        if (track.hits <= 2) {
            track.motion_acceleration = 0.0f;
        } else {
            const double step = max(0.001, entry.step_seconds);
            const float rate = static_cast<float>(1.0 - exp(-step / forward_acceleration_filter_seconds));
            const float raw = (motion_speed - entry.previous_motion_speed) / static_cast<float>(step);
            track.motion_acceleration += rate * (raw - track.motion_acceleration);
        }
        entry.previous_motion_speed = motion_speed;
        track.confirmed = track.hits >= confirm_hits && time_seconds - entry.last_outlier_time > outlier_distrust_seconds;
    }
    for (auto& [id, entry] : entries_) {
        entry.track.seconds_since_update = static_cast<float>(max(0.0, time_seconds - entry.last_time));
    }
}


vector<const VehicleTrack*> VehicleTracker::tracks() const {
    vector<const VehicleTrack*> result;
    result.reserve(entries_.size());
    for (const auto& [id, entry] : entries_) {
        result.push_back(&entry.track);
    }
    return result;
}


