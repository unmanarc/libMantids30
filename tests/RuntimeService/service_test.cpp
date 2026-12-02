/** @file @brief Regression checks for service arguments and configuration loading. */
#include <Mantids30/Runtime/Service/application.h>
#include <Mantids30/Runtime/Service/program_config.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <sys/stat.h>
#include <sys/wait.h>

using Mantids30::Runtime::Service::Arguments::GlobalArguments;
using Mantids30::Core::Memory::Abstract::Var;
using Mantids30::Runtime::Service::Config::Loader;

/** @brief Keep assertions enabled in all build types. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Supply getopt with writable arguments and a null terminator. */
static bool parse(GlobalArguments &arguments, std::vector<std::string> values)
{
    std::vector<char *> argv;
    for (auto &value : values)
    {
        argv.push_back(value.data());
    }
    argv.push_back(nullptr);
    return arguments.parseCommandLineOptions(static_cast<int>(values.size()), argv.data());
}

/** @brief Define the same option schema for independent parser checks. */
static void addOptions(GlobalArguments &arguments)
{
    require(arguments.addCommandLineOption("Test", 'v', "value", "Value", "default", Var::Type::STRING), "Add string option");
    require(arguments.addCommandLineOption("Test", 'f', "flag", "Flag", "0", Var::Type::BOOL), "Add boolean option");
    require(arguments.addCommandLineOption("Test", 'n', "number", "Number", "5", Var::Type::UINT32), "Add numeric option");
}

/** @brief Preserve defaults, optional boolean arguments and repeated option values. */
static void checkArguments()
{
    GlobalArguments arguments;
    addOptions(arguments);
    require(!arguments.addCommandLineOption("Other", 'v', "duplicate", "", "", Var::Type::STRING), "Duplicate short option accepted");
    require(parse(arguments, {"test", "--value=first", "-v", "second", "--flag", "-n", "42"}), "Parse options");
    const auto values = arguments.getCommandLineOptionValues("value");
    require(values.size() == 2 && values.front()->toString() == "first" && values.back()->toString() == "second", "Repeated values changed");
    require(arguments.getCommandLineOptionBooleanValue("flag"), "Implicit boolean value lost");
    require(arguments.getCommandLineOptionValue("number")->toString() == "42", "Numeric option changed");
    require(!arguments.getCommandLineOptionValue("missing"), "Unknown option has a value");
}

/** @brief A new parse must reset getopt and discard the previous parsed values. */
static void checkRepeated()
{
    GlobalArguments arguments;
    addOptions(arguments);
    require(parse(arguments, {"test", "--value=old", "--flag"}), "First parse failed");
    require(parse(arguments, {"test", "-v", "new"}), "Second parse failed");
    require(arguments.getCommandLineOptionValue("value")->toString() == "new", "Previous value survived reparse");
    require(arguments.getCommandLineOptionValues("value").size() == 1, "Previous occurrences survived reparse");
    require(!arguments.getCommandLineOptionBooleanValue("flag"), "Previous boolean survived reparse");
    require(parse(arguments, {"test"}), "Default parse failed");
    require(arguments.getCommandLineOptionValue("value")->toString() == "default", "Default not restored");
}

/** @brief Parser tables must resize for different instances and newly added options. */
static void checkGrowth()
{
    GlobalArguments small;
    require(parse(small, {"test"}), "Empty schema failed");
    GlobalArguments large;
    for (int index = 0; index < 64; ++index)
    {
        require(large.addCommandLineOption("Test", 0, "option" + std::to_string(index), "", "default", Var::Type::STRING), "Add generated option");
    }
    require(parse(large, {"test", "--option63=last"}), "Large schema failed");
    require(large.getCommandLineOptionValue("option63")->toString() == "last", "Large schema value lost");
    require(large.addCommandLineOption("Test", 'x', "extra", "", "", Var::Type::STRING), "Add option after parse");
    require(parse(large, {"test", "--extra=added"}), "Grown schema failed");
    require(large.getCommandLineOptionValue("extra")->toString() == "added", "Grown schema value lost");
}

/** @brief Reject unknown options, missing arguments, invalid numbers and missing mandatory values. */
static void checkInvalid()
{
    GlobalArguments arguments;
    addOptions(arguments);
    require(!parse(arguments, {"test", "--missing"}), "Unknown long option accepted");
    require(!parse(arguments, {"test", "-z"}), "Unknown short option accepted");
    require(!parse(arguments, {"test", "--value"}), "Missing long argument accepted");
    require(!parse(arguments, {"test", "-n"}), "Missing short argument accepted");
    require(!parse(arguments, {"test", "-n", "invalid"}), "Invalid numeric short argument accepted");
    require(arguments.addCommandLineOption("Test", 'r', "required", "", "", Var::Type::STRING, true), "Add mandatory option");
    require(!parse(arguments, {"test"}), "Missing mandatory option accepted");
    require(parse(arguments, {"test", "--required=present"}), "Mandatory option rejected");
}

/** @brief New variables can be inserted and duplicate names preserve the original pointer. */
static void checkVariables()
{
    GlobalArguments arguments;
    const auto first = Var::makeAbstract(Var::Type::STRING, "first");
    const auto second = Var::makeAbstract(Var::Type::STRING, "second");
    require(arguments.addStaticVariable("name", first), "Cannot insert a new static variable");
    require(arguments.getStaticVariable("name") == first, "Static variable pointer changed");
    require(!arguments.addStaticVariable("name", second), "Duplicate static variable accepted");
    require(arguments.getStaticVariable("name") == first, "Duplicate replaced original variable");
    require(!arguments.getStaticVariable("missing"), "Missing static variable exists");
}

/** @brief Exercise actual Bash parsing of quoted defaults and explicitly supplied values. */
static void checkBash()
{
    const std::string value = "O'Reilly $HOME `echo wrong` \\ tail";
    GlobalArguments arguments;
    require(arguments.addCommandLineOption("Test", 'v', "value", "", value, Var::Type::STRING), "Add quoted option");
    for (const auto &values : std::vector<std::vector<std::string>>{{"test"}, {"test", "--value=" + value}})
    {
        require(parse(arguments, values), "Parse quoted option");
        const auto script = "expected=$1; set -- " + arguments.getCurrentProgramOptionsValuesAsBashLine() + "; test \"$#\" -eq 1 && test \"$1\" = \"$expected\"";
        const auto expected = "--value=" + value;
        const pid_t pid = fork();
        require(pid >= 0, "Fork Bash check");
        if (pid == 0)
        {
            execl("/bin/bash", "bash", "-c", script.c_str(), "bash", expected.c_str(), static_cast<char *>(nullptr));
            _exit(127);
        }
        int status = 0;
        require(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, "Generated Bash arguments changed the value");
    }
}

/** @brief Verify optional diagnostics and malformed INFO input without touching installed files. */
static void checkConfig()
{
    char path[] = "/tmp/mantids30-service-XXXXXX";
    require(mkdtemp(path) != nullptr, "Create configuration directory");
    const std::filesystem::path directory(path);
    const auto file = directory / "app.conf";
    {
        std::ofstream output(file);
        output << "section\n{\nvalue 42\n}\n";
    }
    chmod(file.c_str(), S_IRUSR | S_IWUSR);
    const auto loaded = Loader::loadSecureApplicationConfig(nullptr, path, "app.conf");
    require(loaded && loaded->get<int>("section.value") == 42, "Load valid configuration without logger");
    {
        std::ofstream output(file);
        output << "section\n{\n";
    }
    require(!Loader::loadSecureApplicationConfig(nullptr, path, "app.conf"), "Malformed configuration was not reported");
    const auto defaults = Loader::loadSecureApplicationConfig(nullptr, path, "missing.conf");
    require(defaults && defaults->empty(), "Missing file defaults changed");
    require(!Loader::loadSecureApplicationConfig(nullptr, (directory / "missing").string(), "app.conf"), "Missing directory accepted");
    std::filesystem::remove_all(directory);
}

/** @brief Select independent regression groups so a failed case does not hide later checks. */
int main(int argc, char **argv)
{
    try
    {
        require(argc == 2, "Expected test group");
        const std::string group = argv[1];
        if (group == "arguments")
        {
            checkArguments();
        }
        else if (group == "repeated")
        {
            checkRepeated();
        }
        else if (group == "growth")
        {
            checkGrowth();
        }
        else if (group == "invalid")
        {
            checkInvalid();
        }
        else if (group == "variables")
        {
            checkVariables();
        }
        else if (group == "bash")
        {
            checkBash();
        }
        else if (group == "config")
        {
            checkConfig();
        }
        else if (group == "application")
        {
            require(Mantids30::Runtime::Service::StartApplication(0, nullptr, nullptr) == -2, "Invalid startup arguments accepted");
        }
        else
        {
            require(false, "Unknown test group");
        }
        std::cout << "PASS: " << group << '\n';
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
