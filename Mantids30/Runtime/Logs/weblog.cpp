#include "weblog.h"
#include "loglevels.h"

#include <chrono>

#include <ctime>
#include <filesystem>
#include <memory>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>

#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/Core/Helpers/safeint.h>
#include <Mantids30/Core/Helpers/strconv.h>

#include <boost/algorithm/string.hpp>
#include <boost/json.hpp>
#include <boost/property_tree/json_parser.hpp>

#ifndef WIN32
#include <sys/stat.h> // For chmod()
#endif

using namespace Mantids30::Runtime::Logs;

bool WebLog::Config::setMaxFileSize(const std::string &maxFileSize)
{
    const auto parsed = Mantids30::Core::Helpers::StringConversions::getSizeFromString(maxFileSize);
    if (!parsed)
    {
        return false;
    }
    m_maxFileSize = *parsed;
    return true;
}

size_t WebLog::Config::getMaxFileSize() const
{
    return m_maxFileSize;
}

void WebLog::Config::setLogFormat(const std::string &logFormat)
{
    // Convert to lowercase for case-insensitive comparison
    std::string formatStr = boost::to_lower_copy(logFormat);

    // Remove whitespace
    boost::trim(formatStr);

    if (formatStr == "combined")
    {
        m_logFormat = LogFormat::COMBINED;
    }
    else if (formatStr == "json")
    {
        m_logFormat = LogFormat::JSON;
    }
    else
    {
        throw std::invalid_argument("Invalid log format: unknown value");
    }
}

WebLog::Config::LogFormat WebLog::Config::getLogFormat() const
{
    return m_logFormat;
}

WebLog::~WebLog()
{
    stopLogRotationOnScheduleThread();
    m_queueThreadRunning.store(false);
    if (m_queueThread.joinable())
    {
        m_queueThread.join();
    }
}

bool WebLog::start()
{
    {
        std::unique_lock<std::mutex> lock(m_logPrintMutex);
        if (m_logFileHandle.is_open())
        {
            return true;
        }
        // A failed reopen must not replace a still-joinable background worker.
        if (m_queueThread.joinable() || m_rotationThread.joinable())
        {
            return false;
        }
    }

    // Ensure directory exists if required
    if (config.createDir)
    {
        std::filesystem::path dirPath(config.logDirectory);
        std::error_code error;
        std::filesystem::create_directories(dirPath, error);
        if (error)
        {
            if (config.appLog)
            {
                config.appLog->log0("WebLog", LogLevel::ERROR, "Failed to create log directory '%s': %s", config.logDirectory.c_str(), error.message().c_str());
            }
            return false;
        }
    }

    // Open the log file
    m_logFileHandle.open(config.logDirectory + "/" + config.logFile, std::ios::app);
    if (!m_logFileHandle.is_open())
    {
        if (config.appLog)
        {
            config.appLog->log0("WebLog", LogLevel::ERROR, "Failed to open log file '%s/%s'", config.logDirectory.c_str(), config.logFile.c_str());
        }
        return false;
    }

    // Append mode must include bytes written before this instance was started.
    std::error_code sizeError;
    m_logCurrentSize = std::filesystem::file_size(config.logDirectory + "/" + config.logFile, sizeError);
    if (sizeError)
    {
        m_logFileHandle.close();
        return false;
    }

    // Set permissions to 0600
    chmod((config.logDirectory + "/" + config.logFile).c_str(), S_IRUSR | S_IWUSR);

    // Log start of logging
    if (config.appLog)
    {
        std::string logPath = config.logDirectory + "/" + config.logFile;
        config.appLog->log0("WebLog", LogLevel::INFO, "Starting WebLog to %s", logPath.c_str());
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Log format: %s", (config.m_logFormat == Config::JSON ? "JSON" : "Combined"));
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Max file size: %zu bytes", config.m_maxFileSize);
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Max backups: %u", config.maxBackups);
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Rotation on size: %s", config.rotateOnSize ? "true" : "false");
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Rotation on schedule: %s", config.rotateOnSchedule ? "true" : "false");
        config.appLog->log0("WebLog", LogLevel::DEBUG, "Use threaded queue: %s", config.useThreadedQueue ? "true" : "false");
    }

    if (config.rotateCheckOnStartup)
    {
        checkAndExecuteTimeLogRotation();
        checkAndExecuteSizeLogRotation();
    }

    if (!m_logFileHandle.is_open())
    {
        return false;
    }

    if (config.rotateOnSchedule)
    {
        startLogRotationOnScheduleThread();
    }

    if (config.useThreadedQueue)
    {
        m_logQueue.setMaxItems(config.queueMaxItems);
        // Create and start the logging thread
        m_queueThreadRunning.store(true);
        m_queueThread = std::thread(
            [this]()
            {

#ifdef __linux__
                pthread_setname_np(pthread_self(), "WebLog:Print");
#endif

                // Finish all accepted entries when destruction stops admission.
                while (m_queueThreadRunning.load() || !m_logQueue.empty())
                {
                    std::shared_ptr<boost::property_tree::ptree> logEntry = m_logQueue.pop(25);
                    if (logEntry)
                    {
                        printLogToFile(logEntry.get());
                    }
                }
            });
    }
    return true;
}

bool WebLog::log(const boost::property_tree::ptree &logValues)
{
    {
        std::unique_lock<std::mutex> lock(m_logPrintMutex);
        if (!m_logFileHandle.is_open())
        {
            return false;
        }
    }
    if (config.useThreadedQueue)
    {
        return m_logQueue.push(std::make_shared<boost::property_tree::ptree>(logValues), config.queueMaxInsertWaitTimeInMS);
    }
    else
    {
        // Direct logging without queue
        printLogToFile(&logValues);
    }
    return true;
}

void WebLog::startLogRotationOnScheduleThread()
{
    if (m_rotationThreadRunning.load())
    {
        return;
    }

    m_rotationThreadRunning.store(true);
    m_rotationThread = std::thread(
        [this]()
        {

#ifdef __linux__
            pthread_setname_np(pthread_self(), "WebLog:Rotate");
#endif

            std::unique_lock<std::mutex> lock(m_rotationMutex);
            while (m_rotationThreadRunning.load())
            {
                // The predicate also handles spurious notifications.
                if (m_rotationWake.wait_for(lock, std::chrono::minutes(1), [this] { return !m_rotationThreadRunning.load(); }))
                {
                    break;
                }
                lock.unlock();
                checkAndExecuteTimeLogRotation();
                lock.lock();
            }
        });
}

void WebLog::stopLogRotationOnScheduleThread()
{
    {
        std::unique_lock<std::mutex> lock(m_rotationMutex);
        m_rotationThreadRunning.store(false);
    }
    m_rotationWake.notify_all();
    if (m_rotationThread.joinable())
    {
        m_rotationThread.join();
    }
}

void WebLog::checkAndExecuteTimeLogRotation()
{
    if (!config.rotateOnSchedule)
    {
        return;
    }
    // Get current time
    std::time_t now = std::time(nullptr);
    std::tm timeInfo{};
#ifdef _WIN32
    if (localtime_s(&timeInfo, &now) != 0)
#else
    if (localtime_r(&now, &timeInfo) == nullptr)
#endif
    {
        return;
    }
    const std::tm *localTime = &timeInfo;

    // Check if current time matches the rotation schedule
    // has_value() means the field was specified (not "*")
    // If specified, it must match the current time component

    bool minuteMatch = !config.rotationSchedule.minute.has_value() || config.rotationSchedule.minute.value() == localTime->tm_min;

    bool hourMatch = !config.rotationSchedule.hour.has_value() || config.rotationSchedule.hour.value() == localTime->tm_hour;

    bool dayOfWeekMatch = !config.rotationSchedule.dayOfWeek.has_value() || config.rotationSchedule.dayOfWeek.value() == localTime->tm_wday;

    bool dayOfMonthMatch = !config.rotationSchedule.dayOfMonth.has_value() || config.rotationSchedule.dayOfMonth.value() == localTime->tm_mday;

    bool monthMatch = !config.rotationSchedule.month.has_value() || config.rotationSchedule.month.value() == (localTime->tm_mon + 1);

    // Perform rotation only if ALL time components match
    if (minuteMatch && hourMatch && dayOfWeekMatch && dayOfMonthMatch && monthMatch)
    {
        forceLogRotation();
    }
}

void WebLog::checkAndExecuteSizeLogRotation()
{
    std::unique_lock<std::mutex> lock(m_logPrintMutex);
    // Check if the current log file size exceeds the maximum allowed size
    if (config.rotateOnSize && config.m_maxFileSize > 0 && m_logCurrentSize > config.m_maxFileSize && m_logFileHandle.is_open())
    {
        rotateLogFile();
    }
}

void WebLog::forceLogRotation()
{
    std::unique_lock<std::mutex> lock(m_logPrintMutex);
    rotateLogFile();
}

void WebLog::rotateLogFile()
{
    if (!m_logFileHandle.is_open())
    {
        return;
    }
    // Log the rotation event
    if (config.appLog)
    {
        std::string logPath = config.logDirectory + "/" + config.logFile;
        config.appLog->log0("WebLog", LogLevel::INFO, "Rotating log file: %s", logPath.c_str());
    }

    // Close current log file
    m_logFileHandle.close();

    // Rotate existing files
    std::error_code error;
    for (unsigned int i = config.maxBackups; i > 1; --i)
    {
        std::string oldFile = config.logDirectory + "/" + config.logFile + "." + std::to_string(i - 1);
        std::string newFile = config.logDirectory + "/" + config.logFile + "." + std::to_string(i);
        if (std::filesystem::exists(oldFile, error) && !error)
        {
            // Remove the destination first for platforms where rename cannot replace it.
            std::filesystem::remove(newFile, error);
            if (!error)
            {
                std::filesystem::rename(oldFile, newFile, error);
            }
        }
        if (error)
        {
            break;
        }
    }

    // Move current log file to .1
    std::string currentLogPath = config.logDirectory + "/" + config.logFile;
    std::string backupLogPath = config.logDirectory + "/" + config.logFile + ".1";

    if (!error && config.maxBackups > 0)
    {
        std::filesystem::remove(backupLogPath, error);
        if (!error)
        {
            std::filesystem::rename(currentLogPath, backupLogPath, error);
        }
    }

    if (error && config.appLog)
    {
        config.appLog->log0("WebLog", LogLevel::ERROR, "Failed to rotate log file '%s': %s", currentLogPath.c_str(), error.message().c_str());
    }

    // Preserve the current file on rotation failure; zero backups means truncation.
    m_logFileHandle.open(currentLogPath, !error && config.maxBackups == 0 ? std::ios::out | std::ios::trunc : std::ios::out | std::ios::app);

    if (!m_logFileHandle.is_open())
    {
        if (config.appLog)
        {
            config.appLog->log0("WebLog", LogLevel::ERROR, "Failed to reopen log file '%s'", currentLogPath.c_str());
        }
        return;
    }

    m_logCurrentSize = std::filesystem::file_size(currentLogPath, error);
    if (error)
    {
        m_logCurrentSize = 0;
    }

    // Set permissions to 0600
    chmod(currentLogPath.c_str(), S_IRUSR | S_IWUSR);
}

void WebLog::printLogToFile(const boost::property_tree::ptree *value)
{
    {
        std::unique_lock<std::mutex> lock(m_logPrintMutex);
        switch (config.m_logFormat)
        {
        case Config::JSON:
        {
            std::ostringstream oss;
            boost::property_tree::write_json(oss, *value, /*pretty=*/false);
            // Property Tree encodes every scalar as text. Preserve its existing schema,
            // then expose durations as JSON numbers for aggregation by log consumers.
            auto logEntry = boost::json::parse(oss.str());
            for (const char *field : {"executionTimeMs", "queueWaitTimeMs"})
            {
                if (const auto duration = value->get_optional<double>(field))
                {
                    logEntry.as_object()[field] = *duration;
                }
            }
            std::string unformattedJsonString = boost::json::serialize(logEntry) + '\n';
            m_logFileHandle << unformattedJsonString;
            m_logCurrentSize += unformattedJsonString.size();
        }
        break;
        case Config::COMBINED:
        {
            // Implement CLF format (Apache Combined Log Format)
            std::string remoteHost = value->get<std::string>("remoteHost", "-");
            std::string identity = value->get<std::string>("identity", "-");
            std::string user = value->get<std::string>("user", "-");

            // Assuming timestamp is in a standard format like "10/Oct/2023:13:55:36"
            time_t timestamp = static_cast<time_t>(value->get<int64_t>("timestamp", 0));
            std::string requestLine = value->get<std::string>("requestLine", "-");
            uint32_t responseStatus = value->get<uint32_t>("responseStatus", 0);
            std::optional<uint64_t> bytesSent = std::nullopt;

            if (value->get_child_optional("bytesSent"))
            {
                bytesSent = value->get<uint64_t>("bytesSent");
            }

            // Referer and User-Agent
            std::string referer = value->get<std::string>("referer", "-");
            std::string userAgent = value->get<std::string>("userAgent", "-");

            // URL encode (sanitize) string fields for log format
            referer = Mantids30::Core::Helpers::Encoders::toURL(referer, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);
            remoteHost = Mantids30::Core::Helpers::Encoders::toURL(remoteHost, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);
            identity = Mantids30::Core::Helpers::Encoders::toURL(identity, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);
            user = Mantids30::Core::Helpers::Encoders::toURL(user, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);
            userAgent = Mantids30::Core::Helpers::Encoders::toURL(userAgent, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);
            requestLine = Mantids30::Core::Helpers::Encoders::toURL(requestLine, Mantids30::Core::Helpers::Encoders::Type::QUOTEPRINT_ENCODING);

            // Convert timestamp to the required format (e.g., "10/Oct/2023:13:55:36")
            struct tm timeinfo{};
            char buffer[120] = "-";
#ifdef _WIN32
            if (localtime_s(&timeinfo, &timestamp) == 0)
#else
            if (localtime_r(&timestamp, &timeinfo) != nullptr)
#endif
            {
                strftime(buffer, sizeof(buffer), "%d/%b/%Y:%H:%M:%S", &timeinfo);
            }
            std::string formattedTimestamp(buffer);

            // Construct the Combined Log Format line
            std::string logLine = remoteHost + " " + identity + " " + user + " [" + formattedTimestamp + "] \"" + requestLine + "\" " + (responseStatus == 0 ? "-" : std::to_string(responseStatus))
                                  + " " + (bytesSent == std::nullopt ? "-" : std::to_string(*bytesSent)) + " \"" + referer + "\" \"" + userAgent + "\"";

            // Append named durations so the standard access fields retain their positions.
            std::ostringstream timings;
            timings.imbue(std::locale::classic());
            timings << std::fixed << std::setprecision(3);
            for (const char *field : {"executionTimeMs", "queueWaitTimeMs"})
            {
                if (const auto duration = value->get_optional<double>(field))
                {
                    timings << ' ' << field << '=' << *duration;
                }
            }
            logLine += timings.str();

            m_logFileHandle << logLine << '\n';
            m_logCurrentSize += logLine.size() + 1;
        }
        break;
        }
        m_logFileHandle.flush();
    }
    checkAndExecuteSizeLogRotation();
}
