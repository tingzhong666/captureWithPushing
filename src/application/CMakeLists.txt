add_executable(application main.cpp)
set_target_properties(application PROPERTIES OUTPUT_NAME "avStream")
target_include_directories(application PRIVATE ./includes)

find_package(Threads REQUIRED)

target_link_libraries(application Threads::Threads layer common)