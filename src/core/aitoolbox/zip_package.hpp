#pragma once

#include <QByteArray>
#include <QSaveFile>

#include <cstdint>
#include <vector>

namespace swooframe::core::toolbox {

class ZipPackage {
public:
    explicit ZipPackage(const QString& path);
    void add(QByteArray name, QByteArrayView content);
    bool finish();

private:
    struct Entry {
        QByteArray name;
        uint32_t crc, size, offset;
    };
    void write(QByteArrayView bytes);
    QSaveFile file_;
    std::vector<Entry> entries_;
    bool good_;
};

}  // namespace swooframe::core::toolbox
