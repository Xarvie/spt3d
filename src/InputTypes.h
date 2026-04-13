#pragma once

#include <cstdint>
#include <string>

namespace spt3d {
    struct TouchEvent {
        enum Type : uint8_t { Begin, Move, End, Cancel };

        Type type = Begin;
        int id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float timestamp = 0.0f;
    };

    struct KeyEvent {
        enum Type : uint8_t { Down, Up, Repeat };

        Type type = Down;
        std::string key;
        std::string code;
        int scancode = 0;
        bool shift = false;
        bool ctrl = false;
        bool alt = false;
        bool meta = false;
        float timestamp = 0.0f;
    };

    struct MouseEvent {
        enum Type : uint8_t { Down, Up, Move, Wheel };

        Type type = Move;
        int button = 0;
        float x = 0.0f;
        float y = 0.0f;
        float deltaX = 0.0f;
        float deltaY = 0.0f;
        float wheelX = 0.0f;
        float wheelY = 0.0f;
        float timestamp = 0.0f;
    };
} // namespace spt3d
