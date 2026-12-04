add_library(libuitext STATIC
    box_drawing_glyphs.cpp
)

target_include_directories(libuitext PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libconfig
    ${CMAKE_SOURCE_DIR}/third_parties/deque
)

target_link_libraries(libuitext PUBLIC
    common
    dwrite
)

target_compile_features(libuitext PUBLIC cxx_std_23)
