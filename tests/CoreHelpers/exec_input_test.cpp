/** @file @brief Verify literal argv, binary stdin, PATH lookup and child outcomes. */
#include <Mantids30/Core/Helpers/appexec.h>
#include <csignal>
#include <iostream>
#include <iterator>
#include <stdexcept>

/** @brief Fail with a useful diagnostic in every build type. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Supply enough binary data to exceed a pipe buffer. */
static std::string inputBytes()
{
    auto input = std::string(200000, 'x');
    input[1000] = '\0';
    return input;
}

/** @brief Act as a subprocess or verify blocking execution contracts. */
int main(int argc, char **argv)
{
    using Mantids30::Core::Helpers::AppExec;
    if (argc == 3 && std::string(argv[1]) == "--child")
    {
        const std::string input{std::istreambuf_iterator<char>(std::cin), {}};
        return std::string(argv[0]) == "custom-argv-zero" &&
            std::string(argv[2]) == "literal;$(false)" && input == inputBytes() ? 0 : 1;
    }
    if (argc == 2 && std::string(argv[1]) == "--signal")
    {
        std::raise(SIGTERM);
        return 1;
    }
    try
    {
        auto result = AppExec::execWithInput(argv[0], {"custom-argv-zero", "--child", "literal;$(false)"}, inputBytes());
        require(result.status == AppExec::Status::SUCCESS && result.exitCode == 0 && result.output.empty(), "Binary stdin or argv changed");
        result = AppExec::execWithInput("true", {}, inputBytes());
        require(result.status == AppExec::Status::SUCCESS && result.exitCode == 0, "PATH lookup or early stdin close failed");
        result = AppExec::execWithInput("false", {}, "");
        require(result.status == AppExec::Status::SUCCESS && result.exitCode != 0, "Failed child reported success");
        result = AppExec::execWithInput(argv[0], {argv[0], "--signal"}, "");
        require(result.status == AppExec::Status::SUCCESS && result.exitCode == 128 + SIGTERM, "Signal termination lost");
        result = AppExec::execWithInput("/nonexistent/mantids-command", {}, "input");
        require(result.status == AppExec::Status::PROCESS_CREATION_FAILED && result.exitCode == -1, "Missing executable accepted");
        result = AppExec::execWithInput("", {}, "");
        require(result.status == AppExec::Status::INVALID_ARGUMENTS, "Empty executable accepted");
        result = AppExec::execWithInput(std::string("true\0suffix", 11), {}, "");
        require(result.status == AppExec::Status::INVALID_ARGUMENTS, "NUL-containing executable accepted");
        result = AppExec::execWithInput("true", {"true", std::string("arg\0suffix", 10)}, "");
        require(result.status == AppExec::Status::INVALID_ARGUMENTS, "NUL-containing argument accepted");
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
