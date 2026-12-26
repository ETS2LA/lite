#pragma once

#include <ets2la_telemetry/telemetry_reader.h>
#include <opencv2/opencv.hpp>
#include <windows.h>
#include <optional>
#include <chrono>
#include <string>
#include <vector>


namespace utils {


/**
 * 3D coordinate structure.
 * @param x X coordinate.
 * @param y Y coordinate.
 * @param z Z coordinate.
 */
struct Coordinates {
    double x;
    double y;
    double z;
};

/**
 * Rotation structure.
 * @param pitch Pitch angle in degrees.
 * @param yaw Yaw angle in degrees.
 * @param roll Roll angle in degrees.
 */
struct Rotations {
    float pitch;
    float yaw;
    float roll;
};

/**
 * Angle structure.
 * @param azimuth Azimuth angle in degrees.
 * @param elevation Elevation angle in degrees.
 */
struct Angles {
    float azimuth;
    float elevation;
};

/**
 * Screen coordinate structure.
 * @param x X coordinate on the screen.
 * @param y Y coordinate on the screen.
 */
struct ScreenCoordinates {
    double x;
    double y;
};

/**
 * Screen area structure.
 * @param top_left Top left corner of the screen area.
 * @param bottom_right Bottom right corner of the screen area.
 */
struct ScreenArea {
    ScreenCoordinates top_left;
    ScreenCoordinates bottom_right;
};

/**
 * Screen projection structure.
 * @param coordinates The screen coordinates.
 * @param distance The distance from the camera to the point.
 * @param view_depth The depth of the point along the camera viewing direction in meters, this is what the game's depth map stores.
 */
struct ScreenProjection {
    ScreenCoordinates coordinates;
    double distance;
    double view_depth;
};

/**
 * Camera coordinate structure.
 * @param x X coordinate of the camera.
 * @param y Y coordinate of the camera.
 * @param z Z coordinate of the camera.
 * @param pitch Pitch angle of the camera in degrees.
 * @param yaw Yaw angle of the camera in degrees.
 * @param roll Roll angle of the camera in degrees.
 */
struct CameraCoordinates {
    double x;
    double y;
    double z;
    float pitch;
    float yaw;
    float roll;
};


/**
 * PositionEstimation coordinate structure.
 * @param left The left world coordinate of the object.
 * @param right The right world coordinate of the object.
 * @param center The center world coordinate of the object.
 */
struct PositionEstimationCoordinates {
    utils::Coordinates left;
    utils::Coordinates right;
    utils::Coordinates center;
};


/**
 * Float RGBA color structure.
 * @param r Red (0.0 - 1.0)
 * @param g Green (0.0 - 1.0)
 * @param b Blue (0.0 - 1.0)
 * @param a Alpha (0.0 - 1.0)
 */
struct ColorFloat {
    float r;
    float g;
    float b;
    float a;
};

/**
 * Integer RGBA color structure.
 * @param r Red (0 - 255)
 * @param g Green (0 - 255)
 * @param b Blue (0 - 255)
 * @param a Alpha (0 - 255)
 */
struct ColorInt {
    int r;
    int g;
    int b;
    int a;
};


class PIDController {
public:
    PIDController(float kp, float ki, float kd);
    void set_gains(float kp, float ki, float kd);
    void get_gains(float& kp, float& ki, float& kd);
    void set_integral_limit(float limit);
    void get_integral_limit(float& limit);
    float update(float target, float current_value);
    void reset();

private:
    bool initialized_ = false;
    float kp_;
    float ki_;
    float kd_;
    float integral_;
    float integral_limit_;
    float previous_error_;
    float previous_output_;
    std::chrono::steady_clock::time_point last_update_time_;
};


class Timer {
public:
    Timer();
    void start();
    void limit_fps(float fps);
    double get_seconds();
    double get_milliseconds();
    double get_microseconds();
    double get_delta_time();
    double get_fps();
private:
    HANDLE timer_ = nullptr;
    std::chrono::high_resolution_clock::time_point last_limit_update_;
    std::chrono::high_resolution_clock::time_point start_time_;
    double last_delta_update_;
    double last_fps_update_;
};


HWND find_window(
    const std::wstring& window_name,
    const std::vector<std::wstring>& blacklist
);
ScreenArea get_window_position(HWND hwnd);
ScreenArea get_route_advisor_position(
    const cv::Mat& frame,
    const bool side_right
);
void apply_route_advisor_crop(cv::Mat& frame, const bool side_right);

std::optional<Coordinates> convert_route_advisor_pixel_to_world(
    const ScreenCoordinates& pixel,
    const int frame_width,
    const int frame_height,
    const ets2la_telemetry::Telemetry& telemetry
);

std::optional<ScreenCoordinates> convert_world_to_route_advisor_pixel(
    const Coordinates& world,
    const int frame_width,
    const int frame_height,
    const ets2la_telemetry::Telemetry& telemetry
);

cv::Mat warp_route_advisor_to_top_down(
    const cv::Mat& frame,
    const int output_width,
    const int output_height,
    const double meters_per_pixel,
    const ScreenCoordinates& truck_output_position
);

double get_time_seconds();

void set_icon(HWND hwnd, const std::wstring& icon_path);
void set_window_title_bar_color(HWND hwnd, COLORREF color);
void set_window_outline_color(HWND hwnd, COLORREF color);

double dot_product(const Coordinates& a, const Coordinates& b);

float degrees_to_radians(const float degrees);
float radians_to_degrees(const float radians);
double degrees_to_radians(const double degrees);
double radians_to_degrees(const double radians);
double calculate_focal_length(const double fov_degrees, const double frame_height);

ScreenProjection convert_to_screen_coordinate(
    const Coordinates& world_coords,
    const CameraCoordinates& camera_coords,
    const int window_width,
    const int window_height
);

Angles convert_to_angles(
    const ScreenCoordinates screen_coord,
    const int window_width,
    const int window_height
);

Coordinates rotate_vector(
    const Coordinates& vector,
    const Rotations& rotation
);

CameraCoordinates get_6th_camera_coordinate(const ets2la_telemetry::Telemetry& telemetry);

Coordinates camera_ray_direction(const Angles& angles, const CameraCoordinates& cam);

}