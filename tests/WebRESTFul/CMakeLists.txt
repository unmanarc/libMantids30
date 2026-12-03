add_executable(webrestful_test test_main.cpp endpoint_cases.cpp policy_cases.cpp integration_cases.cpp state_cases.cpp)
target_include_directories(webrestful_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(webrestful_test PRIVATE Mantids30_Server_WebRESTFul)

foreach(suite routing security input cors filters sessions integration websocket timing)
    add_test(NAME webrestful_${suite} COMMAND webrestful_test ${suite})
    set_tests_properties(webrestful_${suite} PROPERTIES LABELS "webrestful;${suite}" TIMEOUT 60)
endforeach()

add_executable(webrestful_configuration_test configuration_test.cpp)
target_include_directories(webrestful_configuration_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(webrestful_configuration_test PRIVATE Mantids30_ConfigBuilder_Server_WebRESTFul)
add_test(NAME webrestful_configuration COMMAND webrestful_configuration_test)
set_tests_properties(webrestful_configuration PROPERTIES LABELS "webrestful;configuration" TIMEOUT 30)

add_executable(webrestful_regression_test regression_test.cpp)
target_include_directories(webrestful_regression_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(webrestful_regression_test PRIVATE Mantids30_Server_WebRESTFul)
foreach(case nullable_output version_overflow null_version_handler document_root_reset optional_web_log virtual_connection
             optional_websockets event_before_check connection_event_dispatch standalone_event_config topic_limits
             anonymous_connections memory_template javascript_include template_json_escape file_success_status
             concurrent_events include_cycles configured_static_content access_log_identity connection_limit_callback
             template_function_arguments optional_jwt_validator server_shutdown)
    add_test(NAME webrestful_regression_${case} COMMAND webrestful_regression_test ${case})
    set_tests_properties(webrestful_regression_${case} PROPERTIES LABELS "webrestful;regression" TIMEOUT 30)
endforeach()
