#include "Controller/controller.h"

#include "utils.h"

#include <algorithm>
#include <cstring>
#include <chrono>
#include <cmath>

using namespace std;


namespace {
constexpr ets2la_controller::Button retarder_buttons[] = {
    ets2la_controller::Button::retarder_0,
    ets2la_controller::Button::retarder_1,
    ets2la_controller::Button::retarder_2,
    ets2la_controller::Button::retarder_3,
    ets2la_controller::Button::retarder_4,
    ets2la_controller::Button::retarder_5
};

constexpr float gravity = 9.81f;
constexpr float slope_filter_seconds = 1.5f;

constexpr float backward_roll_speed = 0.3f;
constexpr float backward_stopped_speed = 0.05f;
constexpr float backward_roll_throttle = 0.5f;
constexpr float gear_release_seconds = 0.4f;
constexpr float gear_kick_throttle = 0.3f;
constexpr float gear_kick_seconds = 0.5f;
constexpr float gear_kick_moving_speed = 0.3f;
}


Controller::~Controller() {
    steering_pid_running_.store(false, memory_order_release);
    if (steering_pid_thread_.joinable()) {
        steering_pid_thread_.join();
    }
    stop_acceleration();
}


void Controller::steering_pid_loop() {
    auto steering_pid = utils::PIDController(10.0f, 0.0f, 0.05f);

    ets2la_telemetry::TelemetryReader telemetry_reader;
    ets2la_telemetry::Telemetry telemetry;
    uint64_t last_simulation_time = 0;
    while (steering_pid_running_.load(memory_order_acquire)) {
        if (!telemetry_reader.get_telemetry(telemetry, 1000)) {
            continue;
        }

        if (telemetry.game.simulation_time_us == last_simulation_time) {
            this_thread::sleep_for(chrono::milliseconds(1));
            continue;
        }
        last_simulation_time = telemetry.game.simulation_time_us;

        if (gamepad_mode_.load(memory_order_acquire)) {
            steering_output_.store(
                clamp(
                    steering_pid.update(
                        clamp(steering_target_.load(memory_order_acquire), -1.0f, 1.0f),
                        -clamp(telemetry.truck.effective_steering, -1.0f, 1.0f)
                    ),
                    -1.0f,
                    1.0f
                ),
                memory_order_release
            );
        }
    }
}


void Controller::press_retarder_level(int level) {
    controller_.press(retarder_buttons[clamp(level, 0, 5)]);
}


void Controller::acceleration_loop() {
    ets2la_telemetry::TelemetryReader telemetry_reader;
    ets2la_telemetry::Telemetry telemetry;
    GroundProjection ground_projection;
    uint64_t last_simulation_time = 0;
    float slope = 0.0f;
    int requested_retarder = 0;
    int pressed_retarder = 0;
    uint64_t retarder_pressed_time = 0;
    enum class GearRecovery {
        none,
        stopping,
        releasing,
        selecting_forward
    };
    GearRecovery gear_recovery = GearRecovery::none;
    float gear_recovery_seconds = 0.0f;

    while (acceleration_running_.load(memory_order_acquire)) {
        if (!telemetry_reader.get_telemetry(telemetry, 1000)) {
            continue;
        }

        if (telemetry.game.simulation_time_us == last_simulation_time) {
            this_thread::sleep_for(chrono::milliseconds(1));
            continue;
        }
        const float dt = last_simulation_time == 0 ? 0.0f : static_cast<float>(
            (telemetry.game.simulation_time_us - last_simulation_time) / 1e6
        );
        last_simulation_time = telemetry.game.simulation_time_us;

        if (telemetry.game.paused || !telemetry.truck.present) {
            continue;
        }

        ground_projection.update(telemetry);
        const auto& plane = ground_projection.plane();
        const utils::Rotations truck_rotation{
            telemetry.truck.world.orientation.pitch * 360.0f,
            telemetry.truck.world.orientation.heading * 360.0f,
            telemetry.truck.world.orientation.roll * 360.0f
        };
        const utils::Coordinates forward = utils::rotate_vector({0.0, 0.0, -1.0}, truck_rotation);
        const double horizontal = hypot(forward.x, forward.z);
        if (plane.valid && plane.normal.y > 0.5 && horizontal > 0.1) {
            const double grade = -(plane.normal.x * forward.x + plane.normal.z * forward.z) / (plane.normal.y * horizontal);
            const float sine = static_cast<float>(grade / sqrt(1.0 + grade * grade));
            slope += (1.0f - exp(-dt / slope_filter_seconds)) * (gravity * clamp(sine, -0.08f, 0.08f) - slope);
        }

        AccelerationInput input;
        input.dt = dt;
        input.speed = telemetry.truck.speed;
        input.slope_deceleration = slope;
        input.target_acceleration = acceleration_target_.load(memory_order_acquire);
        input.effective_throttle = telemetry.truck.effective_throttle;
        input.effective_brake = telemetry.truck.effective_brake;
        input.effective_clutch = telemetry.truck.effective_clutch;
        input.retarder_level = static_cast<int>(telemetry.truck.retarder_level);
        input.retarder_steps = static_cast<int>(telemetry.truck.retarder_step_count);
        input.reported_acceleration = -telemetry.truck.local_linear_acceleration.z;
        input.has_reported_acceleration = isfinite(input.reported_acceleration) && abs(input.reported_acceleration) < 30.0f;

        AccelerationOutput output;
        {
            lock_guard lock(acceleration_mutex_);
            output = acceleration_controller_.update(input);
            capability_ = acceleration_controller_.capability();
            acceleration_info_ = acceleration_controller_.info();
        }

        float throttle_output = output.throttle;
        float brake_output = output.brake;
        const bool automatic_gearbox = strcmp(
            telemetry.truck.shifter_type, "automatic") == 0 ||
            strcmp(telemetry.truck.shifter_type, "arcade"
        ) == 0;
        const float speed = telemetry.truck.speed;
        if (!automatic_gearbox) {
            gear_recovery = GearRecovery::none;
        } else if (gear_recovery == GearRecovery::none) {
            if (speed < -backward_roll_speed) {
                gear_recovery = GearRecovery::stopping;
            }
        }
        if (gear_recovery == GearRecovery::stopping) {
            throttle_output = backward_roll_throttle;
            brake_output = 0.0f;
            if (speed > -backward_stopped_speed) {
                gear_recovery = GearRecovery::releasing;
                gear_recovery_seconds = 0.0f;
            }
        } else if (gear_recovery == GearRecovery::releasing) {
            throttle_output = 0.0f;
            brake_output = 0.0f;
            gear_recovery_seconds += dt;
            if (speed < -backward_roll_speed) {
                gear_recovery = GearRecovery::stopping;
            } else if (gear_recovery_seconds >= gear_release_seconds) {
                gear_recovery = GearRecovery::selecting_forward;
                gear_recovery_seconds = 0.0f;
            }
        } else if (gear_recovery == GearRecovery::selecting_forward) {
            throttle_output = gear_kick_throttle;
            brake_output = 0.0f;
            gear_recovery_seconds += dt;
            if (speed < -backward_roll_speed) {
                gear_recovery = GearRecovery::stopping;
            } else if (
                gear_recovery_seconds >= gear_kick_seconds ||
                speed > gear_kick_moving_speed ||
                telemetry.truck.gear > 0)
            {
                gear_recovery = GearRecovery::none;
            }
        }
        controller_.set(ets2la_controller::Axis::throttle, throttle_output);
        controller_.set(ets2la_controller::Axis::brake, brake_output);

        if (input.retarder_steps > 0 || input.retarder_level > 0) {
            requested_retarder = output.retarder_level;
            const bool differs = static_cast<int>(telemetry.truck.retarder_level) != requested_retarder;
            const bool waited = telemetry.game.simulation_time_us - retarder_pressed_time > 500000;
            if (differs && (requested_retarder != pressed_retarder || waited)) {
                press_retarder_level(requested_retarder);
                pressed_retarder = requested_retarder;
                retarder_pressed_time = telemetry.game.simulation_time_us;
            }
        }

        controller_.commit();
    }

    {
        lock_guard lock(acceleration_mutex_);
        acceleration_controller_.reset();
    }
    controller_.set(ets2la_controller::Axis::throttle, 0.0f);
    controller_.set(ets2la_controller::Axis::brake, 0.0f);
    if (telemetry.truck.retarder_level > 0 || pressed_retarder > 0) {
        press_retarder_level(0);
    }
    controller_.commit();
}


void Controller::start_acceleration() {
    if (acceleration_running_.load(memory_order_acquire)) {
        return;
    }
    acceleration_running_.store(true, memory_order_release);
    acceleration_thread_ = thread(&Controller::acceleration_loop, this);
}

void Controller::stop_acceleration() {
    acceleration_running_.store(false, memory_order_release);
    if (acceleration_thread_.joinable()) {
        acceleration_thread_.join();
    }
}


VehicleCapability Controller::capability() const {
    lock_guard lock(acceleration_mutex_);
    return capability_;
}

AccelerationInfo Controller::acceleration_info() const {
    lock_guard lock(acceleration_mutex_);
    return acceleration_info_;
}


void Controller::update() {
    if (gamepad_mode && steering.has_value() && enabled_.load(memory_order_acquire)) {
        gamepad_mode_.store(gamepad_mode, memory_order_release);

        if (steering_pid_running_.load(memory_order_acquire) == false) {
            steering_pid_running_.store(true, memory_order_release);
            steering_pid_thread_ = thread(&Controller::steering_pid_loop, this);
        }

        steering_target_.store(*steering, memory_order_release);

        controller_.set(ets2la_controller::Axis::steering, steering_output_.load(memory_order_acquire));
    } else if (steering_pid_running_.load(memory_order_acquire)) {
        steering_pid_running_.store(false, memory_order_release);
        if (steering_pid_thread_.joinable()) {
            steering_pid_thread_.join();
        }
    }

    if (target_acceleration.has_value() && enabled_.load(memory_order_acquire)) {
        acceleration_target_.store(*target_acceleration, memory_order_release);
        start_acceleration();
    } else {
        stop_acceleration();
    }

    controller_.commit();
}

void Controller::enabled(bool enabled) {
    enabled_.store(enabled, memory_order_release);

    if (!enabled) {
        steering.reset();
        target_acceleration.reset();
        stop_acceleration();
        controller_.release_all();
    }
}

bool Controller::is_enabled() const {
    return enabled_.load(memory_order_acquire);
}