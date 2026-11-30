#include "config_builder.h"

#include <Mantids30/Core/Helpers/propertytree.h>

#include <memory>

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
    log->config.logDirectory = PropertyTree::getString(config, "Logs.Dir", "/var/log", vars);
    log->config.logFile = PropertyTree::getString(config, "Logs.File", "web.log", vars);
    log->config.createDir = config.get<bool>("Logs.CreateDir", false);
    log->config.maxBackups = config.get<unsigned int>("Logs.MaxBackups", 5);
    log->config.rotateCheckOnStartup = config.get<bool>("Logs.RotateOnStartup", true);
    log->config.rotateOnSize = config.get<bool>("Logs.RotateOnSize", true);
    log->config.rotateOnSchedule = config.get<bool>("Logs.RotateOnSchedule", false);
    log->config.queueMaxItems = config.get<uint32_t>("Logs.QueueMaxItems", 10000);
    log->config.queueMaxInsertWaitTimeInMS = config.get<uint32_t>("Logs.QueueMaxInsertWaitTimeInMS", 100);
    log->config.useThreadedQueue = config.get<bool>("Logs.UseThreadedQueue", true);

    // Handle rotation schedule
    const std::string minuteStr = PropertyTree::getString(config, "Logs.RotateSchedule.Minute", "*", vars);
    if (minuteStr != "*")
    {
        log->config.rotationSchedule.minute = std::make_optional(static_cast<uint32_t>(std::stoul(minuteStr)));
    }
    else
    {
        log->config.rotationSchedule.minute = std::nullopt;
    }

    const std::string hourStr = PropertyTree::getString(config, "Logs.RotateSchedule.Hour", "*", vars);
    if (hourStr != "*")
    {
        log->config.rotationSchedule.hour = std::make_optional(static_cast<uint32_t>(std::stoul(hourStr)));
    }
    else
    {
        log->config.rotationSchedule.hour = std::nullopt;
    }

    const std::string dayOfWeekStr = PropertyTree::getString(config, "Logs.RotateSchedule.DayOfWeek", "*", vars);
    if (dayOfWeekStr != "*")
    {
        log->config.rotationSchedule.dayOfWeek = std::make_optional(static_cast<uint32_t>(std::stoul(dayOfWeekStr)));
    }
    else
    {
        log->config.rotationSchedule.dayOfWeek = std::nullopt;
    }

    const std::string dayOfMonthStr = PropertyTree::getString(config, "Logs.RotateSchedule.DayOfMonth", "*", vars);
    if (dayOfMonthStr != "*")
    {
        log->config.rotationSchedule.dayOfMonth = std::make_optional(static_cast<uint32_t>(std::stoul(dayOfMonthStr)));
    }
    else
    {
        log->config.rotationSchedule.dayOfMonth = std::nullopt;
    }

    const std::string monthStr = PropertyTree::getString(config, "Logs.RotateSchedule.Month", "*", vars);
    if (monthStr != "*")
    {
        log->config.rotationSchedule.month = std::make_optional(static_cast<uint32_t>(std::stoul(monthStr)));
    }
    else
    {
        log->config.rotationSchedule.month = std::nullopt;
    }

    // Handle max file size
    std::string maxFileSizeStr = PropertyTree::getString(config, "Logs.MaxFileSize", "100Mb", vars);
    log->config.setMaxFileSize(maxFileSizeStr);

    // Handle log format
    std::string logFormatStr = PropertyTree::getString(config, "Logs.LogFormat", "JSON", vars);
    log->config.setLogFormat(logFormatStr);

    log->start();

    return log;
}