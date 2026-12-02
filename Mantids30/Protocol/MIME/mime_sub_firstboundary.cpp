#include "mime_sub_firstboundary.h"
using namespace Mantids30::Protocol::MIME;
using namespace Mantids30;

MIME_Sub_FirstBoundary::MIME_Sub_FirstBoundary()
{
    setParseStrategy(Mantids30::Core::Memory::Streams::SubParser::ParseStrategy::MULTIDELIMITER);
    setBoundary("XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX");
    m_subParserName = "MIME_Sub_FirstBoundary";
}

std::string MIME_Sub_FirstBoundary::getBoundary() const
{
    return m_boundary;
}

void MIME_Sub_FirstBoundary::setBoundary(const std::string &value)
{
    clear();
    setParseMultiDelimiter({"--" + value + "\r\n", "--" + value + "--\r\n"});
    // Max 512 bytes of trash before the first boundary...
    setParseDataTargetSize(value.size() + 512);
    m_boundary = value;
}

Mantids30::Core::Memory::Streams::SubParser::ParseResult MIME_Sub_FirstBoundary::parse()
{
    if (isStreamEnded() || getFoundDelimiter().empty())
    {
        return ParseResult::PARSE_ERROR;
    }
#ifdef DEBUG
    printf("Initial Delimiter %s received on MIME First Boundary.\n", boundary.c_str());
    fflush(stdout);
#endif
    return Mantids30::Core::Memory::Streams::SubParser::ParseResult::GOTO_NEXT_SUBPARSER;
}
