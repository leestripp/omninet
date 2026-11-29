// OmniNet - Static File Handler Implementation
#include "StaticHandler.h"
#include "utils/Utils.h"
#include "utils/Logger.h"

#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace OmniNet::HTTP {
using OmniNet::Utils::urlDecode;
using OmniNet::Utils::normalizePath;
using OmniNet::Utils::filenameOf;
using OmniNet::Utils::extensionOf;
using OmniNet::Utils::readFile;
using OmniNet::Utils::escapeHtml;
using OmniNet::Utils::directoryOf;
using OmniNet::Logger;

// ============================================================================
// Static Handler
// ============================================================================

std::unordered_map<std::string, std::string> StaticHandler::s_mimeTypes;
std::once_flag StaticHandler::s_mimeTypesInit;

StaticHandler::StaticHandler(std::string rootDir)
    : m_rootDir(std::move(rootDir)) {
    initMimeTypes();
}

void StaticHandler::initMimeTypes() {
    std::call_once(s_mimeTypesInit, []() {
        s_mimeTypes = {
            {".html", "text/html"},
            {".htm", "text/html"},
            {".css", "text/css"},
            {".js", "application/javascript"},
            {".mjs", "application/javascript"},
            {".json", "application/json"},
            {".xml", "application/xml"},
            {".txt", "text/plain"},
            {".csv", "text/csv"},
            {".png", "image/png"},
            {".jpg", "image/jpeg"},
            {".jpeg", "image/jpeg"},
            {".gif", "image/gif"},
            {".bmp", "image/bmp"},
            {".webp", "image/webp"},
            {".svg", "image/svg+xml"},
            {".ico", "image/x-icon"},
            {".pdf", "application/pdf"},
            {".zip", "application/zip"},
            {".gz", "application/gzip"},
            {".tar", "application/x-tar"},
            {".mp3", "audio/mpeg"},
            {".wav", "audio/wav"},
            {".mp4", "video/mp4"},
            {".webm", "video/webm"},
            {".wasm", "application/wasm"},
            {".woff", "font/woff"},
            {".woff2", "font/woff2"},
            {".ttf", "font/ttf"},
            {".otf", "font/otf"},
            {".eot", "application/vnd.ms-fontobject"},
        };
    });
}

bool StaticHandler::handle(const Request& req, Response& resp) {
    // Only handle GET/HEAD
    if (req.method() != Method::GET && req.method() != Method::HEAD) {
        return false;
    }
    
    std::string path;
    try {
        path = resolvePath(req.path());
        Logger::instance().debugF("[StaticHandler] Resolved path: '%s' -> '%s'", std::string(req.path()).c_str(), path.c_str());
    } catch (const std::exception& e) {
        Logger::instance().errorF("[StaticHandler] Failed to resolve path '%s': %s", std::string(req.path()).c_str(), e.what());
        resp = Response::internalError("Failed to resolve path");
        return true;  // Return true to indicate we handled the request (with error)
    }
    
    if (isHidden(path)) {
        Logger::instance().debugF("[StaticHandler] Path is hidden: %s", path.c_str());
        resp = Response::notFound();
        return false;
    }
    
    std::filesystem::path fsPath(path);
    
    try {
        if (std::filesystem::is_directory(fsPath)) {
            Logger::instance().debugF("[StaticHandler] Path is directory: %s", path.c_str());
            // Try index files
            for (const auto& index : m_indexFiles) {
                auto indexPath = fsPath / index;
                if (std::filesystem::exists(indexPath)) {
                    Logger::instance().debugF("[StaticHandler] Found index file: %s", indexPath.string().c_str());
                    resp = serveFileResponse(req, indexPath.string(), std::string(req.path()));
                    return true;
                }
            }
            
            // Directory listing?
            if (m_allowDirectoryListing) {
                resp = serveDirectory(path, std::string(req.path()));
                return true;
            }
            
            Logger::instance().debug(std::string_view("[StaticHandler] Directory has no index file and listing disabled"));
            resp = Response::notFound();
            return false;
        }
        
        if (std::filesystem::is_regular_file(fsPath)) {
            Logger::instance().debugF("[StaticHandler] Path is regular file: %s", path.c_str());
            resp = serveFileResponse(req, path, std::string(req.path()));
            return true;
        }
        
        Logger::instance().debugF("[StaticHandler] Path does not exist or is not accessible: %s", path.c_str());
        resp = Response::notFound();
    } catch (const std::exception& e) {
        Logger::instance().errorF("[StaticHandler] Filesystem error for path '%s': %s", path.c_str(), e.what());
        resp = Response::internalError("Filesystem error: " + std::string(e.what()));
        return true;  // Return true to indicate we handled the request (with error)
    }
    
    return false;
}

std::string StaticHandler::resolvePath(std::string_view urlPath) const {
    std::string path;
    
    // Decode URL path
    auto decoded = Utils::urlDecode(urlPath);
    
    // Normalize and make absolute
    if (decoded.empty() || decoded == "/") {
        path = m_rootDir;
    } else {
        // Remove leading slash
        if (decoded[0] == '/') {
            decoded = decoded.substr(1);
        }
        
        path = m_rootDir + "/" + decoded;
    }
    
    // Normalize path (resolve .. and .)
    return Utils::normalizePath(path);
}

bool StaticHandler::isHidden(std::string_view path) const {
    auto filename = Utils::filenameOf(path);
    return filename.starts_with(".");
}

std::string StaticHandler::mimeType(std::string_view path) {
    initMimeTypes();
    auto ext = Utils::extensionOf(path);
    auto it = s_mimeTypes.find(std::string(ext));
    if (it != s_mimeTypes.end()) {
        return it->second;
    }
    return "application/octet-stream";
}

void StaticHandler::setMimeType(std::string_view extension, std::string_view mimeType) {
    s_mimeTypes[std::string(extension)] = std::string(mimeType);
}

void StaticHandler::setDefaultFile(std::string filename) {
    m_indexFiles.insert(m_indexFiles.begin(), std::move(filename));
}

std::string_view StaticHandler::defaultFile() const {
    if (m_indexFiles.empty()) return std::string_view();
    return m_indexFiles[0];
}

const std::vector<std::string>& StaticHandler::indexFiles() const {
    return m_indexFiles;
}

void StaticHandler::setIndexFiles(std::vector<std::string> files) {
    m_indexFiles = std::move(files);
}

void StaticHandler::allowDirectoryListing(bool allow) {
    m_allowDirectoryListing = allow;
}

bool StaticHandler::directoryListingAllowed() const {
    return m_allowDirectoryListing;
}

void StaticHandler::setCacheMaxAge(std::chrono::seconds maxAge) {
    m_cacheMaxAge = maxAge;
}

std::chrono::seconds StaticHandler::cacheMaxAge() const {
    return m_cacheMaxAge;
}

Response StaticHandler::serveFile(const std::string& realPath, const std::string& urlPath) {
    return serveFileResponse(Request{}, realPath, urlPath);
}

Response StaticHandler::serveFileResponse(const Request& req, const std::string& realPath,
                                          const std::string& urlPath) {
    Response resp;

    Logger::instance().debugF("[StaticHandler] serveFile: realPath='%s', urlPath='%s'", realPath.c_str(), urlPath.c_str());

    if (!std::filesystem::exists(realPath)) {
        Logger::instance().warnF("[StaticHandler] File does not exist: %s", realPath.c_str());
        return Response::notFound();
    }

    try {
        auto content = Utils::readFile(realPath);
        if (!content) {
            Logger::instance().warnF("[StaticHandler] Failed to read file: %s", realPath.c_str());
            return Response::notFound();
        }

        Logger::instance().debugF("[StaticHandler] Successfully read %zu bytes from %s", content->size(), realPath.c_str());

        const auto etag = ResponseUtil::computeETag(*content);
        resp.setETag(etag);
        resp.setContentType(mimeType(realPath));
        resp.setCacheControl("max-age=" + std::to_string(m_cacheMaxAge.count()));
        resp.setHeader("Accept-Ranges", "bytes");
        resp.setStatus(StatusCode::OK);

        const auto rangeHeader = req.header("Range");
        if (rangeHeader && rangeHeader->starts_with("bytes=") && rangeHeader->find(',') == std::string_view::npos) {
            const auto spec = rangeHeader->substr(6);
            const auto dash = spec.find('-');
            auto parseNumber = [](std::string_view value) -> std::optional<uint64_t> {
                if (value.empty()) return std::nullopt;
                uint64_t number = 0;
                const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return std::nullopt;
                return number;
            };

            bool malformed = dash == std::string_view::npos;
            bool unsatisfiable = false;
            uint64_t first = 0;
            uint64_t last = 0;
            const uint64_t size = content->size();

            if (!malformed) {
                const auto firstText = spec.substr(0, dash);
                const auto lastText = spec.substr(dash + 1);
                if (firstText.empty()) {
                    const auto suffix = parseNumber(lastText);
                    if (!suffix) {
                        malformed = true;
                    } else if (*suffix == 0 || size == 0) {
                        unsatisfiable = true;
                    } else {
                        first = *suffix >= size ? 0 : size - *suffix;
                        last = size - 1;
                    }
                } else {
                    const auto requestedFirst = parseNumber(firstText);
                    const auto requestedLast = lastText.empty() ? std::optional<uint64_t>(size - 1) : parseNumber(lastText);
                    if (!requestedFirst || !requestedLast) {
                        malformed = true;
                    } else if (*requestedFirst >= size) {
                        unsatisfiable = true;
                    } else if (*requestedLast < *requestedFirst) {
                        malformed = true;
                    } else {
                        first = *requestedFirst;
                        last = std::min(*requestedLast, size - 1);
                    }
                }
            }

            // Malformed and multi-range requests are ignored as permitted by
            // RFC 7233. A syntactically valid range beyond EOF is a real 416.
            if (unsatisfiable) {
                Response unsatisfied;
                unsatisfied.setStatus(StatusCode::RANGE_NOT_SATISFIABLE);
                unsatisfied.setHeader("Content-Range", "bytes */" + std::to_string(size));
                unsatisfied.setHeader("Accept-Ranges", "bytes");
                return unsatisfied;
            }
            if (!malformed) {
                std::vector<uint8_t> partial(
                    content->begin() + static_cast<std::ptrdiff_t>(first),
                    content->begin() + static_cast<std::ptrdiff_t>(last + 1));
                resp.setStatus(StatusCode::PARTIAL_CONTENT);
                resp.setHeader("Content-Range", "bytes " + std::to_string(first) + "-" +
                               std::to_string(last) + "/" + std::to_string(size));
                resp.setBody(std::move(partial));
                return resp;
            }
        }

        resp.setBody(std::move(*content));
        return resp;
    } catch (const std::exception& e) {
        Logger::instance().errorF("[StaticHandler] Error serving file '%s': %s", realPath.c_str(), e.what());
        return Response::internalError("Error reading file: " + std::string(e.what()));
    }
}

Response StaticHandler::serveDirectory(const std::string& dirPath, const std::string& urlPath) {
    Response resp;
    resp.setStatus(StatusCode::OK);
    resp.setContentType("text/html; charset=utf-8");
    resp.setBody(generateDirectoryListing(dirPath, urlPath, {}));
    return resp;
}

Response StaticHandler::serveIndex(const std::string& dirPath, const std::string& urlPath) {
    return serveDirectory(dirPath, urlPath);
}

// Shared version constant
constexpr const char* SHARED_VERSION = "0.1.0";

std::string StaticHandler::generateDirectoryListing(
    [[maybe_unused]] const std::string& dirPath,
    const std::string& urlPath,
    [[maybe_unused]] const std::vector<std::string>& entries
) {
    std::ostringstream html;
    html << "<!DOCTYPE html>\n";
    html << "<html><head><title>Index of " << Utils::escapeHtml(urlPath) << "</title></head>\n";
    html << "<body><h1>Index of " << Utils::escapeHtml(urlPath) << "</h1>\n";
    html << "<ul>\n";
    
    // Parent directory link
    if (urlPath != "/") {
        auto parent = Utils::directoryOf(urlPath);
        if (parent.empty()) parent = "/";
        html << "<li><a href=\"" << parent << "\">..</a></li>\n";
    }
    
    html << "</ul>\n";
    html << "<hr><pre>OmniNet Static Server v" << SHARED_VERSION << "</pre>\n";
    html << "</body></html>\n";
    
    return html.str();
}

// ============================================================================
// Static Server
// ============================================================================

StaticServer::StaticServer(std::string urlPrefix, std::string rootDir)
    : StaticHandler(std::move(rootDir)), m_urlPrefix(std::move(urlPrefix)) {}

void StaticServer::handleRequest(const Request& req, Response& resp) {
    auto path = req.path();
    
    // Check prefix
    if (!m_urlPrefix.empty() && !path.starts_with(m_urlPrefix)) {
        return;
    }
    
    // Strip prefix and serve from the remainder.
    if (!m_urlPrefix.empty()) {
        path = path.substr(m_urlPrefix.size());
    }
    
    Request strippedReq = req;
    strippedReq.setPath(std::string(path));
    handle(strippedReq, resp);
}

} // namespace OmniNet::HTTP