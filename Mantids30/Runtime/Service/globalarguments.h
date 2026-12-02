#pragma once

#include <Mantids30/Core/Memory/a_var.h>

#include <list>
#include <map>
#include <memory>
#include <string>
#include <shared_mutex>

#include "programvalues.h"

namespace Mantids30::Runtime::Service::Arguments {

/**
 * @brief Options structure for a command line program
 */
struct CommandLineOption
{
    CommandLineOption()
    {
        defaultValVar = nullptr;
        shortOption = 0;
        isMandatory = true;
        optionType = Mantids30::Core::Memory::Abstract::Var::Type::BOOL;
    }

    std::string defaultValue; /**< The default value for the option. */
    std::string description;  /**< The description of the option. */
    bool isMandatory;         /**< Indicates whether the option is mandatory. */

    Mantids30::Core::Memory::Abstract::Var::Type optionType; /**< The type of the variable for the option. */

    std::shared_ptr<Mantids30::Core::Memory::Abstract::Var> defaultValVar;           /**< A pointer to the variable holding the default value. */
    std::list<std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> parsedOption; /**< A list of pointers to variables holding the parsed option values. */

    std::string name; /**< The name of the option. */
    int shortOption;  /**< The short option character. */
};

class GlobalArguments : public Mantids30::Runtime::Service::Values::ProgramValues
{
public:
    GlobalArguments();

    // Program Options
    /**
     * @brief addCommandLineOption Add command line option
     * @param optGroup Option Group Name (for help)
     * @param shortOption Option short name (one character or '\0')
     * @param optName Option full name
     * @param description Option description (for help)
     * @param defaultValue default value (will be translated)
     * @param optionType Abtract Variable type
     * @param isMandatory Mandatory argument (required to start)
     * @return true if added, otherwise false.
     */
    bool addCommandLineOption(const std::string &optGroup, char shortOption, const std::string &optName, const std::string &description, const std::string &defaultValue,
                              const Mantids30::Core::Memory::Abstract::Var::Type &optionType, bool isMandatory = false);
    /**
     * @brief getCommandLineOptionBooleanValue Get Command Line Boolean User introduced boost::json::value
     * @param optionName Option Name (Full name)
     * @return option value (true or false)
     */
    bool getCommandLineOptionBooleanValue(const std::string &optionName);
    /**
     * @brief getCommandLineOptionValue Get Command Line Option boost::json::value (As abstract)
     * @param optionName Option Name (Full name)
     * @return option value (as an abstract, will match with defined optionType in addCommandLineOption)
     */
    std::shared_ptr<Mantids30::Core::Memory::Abstract::Var> getCommandLineOptionValue(const std::string &optionName);
    /**
     * @brief getCommandLineOptionValues Get Command Line Option Values (As list of abstracts)
     * @param optionName Option Name (Full name)
     * @return option values list
     */
    std::list<std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> getCommandLineOptionValues(const std::string &optionName);

    // Program variables.
    /**
     * @brief addStaticVariable Add static variable
     * @param name Variable Name
     * @param var Add Variable Pointer (abstract)
     * @return true if added, false if not
     */
    bool addStaticVariable(const std::string &name, const std::shared_ptr<Mantids30::Core::Memory::Abstract::Var> &var);
    /**
     * @brief getStaticVariable Get static variable
     * @param name Variable Name
     * @return nullptr if not found or pointer to Abstract Variable Pointer (will keep the same introduced pointer)
     */
    std::shared_ptr<Mantids30::Core::Memory::Abstract::Var> getStaticVariable(const std::string &name);

    // Print Help options
    /**
     * @brief printHelp Print help options
     */
    void printHelp();

    // Print the banner.
    /**
     * @brief printProgramHeader Print program banner
     */
    void printProgramHeader();

    /**
     * @brief printCurrentProgramOptionsValues Print introduced/available program options
     */
    void printCurrentProgramOptionsValues();

    /**
     * @brief getCurrentProgramOptionsValuesAsBashLine Print introduced/available program options in one line with bash escapes
     */
    std::string getCurrentProgramOptionsValuesAsBashLine(bool removeInstall = false);

    // Wait forever functions:
    [[nodiscard]] bool isInifiniteWaitAtEnd() const;
    void setInifiniteWaitAtEnd(bool value);

    /**
     * @brief getDefaultHelpOption Get Default option to be used for help (Eg. help for --help)
     * @return default help option
     */
    [[nodiscard]] std::string getDefaultHelpOption() const;
    void setDefaultHelpOption(const std::string &value);

#ifndef _WIN32
    void setUid(uint16_t newUid);
    void setGid(uint16_t newGid);
    [[nodiscard]] uint16_t getUid() const;
    [[nodiscard]] uint16_t getGid() const;

    /**
     * @brief getDefaultDaemonOption Get Default option to deamon compatible (Eg. daemon for --daemon)
     * @return default daemon option
     */
    [[nodiscard]] std::string getDefaultDaemonOption() const;
    void setDefaultDaemonOption(const std::string &value);
#endif

    // INTERNAL FUNCTIONS:
    /** @brief Parse a fresh argument list, replacing previous parsed values and rejecting invalid options. */
    bool parseCommandLineOptions(int argc, char *argv[]);

private:
    int m_extraOptChars = 256;
    std::string m_sDefaultHelpOption;
#ifndef _WIN32
    std::string m_sDefaultDaemonOption;
    uint16_t m_uid{0}, m_gid{0};
#endif
    std::list<std::shared_ptr<CommandLineOption>> getAllCommandLineOptions();
    uint32_t getMaxOptNameSize(const std::list<std::shared_ptr<CommandLineOption> > &options);
    std::string getLine(const uint32_t &size);

    std::shared_ptr<CommandLineOption> getProgramOption(int shortOption);
    std::shared_ptr<CommandLineOption> getProgramOption(const std::string &optName);

    bool m_inifiniteWaitAtEnd = false;

    std::map<std::string, std::list<std::shared_ptr<CommandLineOption>>> m_commandOptions; // group->list of command options
    // TODO: multimap

    // Variables:
    std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> m_variables; // variable name -> variable
    std::shared_mutex m_variablesMutex;
};

} // namespace Mantids30::Runtime::Service::Arguments
