# Command-line developer tools (not shipped).
#   sinter_split: song -> stems with the C++ separation pipeline (timing and exactness tests).

add_executable(sinter_split split_main.cpp)
sinter_configure_target(sinter_split)
target_link_libraries(sinter_split PRIVATE sinter_audio sinter_separation)
target_compile_definitions(sinter_split PRIVATE SINTER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
