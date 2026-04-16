// Copyright 2025 Fictionlab sp. z o.o.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
// THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc/imgproc.hpp>
#include <string>
#include <utility>

#include "cv_bridge/cv_bridge.hpp"
#include "image_snapshotter/image_snapshotter_params.hpp"
#include "image_snapshotter_interfaces/srv/capture_still.hpp"
#include "rclcpp/logging.hpp"
#include "rclcpp/node.hpp"
#include "rclcpp/node_options.hpp"
#include "rclcpp/qos_overriding_options.hpp"
#include "rclcpp/service.hpp"
#include "rclcpp/subscription.hpp"
#include "rclcpp/subscription_options.hpp"
#include "rclcpp/timer.hpp"
#include "rmw/types.h"
#include "sensor_msgs/msg/compressed_image.hpp"
#include "sensor_msgs/msg/image.hpp"

namespace image_snapshotter
{
class ImageSnapshotter : public rclcpp::Node
{
  std::shared_ptr<rclcpp::Service<image_snapshotter_interfaces::srv::CaptureStill>>
    capture_still_service_;
  std::shared_ptr<image_snapshotter_interfaces::srv::CaptureStill::Request> stored_request_;
  std::shared_ptr<rmw_request_id_t> stored_request_header_;
  rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr image_subscription_;
  rclcpp::Subscription<sensor_msgs::msg::CompressedImage>::SharedPtr image_compressed_subscription_;
  rclcpp::TimerBase::SharedPtr timeout_timer_;
  std::shared_ptr<image_snapshotter_params::ParamListener> param_listener_;
  image_snapshotter_params::Params params_;
  uint32_t snapshot_sequence_number_{0};

public:
  explicit ImageSnapshotter(const rclcpp::NodeOptions & options)
  : Node("image_snapshotter", options)
  {
    param_listener_ = std::make_shared<image_snapshotter_params::ParamListener>(this);
    param_listener_->setUserCallback(
      [this](const image_snapshotter_params::Params & params) { params_ = params; });
    params_ = param_listener_->get_params();

    capture_still_service_ = this->create_service<image_snapshotter_interfaces::srv::CaptureStill>(
      "~/capture_still", std::bind(
                           &ImageSnapshotter::handle_capture_still, this, std::placeholders::_1,
                           std::placeholders::_2));

    RCLCPP_INFO(this->get_logger(), "ImageSnapshotter node has been initialized.");
  }

private:
  void handle_capture_still(
    const std::shared_ptr<rmw_request_id_t> request_header,
    const std::shared_ptr<image_snapshotter_interfaces::srv::CaptureStill::Request> request)
  {
    RCLCPP_INFO(this->get_logger(), "Received CaptureStill request");

    if (stored_request_header_ != nullptr) {
      std::string error_msg =
        "A previous request is still being processed. "
        "Ignoring this new request.";
      RCLCPP_WARN(this->get_logger(), "%s", error_msg.c_str());
      image_snapshotter_interfaces::srv::CaptureStill::Response response;
      response.success = false;
      response.reason = std::move(error_msg);
      capture_still_service_->send_response(*request_header, response);
      return;
    }

    stored_request_ = request;
    stored_request_header_ = request_header;
    const double timeout = request->timeout == 0.0 ? 2.0 : request->timeout;
    timeout_timer_ = this->create_timer(
      std::chrono::duration<double>(timeout), std::bind(&ImageSnapshotter::handle_timeout, this));

    auto sub_options = rclcpp::SubscriptionOptions();
    sub_options.qos_overriding_options = rclcpp::QosOverridingOptions(
      {rclcpp::QosPolicyKind::Reliability, rclcpp::QosPolicyKind::Durability});

    if (params_.image_sub_compressed) {
      image_compressed_subscription_ = this->create_subscription<sensor_msgs::msg::CompressedImage>(
        params_.cam_base_topic + "/compressed", 1,
        std::bind(&ImageSnapshotter::handle_image_compressed, this, std::placeholders::_1),
        sub_options);
    } else {
      image_subscription_ = this->create_subscription<sensor_msgs::msg::Image>(
        params_.cam_base_topic, 1,
        std::bind(&ImageSnapshotter::handle_image, this, std::placeholders::_1), sub_options);
    }
  }

  void handle_timeout()
  {
    RCLCPP_WARN(this->get_logger(), "CaptureStill request timed out.");

    if (stored_request_header_ == nullptr) {
      RCLCPP_WARN(this->get_logger(), "No stored request header found on timeout. Ignoring.");
      return;
    }

    if (stored_request_header_ != nullptr) {
      image_snapshotter_interfaces::srv::CaptureStill::Response response;
      response.success = false;
      response.reason = "Request timed out waiting for an image.";
      capture_still_service_->send_response(*stored_request_header_, response);
    }

    this->cleanup();
  }

  void handle_image_compressed(sensor_msgs::msg::CompressedImage::UniquePtr msg)
  {
    if (stored_request_header_ == nullptr) {
      RCLCPP_ERROR(this->get_logger(), "No stored request header found. Ignoring received image.");
      return;
    }

    image_snapshotter_interfaces::srv::CaptureStill::Response response;
    response.success = true;

    if (stored_request_->save_to_file) {
      try {
        save_image_to_file(*msg);
      } catch (const std::exception & e) {
        std::string error_msg = std::string("Failed to save image to file: ") + e.what();
        RCLCPP_ERROR(this->get_logger(), "%s", error_msg.c_str());
        response.success = false;
        response.reason = std::move(error_msg);
      }
    }

    if (stored_request_->include_in_response) {
      response.still.header = msg->header;
      response.still.format = msg->format;
      response.still.data = std::move(msg->data);
    }

    RCLCPP_INFO(this->get_logger(), "Successfully processed image and sending response.");

    capture_still_service_->send_response(*stored_request_header_, response);
    this->cleanup();
  }

  void handle_image(sensor_msgs::msg::Image::ConstSharedPtr msg)
  {
    if (stored_request_header_ == nullptr) {
      RCLCPP_ERROR(this->get_logger(), "No stored request header found. Ignoring received image.");
      return;
    }

    image_snapshotter_interfaces::srv::CaptureStill::Response response;

    cv_bridge::CvImageConstPtr cv_image;
    try {
      cv_image = cv_bridge::toCvShare(msg);
    } catch (const cv_bridge::Exception & e) {
      std::string error_msg = std::string("Failed to convert image to OpenCV format: ") + e.what();
      RCLCPP_ERROR(this->get_logger(), "%s", error_msg.c_str());
      response.success = false;
      response.reason = std::move(error_msg);
      capture_still_service_->send_response(*stored_request_header_, response);
      this->cleanup();
      return;
    }

    sensor_msgs::msg::CompressedImage::UniquePtr compressed_msg =
      std::make_unique<sensor_msgs::msg::CompressedImage>();
    try {
      this->compress_image(cv_image, *compressed_msg);
    } catch (const std::exception & e) {
      std::string error_msg = std::string("Failed to compress image: ") + e.what();
      RCLCPP_ERROR(this->get_logger(), "%s", error_msg.c_str());
      response.success = false;
      response.reason = std::move(error_msg);
      capture_still_service_->send_response(*stored_request_header_, response);
      this->cleanup();
      return;
    }

    this->handle_image_compressed(std::move(compressed_msg));
  }

  void cleanup()
  {
    if (timeout_timer_ != nullptr) {
      timeout_timer_->cancel();
      timeout_timer_ = nullptr;
    }
    image_subscription_ = nullptr;
    image_compressed_subscription_ = nullptr;
    stored_request_ = nullptr;
    stored_request_header_ = nullptr;
  }

  void compress_image(
    const cv_bridge::CvImageConstPtr & cv_image, sensor_msgs::msg::CompressedImage & compressed_msg)
  {
    std::vector<uint8_t> compressed_data;
    cv::imencode(
      "." + params_.output_image_format, cv_image->image, compressed_data,
      this->get_compression_params());

    compressed_msg.header = cv_image->header;
    compressed_msg.format = params_.output_image_format;
    compressed_msg.data = std::move(compressed_data);
  }

  std::vector<int> get_compression_params() const
  {
    return {cv::IMWRITE_JPEG_QUALITY, static_cast<int>(params_.compression_options.jpeg_quality)};
  }

  void save_image_to_file(const sensor_msgs::msg::CompressedImage & msg)
  {
    std::filesystem::path output_path(params_.output_path);
    if (!std::filesystem::exists(output_path)) {
      std::filesystem::create_directories(output_path);
    } else if (!std::filesystem::is_directory(output_path)) {
      throw std::runtime_error("Output path exists but is not a directory: " + params_.output_path);
    }

    std::string filename = this->generate_filename(msg);

    std::filesystem::path file_path = output_path / (filename + "." + params_.output_image_format);
    std::ofstream file(file_path, std::ios::binary);
    if (!file) {
      throw std::runtime_error("Failed to open file for writing: " + file_path.string());
    }
    file.write(reinterpret_cast<const char *>(msg.data.data()), msg.data.size());
    snapshot_sequence_number_++;
  }

  std::string generate_filename(const sensor_msgs::msg::CompressedImage & msg) const
  {
    auto wall_tp = std::chrono::system_clock::now();
    auto wall_zoned = std::chrono::zoned_time{std::chrono::current_zone(), wall_tp};

    auto ros_ns = std::chrono::nanoseconds(
      static_cast<int64_t>(msg.header.stamp.sec) * 1'000'000'000LL + msg.header.stamp.nanosec);
    auto ros_tp = std::chrono::sys_time<std::chrono::nanoseconds>(ros_ns);
    auto ros_zoned = std::chrono::zoned_time{std::chrono::current_zone(), ros_tp};

    std::string_view frame_id{msg.header.frame_id};
    return std::vformat(
      params_.filename_format,
      std::make_format_args(
        wall_tp, wall_zoned, ros_tp, ros_zoned, snapshot_sequence_number_, frame_id));
  }
};

}  // namespace image_snapshotter

#include "rclcpp_components/register_node_macro.hpp"
RCLCPP_COMPONENTS_REGISTER_NODE(image_snapshotter::ImageSnapshotter)
