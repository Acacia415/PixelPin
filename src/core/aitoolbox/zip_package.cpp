#include "zip_package.hpp"

#include <array>

namespace swooframe::core::toolbox {
namespace {

constexpr auto crcTable = [] {
    std::array<uint32_t, 256> values{};
    for (uint32_t i = 0; i < values.size(); ++i) {
        auto value = i;
        for (int b = 0; b < 8; ++b) value = (value >> 1) ^ ((value & 1) ? 0xedb8'8320u : 0u);
        values[i] = value;
    }
    return values;
}();

uint32_t crc32(QByteArrayView data) {
    uint32_t crc = 0xffff'ffffu;
    for (const uint8_t byte : data) crc = (crc >> 8) ^ crcTable[(crc ^ byte) & 255];
    return ~crc;
}

void appendLittle(QByteArray& out, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.append(static_cast<char>(value & 255));
        value >>= 8;
    }
}

}  // namespace

ZipPackage::ZipPackage(const QString& path) : file_(path), good_(file_.open(QIODevice::WriteOnly)) {}

void ZipPackage::write(QByteArrayView bytes) {
    if (good_ && file_.write(bytes.data(), bytes.size()) != bytes.size()) good_ = false;
}

void ZipPackage::add(QByteArray name, QByteArrayView content) {
    if (!good_ || name.isEmpty() || name.size() > UINT16_MAX || entries_.size() >= UINT16_MAX ||
        file_.pos() + name.size() + content.size() + 30 >= UINT32_MAX) {
        good_ = false;
        return;
    }

    const Entry entry{std::move(name), crc32(content), static_cast<uint32_t>(content.size()), static_cast<uint32_t>(file_.pos())};
    QByteArray local;
    appendLittle(local, 0x0403'4b50, 4);
    appendLittle(local, 20, 2);
    appendLittle(local, 0x0800, 2);
    appendLittle(local, 0, 4);  // Stored method and DOS time.
    appendLittle(local, 33, 2);  // 1980-01-01.
    appendLittle(local, entry.crc, 4);
    appendLittle(local, entry.size, 4);
    appendLittle(local, entry.size, 4);
    appendLittle(local, static_cast<uint32_t>(entry.name.size()), 2);
    appendLittle(local, 0, 2);
    local += entry.name;
    write(local);
    write(content);
    entries_.push_back(entry);
}

bool ZipPackage::finish() {
    if (!good_ || entries_.empty()) return false;
    const auto start = file_.pos();
    for (const auto& entry : entries_) {
        QByteArray directory;
        appendLittle(directory, 0x0201'4b50, 4);
        appendLittle(directory, 20, 2);
        appendLittle(directory, 20, 2);
        appendLittle(directory, 0x0800, 2);
        appendLittle(directory, 0, 4);
        appendLittle(directory, 33, 2);
        appendLittle(directory, entry.crc, 4);
        appendLittle(directory, entry.size, 4);
        appendLittle(directory, entry.size, 4);
        appendLittle(directory, static_cast<uint32_t>(entry.name.size()), 2);
        appendLittle(directory, 0, 4);
        appendLittle(directory, 0, 4);
        appendLittle(directory, 0, 4);
        appendLittle(directory, entry.offset, 4);
        directory += entry.name;
        write(directory);
    }

    if (!good_ || file_.pos() + 22 >= UINT32_MAX) return false;
    QByteArray end;
    appendLittle(end, 0x0605'4b50, 4);
    appendLittle(end, 0, 4);
    appendLittle(end, static_cast<uint32_t>(entries_.size()), 2);
    appendLittle(end, static_cast<uint32_t>(entries_.size()), 2);
    appendLittle(end, static_cast<uint32_t>(file_.pos() - start), 4);
    appendLittle(end, static_cast<uint32_t>(start), 4);
    appendLittle(end, 0, 2);
    write(end);
    return good_ && file_.commit();
}

}  // namespace swooframe::core::toolbox
