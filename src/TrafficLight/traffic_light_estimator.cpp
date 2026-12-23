#include "TrafficLight/traffic_light_estimator.h"

#include <algorithm>
#include <cmath>

using namespace std;


namespace {

// the traffic light must be at most this far from the center of the path to be ours
constexpr double maximum_lateral_offset = 5.0;
// keep the front axle stopping line at least this far before the marked stop line on the road
constexpr double front_axle_clearance = 1.0;
// the traffic light must still be in the frame when the truck stops this much further than planned
constexpr double overshoot_tolerance = 1.0;
// a traffic light that is not readable any more stays ours for this long, then it is dropped
constexpr double lost_light_hold_seconds = 3.0;
// two positions closer than this are the same traffic light
constexpr double same_light_distance = 2.0;
// lights whose distance to the path differs less than this count as equally well aligned
constexpr double equal_alignment_margin = 1.0;
// a light further down the road than this behind the chosen light cannot move the stop line
constexpr double stop_line_extension_distance = 10.0;

}


TrafficLightState TrafficLightEstimator::classify(const cv::Mat& frame, const cv::Rect& box) {
    const cv::Rect visible_box = box & cv::Rect(0, 0, frame.cols, frame.rows);
    if (visible_box.area() <= 0) {
        return TrafficLightState::Unknown;
    }
    const cv::Mat crop = frame(visible_box);

    cv::Mat mask_red;
    cv::Mat mask_green;
    cv::Mat mask_yellow;
    cv::inRange(crop, cv::Scalar(0, 0, 200), cv::Scalar(110, 110, 255), mask_red);
    cv::inRange(crop, cv::Scalar(0, 200, 0), cv::Scalar(230, 255, 150), mask_green);
    cv::inRange(crop, cv::Scalar(50, 170, 200), cv::Scalar(170, 240, 255), mask_yellow);

    const double none_threshold = 0.01 * crop.rows * crop.cols;
    const int red_count = cv::countNonZero(mask_red);
    const int green_count = cv::countNonZero(mask_green);
    const int yellow_count = cv::countNonZero(mask_yellow);

    if (red_count > none_threshold && red_count > green_count && red_count > yellow_count) {
        return TrafficLightState::Red;
    }
    if (yellow_count > none_threshold && yellow_count > red_count && yellow_count > green_count) {
        return TrafficLightState::Yellow;
    }
    if (green_count > none_threshold && green_count > red_count && green_count > yellow_count) {
        return TrafficLightState::Green;
    }
    return TrafficLightState::Unknown;
}


bool TrafficLightEstimator::light_visible_when_stopped(
    const Candidate& light,
    const utils::CameraCoordinates& camera_coords,
    const CenterPath& path,
    const double camera_along,
    const double camera_lateral,
    const double stop_along,
    const int frame_width,
    const int frame_height
) const {
    const double camera_position_along = stop_along + camera_along;
    const utils::Coordinates path_point = path.center_at(camera_position_along);
    const utils::Coordinates current_path_point = path.center_at(camera_along);

    double current_x = 0.0;
    double current_z = 0.0;
    double stopped_x = 0.0;
    double stopped_z = 0.0;
    path.direction_at(camera_along, current_x, current_z);
    path.direction_at(camera_position_along, stopped_x, stopped_z);
    double heading_change = utils::radians_to_degrees(atan2(-stopped_x, -stopped_z) - atan2(-current_x, -current_z));
    while (heading_change > 180.0) heading_change -= 360.0;
    while (heading_change < -180.0) heading_change += 360.0;

    utils::CameraCoordinates virtual_camera = camera_coords;
    virtual_camera.x = path_point.x - stopped_z * camera_lateral;
    virtual_camera.z = path_point.z + stopped_x * camera_lateral;
    virtual_camera.y = camera_coords.y + (path_point.y - current_path_point.y);
    virtual_camera.yaw = camera_coords.yaw - static_cast<float>(heading_change);

    const double right_x = -stopped_z;
    const double right_z = stopped_x;
    for (const double width_offset : {-light.half_width, light.half_width}) {
        for (const double height_offset : {-light.half_height, light.half_height}) {
            const utils::ScreenProjection corner = utils::convert_to_screen_coordinate(
                {
                    light.position.x + right_x * width_offset,
                    light.position.y + height_offset,
                    light.position.z + right_z * width_offset
                },
                virtual_camera, frame_width, frame_height
            );
            if (corner.view_depth <= 0.0 ||
                corner.coordinates.x < 0.0 || corner.coordinates.x > frame_width ||
                corner.coordinates.y < 0.0 || corner.coordinates.y > frame_height) {
                return false;
            }
        }
    }
    return true;
}


TrafficLightData TrafficLightEstimator::update(
    const vector<PositionEstimationObject>& objects,
    const cv::Mat& frame,
    const utils::CameraCoordinates& camera_coords,
    const bool standing
) {
    TrafficLightData result;
    if (frame.empty()) {
        return result;
    }
    const double now_seconds = utils::get_time_seconds();
    const CenterPath path(wheel_trajectory_.get_front(true, 130.0f, 1.0f));
    if (!path.valid()) {
        return result;
    }

    double camera_along = 0.0;
    double camera_lateral = 0.0;
    path.project({camera_coords.x, camera_coords.y, camera_coords.z}, camera_along, camera_lateral);

    vector<Candidate> candidates;
    for (const auto& object : objects) {
        if (object.tracking.class_id != object_classes::Stoplight || !object.position_valid || object.tracking.is_coasting) {
            continue;
        }
        const cv::Rect box(
            cvRound(object.tracking.left_x()),
            cvRound(object.tracking.y - object.tracking.height * 0.5f),
            cvRound(object.tracking.width),
            cvRound(object.tracking.height)
        );
        Candidate candidate;
        candidate.id = object.tracking.id;
        candidate.position = object.position.center;
        candidate.state = classify(frame, box);
        const utils::ScreenProjection now_projection = utils::convert_to_screen_coordinate(
            candidate.position, camera_coords, frame.cols, frame.rows
        );
        const double focal_length_pixels = frame.rows * (4.0 / 3.0) / 2.0 / tan(utils::degrees_to_radians(65.0) / 2.0);
        candidate.half_width = 0.5 * box.width * max(now_projection.view_depth, 0.0) / focal_length_pixels;
        candidate.half_height = 0.5 * box.height * max(now_projection.view_depth, 0.0) / focal_length_pixels;
        if (candidate.state != TrafficLightState::Unknown &&
            path.project(candidate.position, candidate.along, candidate.lateral) &&
            candidate.along > 0.0 && abs(candidate.lateral) <= maximum_lateral_offset) {
            candidates.push_back(candidate);
        }
    }

    const vector<Candidate> readable_candidates = candidates;
    const Candidate* live_held = nullptr;
    Candidate remembered = held_;
    bool remembered_valid = false;
    if (has_held_) {
        for (const auto& candidate : candidates) {
            if (hypot(hypot(candidate.position.x - held_.position.x, candidate.position.y - held_.position.y),
                candidate.position.z - held_.position.z) < same_light_distance) {
                live_held = &candidate;
                break;
            }
        }
        remembered_valid = path.project(remembered.position, remembered.along, remembered.lateral) &&
            remembered.along > 0.0 && (standing || abs(remembered.lateral) <= maximum_lateral_offset) &&
            (live_held || now_seconds - held_last_readable_seconds_ <= lost_light_hold_seconds);
    }
    bool using_remembered = false;
    if (remembered_valid && (standing || !live_held)) {
        using_remembered = !live_held;
        const Candidate keep = live_held ? *live_held : remembered;
        candidates.assign(1, keep);
    }
    if (candidates.empty()) {
        has_held_ = false;
        return result;
    }

    double smallest_lateral = abs(candidates.front().lateral);
    for (const auto& candidate : candidates) {
        smallest_lateral = min(smallest_lateral, abs(candidate.lateral));
    }
    Candidate selected;
    bool has_selected = false;
    for (const auto& candidate : candidates) {
        if (abs(candidate.lateral) > smallest_lateral + equal_alignment_margin) {
            continue;
        }
        if (!has_selected || candidate.along < selected.along) {
            selected = candidate;
            has_selected = true;
        }
    }

    const auto stop_positions = [&](const Candidate& candidate, double& road_line_along, double& front_axle_stop_along) {
        road_line_along = candidate.along;
        const double latest_front_axle_stop_along = road_line_along - front_axle_clearance;
        front_axle_stop_along = min(latest_front_axle_stop_along, 0.0);
        double previous_along = latest_front_axle_stop_along;
        for (double along = latest_front_axle_stop_along; along >= 0.0; along -= 0.5) {
            if (light_visible_when_stopped(
                candidate, camera_coords, path, camera_along, camera_lateral, along + overshoot_tolerance, frame.cols, frame.rows
            )) {
                double visible_along = along;
                double hidden_along = previous_along;
                for (int iteration = 0; iteration < 20 && hidden_along - visible_along > 1e-5; ++iteration) {
                    const double midpoint = 0.5 * (visible_along + hidden_along);
                    if (light_visible_when_stopped(
                        candidate, camera_coords, path, camera_along, camera_lateral,
                        midpoint + overshoot_tolerance, frame.cols, frame.rows
                    )) {
                        visible_along = midpoint;
                    } else {
                        hidden_along = midpoint;
                    }
                }
                front_axle_stop_along = visible_along;
                break;
            }
            previous_along = along;
        }
    };

    Candidate stop_light = selected;
    double road_line_along = 0.0;
    double front_axle_stop_along = 0.0;
    stop_positions(selected, road_line_along, front_axle_stop_along);

    for (const auto& other : readable_candidates) {
        if (other.state != selected.state || other.id == selected.id ||
            other.along > selected.along + stop_line_extension_distance) {
            continue;
        }
        double other_road_line_along = 0.0;
        double other_front_axle_stop_along = 0.0;
        stop_positions(other, other_road_line_along, other_front_axle_stop_along);
        if (other_front_axle_stop_along > front_axle_stop_along) {
            stop_light = other;
            road_line_along = other_road_line_along;
            front_axle_stop_along = other_front_axle_stop_along;
        }
    }

    has_held_ = true;
    held_ = selected;
    if (!using_remembered) {
        held_last_readable_seconds_ = now_seconds;
    }

    result.valid = true;
    result.state = selected.state;
    result.light_id = stop_light.id;
    result.light_position = stop_light.position;
    result.road_stop_line_point = path.center_at(road_line_along);
    result.road_stop_line_left = path.left_at(road_line_along);
    result.road_stop_line_right = path.right_at(road_line_along);
    result.front_axle_stop_line_point = path.center_at(front_axle_stop_along);
    result.front_axle_stop_line_left = path.left_at(front_axle_stop_along);
    result.front_axle_stop_line_right = path.right_at(front_axle_stop_along);
    result.timestamp_seconds = now_seconds;
    return result;
}