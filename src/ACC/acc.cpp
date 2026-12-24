#include "ACC/acc.h"
#include "ACC/collision_predictor.h"
#include "TrafficLight/center_path.h"

#include <format>
#include <algorithm>
#include <limits>
#include <array>
#include <cmath>

using namespace std;


// how far ahead objects are looked for, depending on the speed
constexpr float min_lookahead = 60.0f;
constexpr float max_lookahead = 150.0f;

// a new lead only replaces the current one when it is clearly closer
constexpr float lead_switch_margin = 4.0f;
// a lead whose speed is not known well yet may not trigger the hardest braking, unless it is very close
constexpr float hard_braking_gap = 12.0f;
constexpr float hard_braking_uncertainty = 3.0f;
// a track that lost its measurement is extrapolated with its velocity for this long
constexpr float max_extrapolation_seconds = 1.0f;
// a vehicle that is already the lead stays in the corridor this much wider (meters)
constexpr float lead_hysteresis_margin = 0.5f;
// a vehicle that drives towards the truck faster than this is oncoming
// the velocity of a track is only used for the conflict prediction below this uncertainty (m/s)
constexpr float conflict_uncertainty = 3.0f;
// a vehicle must move faster than this (plus twice its speed uncertainty) to be predicted
constexpr float conflict_minimum_speed = 1.5f;
// only vehicles that drive 60 to 120 degrees to the truck direction are checked by the
// collision avoidance, vehicles in front and oncoming vehicles are handled by the normal lead selection
constexpr float perpendicular_share = 0.5f;
// a predicted conflict fades out with this rate (m/s^2 per second)
constexpr float conflict_release_rate = 4.0f;
constexpr float conflict_fade_minimum_speed = 1.0f;
// last moment collision avoidance where the emergency braking starts when the conflict cannot be avoided
// any more with this part of the maximum braking power (the rest is the tolerance)
constexpr float conflict_wait_fraction = 0.9f;
constexpr float minimum_braking_estimate = 3.0f;
constexpr float emergency_braking = 8.0f;
constexpr float turn_speed = 25.0f / 3.6f;
// traffic light data older than this is not used
constexpr double traffic_light_maximum_age = 0.5;
// a yellow light is only stopped for when the constant deceleration to the stop line is at most this (m/s^2)
constexpr float yellow_maximum_deceleration = 3.0f;

struct ACC::LeadVehicle {
    float distance = numeric_limits<float>::max();
    float speed = 0.0f;
    float acceleration = 0.0f;
    float speed_uncertainty = 0.0f;
    float age_seconds = 0.0f;
    int hits = 0;
    int id = -1;
};

float cross_product(
    const utils::Coordinates& a,
    const utils::Coordinates& b,
    const utils::Coordinates& point
) {
    return static_cast<float>(
        (b.x - a.x) * (point.z - a.z) -
        (b.z - a.z) * (point.x - a.x)
    );
}

// the point where two segments cross, false when they do not
static bool segments_cross(
    const utils::Coordinates& a,
    const utils::Coordinates& b,
    const utils::Coordinates& c,
    const utils::Coordinates& d,
    utils::Coordinates& crossing
) {
    const double first_x = b.x - a.x;
    const double first_z = b.z - a.z;
    const double second_x = d.x - c.x;
    const double second_z = d.z - c.z;
    const double denominator = first_x * second_z - first_z * second_x;
    if (abs(denominator) < 1e-9) {
        return false;
    }
    const double along_first = ((c.x - a.x) * second_z - (c.z - a.z) * second_x) / denominator;
    const double along_second = ((c.x - a.x) * first_z - (c.z - a.z) * first_x) / denominator;
    if (along_first < 0.0 || along_first > 1.0 || along_second < 0.0 || along_second > 1.0) {
        return false;
    }
    crossing = {a.x + along_first * first_x, a.y, a.z + along_first * first_z};
    return true;
}


// moves the corner of the corridor outwards, so that a vehicle that is already the lead stays the lead
// while it is a little outside
static utils::Coordinates widen(
    const utils::Coordinates& corner,
    const utils::Coordinates& opposite,
    const float margin
) {
    const double x = corner.x - opposite.x;
    const double z = corner.z - opposite.z;
    const double length = max(hypot(x, z), 1e-6);
    return {corner.x + x / length * margin, corner.y, corner.z + z / length * margin};
}


// Finds out if the line that stands for the width of a vehicle touches the corridor between the
// wheel trajectories. A vehicle counts when one of its points lies inside the corridor or when
// the line crosses an edge of the corridor.
void ACC::update_lead(
    const vector<utils::Coordinates>& left,
    const vector<utils::Coordinates>& right,
    const utils::Coordinates& line_start,
    const utils::Coordinates& line_end,
    int object_id,
    float max_length,
    float margin,
    LeadVehicle& lead
) {
    const size_t sample_count = min(left.size(), right.size());
    if (sample_count < 2) {
        return;
    }
    const utils::Coordinates line_center{
        (line_start.x + line_end.x) * 0.5,
        (line_start.y + line_end.y) * 0.5,
        (line_start.z + line_end.z) * 0.5
    };

    float distance_from_start = 0.0f;
    for (size_t i = 1; i < sample_count; ++i) {
        const auto previous_left = widen(left[i - 1], right[i - 1], margin);
        const auto current_left = widen(left[i], right[i], margin);
        const auto previous_right = widen(right[i - 1], left[i - 1], margin);
        const auto current_right = widen(right[i], left[i], margin);
        const utils::Coordinates previous_center{
            (left[i - 1].x + right[i - 1].x) * 0.5,
            (left[i - 1].y + right[i - 1].y) * 0.5,
            (left[i - 1].z + right[i - 1].z) * 0.5
        };
        const utils::Coordinates current_center{
            (left[i].x + right[i].x) * 0.5,
            (left[i].y + right[i].y) * 0.5,
            (left[i].z + right[i].z) * 0.5
        };
        const float segment_length = static_cast<float>(hypot(
            current_center.x - previous_center.x,
            current_center.z - previous_center.z
        ));
        if (segment_length <= 0.0f) {
            continue;
        }

        const array<utils::Coordinates, 4> corridor{
            previous_left,
            current_left,
            current_right,
            previous_right
        };
        const auto is_inside = [&corridor](const utils::Coordinates& point) {
            bool has_positive_cross = false;
            bool has_negative_cross = false;
            for (size_t edge = 0; edge < corridor.size(); ++edge) {
                const float cross = cross_product(corridor[edge], corridor[(edge + 1) % corridor.size()], point);
                has_positive_cross = has_positive_cross || cross > 0.0f;
                has_negative_cross = has_negative_cross || cross < 0.0f;
            }
            return !has_positive_cross || !has_negative_cross;
        };

        // the touching point closest to the start of this segment is the one that counts
        float best_projection = numeric_limits<float>::max();
        const auto consider = [&](const utils::Coordinates& point) {
            const double segment_x = current_center.x - previous_center.x;
            const double segment_z = current_center.z - previous_center.z;
            const double point_x = point.x - previous_center.x;
            const double point_z = point.z - previous_center.z;
            const double segment_squared_length = segment_x * segment_x + segment_z * segment_z;
            const double projection = segment_squared_length > 0.0 ?
                (point_x * segment_x + point_z * segment_z) / segment_squared_length : 0.0;
            best_projection = min(best_projection, static_cast<float>(clamp(projection, 0.0, 1.0)));
        };
        bool touches = false;
        for (const auto* point : {&line_start, &line_end, &line_center}) {
            if (is_inside(*point)) {
                consider(*point);
                touches = true;
            }
        }
        if (!touches) {
            for (size_t edge = 0; edge < corridor.size(); ++edge) {
                utils::Coordinates crossing;
                if (segments_cross(line_start, line_end, corridor[edge], corridor[(edge + 1) % corridor.size()], crossing)) {
                    consider(crossing);
                    touches = true;
                }
            }
        }

        if (touches) {
            const float path_distance = distance_from_start + segment_length * best_projection;
            if (path_distance < lead.distance) {
                lead.distance = path_distance;
                lead.id = object_id;
            }
        }

        distance_from_start += segment_length;
        if (distance_from_start > max_length) {
            break;
        }
    }
}


ACC::ACC(SharedData& shared_data, Controller& controller, AR *ar):
shared_data_(shared_data),
controller_(controller)
{
    draw_list_ = ar->get_draw_list("acc");

    input_.register_key_binding(
        KeyBinding{
            "y",
            [this]() {
                enabled_ = !enabled_;
            }
        }
    );
}


void ACC::draw_overlay(
    const float set_speed,
    const LeadVehicle lead,
    const PlannerOutput& plan,
    const wstring& traffic_light_text
) {
    draw_list_->rectangle(
        utils::ScreenCoordinates{0, 0},
        utils::ScreenCoordinates(250, 205),
        0,
        -1,
        utils::ColorFloat{0, 0, 0, 0.5}
    );

    draw_list_->rectangle(
        utils::ScreenCoordinates{
            10,
            180
        },
        utils::ScreenCoordinates{
            10 + controller_.get(ets2la_controller::Axis::throttle) * 200,
            185
        },
        0,
        -1,
        utils::ColorFloat{0, 1.0, 0, 1.0}
    );
    draw_list_->rectangle(
        utils::ScreenCoordinates{
            10,
            180
        },
        utils::ScreenCoordinates{
            210,
            185
        },
        0,
        -1,
        utils::ColorFloat{0, 1.0, 0, 0.2}
    );

    draw_list_->rectangle(
        utils::ScreenCoordinates{
            10,
            190
        },
        utils::ScreenCoordinates{
            10 + controller_.get(ets2la_controller::Axis::brake) * 200,
            195
        },
        0,
        -1,
        utils::ColorFloat{1.0, 0, 0, 1.0}
    );
    draw_list_->rectangle(
        utils::ScreenCoordinates{
            10,
            190
        },
        utils::ScreenCoordinates{
            210,
            195
        },
        0,
        -1,
        utils::ColorFloat{1.0, 0, 0, 0.2}
    );

    const wchar_t* mode_names[] = {L"Free", L"Comfort", L"Firm", L"Hard"};
    draw_list_->text(
        format(L"ACC: {}\nSpeed: {:.1f} km/h (set {:.1f})\nTarget Acceleration: {:.2f} m/s^2\nCurrent Acceleration: {:.2f} m/s^2\nBraking Plan: {}\nLead Vehicle: {}\nDistance: {:.1f} m\nLead Speed: {:.1f} km/h\nTraffic Light: {}",
            enabled_ ? L"Enabled" : L"Disabled",
            telemetry_.truck.speed * 3.6f,
            set_speed * 3.6f,
            plan.target_acceleration,
            controller_.acceleration_info().measured_acceleration,
            mode_names[static_cast<int>(plan.mode)],
            lead.id >= 0 ? to_wstring(lead.id) : L"None",
            lead.distance < 10e3 ? lead.distance : 0.0f,
            lead.id >= 0 ? lead_speed_filtered_ * 3.6f : 0.0f,
            traffic_light_text
        ),
        10.0f,
        26.0f,
        16.0f,
        utils::ColorFloat(1.0f, 1.0f, 1.0f, 1.0f)
    );
    draw_list_->publish();
}


bool ACC::update() {
    input_.update();

    if (!enabled_) {
        controller_.set_target_acceleration(nullopt);
        planner_.reset();
        draw_overlay(0, {}, {});
        return false;
    }

    const bool has_telemetry = telemetry_reader_.get_latest_telemetry(telemetry_);
    const double current_time = utils::get_time_seconds();
    if (has_telemetry && telemetry_.frame_index != last_telemetry_frame_index_) {
        last_telemetry_frame_index_ = telemetry_.frame_index;
        last_telemetry_time_ = current_time;
    } else if (has_telemetry && current_time - last_telemetry_time_ < 0.5) {
        return true;
    } else {
        controller_.set_target_acceleration(nullopt);
        planner_.reset();
        draw_overlay(0, {}, {});
        return false;
    }

    const auto navigation_detection = shared_data_.get<NavigationDetectionData>("navigation_detection");
    const auto position_estimation = shared_data_.get<PositionEstimationData>("position_estimation");

    LeadVehicle lead;
    const float ego_speed = telemetry_.truck.speed;
    const float lookahead = clamp(min_lookahead + ego_speed * 3.0f, min_lookahead, max_lookahead);
    const auto trajectories = wheel_trajectory_.get_front(true, lookahead, 1.0f);

    const bool turning = navigation_detection && navigation_detection->turn != 0;

    if (telemetry_.truck.navigation_speed_limit > 0.0f) {
        speed_limit_ = telemetry_.truck.navigation_speed_limit;
    }

    // without a known speed limit the current speed is kept
    float set_speed = speed_limit_ > 0.0f ? speed_limit_ : ego_speed;
    if (turning) {
        set_speed = min(set_speed, turn_speed);
    }

    // the horizontal driving direction of the truck
    const utils::Rotations truck_rotation{
        telemetry_.truck.world.orientation.pitch * 360.0f,
        telemetry_.truck.world.orientation.heading * 360.0f,
        telemetry_.truck.world.orientation.roll * 360.0f
    };
    const utils::Coordinates forward = utils::rotate_vector({0.0, 0.0, -1.0}, truck_rotation);
    const double horizontal = max(hypot(forward.x, forward.z), 1e-6);
    const float forward_x = static_cast<float>(forward.x / horizontal);
    const float forward_z = static_cast<float>(forward.z / horizontal);

    if (position_estimation && !telemetry_.game.paused &&
        (!has_position_snapshot_ || position_estimation->frame_index != last_position_frame_index_)) {
        last_position_frame_index_ = position_estimation->frame_index;
        has_position_snapshot_ = true;

        vector<VehicleMeasurement> measurements;
        for (const auto& object : position_estimation->objects) {
            if (!object.position_valid || object.tracking.is_coasting || !object_classes::is_vehicle(object.tracking.class_id)) {
                continue;
            }
            measurements.push_back(VehicleMeasurement{
                .id = object.tracking.id,
                .position = object.position.center,
                .left = object.position.left,
                .right = object.position.right,
                .distance = static_cast<float>(hypot(
                    object.position.center.x - telemetry_.truck.world.position.x,
                    object.position.center.z - telemetry_.truck.world.position.z
                ))
            });
        }
        tracker_.update(
            measurements,
            telemetry_reader_.ticks_to_ms(position_estimation->timestamp_qpc) / 1000.0,
            forward_x,
            forward_z
        );
    }

    const float step_seconds = static_cast<float>(planner_timer_.get_delta_time());

    float conflict_deceleration = 0.0f;
    if (position_estimation && !telemetry_.game.paused) {
        struct ExtrapolatedTrack {
            const VehicleTrack* track = nullptr;
            utils::Coordinates center{0.0, 0.0, 0.0};
        };
        vector<ExtrapolatedTrack> confirmed_tracks;
        for (const VehicleTrack* track : tracker_.tracks()) {
            if (!track->confirmed) {
                continue;
            }
            const float seconds = min(track->seconds_since_update, max_extrapolation_seconds);
            confirmed_tracks.push_back(ExtrapolatedTrack{
                track,
                {track->position.x + track->velocity_x * seconds, track->position.y, track->position.z + track->velocity_z * seconds}
            });
        }

        LeadVehicle previous_lead;
        for (const auto& item : confirmed_tracks) {
            const VehicleTrack* track = item.track;
            const utils::Coordinates line_start{item.center.x + track->left_offset_x, item.center.y, item.center.z + track->left_offset_z};
            const utils::Coordinates line_end{item.center.x + track->right_offset_x, item.center.y, item.center.z + track->right_offset_z};
            LeadVehicle candidate;
            update_lead(
                trajectories.left_trajectory, trajectories.right_trajectory, line_start, line_end,
                track->id, lookahead, track->id == lead_id_ ? lead_hysteresis_margin : 0.0f, candidate
            );
            if (candidate.id < 0) {
                continue;
            }
            // an uncertain speed counts as a little lower, so the braking starts a bit early and gently
            candidate.speed = max(0.0f, track->forward_speed - 0.5f * track->speed_uncertainty);
            candidate.speed_uncertainty = track->speed_uncertainty;
            candidate.acceleration = track->forward_acceleration;
            candidate.age_seconds = track->age_seconds;
            candidate.hits = track->hits;

            if (candidate.id == lead_id_) {
                previous_lead = candidate;
            }
            if (candidate.distance < lead.distance) {
                lead = candidate;
            }
        }
        // keep the current lead unless another vehicle is clearly closer
        if (previous_lead.id >= 0 && previous_lead.id != lead.id && previous_lead.distance < lead.distance + lead_switch_margin) {
            lead = previous_lead;
        }

        // for all the other vehicles check where do they drive if that crosses the path of the truck
        vector<PathPoint> path;
        const size_t path_samples = min(trajectories.left_trajectory.size(), trajectories.right_trajectory.size());
        float path_distance = 0.0f;
        for (size_t index = 0; index < path_samples; ++index) {
            const double x = 0.5 * (trajectories.left_trajectory[index].x + trajectories.right_trajectory[index].x);
            const double z = 0.5 * (trajectories.left_trajectory[index].z + trajectories.right_trajectory[index].z);
            if (!path.empty()) {
                path_distance += static_cast<float>(hypot(x - path.back().x, z - path.back().z));
            }
            path.push_back(PathPoint{x, z, path_distance});
        }
        vector<MovingObject> others;
        for (const auto& item : confirmed_tracks) {
            if (item.track->id == lead.id) {
                continue;
            }
            const VehicleTrack& track = *item.track;
            const float track_speed = hypot(track.velocity_x, track.velocity_z);
            const bool velocity_known = track.speed_uncertainty < conflict_uncertainty;
            const bool clearly_moving = track_speed > conflict_minimum_speed + 2.0f * track.speed_uncertainty;
            if (!velocity_known || !clearly_moving) {
                continue;
            }

            size_t nearest = 0;
            double nearest_squared_distance = numeric_limits<double>::max();
            for (size_t index = 0; index < path.size(); ++index) {
                const double offset_x = item.center.x - path[index].x;
                const double offset_z = item.center.z - path[index].z;
                const double squared_distance = offset_x * offset_x + offset_z * offset_z;
                if (squared_distance < nearest_squared_distance) {
                    nearest_squared_distance = squared_distance;
                    nearest = index;
                }
            }
            const PathPoint& before = path[nearest > 0 ? nearest - 1 : 0];
            const PathPoint& after = path[min(nearest + 1, path.size() - 1)];
            const double tangent_length = max(hypot(after.x - before.x, after.z - before.z), 1e-6);
            const double tangent_x = (after.x - before.x) / tangent_length;
            const double tangent_z = (after.z - before.z) / tangent_length;
            const double offset_x = item.center.x - path[nearest].x;
            const double offset_z = item.center.z - path[nearest].z;
            const float along_position = path[nearest].distance + static_cast<float>(offset_x * tangent_x + offset_z * tangent_z);
            const float side_position = static_cast<float>(offset_z * tangent_x - offset_x * tangent_z);
            const float along_speed = static_cast<float>(track.velocity_x * tangent_x + track.velocity_z * tangent_z);
            const float side_speed = static_cast<float>(track.velocity_z * tangent_x - track.velocity_x * tangent_z);
            if (along_position < -2.0f || abs(along_speed / track_speed) >= perpendicular_share) {
                continue;
            }
            // measurement noise of the position grows with the distance
            const float distance_to_object = max(along_position, 0.0f);
            const float position_sigma = 0.3f + 0.01f * distance_to_object + distance_to_object * distance_to_object / 6000.0f;
            others.push_back(MovingObject{side_position, along_position, side_speed, along_speed, position_sigma, max(0.0f, -track.motion_acceleration)});
        }
        // the maximum braking power from what the controller has learned (service brake and retarder)
        const auto brake_info = controller_.acceleration_info();
        const float maximum_braking = clamp(
            brake_info.brake_scale + brake_info.retarder_scale * static_cast<float>(telemetry_.truck.retarder_step_count),
            minimum_braking_estimate, emergency_braking
        );
        conflict_deceleration = required_conflict_deceleration(
            others, ego_speed, conflict_wait_fraction * maximum_braking, emergency_braking
        );
    }
    // a conflict that disappears fades out quickly (not at once, the prediction can jitter)
    conflict_filtered_ = ego_speed < conflict_fade_minimum_speed ?
        conflict_deceleration :
        max(conflict_deceleration, conflict_filtered_ - conflict_release_rate * step_seconds);
    lead_id_ = lead.id;
    lead_speed_filtered_ = lead.id >= 0 ? lead.speed : 0.0f;
    lead_acceleration_filtered_ = lead.id >= 0 ? lead.acceleration : 0.0f;

    // where the truck has to stop for a traffic light
    bool has_stop = false;
    float stop_distance = 0.0f;
    wstring traffic_light_text = L"None";
    TrafficLightState light_state = TrafficLightState::Unknown;
    const auto traffic_light = shared_data_.get<TrafficLightData>("traffic_light");
    if (traffic_light && traffic_light->valid &&
        utils::get_time_seconds() - traffic_light->timestamp_seconds < traffic_light_maximum_age) {
        const CenterPath path(trajectories);
        double road_stop_line_along = 0.0;
        double front_axle_stop_along = 0.0;
        double lateral = 0.0;
        if (path.project(traffic_light->road_stop_line_point, road_stop_line_along, lateral) &&
            path.project(traffic_light->front_axle_stop_line_point, front_axle_stop_along, lateral)) {
            light_state = traffic_light->state;
            stop_distance = static_cast<float>(front_axle_stop_along);
            if (light_state == TrafficLightState::Yellow && previous_light_state_ != TrafficLightState::Yellow) {
                const float required = ego_speed * ego_speed / (2.0f * max(stop_distance, 0.5f));
                stop_for_yellow_ = required <= yellow_maximum_deceleration;
            }
            has_stop = (light_state == TrafficLightState::Red ||
                (light_state == TrafficLightState::Yellow && stop_for_yellow_)) &&
                (road_stop_line_along > 0.0 || stopping_for_light_);
            stopping_for_light_ = has_stop;
            const wchar_t* state_names[] = {L"Unknown", L"Red", L"Yellow", L"Green"};
            traffic_light_text = stop_distance >= 0.0f ?
                format(L"{}, stop in {:.1f} m", state_names[static_cast<int>(light_state)], stop_distance) :
                format(L"{}, over by {:.1f} m", state_names[static_cast<int>(light_state)], -stop_distance);
        }
    }
    previous_light_state_ = light_state;

    PlannerOutput plan;
    if (telemetry_.game.paused) {
        controller_.set_target_acceleration(nullopt);
        planner_.reset();
    } else {
        PlannerInput input;
        input.dt = step_seconds;
        input.ego_speed = ego_speed;
        input.ego_acceleration = controller_.acceleration_info().measured_acceleration;
        input.set_speed = set_speed;
        input.has_lead = lead.id >= 0;
        input.gap = lead.distance;
        input.lead_speed = lead_speed_filtered_;
        // only a clear deceleration of the lead is taken into account, and not fully
        input.lead_acceleration = lead_acceleration_filtered_ < -0.3f ?
            max(-6.0f, lead_acceleration_filtered_ * 0.85f) :
            0.0f;
        input.capability = controller_.capability();
        input.allow_hard = lead.speed_uncertainty < hard_braking_uncertainty || lead.distance < hard_braking_gap;
        input.conflict_deceleration = conflict_filtered_;
        input.has_stop = has_stop;
        input.stop_distance = stop_distance;

        plan = planner_.update(input);
        controller_.set_target_acceleration(plan.target_acceleration);
    }

    draw_overlay(set_speed, lead, plan, traffic_light_text);

    return true;
}