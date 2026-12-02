#pragma once

#include "applog.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <thread>

#include <Mantids30/Core/Threads/safe_queue.h>

#include <boost/property_tree/ptree.hpp>

namespace Mantids30::Runtime::Logs {

class WebLog
{
public:
    class Config
    {
    public:
        struct RotateSchedule
        {
            std::optional<uint32_t> minute;
            std::optional<uint32_t> hour;
            std::optional<uint32_t> dayOfWeek;
            std::optional<uint32_t> dayOfMonth;
            std::optional<uint32_t> month;
        };

        enum LogFormat
        {
            JSON,
            COMBINED
        };

        RotateSchedule rotationSchedule;

        /**
         * @brief Set the maximum log size after parsing a byte count with binary units.
         * @return False for invalid or out-of-range input, preserving the previous size.
         */
        bool setMaxFileSize(const std::string &maxFileSize);
        [[nodiscard]] size_t getMaxFileSize() const;

        void setLogFormat(const std::string &logFormat);
        [[nodiscard]] LogFormat getLogFormat() const;

        // Log Path:
        std::string logDirectory = "/var/log";
        std::string logFile = "web.log";
        bool createDir = false;

        // Rotation:
        unsigned int maxBackups = 5;

        bool rotateCheckOnStartup = true;
        bool rotateOnSize = true;
        bool rotateOnSchedule = true;

        // Memory Buffering.
        uint32_t queueMaxItems = 10000;
        uint32_t queueMaxInsertWaitTimeInMS = 100;
        bool useThreadedQueue = true;

        std::shared_ptr<Mantids30::Runtime::Logs::AppLog> appLog;

    private:
        LogFormat m_logFormat = JSON;
        size_t m_maxFileSize = 0;

        friend class WebLog;
    };

    WebLog() = default;
    /** @brief Stop rotation and drain queued entries before releasing the log file. */
    ~WebLog();

    Config config;

    /** @brief Open the log and start configured workers; repeated starts are harmless. */
    bool start();

    /** @brief Submit an entry, returning false if the log is not open or the queue is full. */
    bool log(const boost::property_tree::ptree &logValues);

    void stopLogRotationOnScheduleThread();

    void checkAndExecuteTimeLogRotation();
    void checkAndExecuteSizeLogRotation();

    void forceLogRotation();

private:
    /** @brief Rotate backups and reopen the file while m_logPrintMutex is held. */
    void rotateLogFile();
    void printLogToFile(const boost::property_tree::ptree *value);
    void startLogRotationOnScheduleThread();

    // Serialize to an unformatted string using boost::property_tree
    Mantids30::Core::Threads::Safe::Queue<boost::property_tree::ptree> m_logQueue;
    std::thread m_rotationThread, m_queueThread;
    std::atomic<bool> m_rotationThreadRunning{false};
    std::atomic<bool> m_queueThreadRunning{false};
    // Wake scheduled rotation promptly during shutdown instead of waiting a minute.
    std::mutex m_rotationMutex;
    std::condition_variable m_rotationWake;
    std::ofstream m_logFileHandle;
    size_t m_logCurrentSize = 0;

    //    std::unique_lock<std::mutex> lock(m_mQueue);
    std::mutex m_logPrintMutex;
};

} // namespace Mantids30::Runtime::Logs
