# libconfig — pure configuration types. It must not depend on any other module.
add_library(libconfig INTERFACE)

target_include_directories(libconfig INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# The headers under libconfig/ include only each other and the standard library.
# registry_config.hpp additionally needs win32/ and utility/ headers, but those
# belong to callers that actually read the registry, so they are not declared here:
# a module that includes registry_config.hpp must link common itself.
target_compile_features(libconfig INTERFACE cxx_std_23)
