#include "httpv1_server.h"
#include "Mantids30/Core/Helpers/crypto.h"

#include <ctime>

using namespace Mantids30::Protocol;

using namespace std;

namespace Mantids30::Protocol::HTTP::Detail::StaticContent
{
/** @brief Keep the bytes and their non-owning memory view under one shared lifetime. */
struct Storage
{
    /** @brief Copy bytes before creating the memory view; the string stays immutable. */
    explicit Storage(const std::string &value) : content(value), data(content.data(), content.size()) {}

    const std::string content;
    Mantids30::Core::Memory::Containers::B_MEM data;
};
} // namespace Mantids30::Protocol::HTTP::Detail::StaticContent

void Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement::setData(const std::string &content, const time_t &lastModifiedTime)
{
    auto storage = std::make_shared<Detail::StaticContent::Storage>(content);
    // Aliasing shared ownership lets data views outlive their configuration entry safely.
    setData(std::shared_ptr<Mantids30::Core::Memory::Containers::B_MEM>(storage, &storage->data), lastModifiedTime);
}

// StaticContentElement implementation
void Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement::setData(const std::shared_ptr<Mantids30::Core::Memory::Containers::B_MEM>& data, const time_t &lastModifiedTime)
{
    this->data = data;
    this->lastModifiedTime = lastModifiedTime;

    // Calculate ETAG: SHA256(content + lastModifiedTime)
    if (data && !data->isNull())
    {
        // Get content as string
        auto contentStr = data->toString();
        if (contentStr)
        {
            // Append lastModifiedTime to the hash input
            std::string hashInput = *contentStr + std::to_string(lastModifiedTime);

            // Calculate SHA256 hash
            std::string sha256Hash = Mantids30::Core::Helpers::Crypto::calcSHA256(hashInput);

            // Use first 16 hex characters (8 bytes) of the SHA256 hash for the ETAG
            // SHA256 returns a hex string, so take first 16 chars
            this->etagHash = sha256Hash.substr(0, 16);
        }
        else
        {
            this->etagHash = "empty";
        }
    }
    else
    {
        this->etagHash = "empty";
    }
}

std::string Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement::getETag() const
{
    return this->etagHash;
}

// HTTPv1_Server static content methods
void Mantids30::Protocol::HTTP::HTTPv1_Server::setStaticContentElements(const std::map<std::string, StaticContentElement> &value)
{
    m_staticContentElements = value;
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::verifyStaticContentExistence(const string &path)
{
    return m_staticContentElements.find(path) != m_staticContentElements.end();
}

void Mantids30::Protocol::HTTP::HTTPv1_Server::addStaticContent(const string &path, const StaticContentElement &contentElement)
{
    m_staticContentElements[path] = contentElement;
}
