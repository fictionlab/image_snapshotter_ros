cmake_minimum_required(VERSION 3.10)
project(image_snapshotter)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenCV 4 QUIET
  COMPONENTS
    opencv_core
    opencv_imgproc
    opencv_imgcodecs
)

find_package(ament_cmake REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(generate_parameter_library REQUIRED)
find_package(image_snapshotter_interfaces REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(rmw REQUIRED)
find_package(sensor_msgs REQUIRED)

generate_parameter_library(
  image_snapshotter_params
  src/image_snapshotter_params.yaml
)

add_library(${PROJECT_NAME} SHARED
  src/image_snapshotter.cpp
)

target_link_libraries(${PROJECT_NAME}
  PRIVATE
    cv_bridge::cv_bridge
    image_snapshotter_interfaces::image_snapshotter_interfaces__rosidl_typesupport_cpp
    image_snapshotter_params
    opencv_core
    opencv_imgproc
    opencv_imgcodecs
    rclcpp::rclcpp
    rclcpp_components::component
    rmw::rmw
    sensor_msgs::sensor_msgs__rosidl_typesupport_cpp
)

rclcpp_components_register_node(
  ${PROJECT_NAME}
  PLUGIN "image_snapshotter::ImageSnapshotter"
  EXECUTABLE image_snapshotter_node
)

install(
  TARGETS ${PROJECT_NAME}
  LIBRARY DESTINATION lib
)

if(BUILD_TESTING)
  find_package(ament_lint_auto REQUIRED)

  option(ENABLE_CLANG_TIDY "Enable ament_clang_tidy test" OFF)
  if(ENABLE_CLANG_TIDY)
    include(ProcessorCount)
    processorcount(N)
    set(ament_cmake_clang_tidy_JOBS ${N})
    set(ament_cmake_clang_tidy_HEADER_FILTER "^(?!.*image_snapshotter_params\\.hpp).*")
  else()
    list(APPEND AMENT_LINT_AUTO_EXCLUDE
      ament_cmake_clang_tidy
    )
  endif()

  ament_lint_auto_find_test_dependencies()
endif()

ament_package()
