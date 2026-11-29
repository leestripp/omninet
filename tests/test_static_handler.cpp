#include "http/StaticHandler.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

using namespace OmniNet::HTTP;

namespace {
int failures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::string body(const Response& response) {
    const auto data = response.body();
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

std::string header(const Response& response, const char* name) {
    const auto value = response.header(name);
    return value ? std::string(*value) : std::string();
}

Response requestFile(StaticHandler& handler, const std::string& range = {}) {
    Request request;
    request.setMethod(Method::GET);
    request.setPath("/sample.bin");
    if (!range.empty()) request.setHeader("range", range);
    Response response;
    expect(handler.handle(request, response), "static file request is handled");
    return response;
}

void expectRange(StaticHandler& handler, const std::string& range,
                 const std::string& expectedBody, const std::string& expectedContentRange) {
    const auto response = requestFile(handler, range);
    expect(response.statusInt() == 206, "valid range returns 206");
    expect(body(response) == expectedBody, "206 contains exactly the requested bytes");
    expect(header(response, "Content-Range") == expectedContentRange, "206 Content-Range is exact");
    expect(header(response, "Accept-Ranges") == "bytes", "byte ranges are advertised");
}
}

int main() {
    const auto directory = std::filesystem::temp_directory_path() /
                           ("omninet-static-range-" + std::to_string(getpid()));
    std::filesystem::create_directories(directory);
    {
        std::ofstream output(directory / "sample.bin", std::ios::binary);
        output << "0123456789";
    }

    StaticHandler handler(directory.string());
    const auto full = requestFile(handler);
    expect(full.statusInt() == 200, "no Range preserves ordinary 200");
    expect(body(full) == "0123456789", "ordinary response contains complete file");
    expect(header(full, "Accept-Ranges") == "bytes", "ordinary response advertises ranges");

    expectRange(handler, "bytes=0-3", "0123", "bytes 0-3/10");
    expectRange(handler, "bytes=4-", "456789", "bytes 4-9/10");
    expectRange(handler, "bytes=-3", "789", "bytes 7-9/10");
    expectRange(handler, "bytes=-50", "0123456789", "bytes 0-9/10");
    expectRange(handler, "bytes=8-100", "89", "bytes 8-9/10");

    for (const auto& range : {"bytes=10-", "bytes=-0"}) {
        const auto response = requestFile(handler, range);
        expect(response.statusInt() == 416, "unsatisfiable range returns 416");
        expect(header(response, "Content-Range") == "bytes */10", "416 reports actual file size");
        expect(response.bodySize() == 0, "416 has no media body");
    }

    for (const auto& range : {"items=0-3", "bytes=abc", "bytes=4-2", "bytes=0-1,4-5"}) {
        const auto response = requestFile(handler, range);
        expect(response.statusInt() == 200, "malformed or multiple ranges are ignored");
        expect(body(response) == "0123456789", "ignored range returns complete file");
    }

    std::filesystem::remove_all(directory);
    if (failures == 0) std::cout << "All static byte-range tests passed\n";
    return failures == 0 ? 0 : 1;
}
