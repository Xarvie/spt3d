#pragma once
#include <memory>
#include <string>

namespace spt3d {
    template<typename T>
    struct LoadResult {
        bool success = false;
        std::string error;
        std::shared_ptr<T> data;

        static LoadResult makeSuccess(std::shared_ptr<T> d) { return {true, {}, std::move(d)}; }

        static LoadResult makeError(const std::string &err) { return {false, err, nullptr}; }
    };
} // namespace spt3d
