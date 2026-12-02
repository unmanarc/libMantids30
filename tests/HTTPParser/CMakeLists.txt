add_executable(http_parser_test parser_test.cpp client_cases.cpp server_cases.cpp)
target_include_directories(http_parser_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(http_parser_test PRIVATE Mantids30_Protocol_HTTP)

foreach(suite client_valid client_invalid client_limits server_valid server_invalid server_limits streaming)
    add_test(NAME http_parser_${suite} COMMAND http_parser_test ${suite})
    set_tests_properties(http_parser_${suite} PROPERTIES LABELS "http;parser;${suite}" TIMEOUT 60)
endforeach()

add_executable(http_protocol_regression_test protocol_regression_test.cpp)
target_include_directories(http_protocol_regression_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(http_protocol_regression_test PRIVATE Mantids30_Protocol_HTTP)

foreach(suite websocket_lengths websocket_limits websocket_utf8 websocket_content_limit websocket_upgrade websocket_messages websocket_interleaved
        mime_clear mime_empty mime_truncated mime_endpoint mime_content_limit mime_header_limit mime_parameters headers_date headers_directives
        content_reuse content_chunked_eof response_head response_chunked response_copy static_content)
    add_test(NAME http_protocol_${suite} COMMAND http_protocol_regression_test ${suite})
    set_tests_properties(http_protocol_${suite} PROPERTIES LABELS "http;mime;regression" TIMEOUT 60)
endforeach()
