#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace spt3d {
    struct HttpRequest {
        std::string url;
        std::string method = "GET";
        std::string body;
        std::vector<std::pair<std::string, std::string> > headers;
        int timeout = 30000;
    };

    struct HttpResponse {
        int statusCode = 0;
        std::string body;
        std::string error;
        std::string errMsg;
        bool success = false;
    };
} // namespace spt3d
