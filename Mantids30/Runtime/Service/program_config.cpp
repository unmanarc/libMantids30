#include "program_config.h"

#include <Mantids30/Core/Helpers/file.h>

#include <boost/property_tree/info_parser.hpp>
#include <optional>
#include <unistd.h>

using namespace Mantids30::Runtime::Logs;

std::optional<boost::property_tree::ptree> Mantids30::Runtime::Service::Config::Loader::loadSecureApplicationConfig(Mantids30::Runtime::Logs::AppLog *log, const std::string &dir, const std::string &filePath)
{
    boost::property_tree::ptree pConfig;

    std::string configFile = dir + "/" + filePath;

    if (log)
    {
        log->log0(__func__, LogLevel::INFO, "Loading configuration: %s", (configFile).c_str());
    }

    if (access(dir.c_str(), R_OK))
    {
        if (log)
        {
            log->log0(__func__, LogLevel::CRITICAL, "Missing configuration dir: %s", dir.c_str());
        }
        return std::nullopt;
    }

    //chdir(dir.c_str());
    bool isConfigFileInsecure = true;
    if (!Mantids30::Core::Helpers::File::isSensitiveConfigPermissionInsecure(configFile, &isConfigFileInsecure))
    {
        if (log)
        {
            log->log0(__func__, LogLevel::WARNING, "The configuration '%s' file is inaccessible, loading defaults...", configFile.c_str());
        }
    }
    else
    {
        if (isConfigFileInsecure)
        {
            if (log)
            {
                log->log0(__func__, LogLevel::SECURITY_ALERT,
                      "The permissions of the '%s' file are currently not set to 0600. This may leave your API key exposed to potential security threats. To mitigate this risk, "
                      "we are changing the permissions of the file to ensure that your API key remains secure. Please ensure that you take necessary precautions to protect your API key and "
                      "update any affected applications or services as necessary.",
                          configFile.c_str());
            }

            if (Mantids30::Core::Helpers::File::fixSensitiveConfigPermission(configFile))
            {
                if (log)
                {
                    log->log0(__func__, LogLevel::SECURITY_ALERT, "The permissions of the '%s' file has been changed to 0600.", configFile.c_str());
                }
            }
            else
            {
                if (log)
                {
                    log->log0(__func__, LogLevel::CRITICAL, "The permissions of the '%s' file can't be changed.", configFile.c_str());
                }
                return std::nullopt;
            }
        }

        try
        {
            boost::property_tree::info_parser::read_info(configFile, pConfig);
        }
        catch (const boost::property_tree::info_parser::info_parser_error &error)
        {
            // Invalid or unreadable configuration is reported through the optional result.
            if (log)
            {
                log->log0(__func__, LogLevel::CRITICAL, "Failed to read configuration '%s': %s", configFile.c_str(), error.what());
            }
            return std::nullopt;
        }
    }

    return pConfig;
}
