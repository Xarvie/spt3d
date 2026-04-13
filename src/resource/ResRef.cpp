#include "ResRef.h"
#include "../animation/AnimationData.h"
#include "../animation/SkeletonData.h"
#include "../resource/MeshData.h"
#include "../resource/TextureData.h"
#include "ResourceSystem.h"

namespace spt3d {
    template<typename T>
    ResRef<T>::ResRef(ResHandle handle, const std::string &path, ResourceSystem *sys)
        : m_handle(handle), m_path(path), m_system(sys) {
    }

    template<typename T>
    ResRef<T>::~ResRef() { reset(); }

    template<typename T>
    ResRef<T>::ResRef(ResRef &&o) noexcept
        : m_handle(o.m_handle), m_path(std::move(o.m_path)), m_system(o.m_system) {
        o.m_handle = ResHandle::Invalid();
        o.m_system = nullptr;
    }

    template<typename T>
    ResRef<T> &ResRef<T>::operator=(ResRef &&o) noexcept {
        if (this != &o) {
            reset();
            m_handle = o.m_handle;
            m_path = std::move(o.m_path);
            m_system = o.m_system;
            o.m_handle = ResHandle::Invalid();
            o.m_system = nullptr;
        }
        return *this;
    }

    template<typename T>
    ResRef<T> ResRef<T>::clone() const {
        if (m_system && m_handle.Valid()) {
            m_system->addRef(m_handle);
            return ResRef<T>(m_handle, m_path, m_system);
        }
        return ResRef<T>();
    }

    template<typename T>
    void ResRef<T>::reset() {
        if (m_system && m_handle.Valid()) {
            m_system->release(m_handle);
        }
        m_handle = ResHandle::Invalid();
        m_system = nullptr;
        m_path.clear();
    }

    template<typename T>
    bool ResRef<T>::valid() const {
        return m_system && m_handle.Valid() && m_system->isValid(m_handle);
    }

    template<typename T>
    bool ResRef<T>::ready() const {
        return m_system && m_handle.Valid() && m_system->isReady(m_handle);
    }

    template<typename T>
    bool ResRef<T>::loading() const {
        if (!m_system || !m_handle.Valid())
            return false;
        ResState s = m_system->getState(m_handle);
        return s == ResState::Loading || s == ResState::Parsing || s == ResState::Requested;
    }

    template<typename T>
    bool ResRef<T>::failed() const {
        return m_system && m_handle.Valid() && m_system->getState(m_handle) == ResState::Failed;
    }

    template<typename T>
    ResState ResRef<T>::state() const {
        return m_system ? m_system->getState(m_handle) : ResState::Empty;
    }

    template<typename T>
    std::string ResRef<T>::error() const {
        if (m_system && m_handle.Valid()) {
            return m_system->getError(m_handle);
        }
        return "";
    }

    template<typename T>
    T *ResRef<T>::get() const {
        return m_system ? m_system->get<T>(m_handle) : nullptr;
    }

    template<typename T>
    std::shared_ptr<T> ResRef<T>::getShared() const {
        return m_system ? m_system->getShared<T>(m_handle) : nullptr;
    }

    template class ResRef<MeshData>;
    template class ResRef<SkeletonData>;
    template class ResRef<AnimationData>;
    template class ResRef<TextureData>;
} // namespace spt3d
