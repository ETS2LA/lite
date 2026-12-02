#pragma once

#include "PositionEstimation/ground_projection.h"
#include "Controller/acceleration_controller.h"

#include <ets2la_telemetry/telemetry_reader.h>
#include <ets2la_controller/controller.h>

#include <optional>
#include <atomic>
#include <thread>
#include <mutex>


class Controller {
public:
    Controller() = default;
    ~Controller();

    void update();
    void enabled(bool enabled);
    bool is_enabled() const;

    bool connected() const { return controller_.connected(); }
    const std::string& last_error() const { return controller_.last_error(); }
    void set(ets2la_controller::Axis axis, float value) { controller_.set(axis, value); }
    void set(ets2la_controller::Button button, bool down) { controller_.set(button, down); }
    void press(ets2la_controller::Button button) { controller_.press(button); }
    float get(ets2la_controller::Axis axis) const { return controller_.get(axis); }
    bool get(ets2la_controller::Button button) const { return controller_.get(button); }
    void release_all() { controller_.release_all(); }
    void commit() { controller_.commit(); }
    void heartbeat() { controller_.heartbeat(); }
    bool wait_frame(uint32_t timeout_ms = 1000) { return controller_.wait_frame(timeout_ms); }
    ets2la_controller::Latency latency() const { return controller_.latency(); }
    ets2la_controller::ControllerStats stats() const { return controller_.stats(); }
    void reset_stats() { controller_.reset_stats(); }
    void set_delivery_mode(ets2la_controller::DeliveryMode mode) {
        controller_.set_delivery_mode(mode);
    }

    // What the vehicle can do right now, learned while driving.
    VehicleCapability capability() const;

    // Information about the acceleration controller, learned while driving.
    AccelerationInfo acceleration_info() const;

    // Whether to use the gamepad mode for steering control.
    bool gamepad_mode = false;

    // Target steering angle in radians, positive is right, negative is left.
    std::optional<float> steering;

    // Wanted acceleration of the vehicle in m/s^2.
    // While this has a value, throttle, brake and retarder are controlled, reset it to stop the control.
    std::optional<float> target_acceleration;

private:
    void steering_pid_loop();
    void acceleration_loop();
    void start_acceleration();
    void stop_acceleration();
    void press_retarder_level(int level);

    ets2la_telemetry::TelemetryReader telemetry_reader_;
    ets2la_telemetry::Telemetry telemetry_;
    ets2la_controller::Controller controller_;
    std::thread steering_pid_thread_;
    std::thread acceleration_thread_;
    std::atomic<bool> steering_pid_running_{false};
    std::atomic<bool> acceleration_running_{false};
    std::atomic<bool> enabled_{true};
    std::atomic<float> steering_target_{0.0f};
    std::atomic<float> steering_output_{0.0f};
    std::atomic<float> acceleration_target_{0.0f};
    std::atomic<bool> gamepad_mode_{false};

    mutable std::mutex acceleration_mutex_;
    AccelerationController acceleration_controller_;
    VehicleCapability capability_;
    AccelerationInfo acceleration_info_;
};