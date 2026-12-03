add_executable(configbuilder_test builder_test.cpp)
target_include_directories(configbuilder_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(configbuilder_test PRIVATE Mantids30_ConfigBuilder_Server_WebRESTFul)

foreach(case rest_defaults rest_resources rest_cleanup log_schedule log_format log_start jwt_newlines jwt_creation jwt_retry jwt_same_path jwt_existing)
    add_test(NAME configbuilder_${case} COMMAND configbuilder_test ${case})
    set_tests_properties(configbuilder_${case} PROPERTIES LABELS "configbuilder;regression" TIMEOUT 30)
endforeach()
