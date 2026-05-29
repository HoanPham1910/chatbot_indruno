#pragma once
#include <Arduino.h>

class MemoryPrint : public Print {
public:
    MemoryPrint(uint8_t* buffer, size_t maxLen)
        : _buffer(buffer), _maxLen(maxLen), _pos(0), _overflow(false) {}

    size_t write(uint8_t b) override {
        if (_pos >= _maxLen) {
            _overflow = true;
            return 0;
        }

        _buffer[_pos++] = b;
        return 1;
    }

    size_t write(const uint8_t* data, size_t len) override {
        if (!data || len == 0) return 0;

        size_t freeSpace = _maxLen - _pos;

        if (len > freeSpace) {
            len = freeSpace;
            _overflow = true;
        }

        memcpy(_buffer + _pos, data, len);
        _pos += len;

        return len;
    }

    size_t length() const {
        return _pos;
    }

    bool overflow() const {
        return _overflow;
    }

    void reset() {
        _pos = 0;
        _overflow = false;
    }

private:
    uint8_t* _buffer;
    size_t _maxLen;
    size_t _pos;
    bool _overflow;
};