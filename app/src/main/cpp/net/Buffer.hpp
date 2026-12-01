#pragma once
// Leitura/escrita de tipos do protocolo Minecraft Java (VarInt, String, etc.)
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace mc {

class ByteWriter {
public:
    std::vector<uint8_t> data;

    void u8(uint8_t v) { data.push_back(v); }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void u16(uint16_t v) { u8(v >> 8); u8(v & 0xFF); }
    void i64(int64_t v) {
        for (int i = 7; i >= 0; --i) u8((uint64_t(v) >> (i * 8)) & 0xFF);
    }
    void varint(int32_t value) {
        uint32_t v = uint32_t(value);
        do {
            uint8_t b = v & 0x7F;
            v >>= 7;
            if (v) b |= 0x80;
            u8(b);
        } while (v);
    }
    void string(const std::string& s) {
        varint(int32_t(s.size()));
        data.insert(data.end(), s.begin(), s.end());
    }
    void bytes(const uint8_t* p, size_t n) { data.insert(data.end(), p, p + n); }
};

class ByteReader {
public:
    ByteReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    explicit ByteReader(const std::vector<uint8_t>& v) : p_(v.data()), n_(v.size()) {}

    size_t remaining() const { return n_ - pos_; }
    uint8_t u8() { need(1); return p_[pos_++]; }
    bool boolean() { return u8() != 0; }
    int64_t i64() {
        need(8);
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v = (v << 8) | p_[pos_++];
        return int64_t(v);
    }
    int32_t varint() {
        uint32_t result = 0;
        int shift = 0;
        while (true) {
            uint8_t b = u8();
            result |= uint32_t(b & 0x7F) << shift;
            if (!(b & 0x80)) break;
            shift += 7;
            if (shift >= 35) throw std::runtime_error("VarInt grande demais");
        }
        return int32_t(result);
    }
    std::string string() {
        int32_t len = varint();
        if (len < 0) throw std::runtime_error("String com tamanho negativo");
        need(size_t(len));
        std::string s(reinterpret_cast<const char*>(p_ + pos_), size_t(len));
        pos_ += size_t(len);
        return s;
    }
    void skip(size_t n) { need(n); pos_ += n; }

private:
    void need(size_t n) const {
        if (n_ - pos_ < n) throw std::runtime_error("Fim inesperado do pacote");
    }
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
};

} // namespace mc
