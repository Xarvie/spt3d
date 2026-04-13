#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace spt3d {
    struct FsResult {
        uint64_t id = 0;
        bool success = false;
        std::string error;
        std::vector<uint8_t> data;
    };

    struct WriteResult {
        uint64_t id = 0;
        bool success = false;
        std::string error;
    };

    using ReadCallback = std::function<void(const uint8_t *data, size_t size, bool success)>;
    using WriteCallback = std::function<void(bool success, const std::string &error)>;
    using FsResultCallback = std::function<void(FsResult)>;
    using WriteResultCallback = std::function<void(WriteResult)>;

    class IFileSystemProvider {
    public:
        virtual ~IFileSystemProvider() = default;

        virtual const char *scheme() const = 0;

        virtual uint64_t read(const std::string &path, FsResultCallback cb) = 0;

        virtual uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                               WriteResultCallback cb) = 0;

        virtual void cancel(uint64_t id) = 0;
    };
} // namespace spt3d
