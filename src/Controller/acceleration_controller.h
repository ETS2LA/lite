#pragma once

#include <utility>
#include <deque>


// What the vehicle can currently do.
// All values are net accelerations of the vehicle (rolling resistance and slope included).
struct VehicleCapability {
    float max_acceleration = 0.4f;  // Strongest acceleration the drivetrain can give now (m/s^2).
    float max_deceleration = 2.5f;  // Strongest deceleration all brakes together can give now (m/s^2, positive).
    float response_time = 0.5f;  // Time constant between a changed command and the vehicle reacting (s).
};

// Input to the acceleration controller.
struct AccelerationInput {
    float dt = 0.0f;  // Simulation time since the last call in seconds.
    float speed = 0.0f;  // Speed in m/s, negative in reverse.
    float slope_deceleration = 0.0f;  // Gravity along the road, positive uphill (m/s^2).
    float target_acceleration = 0.0f;  // Wanted net acceleration of the vehicle (m/s^2).
    float effective_throttle = 0.0f;  // Throttle the game uses [0, 1].
    float effective_brake = 0.0f;  // Service brake the game uses [0, 1].
    float effective_clutch = 0.0f;  // Clutch the game uses [0, 1].
    int retarder_level = 0;  // Current retarder level.
    int retarder_steps = 0;  // Number of retarder levels, 0 if there is no retarder.
    float reported_acceleration = 0.0f;  // Acceleration along the driving direction as the game reports it (m/s^2).
    bool has_reported_acceleration = false;  // False when the game gives no usable value, the speed is differentiated then.
};

// Output of the acceleration controller.
struct AccelerationOutput {
    float throttle = 0.0f;  // Throttle [0, 1].
    float brake = 0.0f;  // Service brake [0, 1].
    int retarder_level = 0;  // Retarder level.
    bool holding = false;  // Whether the vehicle is held at standstill.
};

// Information about the acceleration controller.
struct AccelerationInfo {
    float measured_acceleration = 0.0f;
    float brake_scale = 0.0f;
    float retarder_scale = 0.0f;
};


/**
 * Turns a wanted net acceleration into throttle, service brake and retarder.
 *
 * Nothing about the vehicle is configured. The pedal -> acceleration behaviour is learned
 * while driving:
 *   - resistance: acceleration lost while coasting (rolling resistance, drag, engine drag)
 *   - drive_scale: acceleration per full throttle
 *   - brake_scale: deceleration per full service brake
 *   - retarder_scale: deceleration per retarder level
 *   - response_time: how late the vehicle follows a command
 *
 * The wanted acceleration is converted into one pedal acceleration
 * `pedal = target + resistance + slope + trim`
 * and only that single value is split into throttle / coasting / retarder + brake.
 */
class AccelerationController {
public:
    AccelerationOutput update(const AccelerationInput& input);
    VehicleCapability capability() const;
    AccelerationInfo info() const;
    void reset();

private:
    float drive_gain_at(float speed, int knot_weights_out[2], float weights_out[2]) const;
    float drive_acceleration(float speed) const;
    float resistance(float speed) const;
    void learn(const AccelerationInput& input, float dt);
    void learn_response(const AccelerationInput& input, float dt);
    AccelerationOutput compute_output(const AccelerationInput& input, float dt);

    static constexpr int gain_knot_count = 7;
    float drive_scale_ = 7.0f;
    float drive_ratio_[gain_knot_count] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float brake_scale_ = 8.0f;
    float retarder_scale_ = 0.4f;
    float resistance_constant_ = 0.3f;
    float resistance_quadratic_ = 0.4f;
    float response_time_ = 0.35f;
    bool throttle_active_ = false;

    bool has_previous_ = false;
    float previous_speed_ = 0.0f;
    float measured_acceleration_ = 0.0f;
    float model_acceleration_ = 0.0f;
    float clock_ = 0.0f;
    std::deque<std::pair<float, float>> speed_history_;

    float settled_seconds_ = 0.0f;
    float lagged_throttle_ = 0.0f;
    float lagged_brake_ = 0.0f;
    int previous_retarder_ = 0;

    float trim_ = 0.0f;
    float launch_boost_ = 0.0f;
    float low_speed_brake_assist_ = 0.0f;
    float stuck_seconds_ = 0.0f;
    float lagged_target_ = 0.0f;
    float retarder_hold_ = 0.0f;
    bool holding_ = false;
    float last_speed_ = 0.0f;
    float last_slope_ = 0.0f;
    int last_retarder_steps_ = 0;
    AccelerationOutput last_output_;
};