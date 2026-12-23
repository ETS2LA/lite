#include "navigation_detection.h"
#include "shared_data.h"

using namespace std;


float get_pixel_average(const cv::Mat& frame, int x, int y) {
    int x_left = max(0, x - 1);
    int x_right = min(frame.cols - 1, x + 1);
    int y_above = max(0, y - 1);
    int y_below = min(frame.rows - 1, y + 1);

    float value = 0.0f;
    value += static_cast<float>(frame.at<uint8_t>(y, x));
    value += static_cast<float>(frame.at<uint8_t>(y_above, x_left));
    value += static_cast<float>(frame.at<uint8_t>(y_above, x));
    value += static_cast<float>(frame.at<uint8_t>(y_above, x_right));
    value += static_cast<float>(frame.at<uint8_t>(y_below, x_left));
    value += static_cast<float>(frame.at<uint8_t>(y_below, x));
    value += static_cast<float>(frame.at<uint8_t>(y_below, x_right));

    return value / (7.0f * 255.0f);
}

vector<int> get_lane_edges(const cv::Mat& frame, int y_coordinate, float tilt, int y_offset) {
    bool detecting_lane = false;
    vector<int> lane_edges;

    for (int x = 0; x < frame.cols; ++x) {
        int y = static_cast<int>(round(y_coordinate + y_offset + (frame.cols / 2 - x) * tilt));
        if (y < 0) {
            y = 0;
        }
        if (y > frame.rows - 1) {
            y = frame.rows - 1;
        }

        uint8_t pixel = frame.at<uint8_t>(y, x);
        if (pixel > 0) {
            if (!detecting_lane) {
                detecting_lane = true;
                lane_edges.push_back(x);
            }
        } else {
            if (detecting_lane) {
                detecting_lane = false;
                lane_edges.push_back(x);
            }
        }
    }

    if (lane_edges.size() < 2) {
        lane_edges.push_back(frame.cols - 1);
    }

    return lane_edges;
}

pair<float, float> NavigationDetection::get_lane_position(const vector<int>& lane_edges, int y_coordinate) {
    float left_x_lane = 0.0f;
    float right_x_lane = static_cast<float>(mask_red_green_.cols - 1);
    if (lane_edges.size() >= 2) {
        float best_distance = numeric_limits<float>::max();
        for (size_t i = 0; i + 1 < lane_edges.size(); i += 2) {
            float left_x  = static_cast<float>(lane_edges[i]) - get_pixel_average(mask_red_green_, lane_edges[i], y_coordinate);
            float right_x = static_cast<float>(lane_edges[i + 1]) + get_pixel_average(mask_red_green_, lane_edges[i + 1], y_coordinate);
            float center = (left_x + right_x) / 2.0f;
            float distance = abs(center - static_cast<float>(frame_.cols - 1) / 2.0f);

            if (distance < best_distance) {
                best_distance = distance;
                left_x_lane = left_x;
                right_x_lane = right_x;
            }
        }
    }

    return {left_x_lane, right_x_lane};
}


NavigationDetection::NavigationDetection(SharedData& shared_data, Controller& controller, AR *ar):
shared_data_(shared_data),
controller_(controller)
{
    draw_list_ = ar->get_draw_list("navigation_detection");

    input_.register_key_binding(
        KeyBinding{
            "x",
            [this]() {
                control_enabled_ = !control_enabled_;
                utils::set_window_outline_color(
                    utils::find_window(L"Navigation Detection", {}),
                    control_enabled_ ? RGB(0, 255, 0) : RGB(255, 0, 0)
                );
            }
        }
    );
}


void NavigationDetection::update() {
    input_.update();
    if (!control_enabled_) {
        controller_.set_steering(nullopt);
        last_correction_ = 0.0f;
    }

    if (!reader_.get(capture_frame_, 200)) {
        controller_.set_steering(nullopt);
        return;
    }
    const double current_time = utils::get_time_seconds();

    auto& frame_data = capture_frame_.frame;
    cv::Mat native(int(frame_data.height), int(frame_data.width), CV_8UC4, frame_data.data.data(), frame_data.stride);
    const utils::ScreenArea route_advisor = utils::get_route_advisor_position(native, true);
    if (frame_data.layout() == ets2la_capture::PixelLayout::RGBA8) {
        utils::apply_route_advisor_crop(native, true);
        cv::cvtColor(native, frame_, cv::COLOR_RGBA2BGR);
    } else {
        utils::apply_route_advisor_crop(native, true);
        cv::cvtColor(native, frame_, cv::COLOR_BGRA2BGR);
    }

    if (!capture_frame_.telemetry.valid) {
        controller_.set_steering(nullopt);
        return;
    }
    telemetry_ = capture_frame_.telemetry;

    draw_list_->clear();

    indicator_left_ = telemetry_.truck.left_blinker;
    indicator_right_ = telemetry_.truck.right_blinker;

    // remove speed limit icon
    const int inverse_roi_width = static_cast<int>(round(frame_.cols / 7.7f));
    const int inverse_roi_height = static_cast<int>(round(frame_.rows / 3.95f));
    frame_(cv::Rect(0, 0, inverse_roi_width, inverse_roi_height)).setTo(cv::Scalar(0));
    frame_(cv::Rect(frame_.cols - inverse_roi_width, 0, inverse_roi_width, inverse_roi_height)).setTo(cv::Scalar(0));

    cv::inRange(frame_, lower_red_, upper_red_, mask_red_);
    cv::inRange(frame_, lower_green_, upper_green_, mask_green_);
    cv::bitwise_or(mask_red_, mask_green_, mask_red_green_);

    // set the inverse of the mask to black and the mask to gray on the original frame
    frame_.setTo(cv::Scalar(0,0,0), ~mask_red_green_);
    frame_.setTo(cv::Scalar(128, 128, 128), mask_red_green_);

    int y_coordinate_of_lane = static_cast<int>(round(mask_red_green_.rows/2.5f));
    int y_coordinate_of_turn = static_cast<int>(round(mask_red_green_.rows/6.0f));

    float tilt = 0.0f;
    if (turn_ahead_direction_ == TURN_LEFT) {
        tilt = 0.25f;
    } else if (turn_ahead_direction_ == TURN_RIGHT) {
        tilt = -0.25f;
    }

    vector<int> lane_edges = get_lane_edges(mask_red_green_, y_coordinate_of_lane, tilt, detection_offset_lane_y_);

    pair<float, float> lane_position = get_lane_position(lane_edges, y_coordinate_of_lane);
    float left_x_lane = lane_position.first;
    float right_x_lane = lane_position.second;
    float left_y_lane = round(y_coordinate_of_lane + detection_offset_lane_y_ + (frame_.cols / 2.0f - left_x_lane) * tilt);
    float right_y_lane = round(y_coordinate_of_lane + detection_offset_lane_y_ + (frame_.cols / 2.0f - right_x_lane) * tilt);
    if (right_x_lane == frame_.cols - 1) {
        left_x_lane = 0.0f;
        right_x_lane = 0.0f;
        left_y_lane = y_coordinate_of_lane;
        right_y_lane = y_coordinate_of_lane;
    }

    vector<int> turn_edges = get_lane_edges(mask_red_green_, y_coordinate_of_turn, 0.0f, detection_offset_lane_y_);

    pair<float, float> turn_position = get_lane_position(turn_edges, y_coordinate_of_turn);
    float left_x_turn = turn_position.first;
    float right_x_turn = turn_position.second;
    if (right_x_turn == frame_.cols - 1) {
        left_x_turn = 0;
        right_x_turn = 0;
    }

    float width_lane = right_x_lane - left_x_lane;
    float width_turn = right_x_turn - left_x_turn;
    float center_x_lane = (left_x_lane + right_x_lane) / 2.0f;
    float center_x_turn = (left_x_turn + right_x_turn) / 2.0f;

    int approve_x_left = static_cast<int>(round(mask_red_green_.cols * 0.155f));
    int approve_x_right = static_cast<int>(round(mask_red_green_.cols * 0.845f));

    int approve_upper_y_left = 0;
    int approve_lower_y_left = 0;
    for (int y = mask_red_green_.rows - 1; y >= 0; --y) {
        if (mask_red_green_.at<uint8_t>(y, approve_x_left) >= 128) {
            if (approve_upper_y_left == 0) {
                approve_upper_y_left = y;
                approve_lower_y_left = y;
            } else {
                approve_lower_y_left = y;
            }
        } else {
            if (approve_upper_y_left != 0) {
                break;
            }
        }
    }

    int approve_upper_y_right = 0;
    int approve_lower_y_right = 0;
    for (int y = mask_red_green_.rows - 1; y >= 0; --y) {
        if (mask_red_green_.at<uint8_t>(y, approve_x_right) >= 128) {
            if (approve_upper_y_right == 0) {
                approve_upper_y_right = y;
                approve_lower_y_right = y;
            } else {
                approve_lower_y_right = y;
            }
        } else {
            if (approve_upper_y_right != 0) {
                break;
            }
        }
    }

    if (approve_upper_y_left != 0 && approve_upper_y_right != 0) {
        if (
            (y_coordinate_of_lane >= approve_lower_y_left + (approve_lower_y_left - approve_upper_y_left) &&
             y_coordinate_of_lane <= approve_upper_y_left - (approve_lower_y_left - approve_upper_y_left))
            ||
            (y_coordinate_of_lane >= approve_lower_y_right + (approve_lower_y_right - approve_upper_y_right) &&
             y_coordinate_of_lane <= approve_upper_y_right - (approve_lower_y_right - approve_upper_y_right))
        ) {
            int distance = min(approve_lower_y_left, approve_lower_y_right) - y_coordinate_of_lane;
            if (distance < 0) {
                detection_offset_lane_y_ = distance;
            } else {
                detection_offset_lane_y_ = 0;
            }
        } else {
            detection_offset_lane_y_ = 0;
        }
    } else {
        detection_offset_lane_y_ = 0;
    }

    if (width_turn == 0) {
        if (approve_upper_y_left != 0) {
            turn_ahead_detected_ = true;
            turn_ahead_direction_ = TURN_LEFT;
        }
        if (approve_upper_y_right != 0) {
            turn_ahead_detected_ = true;
            turn_ahead_direction_ = TURN_RIGHT;
        }
    } else {
        turn_ahead_detected_ = false;
        turn_ahead_direction_ = TURN_NONE;
    }

    if (approve_upper_y_left != 0 && approve_upper_y_right != 0) {
        turn_ahead_detected_ = false;
        turn_ahead_direction_ = TURN_NONE;
    }

    if (approve_upper_y_left == 0 && approve_upper_y_right == 0) {
        turn_ahead_detected_ = false;
        turn_ahead_direction_ = TURN_NONE;
    }

    if (turn_ahead_detected_) {
        last_turn_ahead_detected_ = current_time;
        lane_change_current_lane_ = 0;
        lane_change_start_time_ = current_time;
        lane_change_start_offset_ = lane_change_offset_;
    }

    bool indicator_changed_by_code = turn_ahead_detected_;

    if (indicator_left_ != last_indicator_left_) {
        indicator_left_wait_for_response_ = false;
    }
    if (indicator_right_ != last_indicator_right_) {
        indicator_right_wait_for_response_ = false;
    }

    if (current_time - 1 > indicator_left_response_timer_) {
        indicator_left_wait_for_response_ = false;
    }
    if (current_time - 1 > indicator_right_response_timer_) {
        indicator_right_wait_for_response_ = false;
    }

    if (indicator_left_ && indicator_left_ != last_indicator_left_ && !indicator_changed_by_code && current_time - 1 > last_turn_ahead_detected_) {
        lane_change_current_lane_ += 1;
        lane_change_start_time_ = current_time;
        lane_change_start_offset_ = lane_change_offset_;
    }
    if (indicator_right_ && indicator_right_ != last_indicator_right_ && !indicator_changed_by_code && current_time - 1 > last_turn_ahead_detected_) {
        lane_change_current_lane_ -= 1;
        lane_change_start_time_ = current_time;
        lane_change_start_offset_ = lane_change_offset_;
    }

    lane_change_progress_ = static_cast<float>(clamp((current_time - lane_change_start_time_) / 3.0, 0.0, 1.0));
    lane_change_target_offset_ = static_cast<float>(frame_.cols / 24.5f) * static_cast<float>(lane_change_current_lane_);
    lane_change_offset_ = lane_change_start_offset_ + (lane_change_target_offset_ - lane_change_start_offset_) * lane_change_progress_;


    float correction = 0.0f;
    if (width_lane != 0) {
        correction = (frame_.cols / 2.0f - center_x_lane) / frame_.cols * 7.0f;
        if (turn_ahead_direction_ == TURN_LEFT) {
            correction -= width_lane / 1200.0f;
        } else if (turn_ahead_direction_ == TURN_RIGHT) {
            correction += width_lane / 1200.0f;
        }
        correction += lane_change_offset_ / frame_.cols * 7.0f;
    }


    if (control_enabled_) {
        const float elapsed_seconds = static_cast<float>(min(current_time - last_steering_time_, 0.2));
        const float smoothing_weight = 1.0f - pow(1.0f / 3.0f, elapsed_seconds * 20.0f);
        correction = last_correction_ + (correction - last_correction_) * smoothing_weight;
        last_correction_ = correction;
        last_steering_time_ = current_time;

        if (telemetry_.truck.speed > -0.1f) {
            controller_.set_steering(-correction);
        } else {
            controller_.set_steering(correction);
        }

        // handle indicators for turns
        if (turn_ahead_direction_ == TURN_LEFT && !indicator_left_ && !indicator_left_wait_for_response_) {
            controller_.press(ets2la_controller::Button::blinker_left);
            indicator_left_wait_for_response_ = true;
            indicator_left_response_timer_ = current_time;
        }
        if (turn_ahead_direction_ == TURN_RIGHT && !indicator_right_ && !indicator_right_wait_for_response_) {
            controller_.press(ets2la_controller::Button::blinker_right);
            indicator_right_wait_for_response_ = true;
            indicator_right_response_timer_ = current_time;
        }

        // handle indicators for lane changes
        if (lane_change_progress_ == 1.0f && indicator_left_ && !indicator_left_wait_for_response_ && !indicator_changed_by_code) {
            controller_.press(ets2la_controller::Button::blinker_left);
            indicator_left_wait_for_response_ = true;
            indicator_left_response_timer_ = current_time;
        }
        if (lane_change_progress_ == 1.0f && indicator_right_ && !indicator_right_wait_for_response_ && !indicator_changed_by_code) {
            controller_.press(ets2la_controller::Button::blinker_right);
            indicator_right_wait_for_response_ = true;
            indicator_right_response_timer_ = current_time;
        }
    }


    last_indicator_left_ = indicator_left_;
    last_indicator_right_ = indicator_right_;

    NavigationDetectionData navigation_detection_data{
        .turn = turn_ahead_direction_
    };
    shared_data_.set("navigation_detection", navigation_detection_data);


    draw_list_->rectangle(
        utils::ScreenCoordinates{
            route_advisor.top_left.x - 1,
            route_advisor.top_left.y - 1
        },
        utils::ScreenCoordinates{
            route_advisor.bottom_right.x + 1,
            route_advisor.bottom_right.y + 1
        },
        0,
        1,
        control_enabled_ ?utils::ColorFloat{0.0f, 1.0f, 0.0f, 1.0f} : utils::ColorFloat{1.0f, 0.0f, 0.0f, 1.0f}
    );

    if (width_lane != 0) {
        draw_list_->line(
            utils::ScreenCoordinates{
                route_advisor.top_left.x + left_x_lane,
                route_advisor.top_left.y + left_y_lane
            },
            utils::ScreenCoordinates{
                route_advisor.top_left.x + right_x_lane,
                route_advisor.top_left.y + right_y_lane
            },
            1,
            3,
            {0.0f, 1.0f, 1.0f, 1.0f}
        );
    }

    if (width_turn != 0) {
        draw_list_->line(
            utils::ScreenCoordinates{
                route_advisor.top_left.x + left_x_turn,
                route_advisor.top_left.y + y_coordinate_of_turn
            },
            utils::ScreenCoordinates{
                route_advisor.top_left.x + right_x_turn,
                route_advisor.top_left.y + y_coordinate_of_turn
            },
            1,
            3,
            {0.0f, 1.0f, 1.0f, 1.0f}
        );
    }

    if (approve_lower_y_left != 0) {
        draw_list_->line(
            utils::ScreenCoordinates{
                route_advisor.top_left.x + approve_x_left,
                route_advisor.top_left.y + approve_upper_y_left
            },
            utils::ScreenCoordinates{
                route_advisor.top_left.x + approve_x_left,
                route_advisor.top_left.y + approve_lower_y_left
            },
            1,
            3,
            {0.0f, 1.0f, 1.0f, 1.0f}
        );
    }

    if (approve_lower_y_right != 0) {
        draw_list_->line(
            utils::ScreenCoordinates{
                route_advisor.top_left.x + approve_x_right,
                route_advisor.top_left.y + approve_upper_y_right
            },
            utils::ScreenCoordinates{
                route_advisor.top_left.x + approve_x_right,
                route_advisor.top_left.y + approve_lower_y_right
            },
            1,
            3,
            {0.0f, 1.0f, 1.0f, 1.0f}
        );
    }

    draw_list_->publish();
}