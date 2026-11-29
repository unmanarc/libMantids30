/** @file @brief Verify ordered JSON collections and atomic publication failures. */
#include <Mantids30/DataFormat/JSON/config_directory.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>

/** @brief Fail with a useful diagnostic in every build type. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Verify copied files, order, nested arrays, ignored files and all-or-nothing saves. */
static void checkDirectory(const std::filesystem::path &directory)
{
    namespace fs = std::filesystem;
    const auto path = directory / "collection.d";
    require(Mantids30::DataFormat::JSON::readConfigDirectory(path.string()).empty(), "Missing collection not empty");
    // Exercise initial publication separately from exchange of an existing directory.
    Mantids30::DataFormat::JSON::writeConfigDirectory(path.string(), {boost::json::object{{"id", "initial"}}});
    require(Mantids30::DataFormat::JSON::readConfigDirectory(path.string()).size() == 1, "Initial publication failed");
    for (const auto &entry : fs::directory_iterator(path))
    {
        struct stat status{};
        require(stat(entry.path().c_str(), &status) == 0 && (status.st_mode & 0777) == 0600, "Configuration permissions not private");
    }
    fs::remove_all(path);
    fs::create_directory(path);
    const boost::json::object first{{"name", "../first/λ"}, {"args", boost::json::array{"one", "two"}}};
    const boost::json::object second{{"name", "second"}};
    std::ofstream(path / "20-second.json") << second;
    std::ofstream(path / "10-first.json") << first;
    std::ofstream(path / "notes.txt") << "keep";
    std::ofstream(path / "disabled.json.disabled") << "not JSON";
    const boost::json::array expected{first, second};
    require(Mantids30::DataFormat::JSON::readConfigDirectory(path.string()) == expected, "Copied file ordering changed");
    Mantids30::DataFormat::JSON::writeConfigDirectory(path.string() + "/", {second, first});
    require(Mantids30::DataFormat::JSON::readConfigDirectory(path.string()) == boost::json::array{second, first}, "Saved order changed");
    require(fs::exists(path / "notes.txt") && fs::exists(path / "disabled.json.disabled"), "Unrelated files removed");
    bool failed = false;
    try
    {
        Mantids30::DataFormat::JSON::writeConfigDirectory(path.string(), {first, 42});
    }
    catch (const std::exception &)
    {
        failed = true;
    }
    require(failed && Mantids30::DataFormat::JSON::readConfigDirectory(path.string()) == boost::json::array{second, first},
            "Partial save changed collection");
    for (const auto &entry : fs::directory_iterator(directory))
    {
        require(entry.path().filename().string().find("collection.d.") != 0, "Staging directory leaked");
    }
    std::ofstream(path / "invalid.json") << "[]";
    failed = false;
    try
    {
        Mantids30::DataFormat::JSON::readConfigDirectory(path.string());
    }
    catch (const std::exception &)
    {
        failed = true;
    }
    require(failed, "Array document accepted in collection");
    fs::remove(path / "invalid.json");
    fs::create_symlink(path / "notes.txt", path / "link.json");
    failed = false;
    try
    {
        Mantids30::DataFormat::JSON::readConfigDirectory(path.string());
    }
    catch (const std::exception &)
    {
        failed = true;
    }
    require(failed, "Symlink JSON entry accepted");
    fs::remove(path / "link.json");
    Mantids30::DataFormat::JSON::writeConfigDirectory(path.string(), {});
    require(Mantids30::DataFormat::JSON::readConfigDirectory(path.string()).empty(), "Last deletion left entries");
    fs::remove_all(path);
    fs::create_directory(path);
    fs::create_directory(path / "invalid.json");
    failed = false;
    try
    {
        Mantids30::DataFormat::JSON::readConfigDirectory(path.string());
    }
    catch (const std::exception &)
    {
        failed = true;
    }
    require(failed, "Directory JSON entry accepted");
    fs::remove_all(path);
    std::ofstream(path) << "blocked";
    failed = false;
    try
    {
        Mantids30::DataFormat::JSON::writeConfigDirectory(path.string(), {});
    }
    catch (const std::exception &)
    {
        failed = true;
    }
    require(failed && fs::is_regular_file(path), "Invalid target replaced");
    fs::remove(path);
}

/** @brief Isolate collection files and always remove test artifacts. */
int main()
{
    std::string pattern = "/tmp/mantids-json-directory-XXXXXX";
    if (!mkdtemp(pattern.data()))
    {
        return 1;
    }
    const std::filesystem::path directory(pattern);
    try
    {
        checkDirectory(directory);
        std::filesystem::remove_all(directory);
        return 0;
    }
    catch (const std::exception &error)
    {
        std::filesystem::remove_all(directory);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
