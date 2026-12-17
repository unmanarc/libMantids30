add_executable(configbuilder_test builder_test.cpp)
target_include_directories(configbuilder_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(configbuilder_test PRIVATE Mantids30_ConfigBuilder_Server_WebRESTFul)

foreach(case rest_defaults rest_resources rest_cleanup rest_pwa log_schedule log_format log_start jwt_newlines jwt_creation jwt_key_sizes jwt_invalid_sizes jwt_ecdsa jwt_ecdsa_vector jwt_retry jwt_same_path jwt_existing)
    add_test(NAME configbuilder_${case} COMMAND configbuilder_test ${case})
    set_tests_properties(configbuilder_${case} PROPERTIES LABELS "configbuilder;regression" TIMEOUT 30)
endforeach()

# Generating multiple 4096-bit RSA pairs can take longer on shared CI runners.
set_tests_properties(configbuilder_jwt_key_sizes PROPERTIES TIMEOUT 90)
