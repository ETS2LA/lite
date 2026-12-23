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
    Controller();
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    void set(ets2la_controller::Axis axis, float value);
    void set(ets2la_controller::Button button, bool down);
    void press(ets2la_controller::Button button);
    float get(ets2la_controller::Axis axis) const;

    // Target steering, positive is right, negative is left.
    // While this has a value, the steering axis is controlled by a PID. Reset it to stop the control.
    void set_steering(std::optional<float> steering);

    // Wanted acceleration of the vehicle in m/s^2.
    // While this has a value, throttle, brake and retarder are controlled. Reset it to stop the control.
    void set_target_acceleration(std::optional<float> target_acceleration);

    // What the vehicle can do right now, learned while driving.
    VehicleCapability capability() const;

    // Information about the acceleration controller, learned while driving.
    AccelerationInfo acceleration_info() const;

private:
    void control_loop();
    void press_retarder_level(int level);

    mutable std::mutex mutex_;
    ets2la_controller::Controller controller_;
    std::optional<float> steering_;
    std::optional<float> target_acceleration_;
    AccelerationController acceleration_controller_;
    VehicleCapability capability_;
    AccelerationInfo acceleration_info_;

    std::atomic<bool> running_{true};
    std::thread thread_;
};