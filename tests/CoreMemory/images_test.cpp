#include <Mantids30/Core/Memory/images.h>
#include <Mantids30/Core/Helpers/encoders.h>

#include <array>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

using Mantids30::Core::Helpers::Encoders;
using Mantids30::Core::Memory::Images;

namespace MemoryTests::ImageInspection
{
/** @brief Keep assertions active in release builds. */
void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Test metadata, limits, exact stream boundaries and adversarial container sections. */
void testImages()
{
    const std::string png = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAFklEQVR4nGNkYPjPwMDAxMDAwMDAAAALHwEDmIWXfgAAAABJRU5ErkJggg==";
    const std::string jpeg = "data:image/jpeg;base64,/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAACAAIDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDxyiiiv3E8w//Z";
    const std::string gif = "data:image/gif;base64,R0lGODdhAgACAIEAAAAA/wAAAAAAAAAAACwAAAAAAgACAAAIBgABCAQQEAA7";
    const Images::Limits limits{2 * 1024 * 1024, 4096, 4096};
    const std::array<std::pair<std::string, std::string_view>, 3> fixtures{{
        {png, "image/png"}, {jpeg, "image/jpeg"}, {gif, "image/gif"}}};
    require(!Images::inspect({}, limits), "Empty container accepted");
    std::mt19937 random(20261130);
    for (const auto &[url, mime] : fixtures)
    {
        const auto original = Encoders::decodeFromBase64(url.substr(url.find(',') + 1));
        auto bytes = original;
        const auto info = Images::inspect(bytes, limits);
        require(info && info->mimeType == mime && info->width == 2 && info->height == 2, "Incorrect detected image metadata");
        require(bytes == original, "Inspection modified the original container");
        require(!Images::inspect(bytes, {}), "Unconfigured limits accepted");
        require(!Images::inspect(bytes, {bytes.size() - 1, 4096, 4096}), "Byte limit ignored");
        require(!Images::inspect(bytes, {limits.maxBytes, 1, 4096}), "Width limit ignored");
        require(!Images::inspect(bytes, {limits.maxBytes, 4096, 1}), "Height limit ignored");
        require(!Images::inspect(bytes + 'x', limits), "Trailing container bytes accepted");
        for (size_t length = 0; length < bytes.size(); ++length)
        {
            require(!Images::inspect(std::string_view(bytes).substr(0, length), limits), "Truncated container accepted");
        }
        // Mutated payloads may be structurally valid: the contract excludes pixel decompression.
        for (size_t attempt = 0; attempt < 5000; ++attempt)
        {
            auto mutated = bytes;
            for (size_t mutation = 0; mutation < 8; ++mutation)
            {
                mutated.at(random() % mutated.size()) = static_cast<char>(random());
            }
            if (attempt % 2 == 0)
            {
                mutated.resize(random() % (mutated.size() + 1));
            }
            static_cast<void>(Images::inspect(mutated, limits));
        }
    }
    auto pngBytes = Encoders::decodeFromBase64(png.substr(png.find(',') + 1));
    pngBytes.replace(8, 4, 4, static_cast<char>(0xff));
    require(!Images::inspect(pngBytes, limits), "PNG oversized chunk accepted");
    auto jpegBytes = Encoders::decodeFromBase64(jpeg.substr(jpeg.find(',') + 1));
    jpegBytes.replace(4, 2, 2, static_cast<char>(0xff));
    require(!Images::inspect(jpegBytes, limits), "JPEG oversized segment accepted");
    auto gifBytes = Encoders::decodeFromBase64(gif.substr(gif.find(',') + 1));
    gifBytes.at(36) = static_cast<char>(0xff);
    require(!Images::inspect(gifBytes, limits), "GIF oversized sub-block accepted");
}
} // namespace MemoryTests::ImageInspection

using namespace MemoryTests::ImageInspection;

/** @brief Run generic image inspection without an account database, JSON policy or image codec. */
int main()
{
    try
    {
        testImages();
        std::cout << "Image stream inspection tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
