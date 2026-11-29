/** @file @brief Ordered JSON object collections with atomic Linux publication. */
#pragma once

#include <boost/json.hpp>
#include <string>

namespace Mantids30::DataFormat::JSON {

/**
 * @brief Read immediate regular .json files in filename order.
 * @param path Collection directory; a missing directory yields an empty array.
 * @return One object per file, preserving nested arrays and filename order.
 * @throws std::exception On malformed JSON, non-object documents, nonregular JSON entries or I/O errors.
 */
boost::json::array readConfigDirectory(const std::string &path);

/**
 * @brief Atomically replace an ordered collection using a sibling staging directory.
 * @param path Collection directory; its parent must exist and permit replacement.
 * @param definitions One JSON object per file; id or name labels escaped filenames.
 * @throws std::exception On invalid definitions, unsupported platforms or persistence errors.
 * @note Linux only. Existing collections require renameat2(RENAME_EXCHANGE) support.
 *       Publication never exposes a partially written collection. Concurrent readers
 *       requiring a snapshot must synchronize with writers. New files have mode 0600;
 *       unrelated non-.json entries are preserved. Cleanup after publication is best effort.
 *       Atomic visibility does not guarantee recovery after a power failure.
 */
void writeConfigDirectory(const std::string &path, const boost::json::array &definitions);

} // namespace Mantids30::DataFormat::JSON
