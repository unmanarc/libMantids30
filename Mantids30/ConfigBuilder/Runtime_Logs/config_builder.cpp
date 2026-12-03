#include "config_builder.h"

#include <Mantids30/Core/Helpers/propertytree.h>

#include <memory>
#include <stdexcept>

using namespace Mantids30;
using Mantids30::Core::Helpers::PropertyTree;
std::shared_ptr<Mantids30::Runtime::Logs::AppLog> Mantids30::ConfigBuilder::Runtime_Logs::Builder::createAppLog(const boost::property_tree::ptree &ptr, uint8_t logMode)
{
    if (ptr.get<bool>("Logs.ToSyslog", true))
    {
        logMode |= static_cast<uint8_t>(Mantids30::Runtime::Logs::Mode::SYSLOG);
    }

    std::shared_ptr<Mantids30::Runtime::Logs::AppLog> log = std::make_shared<Mantids30::Runtime::Logs::AppLog>(logMode);
    log->setDebug(ptr.get<bool>("Logs.Debug", false));
    log->enableDateLogging = ptr.get<bool>("Logs.ShowDate", true);
    log->enableColorLogging = ptr.get<bool>("Logs.ShowColors", true);
    log->enableAttributeNameLogging = ptr.get<bool>("Logs.EnableAttributeNameLogging", false);
    log->enableEmptyFieldLogging = ptr.get<bool>("Logs.EnableEmptyFieldLogging", true);
    log->fieldSeparator = ptr.get<std::string>("Logs.FieldSeparator", ",");
    log->moduleFieldMinWidth = ptr.get<unsigned int>("Logs.ModuleFieldMinWidth", 26);

    return log;
}

std::shared_ptr<Mantids30::Runtime::Logs::RPCLog> Mantids30::ConfigBuilder::Runtime_Logs::Builder::createRPCLog(const boost::property_tree::ptree &ptr, uint8_t logMode)
{
    if (ptr.get<bool>("Logs.ToSyslog", true))
    {
        logMode |= static_cast<uint8_t>(Mantids30::Runtime::Logs::Mode::SYSLOG);
    }

    std::shared_ptr<Mantids30::Runtime::Logs::RPCLog> log = std::make_shared<Mantids30::Runtime::Logs::RPCLog>(logMode);
    log->setDebug(ptr.get<bool>("Logs.Debug", false));
    log->enableColorLogging = ptr.get<bool>("Logs.ShowColors", true);
    log->enableDateLogging = ptr.get<bool>("Logs.ShowDate", true);
    log->enableEmptyFieldLogging = ptr.get<bool>("Logs.EnableEmptyFieldLogging", true);
    log->enableDomainLogging = ptr.get<bool>("Logs.EnableDomainLogging", false);
    log->enableModuleLogging = ptr.get<bool>("Logs.EnableModuleLogging", false);
    log->moduleFieldMinWidth = ptr.get<unsigned int>("Logs.ModuleFieldMinWidth", 26);
    log->enableAttributeNameLogging = ptr.get<bool>("Logs.EnableAttributeNameLogging", false);
    log->fieldSeparator = ptr.get<std::string>("Logs.FieldSeparator", ",");

    return log;
}

std::shared_ptr<Mantids30::Runtime::Logs::AppLog> Mantids30::ConfigBuilder::Runtime_Logs::Builder::createInitLog(uint8_t logMode)
{
    std::shared_ptr<Mantids30::Runtime::Logs::AppLog> initLog = std::make_shared<Mantids30::Runtime::Logs::AppLog>(logMode);
    initLog->enableAttributeNameLogging = false;
    initLog->enableDateLogging = true;
    initLog->enableEmptyFieldLogging = true;
    initLog->enableColorLogging = true;
    initLog->fieldSeparator = ",";
    initLog->moduleFieldMinWidth = 26;
    return initLog;
}

std::shared_ptr<Mantids30::Runtime::Logs::WebLog> Mantids30::ConfigBuilder::Runtime_Logs::Builder::createWebLog(const std::shared_ptr<Mantids30::Runtime::Logs::AppLog> &appLog, const boost::property_tree::ptree &config,
                                                                                                    const std::map<std::string, std::string> &vars)
{
    std::shared_ptr<Mantids30::Runtime::Logs::WebLog> log = std::make_shared<Mantids30::Runtime::Logs::WebLog>();
    log->config.appLog = appLog;
    log->config.logDirectory = PropertyTree::get<std::string>(config, "Logs.Dir", "/var/log", vars);
    log->config.logFile = PropertyTree::get<std::string>(config, "Logs.File", "web.log", vars);
    log->config.createDir = PropertyTree::get<bool>(config, "Logs.CreateDir", false, vars);
    log->config.maxBackups = PropertyTree::get<unsigned int>(config, "Logs.MaxBackups", 5, vars);
    log->config.rotateCheckOnStartup = PropertyTree::get<bool>(config, "Logs.RotateOnStartup", true, vars);
    log->config.rotateOnSize = PropertyTree::get<bool>(config, "Logs.RotateOnSize", true, vars);
    log->config.rotateOnSchedule = PropertyTree::get<bool>(config, "Logs.RotateOnSchedule", false, vars);
    log->config.queueMaxItems = PropertyTree::get<uint32_t>(config, "Logs.QueueMaxItems", 10000, vars);
    log->config.queueMaxInsertWaitTimeInMS = PropertyTree::get<uint32_t>(config, "Logs.QueueMaxInsertWaitTimeInMS", 100, vars);
    log->config.useThreadedQueue = PropertyTree::get<bool>(config, "Logs.UseThreadedQueue", true, vars);

    // Parse complete schedule values without throwing or truncating oversized numbers.
    struct ScheduleField
    {
        const char *path;
        uint32_t minimum;
        uint32_t maximum;
        std::optional<uint32_t> *value;
    };
    const ScheduleField fields[] = {
        {"Logs.RotateSchedule.Minute", 0, 59, &log->config.rotationSchedule.minute},
        {"Logs.RotateSchedule.Hour", 0, 23, &log->config.rotationSchedule.hour},
        {"Logs.RotateSchedule.DayOfWeek", 0, 6, &log->config.rotationSchedule.dayOfWeek},
        {"Logs.RotateSchedule.DayOfMonth", 1, 31, &log->config.rotationSchedule.dayOfMonth},
        {"Logs.RotateSchedule.Month", 1, 12, &log->config.rotationSchedule.month}
    };
    for (const auto &field : fields)
    {
        const std::string value = PropertyTree::get<std::string>(config, field.path, "*", vars);
        if (value == "*")
        {
            *field.value = std::nullopt;
            continue;
        }
        const auto parsed = boost::property_tree::ptree(value).get_value_optional<uint32_t>();
        if (!parsed || *parsed < field.minimum || *parsed > field.maximum)
        {
            if (appLog)
            {
                appLog->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Invalid web log rotation schedule: %s=%s", field.path, value.c_str());
            }
            return nullptr;
        }
        *field.value = *parsed;
    }

    // Handle max file size
    std::string maxFileSizeStr = PropertyTree::get<std::string>(config, "Logs.MaxFileSize", "100Mb", vars);
    if (!log->config.setMaxFileSize(maxFileSizeStr))
    {
        if (appLog)
        {
            appLog->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Invalid maximum web log file size: %s", maxFileSizeStr.c_str());
        }
        return nullptr;
    }

    // Handle log format
    std::string logFormatStr = PropertyTree::get<std::string>(config, "Logs.LogFormat", "JSON", vars);
    try
    {
        log->config.setLogFormat(logFormatStr);
    }
    catch (const std::invalid_argument &)
    {
        if (appLog)
        {
            appLog->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Invalid web log format: %s", logFormatStr.c_str());
        }
        return nullptr;
    }

    if (!log->start())
    {
        return nullptr;
    }

    return log;
}
