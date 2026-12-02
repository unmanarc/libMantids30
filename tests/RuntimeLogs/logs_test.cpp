/** @file @brief Regression checks for formatting, file rotation and joined logger shutdown. */
#include <Mantids30/Runtime/Logs/applog.h>
#include <Mantids30/Runtime/Logs/rpclog.h>
#include <Mantids30/Runtime/Logs/weblog.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
#include <unistd.h>

using namespace Mantids30::Runtime::Logs;

/** @brief Keep assertions enabled in all build types. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Own a unique directory and remove test files even after a failed assertion. */
struct TemporaryDirectory
{
    std::filesystem::path path;
    /** @brief Allocate a directory without colliding with parallel tests. */
    TemporaryDirectory()
    {
        char directory[] = "/tmp/mantids30-logs-XXXXXX";
        require(mkdtemp(directory) != nullptr, "Create log test directory");
        path = directory;
    }
    /** @brief Remove only the files owned by this fixture. */
    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

/** @brief Read a flushed log or backup in full. */
static std::string readFile(const std::filesystem::path &path)
{
    std::ifstream input(path);
    require(input.good(), "Read test log");
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/** @brief Configure deterministic direct logging with optional features disabled. */
static void configure(WebLog &log, const TemporaryDirectory &directory)
{
    log.config.logDirectory = directory.path.string();
    log.config.logFile = "access.log";
    log.config.useThreadedQueue = false;
    log.config.rotateOnSchedule = false;
    log.config.rotateOnSize = false;
    log.config.rotateCheckOnStartup = false;
}

/** @brief Build a valid JSON access entry without relying on wall-clock time. */
static boost::property_tree::ptree entry(const std::string &message)
{
    boost::property_tree::ptree value;
    value.put("requestLine", message);
    value.put("timestamp", 1700000000);
    value.put("executionTimeMs", 1.5);
    return value;
}

/** @brief Zero and one-byte buffers must not read outside their allocated storage. */
static void checkBuffers()
{
    FILE *capture = std::tmpfile();
    require(capture != nullptr, "Create formatting capture");
    std::fflush(stdout);
    const int saved = dup(STDOUT_FILENO);
    require(saved >= 0 && dup2(fileno(capture), STDOUT_FILENO) >= 0, "Redirect formatting capture");
    AppLog app;
    app.enableDateLogging = false;
    app.enableColorLogging = false;
    RPCLog rpc;
    rpc.enableDateLogging = false;
    rpc.enableColorLogging = false;
    app.log("Test", "", "", INFO, 0, "%s", "zero");
    rpc.log(INFO, "", "", "", "", "Test", 0, "%s", "zero");
    std::fflush(stdout);
    const auto zeroSize = std::ftell(capture);
    app.log("Test", "", "", INFO, 1, "%s", "one");
    rpc.log(INFO, "", "", "", "", "Test", 1, "%s", "one");
    app.log("Test", "", "", INFO, 5, "%s", "abcdefgh");
    rpc.log(INFO, "", "", "", "", "Test", 5, "%s", "abcdefgh");
    std::fflush(stdout);
    dup2(saved, STDOUT_FILENO);
    close(saved);
    std::rewind(capture);
    std::string output;
    char buffer[1024];
    size_t count;
    while ((count = std::fread(buffer, 1, sizeof(buffer), capture)) != 0)
    {
        output.append(buffer, count);
    }
    std::fclose(capture);
    require(zeroSize == 0, "Zero-sized buffers emitted a log entry");
    require(std::count(output.begin(), output.end(), '\n') == 4, "Small buffers lost valid entries");
    require(output.find("abcd") != std::string::npos && output.find("abcde") == std::string::npos, "Formatting truncation changed");
}

/** @brief Failed starts tolerate an absent diagnostic logger and allow a later retry. */
static void checkOpen()
{
    TemporaryDirectory directory;
    WebLog log;
    configure(log, directory);
    require(!log.log(entry("before-start")), "Unopened logger accepted an entry");
    log.forceLogRotation();
    require(std::filesystem::is_empty(directory.path), "Unopened logger rotated a file");
    log.config.logDirectory = (directory.path / "missing").string();
    require(!log.start(), "Missing directory unexpectedly opened");
    {
        std::ofstream blocker(directory.path / "blocker");
        blocker << "file";
    }
    log.config.logDirectory = (directory.path / "blocker" / "child").string();
    log.config.createDir = true;
    require(!log.start(), "Invalid directory unexpectedly created");
    log.config.logDirectory = (directory.path / "created" / "child").string();
    require(log.start() && log.start(), "Retry or repeated start failed");
    require(log.log(entry("after-retry")), "Retry logger cannot write");
    require(readFile(std::filesystem::path(log.config.logDirectory) / "access.log").find("after-retry") != std::string::npos, "Retry lost the entry");
}

/** @brief Keep the configured number of generations and truncate when no backup is requested. */
static void checkRotation()
{
    TemporaryDirectory directory;
    WebLog log;
    configure(log, directory);
    log.config.maxBackups = 2;
    require(log.start(), "Start rotation logger");
    for (const char *message : {"first", "second", "third"})
    {
        require(log.log(entry(message)), "Write rotation entry");
        log.forceLogRotation();
    }
    require(readFile(directory.path / "access.log.1").find("third") != std::string::npos, "Latest backup is incorrect");
    require(readFile(directory.path / "access.log.2").find("second") != std::string::npos, "Previous backup is incorrect");
    require(!std::filesystem::exists(directory.path / "access.log.3"), "Too many backups created");
    WebLog noBackups;
    configure(noBackups, directory);
    noBackups.config.logFile = "zero.log";
    noBackups.config.maxBackups = 0;
    require(noBackups.start() && noBackups.log(entry("discard")), "Write log without backups");
    noBackups.forceLogRotation();
    require(readFile(directory.path / "zero.log").empty(), "No-backup rotation did not truncate");
    require(!std::filesystem::exists(directory.path / "zero.log.1"), "Zero backups still created a backup");
}

/** @brief Existing bytes count toward the size limit in both direct and queued modes. */
static void checkExisting()
{
    TemporaryDirectory directory;
    for (const bool threaded : {false, true})
    {
        const auto name = threaded ? "queued.log" : "direct.log";
        {
            std::ofstream output(directory.path / name);
            output << "existing data\n";
        }
        WebLog log;
        configure(log, directory);
        log.config.logFile = name;
        log.config.useThreadedQueue = threaded;
        log.config.rotateOnSize = true;
        log.config.rotateCheckOnStartup = true;
        require(log.config.setMaxFileSize("4"), "Set rotation size");
        require(log.start(), "Start existing log");
        require(readFile(directory.path / (std::string(name) + ".1")) == "existing data\n", "Existing size was ignored at startup");
    }
}

/** @brief Disabled schedule rotation must not run during startup or explicit schedule checks. */
static void checkDisabled()
{
    TemporaryDirectory directory;
    {
        std::ofstream output(directory.path / "access.log");
        output << "preserved\n";
    }
    WebLog log;
    configure(log, directory);
    log.config.useThreadedQueue = true;
    log.config.rotateCheckOnStartup = true;
    require(log.start(), "Start disabled rotation logger");
    log.checkAndExecuteTimeLogRotation();
    require(!std::filesystem::exists(directory.path / "access.log.1"), "Disabled schedule rotated on startup");
    require(readFile(directory.path / "access.log") == "preserved\n", "Disabled schedule changed the current file");
}

/** @brief An ordinary filesystem error preserves the active file and does not throw. */
static void checkFailure()
{
    TemporaryDirectory directory;
    WebLog log;
    configure(log, directory);
    log.config.maxBackups = 1;
    require(log.start() && log.log(entry("before-error")), "Start failure fixture");
    std::filesystem::create_directory(directory.path / "access.log.1");
    {
        std::ofstream blocker(directory.path / "access.log.1" / "blocker");
        blocker << "keep";
    }
    log.forceLogRotation();
    require(log.log(entry("after-error")), "Logger did not recover from rotation error");
    const auto contents = readFile(directory.path / "access.log");
    require(contents.find("before-error") != std::string::npos && contents.find("after-error") != std::string::npos, "Rotation failure lost current contents");
}

/** @brief Destruction wakes scheduled rotation and joins the queue after draining accepted entries. */
static void checkThreaded()
{
    TemporaryDirectory directory;
    const auto before = std::chrono::steady_clock::now();
    {
        WebLog log;
        configure(log, directory);
        log.config.useThreadedQueue = true;
        log.config.rotateOnSchedule = true;
        require(log.start() && log.start(), "Repeated threaded start failed");
        for (int index = 0; index < 100; ++index)
        {
            require(log.log(entry("queued-" + std::to_string(index))), "Queue rejected a test entry");
        }
        log.stopLogRotationOnScheduleThread();
        log.stopLogRotationOnScheduleThread();
    }
    require(std::chrono::steady_clock::now() - before < std::chrono::seconds(2), "Logger shutdown waited for the rotation interval");
    const auto contents = readFile(directory.path / "access.log");
    require(std::count(contents.begin(), contents.end(), '\n') == 100, "Destruction lost queued entries");
}

/** @brief Concurrent writers and forced/size rotations must retain every complete entry. */
static void checkConcurrent()
{
    TemporaryDirectory directory;
    {
        WebLog log;
        configure(log, directory);
        log.config.rotateOnSize = true;
        log.config.maxBackups = 128;
        require(log.config.setMaxFileSize("512") && log.start(), "Start concurrent logger");
        std::vector<std::thread> writers;
        std::atomic<bool> accepted{true};
        for (int writer = 0; writer < 4; ++writer)
        {
            writers.emplace_back([&log, &accepted, writer]()
            {
                for (int index = 0; index < 30; ++index)
                {
                    if (!log.log(entry(std::to_string(writer) + ":" + std::to_string(index))))
                    {
                        accepted = false;
                    }
                }
            });
        }
        std::thread rotation([&log]()
        {
            for (int index = 0; index < 10; ++index)
            {
                log.forceLogRotation();
                log.checkAndExecuteSizeLogRotation();
            }
        });
        for (auto &writer : writers)
        {
            writer.join();
        }
        rotation.join();
        require(accepted, "Concurrent logger rejected an entry");
    }
    size_t lines = 0;
    for (const auto &file : std::filesystem::directory_iterator(directory.path))
    {
        const auto contents = readFile(file.path());
        lines += std::count(contents.begin(), contents.end(), '\n');
    }
    require(lines == 120, "Concurrent rotation lost or duplicated entries");
}

/** @brief Run independently selectable regression groups. */
int main(int argc, char **argv)
{
    try
    {
        require(argc == 2, "Expected test group");
        const std::string group = argv[1];
        if (group == "buffers")
        {
            checkBuffers();
        }
        else if (group == "open")
        {
            checkOpen();
        }
        else if (group == "rotation")
        {
            checkRotation();
        }
        else if (group == "existing")
        {
            checkExisting();
        }
        else if (group == "disabled")
        {
            checkDisabled();
        }
        else if (group == "failure")
        {
            checkFailure();
        }
        else if (group == "threaded")
        {
            checkThreaded();
        }
        else if (group == "concurrent")
        {
            checkConcurrent();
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
