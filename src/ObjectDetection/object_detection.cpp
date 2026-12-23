#include "ObjectDetection/object_detection.h"
#include "shared_data.h"

#include <ets2la_capture/synced_reader.h>
#include <ets2la_depth/depth_reader.h>
#include <dml_provider_factory.h>
#include <filesystem>
#include <algorithm>
#include <stdexcept>
#include <numeric>
#include <future>
#include <array>

using namespace std;


namespace {

ets2la_capture::SyncedFrame capture_frame;
ets2la_capture::SyncedReader reader;
ets2la_depth::DepthReader depth_reader;
vector<int> class_aware_nms(
    const vector<cv::Rect>& boxes,
    const vector<float>& scores,
    const vector<int>& class_ids,
    const float same_class_threshold,
    const float different_class_threshold
) {
    vector<int> order(boxes.size());
    iota(order.begin(), order.end(), 0);
    sort(order.begin(), order.end(), [&](const int left, const int right) {
        return scores[left] > scores[right];
    });

    vector<int> kept;
    for (const int candidate : order) {
        bool suppressed = false;
        for (const int selected : kept) {
            const cv::Rect intersection = boxes[candidate] & boxes[selected];
            const float union_area = static_cast<float>(boxes[candidate].area() + boxes[selected].area() - intersection.area());
            const float overlap = union_area > 0.0f ?
                static_cast<float>(intersection.area()) / union_area :
                0.0f;
            const float threshold = class_ids[candidate] == class_ids[selected] ?
                same_class_threshold :
                different_class_threshold;
            if (overlap > threshold) {
                suppressed = true;
                break;
            }
        }
        if (!suppressed) {
            kept.push_back(candidate);
        }
    }
    return kept;
}


Ort::SessionOptions make_session_options(
    const ObjectDetector::Device device,
    const int directml_adapter
) {
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);
    if (device == ObjectDetector::Device::DirectML) {
        Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(options, directml_adapter));
    }
    return options;
}

filesystem::path model_path() {
    wchar_t executable_path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable_path, MAX_PATH);
    if (length == 0 || length == MAX_PATH) {
        throw runtime_error("Could not determine the executable path.");
    }
    return filesystem::path(executable_path).parent_path() / "assets" / "yolo26n_2026-09-20_18-29-19-960x540.onnx";
}

}


ObjectDetector::ObjectDetector(SharedData& shared_data, const Config& config):
    config_(config),
    shared_data_(shared_data),
    environment_(ORT_LOGGING_LEVEL_WARNING, "ETS2LA-Lite object detection"),
    session_options_(make_session_options(config_.device, config_.directml_adapter)),
    session_(environment_, model_path().wstring().c_str(), session_options_)
{
    Ort::AllocatorWithDefaultOptions allocator;
    input_name_ = session_.GetInputNameAllocated(0, allocator).get();
    output_name_ = session_.GetOutputNameAllocated(0, allocator).get();

    const auto input_shape = session_.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
    if (input_shape.size() == 4 && input_shape[2] > 0 && input_shape[3] > 0) {
        input_height_ = static_cast<size_t>(input_shape[2]);
        input_width_ = static_cast<size_t>(input_shape[3]);
    }
}


ObjectDetector::Detections ObjectDetector::infer(const cv::Mat& frame) {
    const float scale = min(
        static_cast<float>(input_width_) / static_cast<float>(frame.cols),
        static_cast<float>(input_height_) / static_cast<float>(frame.rows)
    );
    const int resized_width = cvRound(frame.cols * scale);
    const int resized_height = cvRound(frame.rows * scale);
    const int pad_x = static_cast<int>(input_width_) - resized_width;
    const int pad_y = static_cast<int>(input_height_) - resized_height;

    cv::Mat bgr_frame;
    if (frame.channels() == 3) {
        bgr_frame = frame;
    } else if (frame.channels() == 4) {
        cv::cvtColor(frame, bgr_frame, cv::COLOR_BGRA2BGR);
    } else {
        throw runtime_error("Object detection requires a BGR or BGRA frame.");
    }

    cv::Mat resized;
    cv::resize(bgr_frame, resized, cv::Size(resized_width, resized_height));
    cv::Mat letterboxed(static_cast<int>(input_height_), static_cast<int>(input_width_), CV_8UC3, cv::Scalar(114, 114, 114));
    resized.copyTo(letterboxed(cv::Rect(pad_x / 2, pad_y / 2, resized_width, resized_height)));

    cv::Mat rgb;
    cv::cvtColor(letterboxed, rgb, cv::COLOR_BGR2RGB);
    rgb.convertTo(rgb, CV_32FC3, 1.0 / 255.0);

    vector<float> input_tensor_values(3 * input_width_ * input_height_);
    array<cv::Mat, 3> channels = {
        cv::Mat(static_cast<int>(input_height_), static_cast<int>(input_width_), CV_32FC1, input_tensor_values.data()),
        cv::Mat(static_cast<int>(input_height_), static_cast<int>(input_width_), CV_32FC1, input_tensor_values.data() + input_width_ * input_height_),
        cv::Mat(static_cast<int>(input_height_), static_cast<int>(input_width_), CV_32FC1, input_tensor_values.data() + 2 * input_width_ * input_height_)
    };
    cv::split(rgb, channels);

    const array<int64_t, 4> input_shape = {1, 3, static_cast<int64_t>(input_height_), static_cast<int64_t>(input_width_)};
    Ort::MemoryInfo memory_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value input_tensor = Ort::Value::CreateTensor<float>(
        memory_info,
        input_tensor_values.data(),
        input_tensor_values.size(),
        input_shape.data(),
        input_shape.size()
    );

    const char* input_names[] = {input_name_.c_str()};
    const char* output_names[] = {output_name_.c_str()};
    auto output_tensors = session_.Run(Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1);

    const auto tensor_info = output_tensors[0].GetTensorTypeAndShapeInfo();
    const auto output_shape = tensor_info.GetShape();
    const float* output = output_tensors[0].GetTensorData<float>();
    if (output_shape.size() != 3 || output_shape[0] != 1) {
        throw runtime_error("Unsupported YOLO ONNX output shape.");
    }

    const bool nms_output = output_shape[2] == 6;
    const bool channels_first = !nms_output && output_shape[1] < output_shape[2];
    const size_t attributes = static_cast<size_t>(nms_output ? 6 : (channels_first ? output_shape[1] : output_shape[2]));
    const size_t candidates = static_cast<size_t>(channels_first ? output_shape[2] : output_shape[1]);
    if (attributes < 5 || (!nms_output && attributes > object_classes::Count + 5)) {
        throw runtime_error("Unsupported YOLO ONNX output attributes.");
    }

    vector<cv::Rect> boxes;
    vector<float> scores;
    vector<int> class_ids;
    for (size_t candidate = 0; candidate < candidates; ++candidate) {
        auto value = [&](size_t attribute) {
            return channels_first ? output[attribute * candidates + candidate] : output[candidate * attributes + attribute];
        };

        float best_score = value(4);
        int best_class = static_cast<int>(value(5));
        if (!nms_output) {
            best_score = 0.0f;
            best_class = -1;
            for (size_t class_index = 0; class_index < attributes - 4; ++class_index) {
                const float score = value(class_index + 4);
                if (score > best_score) {
                    best_score = score;
                    best_class = static_cast<int>(class_index);
                }
            }
        }
        if (best_score < config_.confidence_threshold || !object_classes::is_valid(best_class)) {
            continue;
        }

        const float left = (value(0) - static_cast<float>(pad_x / 2)) / scale;
        const float top = (value(1) - static_cast<float>(pad_y / 2)) / scale;
        const float right = (value(2) - static_cast<float>(pad_x / 2)) / scale;
        const float bottom = (value(3) - static_cast<float>(pad_y / 2)) / scale;
        cv::Rect box(
            cvRound(left),
            cvRound(top),
            cvRound(right - left),
            cvRound(bottom - top)
        );
        box &= cv::Rect(0, 0, frame.cols, frame.rows);
        if (box.area() > 0) {
            boxes.push_back(box);
            scores.push_back(best_score);
            class_ids.push_back(best_class);
        }
    }

    const vector<int> kept = class_aware_nms(
        boxes,
        scores,
        class_ids,
        config_.same_class_nms_threshold,
        config_.different_class_nms_threshold
    );
    ObjectDetector::Detections detections;
    detections.frame_width = frame.cols;
    detections.frame_height = frame.rows;
    detections.detections.reserve(kept.size());
    for (const int index : kept) {
        detections.detections.push_back({boxes[index], class_ids[index], scores[index]});
    }
    return detections;
}


void ObjectDetector::run() {
    if (!reader.get(capture_frame, 1000)) {
        return;
    }

    auto& frame_data = capture_frame.frame;
    cv::Mat native(int(frame_data.height), int(frame_data.width), CV_8UC4, frame_data.data.data(), frame_data.stride);
    auto frame_pointer = make_shared<cv::Mat>();
    cv::Mat& frame = *frame_pointer;
    if (frame_data.layout() == ets2la_capture::PixelLayout::RGBA8) {
        cv::cvtColor(native, frame, cv::COLOR_RGBA2BGR);
    } else {
        cv::cvtColor(native, frame, cv::COLOR_BGRA2BGR);
    }

    future<shared_ptr<const ets2la_depth::DepthFrame>> depth_future;
    if (config_.fetch_depth) {
        depth_future = async(launch::async, [timestamp_qpc = frame_data.timestamp_qpc]() {
            shared_ptr<const ets2la_depth::DepthFrame> result;
            auto depth_frame = make_shared<ets2la_depth::DepthFrame>();
            if (depth_reader.get_frame_near(*depth_frame, timestamp_qpc, 25.0, 40)) {
                result = move(depth_frame);
            }
            return result;
        });
    }

    Detections objects = infer(frame);
    shared_ptr<const ets2la_depth::DepthFrame> depth = depth_future.valid() ? depth_future.get() : nullptr;

    shared_data_.set("object_detection", ObjectDetectionData{
        .frame = frame_pointer,
        .depth = move(depth),
        .objects = move(objects),
        .telemetry = capture_frame.telemetry,
        .frame_index = frame_data.frame_index,
        .timestamp_qpc = frame_data.timestamp_qpc
    });
}