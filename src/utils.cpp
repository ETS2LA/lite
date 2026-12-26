#include "utils.h"
#include <numbers>

using namespace std;


namespace utils {


/**
 * PID controller class.
 * @param kp Proportional gain
 * @param ki Integral gain
 * @param kd Derivative gain
 */
PIDController::PIDController(float kp, float ki, float kd):
kp_(kp),
ki_(ki),
kd_(kd),
integral_(0.0f),
integral_limit_(1.0f),
previous_error_(0.0f) {}

/**
 * Set the PID gains.
 * @param kp Proportional gain
 * @param ki Integral gain
 * @param kd Derivative gain
 */
void PIDController::set_gains(float kp, float ki, float kd) {
    kp_ = kp;
    ki_ = ki;
    kd_ = kd;
}

/**
 * Get the PID gains.
 * @param kp Proportional gain
 * @param ki Integral gain
 * @param kd Derivative gain
 */
void PIDController::get_gains(float& kp, float& ki, float& kd) {
    kp = kp_;
    ki = ki_;
    kd = kd_;
}

/**
 * Set the integral limit to prevent windup.
 * @param limit The maximum absolute value for the integral term.
 */
void PIDController::set_integral_limit(float limit) {
    integral_limit_ = abs(limit);
}

/**
 * Get the integral limit.
 * @param limit The maximum absolute value for the integral term.
 */
void PIDController::get_integral_limit(float& limit) {
    limit = integral_limit_;
}

/**
 * Update the PID controller with the target and current values, and get the control output.
 * @param target The desired target value.
 * @param current_value The current value to compare against the target.
 * @return The control output calculated by the PID controller.
 */
float PIDController::update(float target, float current_value) {
    auto current_time = chrono::high_resolution_clock::now();
    float dt = chrono::duration<float>(current_time - last_update_time_).count();
    if (dt <= 0.0f) {
        return previous_output_;
    }
    last_update_time_ = current_time;

    float error = target - current_value;
    if (!initialized_) {
        previous_error_ = error;
        initialized_ = true;
    }

    integral_ += error * dt;
    float derivative = (error - previous_error_) / dt;
    float output = kp_ * error + ki_ * integral_ + kd_ * derivative;

    integral_ = clamp(integral_, -integral_limit_, integral_limit_);
    previous_error_ = error;
    previous_output_ = output;
    return output;
}

/**
 * Reset the PID controller.
 */
void PIDController::reset() {
    initialized_ = false;
    integral_ = 0.0f;
    previous_error_ = 0.0f;
    previous_output_ = 0.0f;
    last_update_time_ = chrono::steady_clock::now();
}


/**
 * Timer class.
 */
Timer::Timer():
    timer_(CreateWaitableTimerExW(
        nullptr,
        nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE
    )),
    last_delta_update_(0.0),
    last_fps_update_() {}

/**
 * Limit the frame rate to a specified FPS.
 * @param fps The maximum frames per second to limit to.
 */
void Timer::limit_fps(float fps) {
    double frame_time = 1.0 / static_cast<double>(fps);
    double remaining = frame_time - chrono::duration<double>(chrono::high_resolution_clock::now() - last_limit_update_).count();
    if (remaining > 0.0) {
        LARGE_INTEGER due_time{};
        due_time.QuadPart = -static_cast<LONGLONG>(ceil(remaining * 10000000.0));
        SetWaitableTimer(timer_, &due_time, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(timer_, INFINITE);
    }
    last_limit_update_ = chrono::high_resolution_clock::now();
}

/**
 * Start the timer.
 */
void Timer::start() {
    start_time_ = chrono::high_resolution_clock::now();
}

/**
 * Get the elapsed time in seconds since the timer was started.
 * @return Elapsed time in seconds.
 */
double Timer::get_seconds() {
    auto now = chrono::high_resolution_clock::now();
    return chrono::duration<double>(now - start_time_).count();
}

/**
 * Get the elapsed time in milliseconds since the timer was started.
 * @return Elapsed time in milliseconds.
 */
double Timer::get_milliseconds() {
    auto now = chrono::high_resolution_clock::now();
    return chrono::duration<double, milli>(now - start_time_).count();
}

/**
 * Get the elapsed time in microseconds since the timer was started.
 * @return Elapsed time in microseconds.
 */
double Timer::get_microseconds() {
    auto now = chrono::high_resolution_clock::now();
    return chrono::duration<double, micro>(now - start_time_).count();
}

/**
 * Get the delta time based on the time since the last get_delta_time() call.
 * @return The calculated FPS.
 */
double Timer::get_delta_time() {
    double current_time = chrono::duration<double>(chrono::high_resolution_clock::now().time_since_epoch()).count();
    double delta = current_time - last_delta_update_;
    last_delta_update_ = current_time;
    return delta;
}

/**
 * Get the frames per second based on the time since the last get_fps() call.
 * @return The calculated FPS.
 */
double Timer::get_fps() {
    double current_time = chrono::duration<double>(chrono::high_resolution_clock::now().time_since_epoch()).count();
    double fps = 1.0 / (current_time - last_fps_update_);
    last_fps_update_ = current_time;
    return fps;
}


/**
 * Finds a window whose title contains window_name but does not include any blacklist terms.
 * @param window_name The name (or part of the name) of the window to find.
 * @param blacklist A list of terms that should not be present in the window title.
 * @return The handle to the found window, or nullptr if no suitable window was found.
 */
HWND find_window(const wstring& window_name, const vector<wstring>& blacklist) {
    HWND found_handle = nullptr;

    struct Params {
        const wstring* target_name;
        const vector<wstring>* blacklist;
        HWND* output;
    } params{ &window_name, &blacklist, &found_handle };

    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            auto params = reinterpret_cast<Params*>(lParam);
            const wstring& target_name = *params->target_name;
            const vector<wstring>& blacklist = *params->blacklist;

            const int length = GetWindowTextLengthW(hwnd);
            if (length == 0) return TRUE;

            wstring window_title(length + 1, L'\0');
            GetWindowTextW(hwnd, &window_title[0], length + 1);
            window_title.resize(length);

            if (window_title.find(target_name) != wstring::npos) {
                for (const auto& term : blacklist) {
                    // if any blacklist term is found, skip this window
                    if (window_title.find(term) != wstring::npos) return TRUE;
                }
                // valid window found, stop enumeration
                *params->output = hwnd;
                return FALSE;
            }

            return TRUE;
        },
        reinterpret_cast<LPARAM>(&params)
    );

    return found_handle;
}


/**
 * Get the position of a window.
 * @param hwnd The handle to the window.
 * @return A vector containing the x1, y1, x2, and y2 coordinates of the window.
 */
ScreenArea get_window_position(HWND hwnd) {
    ScreenArea position;

    if (hwnd == nullptr) {
        return position;
    }

    RECT client_rect;
    if (!GetClientRect(hwnd, &client_rect)) {
        return position;
    }

    POINT top_left{client_rect.left, client_rect.top};
    POINT bottom_right{client_rect.right, client_rect.bottom};
    if (!ClientToScreen(hwnd, &top_left) || !ClientToScreen(hwnd, &bottom_right)) {
        return position;
    }

    position.top_left.x = top_left.x;
    position.top_left.y = top_left.y;
    position.bottom_right.x = bottom_right.x;
    position.bottom_right.y = bottom_right.y;

    return position;
}


/**
 * Get the position of the route advisor area in the frame.
 * @param frame The full game frame.
 * @param side_right Whether the route advisor is on the right side or left side of the frame.
 * @return A ScreenArea structure containing the coordinates of the route advisor area.
 */
ScreenArea get_route_advisor_position(
    const cv::Mat& frame,
    const bool side_right
) {
    const double margin_side = 24.0;
    const double margin_bottom_with_route = 51.0;
    const double margin_bottom_without_route = 24.0;
    const double map_width = 324.0;
    const double map_height_with_route = 228.0;
    const double narrowest_aspect_ratio = 1.6;

    const double layout_height = std::fmin(
        static_cast<double>(frame.rows),
        frame.cols / narrowest_aspect_ratio
    );

    const double scale = layout_height / 1080.0;
    const double offset_y = std::floor((frame.rows - layout_height) / 2.0 + 0.5);
    const double layout_bottom = offset_y + layout_height;

    const double width = std::floor(map_width * scale);
    const double top = std::floor(layout_bottom - (margin_bottom_with_route + map_height_with_route) * scale + 0.5);

    const double right_side_left = std::floor(frame.cols - (margin_side + map_width) * scale);
    const double left = side_right ? right_side_left : frame.cols - (right_side_left + width);

    const double bottom_with_route = top + std::floor(map_height_with_route * scale + 0.5);
    const double bottom_without_route = std::floor(layout_bottom - margin_bottom_without_route * scale);

    bool has_route = true;
    const int sample_row = static_cast<int>(bottom_without_route) - 2;
    const int sample_left = std::max(0, static_cast<int>(left));
    const int sample_right = std::min(frame.cols, static_cast<int>(left + width));

    if (!frame.empty() && frame.depth() == CV_8U && frame.channels() >= 3
        && sample_row >= 0 && sample_row < frame.rows && sample_right > sample_left) {
        const int tolerance = 5;
        const int channel_count = frame.channels();
        const uchar* row = frame.ptr<uchar>(sample_row);

        int road_pixel_count = 0;
        int sample_count = 0;
        for (int x = sample_left; x < sample_right; x += 2) {
            const uchar* pixel = row + x * channel_count;
            const int first = pixel[0];
            const int second = pixel[1];
            const int third = pixel[2];

            const bool discovered_rgb = (
                std::abs(first - 255) <= tolerance &&
                std::abs(second - 198) <= tolerance &&
                std::abs(third - 76) <= tolerance
            );
            const bool discovered_bgr = (
                std::abs(first - 76) <= tolerance &&
                std::abs(second - 198) <= tolerance &&
                std::abs(third - 255) <= tolerance
            );
            const bool undiscovered = (
                std::abs(first - 112) <= tolerance &&
                std::abs(second - 112) <= tolerance &&
                std::abs(third - 112) <= tolerance
            );

            if (discovered_rgb || discovered_bgr || undiscovered) {
                road_pixel_count++;
            }
            sample_count++;
        }

        has_route = road_pixel_count * 100 <= sample_count * 15;
    }

    ScreenArea area;
    area.top_left = {left, top};
    area.bottom_right = {left + width, has_route ? bottom_with_route : bottom_without_route};
    return area;
}


/**
 * Applies a crop to the given frame to focus on the route advisor area.
 * @param frame The frame to apply the crop to.
 * @param side_right Whether the route advisor is on the right side or left side of the frame.
 */
void apply_route_advisor_crop(cv::Mat& frame, const bool side_right) {
    const ScreenArea area = get_route_advisor_position(frame, side_right);

    int map_x1 = max(0, min(static_cast<int>(area.top_left.x), frame.cols));
    int map_y1 = max(0, min(static_cast<int>(area.top_left.y), frame.rows));
    int map_x2 = max(0, min(static_cast<int>(area.bottom_right.x), frame.cols));
    int map_y2 = max(0, min(static_cast<int>(area.bottom_right.y), frame.rows));

    if (map_x1 >= map_x2 || map_y1 >= map_y2) {
        return;
    }

    frame = frame(cv::Rect(map_x1, map_y1, map_x2 - map_x1, map_y2 - map_y1)).clone();
}


/**
 * Determine whether a route is planned from the size of the cropped route advisor frame.
 * @param frame_width The width of the cropped route advisor frame in pixels.
 * @param frame_height The height of the cropped route advisor frame in pixels.
 * @return True if a route is planned.
 */
static bool is_route_planned_from_frame_size(
    const int frame_width,
    const int frame_height
) {
    const double map_width = 324.0;
    const double map_height_with_route = 228.0;
    const double map_height_without_route = 255.0;

    const double aspect_ratio = static_cast<double>(frame_width) / static_cast<double>(frame_height);
    const double aspect_ratio_with_route = map_width / map_height_with_route;
    const double aspect_ratio_without_route = map_width / map_height_without_route;

    return abs(aspect_ratio - aspect_ratio_with_route) <= abs(aspect_ratio - aspect_ratio_without_route);
}


/**
 * Camera model of the route advisor at the closest zoom level.
 * The values were measured with RenderDoc and the help of Claude.
 */
namespace {
struct RouteAdvisorCamera {
    double sin_pitch;
    double cos_pitch;
    double tan_half_vertical_fov;
    double aspect_ratio;
    double height_above_ground;
    double distance_behind_truck;
};
}

/**
 * Get the route advisor camera model for a cropped route advisor frame.
 * @param frame_width The width of the cropped route advisor frame in pixels, must be greater than zero.
 * @param frame_height The height of the cropped route advisor frame in pixels, must be greater than zero.
 * @return The camera model.
 */
static RouteAdvisorCamera get_route_advisor_camera(
    const int frame_width,
    const int frame_height
) {
    const bool route_planned = is_route_planned_from_frame_size(frame_width, frame_height);
    const double camera_pitch_degrees = 40.0;
    const double camera_distance = 50.0;
    const double vertical_projection_scale = route_planned ? 1.58904 : 1.51780;
    const double ground_below_truck_arrow = 1.0;

    const double camera_pitch = degrees_to_radians(camera_pitch_degrees);

    RouteAdvisorCamera camera;
    camera.sin_pitch = sin(camera_pitch);
    camera.cos_pitch = cos(camera_pitch);
    camera.tan_half_vertical_fov = 1.0 / vertical_projection_scale;
    camera.aspect_ratio = static_cast<double>(frame_width) / static_cast<double>(frame_height);
    camera.height_above_ground = camera_distance * camera.sin_pitch + ground_below_truck_arrow;
    camera.distance_behind_truck = camera_distance * camera.cos_pitch;
    return camera;
}


/**
 * Convert a route advisor pixel to a ground position relative to the truck.
 * @param pixel The pixel in the frame.
 * @param frame_width The width of the cropped route advisor frame in pixels.
 * @param frame_height The height of the cropped route advisor frame in pixels.
 * @return The ground position relative to the truck, or nullopt if the frame is invalid or the pixel does not hit the ground.
 */
static optional<Coordinates> convert_route_advisor_pixel_to_truck_ground(
    const ScreenCoordinates& pixel,
    const int frame_width,
    const int frame_height
) {
    if (frame_width <= 0 || frame_height <= 0) {
        return nullopt;
    }

    const RouteAdvisorCamera camera = get_route_advisor_camera(frame_width, frame_height);

    const double normalized_x = 2.0 * pixel.x / frame_width - 1.0;
    const double normalized_y = 1.0 - 2.0 * pixel.y / frame_height;
    const double ray_right = normalized_x * camera.aspect_ratio * camera.tan_half_vertical_fov;
    const double ray_up = normalized_y * camera.tan_half_vertical_fov;

    const double ray_y = -camera.sin_pitch + ray_up * camera.cos_pitch;
    const double ray_z = -camera.cos_pitch - ray_up * camera.sin_pitch;
    if (ray_y >= 0.0) {
        return nullopt;
    }

    const double ray_length = -camera.height_above_ground / ray_y;

    return Coordinates{
        ray_right * ray_length,
        0.0,
        camera.distance_behind_truck + ray_z * ray_length
    };
}


/**
 * Convert a ground position relative to the truck to a pixel of the route advisor.
 * @param ground_offset The ground position relative to the truck, the y coordinate is ignored.
 * @param frame_width The width of the cropped route advisor frame in pixels.
 * @param frame_height The height of the cropped route advisor frame in pixels.
 * @return The pixel coordinates, or nullopt if the frame is invalid or the position is behind the camera.
 */
static optional<ScreenCoordinates> convert_truck_ground_to_route_advisor_pixel(
    const Coordinates& ground_offset,
    const int frame_width,
    const int frame_height
) {
    if (frame_width <= 0 || frame_height <= 0) {
        return nullopt;
    }

    const RouteAdvisorCamera camera = get_route_advisor_camera(frame_width, frame_height);

    const double camera_to_point_y = -camera.height_above_ground;
    const double camera_to_point_z = ground_offset.z - camera.distance_behind_truck;

    const double depth = -camera_to_point_y * camera.sin_pitch - camera_to_point_z * camera.cos_pitch;
    if (depth <= 0.0) {
        return nullopt;
    }
    const double up_distance = camera_to_point_y * camera.cos_pitch - camera_to_point_z * camera.sin_pitch;

    const double ray_right = ground_offset.x / depth;
    const double ray_up = up_distance / depth;
    const double normalized_x = ray_right / (camera.aspect_ratio * camera.tan_half_vertical_fov);
    const double normalized_y = ray_up / camera.tan_half_vertical_fov;

    return ScreenCoordinates{
        (normalized_x + 1.0) * frame_width / 2.0,
        (1.0 - normalized_y) * frame_height / 2.0
    };
}


/**
 * Convert a pixel of the route advisor to a world coordinate.
 * @param pixel The pixel in the frame.
 * @param frame_width The width of the cropped route advisor frame in pixels.
 * @param frame_height The height of the cropped route advisor frame in pixels.
 * @param telemetry The telemetry data of the same moment as the frame.
 * @return The world coordinates of the pixel, or nullopt if the frame is invalid or the pixel does not hit the ground.
 */
optional<Coordinates> convert_route_advisor_pixel_to_world(
    const ScreenCoordinates& pixel,
    const int frame_width,
    const int frame_height,
    const ets2la_telemetry::Telemetry& telemetry
) {
    const optional<Coordinates> ground_offset = convert_route_advisor_pixel_to_truck_ground(pixel, frame_width, frame_height);
    if (!ground_offset) {
        return nullopt;
    }

    const Rotations truck_heading{
        0.0f,
        telemetry.truck.world.orientation.heading * 360.0f,
        0.0f
    };
    const Coordinates rotated_offset = rotate_vector(*ground_offset, truck_heading);

    return Coordinates{
        telemetry.truck.world.position.x + rotated_offset.x,
        telemetry.truck.world.position.y + rotated_offset.y,
        telemetry.truck.world.position.z + rotated_offset.z
    };
}


/**
 * Convert a world coordinate to a pixel of the route advisor.
 * @param world The world coordinate.
 * @param frame_width The width of the cropped route advisor frame in pixels.
 * @param frame_height The height of the cropped route advisor frame in pixels.
 * @param telemetry The telemetry data of the same moment as the frame.
 * @return The pixel coordinates, or nullopt if the frame is invalid or the world coordinate is behind the camera.
 */
optional<ScreenCoordinates> convert_world_to_route_advisor_pixel(
    const Coordinates& world,
    const int frame_width,
    const int frame_height,
    const ets2la_telemetry::Telemetry& telemetry
) {
    const Coordinates world_offset{
        world.x - telemetry.truck.world.position.x,
        0.0,
        world.z - telemetry.truck.world.position.z
    };

    const Rotations inverse_truck_heading{
        0.0f,
        -telemetry.truck.world.orientation.heading * 360.0f,
        0.0f
    };
    const Coordinates ground_offset = rotate_vector(world_offset, inverse_truck_heading);

    return convert_truck_ground_to_route_advisor_pixel(ground_offset, frame_width, frame_height);
}


/**
 * Warp the cropped route advisor frame to a top down view.
 * @param frame The cropped route advisor frame.
 * @param output_width The width of the top down view in pixels.
 * @param output_height The height of the top down view in pixels.
 * @param meters_per_pixel The size of one pixel of the top down view in meters.
 * @param truck_output_position The position of the truck in the top down view.
 * @return The top down view, or an empty image if the frame or the parameters are invalid.
 */
cv::Mat warp_route_advisor_to_top_down(
    const cv::Mat& frame,
    const int output_width,
    const int output_height,
    const double meters_per_pixel,
    const ScreenCoordinates& truck_output_position
) {
    if (frame.empty() || output_width <= 0 || output_height <= 0 || meters_per_pixel <= 0.0) {
        return cv::Mat();
    }

    const double frame_width = static_cast<double>(frame.cols);
    const double frame_height = static_cast<double>(frame.rows);
    const ScreenCoordinates frame_corners[4] = {
        {0.0, 0.0},
        {frame_width, 0.0},
        {frame_width, frame_height},
        {0.0, frame_height}
    };

    cv::Point2f source_points[4];
    cv::Point2f destination_points[4];
    for (int corner_index = 0; corner_index < 4; corner_index++) {
        const optional<Coordinates> ground_offset = convert_route_advisor_pixel_to_truck_ground(
            frame_corners[corner_index],
            frame.cols,
            frame.rows
        );
        if (!ground_offset) {
            return cv::Mat();
        }

        const double destination_x = truck_output_position.x + ground_offset->x / meters_per_pixel;
        const double destination_y = truck_output_position.y + ground_offset->z / meters_per_pixel;
        source_points[corner_index] = cv::Point2f(
            static_cast<float>(frame_corners[corner_index].x - 0.5),
            static_cast<float>(frame_corners[corner_index].y - 0.5)
        );
        destination_points[corner_index] = cv::Point2f(
            static_cast<float>(destination_x - 0.5),
            static_cast<float>(destination_y - 0.5)
        );
    }

    const cv::Mat homography = cv::getPerspectiveTransform(source_points, destination_points);

    cv::Mat top_down;
    cv::warpPerspective(
        frame,
        top_down,
        homography,
        cv::Size(output_width, output_height),
        cv::INTER_LINEAR,
        cv::BORDER_CONSTANT,
        cv::Scalar()
    );
    return top_down;
}


/**
 * Get the current time in seconds with nanosecond precision.
 * @return The current time in seconds.
 */
double get_time_seconds() {
    auto now = chrono::high_resolution_clock::now();
    auto now_ns = chrono::time_point_cast<chrono::nanoseconds>(now);
    return static_cast<double>(now_ns.time_since_epoch().count()) / 1e9;
}


/**
 * Set the icon of a window.
 * @param hwnd The handle to the window.
 * @param icon_path The path to the .ico file.
 */
void set_icon(HWND hwnd, const wstring& icon_path) {
    HICON h_icon = static_cast<HICON>(LoadImageW(
        nullptr,
        icon_path.c_str(),
        IMAGE_ICON,
        32,
        32,
        LR_LOADFROMFILE | LR_DEFAULTSIZE | LR_SHARED
    ));

    if (h_icon) {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(h_icon));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(h_icon));
    }
}


/**
 * Set the title bar color of a window.
 * @param hwnd The handle to the window.
 * @param color The color to set the title bar to.
 */
void set_window_title_bar_color(HWND hwnd, COLORREF color) {
    if (!hwnd) return;

    HMODULE h_dwm = LoadLibraryW(L"dwmapi.dll");
    if (!h_dwm) return;

    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto pDwmSetWindowAttribute = reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(h_dwm, "DwmSetWindowAttribute"));
    if (!pDwmSetWindowAttribute) {
        return;
    }

    constexpr DWORD DWMWA_CAPTION_COLOR = 35;
    pDwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &color, sizeof(color));
}


/**
 * Set the outline color of a window.
 * @param hwnd The handle to the window.
 * @param color The color to set the outline to.
 */
void set_window_outline_color(HWND hwnd, COLORREF color) {
    if (!hwnd) return;

    HMODULE h_dwm = LoadLibraryW(L"dwmapi.dll");
    if (!h_dwm) return;

    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto pDwmSetWindowAttribute = reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(h_dwm, "DwmSetWindowAttribute"));
    if (!pDwmSetWindowAttribute) {
        return;
    }

    constexpr DWORD DWMWA_BORDER_COLOR = 34;
    pDwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &color, sizeof(color));
}


/**
 * Calculate the dot product of two 3D vectors.
 * @param a The first vector.
 * @param b The second vector.
 * @return The dot product of the two vectors.
 */
double dot_product(const Coordinates& a, const Coordinates& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}


/**
 * Convert degrees to radians.
 * @param degrees The angle in degrees.
 * @return The angle in radians.
 */
float degrees_to_radians(const float degrees) {
    return degrees * static_cast<float>(numbers::pi) / 180.0f;
}


/**
 * Convert radians to degrees.
 * @param radians The angle in radians.
 * @return The angle in degrees.
 */
float radians_to_degrees(const float radians) {
    return radians * 180.0f / static_cast<float>(numbers::pi);
}


/**
 * Convert degrees to radians.
 * @param degrees The angle in degrees.
 * @return The angle in radians.
 */
double degrees_to_radians(const double degrees) {
    return degrees * numbers::pi / 180.0;
}


/**
 * Convert radians to degrees.
 * @param radians The angle in radians.
 * @return The angle in degrees.
 */
double radians_to_degrees(const double radians) {
    return radians * 180.0 / numbers::pi;
}


/**
 * Calculate the focal length of a camera given its field of view and frame height.
 * @param fov_degrees The field of view in degrees.
 * @param frame_height The height of the camera frame in pixels.
 * @return The focal length of the camera.
 */
double calculate_focal_length(const double fov_degrees, const double frame_height) {
    return (frame_height * (4.0 / 3.0) / 2.0) / tan(degrees_to_radians(fov_degrees) / 2.0);
}


/**
 * Convert world coordinates to screen coordinates.
 * @param world_coords The world coordinates.
 * @param camera_coords The camera coordinates.
 * @param window_width The width of the window.
 * @param window_height The height of the window.
 * @return The screen projection.
 */
ScreenProjection convert_to_screen_coordinate(const Coordinates& world_coords, const CameraCoordinates& camera_coords, const int window_width, const int window_height) {
    ScreenProjection screen_proj;

    double relative_x = world_coords.x - camera_coords.x;
    double relative_y = world_coords.y - camera_coords.y;
    double relative_z = world_coords.z - camera_coords.z;

    float cos_yaw = cos(degrees_to_radians(camera_coords.yaw));
    float sin_yaw = sin(degrees_to_radians(camera_coords.yaw));
    double new_x = relative_x * cos_yaw + relative_z * sin_yaw;
    double new_z = relative_z * cos_yaw - relative_x * sin_yaw;

    float cos_pitch = cos(degrees_to_radians(camera_coords.pitch));
    float sin_pitch = sin(degrees_to_radians(camera_coords.pitch));
    double new_y = relative_y * cos_pitch - new_z * sin_pitch;
    double final_z = new_z * cos_pitch + relative_y * sin_pitch;

    float cos_roll = cos(degrees_to_radians(camera_coords.roll));
    float sin_roll = sin(degrees_to_radians(camera_coords.roll));
    double final_x = new_x * cos_roll - new_y * sin_roll;
    double final_y = new_y * cos_roll + new_x * sin_roll;


    if (final_z >= 0) {
        screen_proj.coordinates.x = -1;
        screen_proj.coordinates.y = -1;
        screen_proj.distance = -1;
        screen_proj.view_depth = -1;
        return screen_proj;
    }

    // FOV for 6th cam is always 65 degrees
    double focal_length = calculate_focal_length(65.0, window_height);

    screen_proj.coordinates.x = (final_x / final_z) * focal_length + (window_width / 2.0);
    screen_proj.coordinates.y = (final_y / final_z) * focal_length + (window_height / 2.0);

    screen_proj.coordinates.x = window_width - screen_proj.coordinates.x;

    screen_proj.distance = sqrt(relative_x * relative_x + relative_y * relative_y + relative_z * relative_z);
    screen_proj.view_depth = -final_z;

    return screen_proj;
}


/**
 * Convert screen coordinates to angles.
 * @param screen_coord The screen coordinates.
 * @param window_width The width of the window.
 * @param window_height The height of the window.
 * @return The angles corresponding to the screen coordinates.
 */
Angles convert_to_angles(const ScreenCoordinates screen_coord, const int window_width, const int window_height) {
    Angles angles;

    // FOV for 6th cam is always 65 degrees
    double focal_length = calculate_focal_length(65.0, window_height);

    angles.azimuth = atan2(screen_coord.x - window_width / 2.0, focal_length) * (180.0f / numbers::pi);
    angles.elevation = atan2(screen_coord.y - window_height / 2.0, focal_length) * (180.0f / numbers::pi);

    return angles;
}


/**
 * Rotate a vector by given rotation angles.
 * @param vector The vector to rotate.
 * @param rotations The rotation angles in degrees.
 * @return The rotated vector.
 */
Coordinates rotate_vector(const Coordinates& vector, const Rotations& rotations) {
    float pitch = degrees_to_radians(rotations.pitch);
    float yaw = degrees_to_radians(rotations.yaw);
    float roll = degrees_to_radians(rotations.roll);

    float cos_pitch = cos(pitch);
    float sin_pitch = sin(pitch);
    float cos_yaw = cos(yaw);
    float sin_yaw = sin(yaw);
    float cos_roll = cos(roll);
    float sin_roll = sin(roll);

    Coordinates result;

    result.x = (
        vector.x * (cos_yaw * cos_roll + sin_yaw * sin_pitch * sin_roll) +
        vector.y * (-sin_roll * cos_yaw + cos_roll * sin_pitch * sin_yaw) +
        vector.z * cos_pitch * sin_yaw
    );

    result.y = (
        vector.x * (cos_pitch * sin_roll) +
        vector.y * cos_roll * cos_pitch +
        vector.z * -sin_pitch
    );

    result.z = (
        vector.x * (-sin_yaw * cos_roll + cos_yaw * sin_pitch * sin_roll) +
        vector.y * (sin_roll * sin_yaw + cos_roll * sin_pitch * cos_yaw) +
        vector.z * cos_pitch * cos_yaw
    );

    return result;
}


/**
 * Get the coordinates of the 6th camera from telemetry data.
 * @param telemetry_data The telemetry data.
 * @return The coordinates of the 6th camera.
 */
CameraCoordinates get_6th_camera_coordinate(const ets2la_telemetry::Telemetry& telemetry) {
    // vector from the truck center to the 6th camera
    Coordinates offset_vector{
        0.0,
        1.5,
        -0.1
    };
    // only truck rotation
    Rotations truck_rotation{
        telemetry.truck.world.orientation.pitch * 360.0f,
        telemetry.truck.world.orientation.heading * 360.0f,
        telemetry.truck.world.orientation.roll * 360.0f
    };
    Coordinates rotated_offset = rotate_vector(offset_vector, truck_rotation);

    // truck position with rotated offset and with cabin rotation applied
    CameraCoordinates camera_coords{
        telemetry.truck.world.position.x + rotated_offset.x,
        telemetry.truck.world.position.y + rotated_offset.y,
        telemetry.truck.world.position.z + rotated_offset.z,
        360.0f - telemetry.truck.world.orientation.pitch * 360.0f + 360.0f - telemetry.truck.cabin_offset.orientation.pitch * 360.0f,
        360.0f - telemetry.truck.world.orientation.heading * 360.0f + 360.0f - telemetry.truck.cabin_offset.orientation.heading * 360.0f,
        360.0f - telemetry.truck.world.orientation.roll * 360.0f + 360.0f - telemetry.truck.cabin_offset.orientation.roll * 360.0f,
    };

    return camera_coords;
}


/**
 * Convert a camera-relative screen angle into a world-space ray direction.
 * @param angles The camera-relative screen angles.
 * @param cam The camera coordinates.
 * @return The world-space ray direction.
 */
Coordinates camera_ray_direction(const Angles& angles, const CameraCoordinates& cam) {
    const double az = degrees_to_radians(static_cast<double>(angles.azimuth));
    const double el = degrees_to_radians(static_cast<double>(angles.elevation));

    const double t_az = tan(az);
    const double t_el = -tan(el);
    const double len_inv = 1.0 / sqrt(t_az * t_az + t_el * t_el + 1.0);

    double x = t_az * len_inv;
    double y = t_el * len_inv;
    double z = -1.0 * len_inv;

    const double roll = degrees_to_radians(static_cast<double>(cam.roll));
    const double c_r = cos(roll);
    const double s_r = sin(roll);

    // rot_z(-roll)
    double nx = x * c_r + y * s_r;
    double ny = y * c_r - x * s_r;
    x = nx; y = ny;

    const double pitch = degrees_to_radians(static_cast<double>(cam.pitch));
    const double c_p = cos(pitch);
    const double s_p = sin(pitch);

    // rot_x(-pitch)
    ny = y * c_p + z * s_p;
    double nz = z * c_p - y * s_p;
    y = ny; z = nz;

    const double yaw = degrees_to_radians(static_cast<double>(cam.yaw));
    const double c_y = cos(yaw);
    const double s_y = sin(yaw);

    // rot_y(-yaw)
    nx = x * c_y - z * s_y;
    nz = z * c_y + x * s_y;

    return Coordinates{nx, y, nz};
}


}