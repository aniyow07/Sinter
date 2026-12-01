# Command-line developer tools (not shipped).
#   sinter_split: song -> stems with the C++ separation pipeline (timing and exactness tests).
#   sinter_sections: songs -> sections with the C++ SongFormer pipeline, checked against the Python golden data.

add_executable(sinter_split split_main.cpp)
sinter_configure_target(sinter_split)
target_link_libraries(sinter_split PRIVATE sinter_audio sinter_separation)
target_compile_definitions(sinter_split PRIVATE SINTER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

add_executable(sinter_sections sections_main.cpp)
sinter_configure_target(sinter_sections)
target_link_libraries(sinter_sections PRIVATE sinter_audio sinter_analysis)
target_compile_definitions(sinter_sections PRIVATE SINTER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
