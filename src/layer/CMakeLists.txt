add_library(layer 
    capture/captor.cpp
)
target_include_directories(layer 
PUBLIC 
    ./capture/includes
    )
target_link_libraries(layer v4l2)
