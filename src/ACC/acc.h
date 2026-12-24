#pragma once

#include "WheelTrajectory/wheel_trajectory.h"
#include "TrafficLight/traffic_light_data.h"
#include "ACC/acceleration_planner.h"
#include "ACC/vehicle_tracker.h"
#include "Controller/controller.h"
#include "shared_data.h"
#include "input.h"
#include "utils.h"

#include <ets2la_telemetry/telemetry_reader.h>
#include <cstdint>
#include <memory>
#include <vector>


class ACC {
public:
    ACC(SharedData& shared_data, Controller& controller, AR *ar);
    bool update();

private:
    struct LeadVehicle;

    static void update_lead(
        const std::vector<utils::Coordinates>& left,
        const std::vector<utils::Coordinates>& right,
        const utils::Coordinates& line_start,
        const utils::Coordinates& line_end,
        int object_id,
        float max_length,
        float margin,
        LeadVehicle& lead
    );

    void draw_overlay(
        const float set_speed,
        const LeadVehicle lead,
        const PlannerOutput& plan,
        const std::wstring& traffic_light_text = L"None"
    );

    SharedData& shared_data_;
    std::shared_ptr<DrawList> draw_list_;
    ets2la_telemetry::TelemetryReader telemetry_reader_;
    ets2la_telemetry::Telemetry telemetry_;
    WheelTrajectory wheel_trajectory_;
    InputHandler input_;
    Controller& controller_;
    AccelerationPlanner planner_;
    bool enabled_ = true;
    uint64_t last_telemetry_frame_index_ = 0;
    double last_telemetry_time_ = 0.0;

    float speed_limit_ = 0.0f;
    VehicleTracker tracker_;
    uint64_t last_position_frame_index_ = 0;
    bool has_position_snapshot_ = false;

    int lead_id_ = -1;
    float conflict_filtered_ = 0.0f;
    float lead_speed_filtered_ = 0.0f;
    float lead_acceleration_filtered_ = 0.0f;

    TrafficLightState previous_light_state_ = TrafficLightState::Unknown;
    bool stop_for_yellow_ = false;
    bool stopping_for_light_ = false;

    utils::Timer planner_timer_;
};