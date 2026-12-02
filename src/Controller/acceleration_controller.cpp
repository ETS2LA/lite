#include "Controller/acceleration_controller.h"

#include <algorithm>
#include <cmath>

using namespace std;


namespace {

constexpr float acceleration_filter_seconds = 0.08f;
constexpr float derived_window_seconds = 0.4f;
constexpr float learning_seconds = 2.0f;
constexpr float minimum_settled_seconds = 0.5f;
constexpr float minimum_learning_speed = 0.3f;
constexpr float reference_speed = 25.0f;
constexpr float brake_reference = 8.0f;
constexpr float retarder_reference = 0.4f;

// speeds at which the drive gain is learned, and the assumed shape before anything is learned,
// the acceleration per throttle is largest at low speed and falls with the speed
constexpr float knot_speeds[7] = {0.0f, 2.0f, 4.0f, 7.0f, 10.0f, 15.0f, 25.0f};
constexpr float knot_profile[7] = {2.4f, 1.8f, 1.35f, 1.1f, 1.0f, 0.90f, 0.85f};

// pedal acceleration above which the throttle opens or below which it closes again
constexpr float throttle_open = 0.12f;
constexpr float throttle_close = 0.03f;
// pedal acceleration range below the throttle range that is simply coasting
constexpr float coast_deceleration = 0.1f;
constexpr float brake_minimum = 0.005f;

// pedal acceleration change per second, converted to the pedal position with the learned gain
constexpr float throttle_rate_up = 4.0f;
constexpr float throttle_rate_down = 15.0f;
constexpr float brake_rate_up = 6.0f;
constexpr float brake_rate_up_emergency = 40.0f;
constexpr float brake_rate_down = 6.0f;

constexpr float trim_gain = 0.5f;
constexpr float trim_limit = 0.4f;
constexpr float trim_steady_difference = 0.3f;
constexpr float retarder_hold_seconds = 1.2f;
constexpr float trim_leak_seconds = 20.0f;

// the game keeps the vehicle at rest until the throttle is high enough. While the
// vehicle should accelerate from standstill but does not move, extra throttle is added.
constexpr float launch_speed = 0.15f;
constexpr float launch_minimum_target = 0.3f;
constexpr float launch_ramp_rate = 0.25f;
// the extra throttle starts after the vehicle did not move for this long
constexpr float launch_wait_seconds = 0.4f;
constexpr float launch_limit = 0.7f;
constexpr float launch_release_rate = 2.0f;
constexpr float standstill_enter_speed = 0.15f;
constexpr float standstill_leave_speed = 0.6f;
constexpr float retarder_min_speed = 3.0f;

constexpr float assist_speed_limit = 3.0f;
constexpr float assist_minimum_target = 0.3f;
constexpr float assist_shortfall_deadband = 0.15f;
constexpr float assist_rate = 5.0f;
constexpr float assist_limit = 3.0f;
constexpr float assist_decay_seconds = 0.5f;
constexpr int retarder_max_level = 5;

void slew(float& value, const float target, const float rate_up, const float rate_down, const float dt) {
    if (target > value) {
        value = min(target, value + rate_up * dt);
    } else {
        value = max(target, value - rate_down * dt);
    }
}

}


float AccelerationController::drive_gain_at(const float speed, int knots_out[2], float weights_out[2]) const {
    const float clamped = clamp(speed, knot_speeds[0], knot_speeds[gain_knot_count - 1]);
    int upper = 1;
    while (upper < gain_knot_count - 1 && knot_speeds[upper] < clamped) {
        ++upper;
    }
    const int lower = upper - 1;
    const float upper_weight = (clamped - knot_speeds[lower]) / (knot_speeds[upper] - knot_speeds[lower]);
    knots_out[0] = lower;
    knots_out[1] = upper;
    weights_out[0] = 1.0f - upper_weight;
    weights_out[1] = upper_weight;
    return drive_scale_ * (
        weights_out[0] * knot_profile[lower] * drive_ratio_[lower] +
        weights_out[1] * knot_profile[upper] * drive_ratio_[upper]
    );
}

float AccelerationController::drive_acceleration(const float speed) const {
    int knots[2];
    float weights[2];
    return drive_gain_at(speed, knots, weights);
}

float AccelerationController::resistance(const float speed) const {
    const float normalized = max(speed, 0.0f) / reference_speed;
    return resistance_constant_ + resistance_quadratic_ * normalized * normalized;
}

void AccelerationController::reset() {
    has_previous_ = false;
    speed_history_.clear();
    measured_acceleration_ = 0.0f;
    model_acceleration_ = 0.0f;
    settled_seconds_ = 0.0f;
    trim_ = 0.0f;
    low_speed_brake_assist_ = 0.0f;
    holding_ = false;
    throttle_active_ = false;
    last_output_ = {};
}


void AccelerationController::learn(const AccelerationInput& input, const float dt) {
    const float lag_factor = 1.0f - exp(-dt / max(0.7f * response_time_, 0.1f));
    lagged_throttle_ += lag_factor * (input.effective_throttle - lagged_throttle_);
    lagged_brake_ += lag_factor * (input.effective_brake - lagged_brake_);

    const bool still =
        input.retarder_level == previous_retarder_ &&
        input.effective_clutch < 0.05f &&
        abs(input.effective_throttle - lagged_throttle_) < 0.1f &&
        abs(input.effective_brake - lagged_brake_) < 0.08f;
    settled_seconds_ = still ? settled_seconds_ + dt : 0.0f;
    previous_retarder_ = input.retarder_level;

    if (input.speed < minimum_learning_speed || settled_seconds_ < minimum_settled_seconds) {
        return;
    }

    const float without_slope = measured_acceleration_ + input.slope_deceleration;
    const float resist = resistance(input.speed);
    const float throttle = lagged_throttle_;
    const float brake = lagged_brake_;
    const int level = input.retarder_level;
    const float rate = 1.0f - exp(-dt / learning_seconds);

    if (throttle < 0.01f && brake < 0.01f && level == 0) {
        if (input.speed < 1.5f) {
            return;
        }
        const float normalized = input.speed / reference_speed;
        const float squared = normalized * normalized;
        const float error = clamp(-without_slope, -0.2f, 2.0f) - resist;
        const float slow_rate = rate / (1.0f + squared * squared);
        resistance_constant_ = clamp(resistance_constant_ + slow_rate * error, 0.02f, 0.8f);
        resistance_quadratic_ = clamp(resistance_quadratic_ + slow_rate * error * squared, 0.0f, 1.2f);
    } else if (throttle > 0.03f && brake < 0.01f && level == 0) {
        int knots[2];
        float weights[2];
        const float gain = drive_gain_at(input.speed, knots, weights);
        const float predicted = gain * throttle - resist - input.slope_deceleration;
        const float error = clamp(measured_acceleration_ - predicted, -1.5f, 1.5f);

        const float scale_regressor = gain / drive_scale_ * throttle;
        drive_scale_ = clamp(
            drive_scale_ + rate * error * scale_regressor / (scale_regressor * scale_regressor + 0.01f),
            1.5f, 25.0f
        );
        for (int index = 0; index < 2; ++index) {
            const int knot = knots[index];
            const float regressor = weights[index] * drive_scale_ * knot_profile[knot] * throttle;
            drive_ratio_[knot] = clamp(
                drive_ratio_[knot] + 0.3f * rate * error * regressor / (regressor * regressor + 0.05f),
                0.4f, 2.5f
            );
        }
    } else if (throttle < 0.01f && (brake > 0.02f || level > 0)) {
        const float decelerating = -without_slope - resist;
        const float brake_input = brake * brake_reference;
        const float retarder_input = static_cast<float>(level) * retarder_reference;
        const float energy = brake_input * brake_input + retarder_input * retarder_input;
        if (energy > 0.1f) {
            const float predicted =
                brake_scale_ / brake_reference * brake_input +
                retarder_scale_ / retarder_reference * retarder_input;
            const float error = clamp(decelerating - predicted, -2.0f, 2.0f);
            const float step = rate * 2.0f * error / (energy + 0.1f);
            brake_scale_ = clamp(brake_scale_ + brake_reference * step * brake_input, 2.5f, 25.0f);
            retarder_scale_ = clamp(retarder_scale_ + retarder_reference * step * retarder_input, 0.1f, 1.2f);
        }
    }
}


void AccelerationController::learn_response(const AccelerationInput& input, const float dt) {
    const float steady =
        last_output_.throttle * drive_acceleration(input.speed) -
        last_output_.brake * brake_scale_ -
        static_cast<float>(last_output_.retarder_level) * retarder_scale_ -
        resistance(input.speed) - input.slope_deceleration;

    const float difference = steady - model_acceleration_;
    model_acceleration_ += (1.0f - exp(-dt / response_time_)) * difference;

    if (input.speed < minimum_learning_speed || last_output_.holding || abs(difference) < 0.5f) {
        return;
    }
    const float error = measured_acceleration_ - model_acceleration_;
    if (abs(error) < 0.1f) {
        return;
    }
    const bool vehicle_is_faster = (error > 0.0f) == (difference > 0.0f);
    response_time_ *= 1.0f + (vehicle_is_faster ? -0.2f : 0.2f) * dt;
    response_time_ = clamp(response_time_, 0.15f, 0.7f);
}


AccelerationOutput AccelerationController::compute_output(const AccelerationInput& input, const float dt) {
    AccelerationOutput output;
    const float speed = input.speed;
    const float target = input.target_acceleration;

    if (holding_) {
        if (target > 0.15f || abs(speed) > standstill_leave_speed) {
            holding_ = false;
        }
    } else if (abs(speed) < standstill_enter_speed && target <= 0.05f) {
        holding_ = true;
    }
    if (holding_) {
        output.holding = true;
        output.brake = clamp((abs(input.slope_deceleration) + 0.5f) / brake_scale_, 0.08f, 1.0f);
        trim_ = 0.0f;
        launch_boost_ = 0.0f;
        low_speed_brake_assist_ = 0.0f;
        throttle_active_ = false;
        return output;
    }

    const float resist = resistance(speed);
    const bool low_speed_braking = speed < assist_speed_limit && target < -assist_minimum_target;
    const float shortfall = measured_acceleration_ - lagged_target_;
    if (low_speed_braking && shortfall > assist_shortfall_deadband) {
        low_speed_brake_assist_ = min(
            low_speed_brake_assist_ + assist_rate * (shortfall - assist_shortfall_deadband) * dt, assist_limit);
    } else {
        low_speed_brake_assist_ -= low_speed_brake_assist_ * dt / assist_decay_seconds;
    }
    const float pedal = target + resist + input.slope_deceleration + trim_ - low_speed_brake_assist_;
    const float gain = max(drive_acceleration(speed), 1.0f);

    float throttle = 0.0f;
    float brake = 0.0f;
    int level = last_output_.retarder_level;
    const int steps = min(input.retarder_steps, retarder_max_level);
    level = clamp(level, 0, steps);

    throttle_active_ = pedal > (throttle_active_ ? throttle_close : throttle_open);

    bool in_coast_zone = false;
    if (throttle_active_) {
        throttle = clamp(pedal / gain, 0.0f, 1.0f);
        level = 0;
    } else if (-pedal < coast_deceleration) {
        in_coast_zone = true;
        level = 0;
    } else {
        const float wanted = -pedal;
        retarder_hold_ += dt;
        const int level_before = level;
        if (steps > 0 && speed > retarder_min_speed && retarder_hold_ >= retarder_hold_seconds) {
            while (level < steps && wanted - level * retarder_scale_ > 0.7f * retarder_scale_) {
                ++level;
            }
            while (level > 0 && wanted - level * retarder_scale_ < -0.4f * retarder_scale_) {
                --level;
            }
            if (level != level_before) {
                retarder_hold_ = 0.0f;
            }
        } else if (steps == 0 || speed <= retarder_min_speed) {
            level = 0;
        }
        const float active_level = static_cast<float>(min(input.retarder_level, steps));
        const float left_over = wanted - active_level * retarder_scale_;
        if (left_over > 0.0f) {
            brake = clamp(left_over / brake_scale_, 0.0f, 1.0f);
            if (brake < brake_minimum) {
                brake = 0.0f;
            }
        }
    }

    lagged_target_ += (1.0f - exp(-dt / max(response_time_, 0.2f))) * (target - lagged_target_);
    const float error = lagged_target_ - measured_acceleration_;
    const bool steady = abs(target - lagged_target_) < trim_steady_difference;
    const bool saturated =
        (last_output_.throttle >= 0.99f && error > 0.0f) ||
        (last_output_.brake >= 0.99f && error < 0.0f);
    if (!saturated && !in_coast_zone && steady) {
        trim_ += trim_gain * error * dt;
    }
    trim_ -= trim_ * dt / trim_leak_seconds;
    trim_ = clamp(trim_, -trim_limit, trim_limit);

    const float brake_up = (target < -3.0f ? brake_rate_up_emergency : brake_rate_up) / brake_scale_;
    float limited_throttle = last_output_.throttle;
    slew(limited_throttle, throttle, throttle_rate_up / gain, throttle_rate_down / gain, dt);
    float limited_brake = last_output_.brake;
    slew(limited_brake, brake, brake_up, brake_rate_down / brake_scale_, dt);

    const bool stuck_at_standstill = abs(speed) < launch_speed && target > launch_minimum_target &&
        measured_acceleration_ < 0.3f * target;
    stuck_seconds_ = stuck_at_standstill ? stuck_seconds_ + dt : 0.0f;
    if (stuck_at_standstill && stuck_seconds_ > launch_wait_seconds) {
        launch_boost_ = min(launch_boost_ + launch_ramp_rate * dt, launch_limit);
    } else if (!stuck_at_standstill) {
        launch_boost_ = max(launch_boost_ - launch_release_rate * dt, 0.0f);
    }
    output.throttle = clamp(limited_throttle + launch_boost_, 0.0f, 1.0f);
    output.brake = limited_brake;
    output.retarder_level = level;
    return output;
}


AccelerationOutput AccelerationController::update(const AccelerationInput& input) {
    if (input.dt <= 0.0f || input.dt > 0.2f) {
        has_previous_ = false;
        speed_history_.clear();
        return last_output_;
    }
    const float dt = input.dt;

    if (has_previous_ && abs(input.speed - previous_speed_) > 3.0f) {
        reset();
    }
    if (!has_previous_) {
        previous_speed_ = input.speed;
        speed_history_.clear();
        measured_acceleration_ = input.has_reported_acceleration ? input.reported_acceleration : 0.0f;
        model_acceleration_ = 0.0f;
        has_previous_ = true;
    }
    previous_speed_ = input.speed;
    clock_ += dt;

    if (input.has_reported_acceleration) {
        measured_acceleration_ += (1.0f - exp(-dt / acceleration_filter_seconds)) *
            (input.reported_acceleration - measured_acceleration_);
    } else {
        speed_history_.emplace_back(clock_, input.speed);
        while (speed_history_.size() > 2 && clock_ - speed_history_[1].first >= derived_window_seconds) {
            speed_history_.pop_front();
        }
        const float window = clock_ - speed_history_.front().first;
        if (window > 0.1f) {
            const float raw = (input.speed - speed_history_.front().second) / window;
            measured_acceleration_ += (1.0f - exp(-dt / 0.1f)) * (raw - measured_acceleration_);
        }
    }

    learn(input, dt);
    learn_response(input, dt);

    last_speed_ = input.speed;
    last_slope_ = input.slope_deceleration;
    last_retarder_steps_ = min(input.retarder_steps, retarder_max_level);

    last_output_ = compute_output(input, dt);
    return last_output_;
}


VehicleCapability AccelerationController::capability() const {
    VehicleCapability capability;
    const float speed = max(last_speed_, 0.0f);
    const float resist = resistance(speed);
    capability.max_acceleration = max(0.0f, 0.95f * drive_acceleration(speed) - resist - last_slope_);
    capability.max_deceleration = max(
        1.0f,
        0.9f * brake_scale_ + 0.9f * last_retarder_steps_ * retarder_scale_ + resist + last_slope_
    );
    capability.response_time = response_time_;
    return capability;
}


AccelerationInfo AccelerationController::info() const {
    return AccelerationInfo{
        .measured_acceleration = measured_acceleration_,
        .brake_scale = brake_scale_,
        .retarder_scale = retarder_scale_
    };
}