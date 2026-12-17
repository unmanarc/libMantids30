#include "apiserver_config.h"
#include <memory>

using namespace Mantids30::Server::WebRESTFul;

bool APIServerConfig::setAsPWA(const PWAConfig &settings, std::string *error)
{
    if (!settings.validate(error))
    {
        return false;
    }
    // Generate once, before changing the active configuration or its resource paths.
    PWAConfig settingsCopy = settings;
    const auto elements = settingsCopy.createStaticContentElements();
    std::lock_guard<std::mutex> lock(m_internalContentMutex);
    clearPWAStaticContent();
    m_pwaConfig = std::move(settingsCopy);
    for (const auto &element : elements)
    {
        m_staticContentElements[element.first] = element.second;
    }
    return true;
}

void APIServerConfig::disablePWA()
{
    std::lock_guard<std::mutex> lock(m_internalContentMutex);
    clearPWAStaticContent();
}

void APIServerConfig::clearPWAStaticContent()
{
    if (m_pwaConfig)
    {
        m_staticContentElements.erase(m_pwaConfig->manifestPath);
        m_staticContentElements.erase(m_pwaConfig->serviceWorkerPath);
        m_staticContentElements.erase(m_pwaConfig->registrationScriptPath);
    }
    m_pwaConfig.reset();
}

const PWAConfig *APIServerConfig::getPWAConfig() const
{
    return m_pwaConfig ? &*m_pwaConfig : nullptr;
}

APIServerConfig::~APIServerConfig() = default;

void APIServerConfig::setSoftwareVersion(const uint32_t major, const uint32_t minor, const uint32_t subminor, const std::string &subText)
{
    softwareVersion = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(subminor) + (subText.empty() ? "" : (" " + subText));
}

bool APIServerConfig::isDocumentRootPathAccesible() const
{
    return !access(m_documentRootPath.c_str(), R_OK);
}

bool APIServerConfig::setDocumentRootPath(const std::string &value)
{
    // An empty value disables file serving and does not name a filesystem entry.
    if (value.empty())
    {
        m_documentRootPath.clear();
        return true;
    }

    // Check if the provided path has read access.
    if (access(value.c_str(), R_OK))
    {
        return false;
    }

    // Set the local path for resources.
    m_documentRootPath = value;

    // Resolve the full absolute path and set `documentRootPath` if successful.
    char *cFullPath = realpath(value.c_str(), nullptr);
    if (cFullPath)
    {
        m_documentRootPath = cFullPath;
        free(cFullPath); // Free the allocated memory after usage.
    }
    else
    {
        // If `realpath` fails, keep the original path.
        m_documentRootPath = value;
    }

    // If automatic loading of resources filters is enabled:
    if (autoloadResourcesFilter)
    {
        // Construct the path to the `resources.conf` file.
        std::string resourceFilterPath = m_documentRootPath + "/resources.conf";

        // Check if the `resources.conf` file has read access.
        if (!access(resourceFilterPath.c_str(), R_OK))
        {
            // Create a new `ResourcesFilter` object and attempt to load filters from the file.
            std::shared_ptr<Mantids30::Server::WebRESTFul::ResourcesFilter> rf = std::make_shared<Mantids30::Server::WebRESTFul::ResourcesFilter>();
            if (rf->loadFiltersFromFile(resourceFilterPath))
            {
                // Assign the new resources filter. (if there is another resource filter, the first one is destroyed)
                resourceFilter = rf;
            }
            // If loading fails, delete the newly created filter object (automatically by the shared pointer)
        }
    }

    // Return true to indicate that the document root path was set successfully.
    return true;
}

void APIServerConfig::addStaticContentElement(const std::string &path, const std::string &content, const std::string &contentType,
                                             const std::map<std::string, std::string> &httpHeaders)
{
    StaticContentElement element;
    element.setData(content);
    element.contentType = contentType;
    element.httpHeaders = httpHeaders;
    std::lock_guard<std::mutex> lck(m_internalContentMutex);
    m_staticContentElements[path] = std::move(element);
}

bool APIServerConfig::addOverlappedDirectory(std::string internalPath, std::string fsPath)
{
    // Ensure internalPath ends with '/'
    if (internalPath.empty() || internalPath.back() != '/')
    {
        internalPath += '/';
    }

    // Check if internalPath or fsPath is empty
    if (fsPath.empty())
    {
        return false;
    }

    // Validate that the filesystem path exists and is readable
    if (access(fsPath.c_str(), R_OK) != 0)
    {
        return false;
    }

    // Resolve the full absolute path and set `documentRootPath` if successful.
    std::unique_ptr<char, decltype(&free)> cFullPath(realpath(fsPath.c_str(), nullptr), &free);
    if (cFullPath)
    {
        fsPath = cFullPath.get();
    }

    // Add the mapping to our internal structure or configuration
    m_overlappedDirectories.emplace_back(internalPath, fsPath);
    return true;
}

const std::list<std::pair<std::string, std::string> > &APIServerConfig::getOverlappedDirectories() const
{
    return m_overlappedDirectories;
}

std::map<std::string, APIServerConfig::StaticContentElement> APIServerConfig::getStaticContentElements()
{
    std::lock_guard<std::mutex> lck(m_internalContentMutex);
    return m_staticContentElements;
}

std::string APIServerConfig::getDocumentRootPath() const
{
    return m_documentRootPath;
}
