#pragma once

#include <Mantids30/DataFormat/JSON/json.h>

#include <Mantids30/Core/Memory/streamable_object.h>


#include <cstdint>
#include <functional>
#include <map>
#include <memory> // std::unique_ptr / std::shared_ptr were used without including this
#include <optional>
#include <string>
#include <vector>

namespace Mantids30::Scripting {

using ApiCallback_t = std::function<boost::json::value(
    const std::string &baseApiUrl,
    const uint32_t &apiVersion,
    const std::string &methodType,
    const std::string &endpointName,
    const boost::json::value &postParameters)>;


class MantidsLang : public Mantids30::Core::Memory::Streams::StreamableObject
{
public:
    /** @brief Native function receiving a borrowed context pointer and a typed JSON argument. */
    using InternalFunction_t = std::function<boost::json::value(void *, const boost::json::value &)>;

    /** @brief Functions available to output expressions, nested blocks and rendered files. */
    std::map<std::string, InternalFunction_t> internalFunctions;

    /** @brief Borrowed callback context; its lifetime must cover template rendering. */
    void *internalFunctionContext = nullptr;

    struct Token
    {
        enum class Type : uint8_t {
            DATA,
            SUBTAG
        } type = Type::DATA;
        std::unique_ptr<MantidsLang> subTag = nullptr;
        std::string tagName;
        std::vector<char> buffer;
    };

    MantidsLang(const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &source,
                const std::shared_ptr<boost::json::value> &jsonContext = nullptr,
                MantidsLang *parent = nullptr,
                ApiCallback_t apiCallback = nullptr);

    /** @brief Parse the source and render it, returning false on source or output failure. */
    bool streamTo(Mantids30::Core::Memory::Streams::StreamableObject *out) override;

    /** @brief Buffer template bytes and render the root tokens when EOF is received. */
    std::optional<size_t> writeImpl(const void *buf, const size_t &count) override;

    ApiCallback_t apiCallback;

    /** @brief Return true when no literal data or structural tags have been parsed. */
    bool isEmpty() const;

    void setDefaultPath(const std::string &newDefaultPath);

private:
    /** @brief Find a complete tag without treating quoted text or JSON object braces as delimiters. */
    static bool findTag(const std::string &text, size_t searchStart, size_t &tagStart, size_t &tagLength);

    /** @brief Find the matching bracket, respecting nested brackets and quoted JSON/path strings. */
    static size_t findClosingBracket(const std::string &text, size_t bracketStart);

    /**
     * @brief Resolve a path, JSON literal or native function call for an output command.
     * @return A typed JSON value (null for missing paths), or nullopt for invalid expressions.
     * @param functionDepth Native call nesting depth, limited to 64 to bound stack use.
     */
    std::optional<boost::json::value> evaluateParameter(const std::string &expression,
                                                       const boost::json::value &currentJsonContext,
                                                       size_t functionDepth = 0) const;

    static std::string trimCopy(const std::string &in);
    static std::string extractCommandName(const std::string &tagName);

    bool printJSON( const std::string &action , const boost::json::value & value);
    /** @brief Render a block for each collection entry, propagating nested output failures. */
    bool iterateJSON(const std::string &foreachParam, const boost::json::value &currentJsonContext, const Token &token, size_t depth);
    /** @brief Render a matching conditional block and propagate nested output failures. */
    bool checkConditionalOnJSON(const std::string &conditional, const boost::json::value &currentJsonContext, const Token &token, size_t depth);

    /** @brief Render parsed tokens, stopping and marking writeStatus on output failure. */
    void processTokens(const boost::json::value & currentJsonContext, size_t depth = 0);
    void parseTagsFromBuffer();

    // Parse-only recursion for EOF: flushes pending buffers of the open subtag chain.
    void finalizeParsing();

    /** @brief Create a nested parser with the current output, context and file base. */
    void addSubTagToken(const std::string &tagName, bool activate);
    void createSubTag(const std::string &tagName);
    void closeSubTag(const std::string &dataAfterClosing);

    // Guarantees that tokens.back() is a writable DATA token.
    Token &currentDataToken();

    //std::string tag;
    std::string expectedClosingTag;

    std::string defaultPath;

    // INSIDE TAG STATUS:
    std::vector<Token> tokens;

    std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> source;
    std::shared_ptr<boost::json::value> jsonContext;
    Mantids30::Core::Memory::Streams::StreamableObject *output = nullptr;

    // Parent pointer for nested context tracking
    MantidsLang *parent = nullptr;

    // Current active subtag (when inside a subtag, writes go here)
    MantidsLang *activeSubTag = nullptr;

    // EOF state
    bool eofReached = false;

    // This subtag already found its {{/NAME}}; it must not accept more data.
    bool closed = false;

    // true for {{#tag!}} self-closing tags, false for block tags (foreach, if)
    bool selfClosing = false;
};

} // namespace Mantids30::Scripting
