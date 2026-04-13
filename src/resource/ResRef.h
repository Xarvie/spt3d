#pragma once
#include "ResHandle.h"
#include <memory>
#include <string>

namespace spt3d {
    class ResourceSystem;

    // =========================================================================
    //  ResRef<T> — Move-only smart reference to a loaded resource
    // =========================================================================
    //  LIFETIME REQUIREMENT:
    //  ResRef holds a raw pointer to ResourceSystem. The ResourceSystem MUST
    //  outlive all ResRef instances. This is guaranteed by the typical usage:
    //    - ResourceSystem is created at startup (global/unique_ptr in main)
    //    - All ResRef instances are owned by game objects/stack variables
    //    - ResourceSystem::shutdown() is called after all game objects destroyed
    //
    //  If you need a ResRef that can outlive ResourceSystem, store the data
    //  directly (std::shared_ptr<T> via getShared()) instead.
    // =========================================================================
    template<typename T>
    class ResRef {
    public:
        ResRef() = default;

        ~ResRef();

        ResRef(const ResRef &) = delete;

        ResRef &operator=(const ResRef &) = delete;

        ResRef(ResRef &&o) noexcept;

        ResRef &operator=(ResRef &&o) noexcept;

        ResRef clone() const;

        void reset();

        bool valid() const;

        bool ready() const;

        bool loading() const;

        bool failed() const;

        ResHandle handle() const { return m_handle; }

        ResState state() const;

        const std::string &path() const { return m_path; }

        std::string error() const;

        T *get() const;

        T *operator->() const { return get(); }

        T &operator*() const { return *get(); }

        explicit operator bool() const { return ready(); }

        std::shared_ptr<T> getShared() const;

    private:
        friend class ResourceSystem;

        ResRef(ResHandle handle, const std::string &path, ResourceSystem *sys);

        ResHandle m_handle;
        std::string m_path;
        ResourceSystem *m_system = nullptr;
    };
} // namespace spt3d
