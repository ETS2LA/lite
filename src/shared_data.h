#pragma once

#include "ObjectDetection/object_detection.h"
#include "tracker.h"
#include "utils.h"

#include <ets2la_telemetry/telemetry_reader.h>
#include <ets2la_depth/depth_reader.h>
#include <unordered_map>
#include <cstdint>
#include <utility>
#include <memory>
#include <string>
#include <mutex>
#include <any>


struct ObjectDetectionData {
    std::shared_ptr<const cv::Mat> frame;
    std::shared_ptr<const ets2la_depth::DepthFrame> depth;
    ObjectDetector::Detections objects;
    ets2la_telemetry::Telemetry telemetry;
    uint64_t frame_index = 0;
    uint64_t timestamp_qpc = 0;
};

struct PositionEstimationObject {
    Tracker::Object tracking;
    utils::PositionEstimationCoordinates position{};
    bool position_valid = false;
};

struct PositionEstimationData {
    std::vector<PositionEstimationObject> objects;
    uint64_t frame_index = 0;
    uint64_t timestamp_qpc = 0;
};

struct NavigationDetectionData {
    int turn;
};


class SharedData {
public:
    template <typename T>
    void set(const std::string& name, T value) {
        auto snapshot = std::make_shared<const T>(std::move(value));
        std::lock_guard lock(mutex_);
        values_[name] = std::move(snapshot);
    }

    template <typename T>
    std::shared_ptr<const T> get(const std::string& name) const {
        std::lock_guard lock(mutex_);
        const auto value = values_.find(name);
        if (value == values_.end()) {
            return nullptr;
        }

        return std::any_cast<std::shared_ptr<const T>>(value->second);
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::any> values_;
};