#include "image_export_exif.hpp"

#include <cstdlib>

#include <QDataStream>
#include <QDateTime>
#include <QIODevice>
#include <QtEndian>

namespace swooframe::core {
namespace {

constexpr quint16 ascii = 2;
constexpr quint16 unsignedLong = 4;
constexpr quint16 undefined = 7;
constexpr quint32 subIfd = 8 + 2 + 3 * 12 + 4;
constexpr quint32 dataStart = subIfd + 2 + 8 * 12 + 4;

quint32 pngCrc(QByteArrayView bytes) {
    quint32 crc = 0xffffffff;
    for (const unsigned char byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

QByteArray exifOffset(int offsetSeconds) {
    const int minutes = std::abs(offsetSeconds) / 60;
    auto text = QStringLiteral("%1%2:%3").arg(offsetSeconds < 0 ? QLatin1Char('-') : QLatin1Char('+'))
        .arg(minutes / 60, 2, 10, QLatin1Char('0')).arg(minutes % 60, 2, 10, QLatin1Char('0')).toLatin1();
    text.append('\0');
    return text;
}

}  // namespace

QByteArray imageExifPayload(int width, int height) {
    if (width <= 0 || height <= 0) return {};
    const QDateTime now = QDateTime::currentDateTime();
    auto time = now.toString(QStringLiteral("yyyy:MM:dd HH:mm:ss")).toLatin1();
    time.append('\0');
    const auto offset = exifOffset(now.offsetFromUtc());
    QByteArray payload, data;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    const auto entry = [&](quint16 tag, quint32 value) {
        out << tag << unsignedLong << quint32{1} << value;
    };
    const auto text = [&](quint16 tag, quint16 type, QByteArrayView bytes) {
        out << tag << type << static_cast<quint32>(bytes.size());
        if (bytes.size() <= 4) {
            out.writeRawData(bytes.data(), bytes.size());
            for (qsizetype i = bytes.size(); i < 4; ++i) out << quint8{0};
        } else {
            out << (dataStart + static_cast<quint32>(data.size()));
            data.append(bytes);
            if (data.size() % 2) data.append('\0');
        }
    };

    out.writeRawData("II", 2);
    out << quint16{42} << quint32{8} << quint16{3};
    static constexpr char software[] = "Swooframe " SWOOFRAME_VERSION;
    text(0x0131, ascii, QByteArrayView(software, sizeof(software)));
    text(0x0132, ascii, time);
    entry(0x8769, subIfd);
    out << quint32{0} << quint16{8};
    text(0x9000, undefined, QByteArrayView("0231", 4));
    text(0x9003, ascii, time);
    text(0x9004, ascii, time);
    text(0x9010, ascii, offset);
    text(0x9011, ascii, offset);
    text(0x9012, ascii, offset);
    entry(0xa002, static_cast<quint32>(width));
    entry(0xa003, static_cast<quint32>(height));
    out << quint32{0};
    payload.append(data);
    return payload;
}

bool attachExifToQtImage(QByteArray& encoded, contracts::EncodedImageFormat format, QByteArrayView tiff) {
    using contracts::EncodedImageFormat;
    if (tiff.empty()) return true;
    if (format == EncodedImageFormat::Png) {
        constexpr int ihdrEnd = 33;
        if (encoded.size() < ihdrEnd || !encoded.startsWith("\x89PNG\r\n\x1a\n") ||
            QByteArrayView(encoded).sliced(12, 4) != QByteArrayView("IHDR", 4)) return false;
        QByteArray body = QByteArrayLiteral("eXIf");
        body.append(tiff);
        QByteArray chunk;
        QDataStream stream(&chunk, QIODevice::WriteOnly);
        stream << static_cast<quint32>(tiff.size());
        stream.writeRawData(body.data(), body.size());
        stream << pngCrc(body);
        encoded.insert(ihdrEnd, chunk);
    } else if (format == EncodedImageFormat::Jpeg) {
        if (encoded.size() < 4 || !encoded.startsWith("\xff\xd8") || tiff.size() > 65527) return false;
        qsizetype position = 2;
        if (encoded.size() >= 6 && QByteArrayView(encoded).sliced(2, 2) == QByteArrayView("\xff\xe0", 2)) {
            position = 4 + qFromBigEndian<quint16>(encoded.constData() + 4);
            if (position > encoded.size()) return false;
        }
        QByteArray segment;
        QDataStream stream(&segment, QIODevice::WriteOnly);
        stream << quint16{0xffe1} << static_cast<quint16>(2 + 6 + tiff.size());
        stream.writeRawData("Exif\0\0", 6);
        stream.writeRawData(tiff.data(), tiff.size());
        encoded.insert(position, segment);
    }
    return true;
}

}  // namespace swooframe::core
