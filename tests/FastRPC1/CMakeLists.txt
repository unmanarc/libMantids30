find_package(Threads REQUIRED)
add_executable(fastrpc_wait_test wait_test.cpp)
target_include_directories(fastrpc_wait_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(fastrpc_wait_test PRIVATE Mantids30_Protocol_FastRPC1 Threads::Threads)
add_test(NAME fastrpc_early_answer COMMAND fastrpc_wait_test)
add_test(NAME fastrpc_fixed_deadline COMMAND fastrpc_wait_test deadline)
add_test(NAME fastrpc_disconnect COMMAND fastrpc_wait_test disconnect)
set_tests_properties(fastrpc_early_answer fastrpc_fixed_deadline fastrpc_disconnect
    PROPERTIES TIMEOUT 10 LABELS "rpc;threads")
