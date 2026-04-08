cmake_minimum_required(VERSION 3.10)
project(image_snapshotter)

find_package(ament_cmake REQUIRED)
find_package(image_snapshotter_interfaces REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(rmw REQUIRED)
find_package(sensor_msgs REQUIRED)

add_library(${PROJECT_NAME} SHARED
  src/image_snapshotter.cpp
)

target_link_libraries(${PROJECT_NAME}
  PRIVATE
    rclcpp::rclcpp
    rclcpp_components::component
    rmw::rmw
    image_snapshotter_interfaces::image_snapshotter_interfaces__rosidl_typesupport_cpp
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
  else()
    list(APPEND AMENT_LINT_AUTO_EXCLUDE
      ament_cmake_clang_tidy
    )
  endif()

  ament_lint_auto_find_test_dependencies()
endif()

ament_package()
