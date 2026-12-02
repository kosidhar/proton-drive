// Qt 5 builds only (Plasma 5, #617): what Qt 6 has and the parsers use, but Qt 5 doesn't.
#pragma once

#include <QtGlobal>

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <QByteArray>
#include <cstring>

// Qt 6.0 added QByteArrayView. This is the part of it the parsers use: a non-owning view of bytes, which the caller
// keeps alive while the view is used.
class QByteArrayView {
public:
    constexpr QByteArrayView() noexcept = default;
    constexpr QByteArrayView(const char *data, qsizetype size) noexcept : m_data(data), m_size(size) {}
    QByteArrayView(const char *text) noexcept : m_data(text), m_size(text ? qsizetype(std::strlen(text)) : 0) {}
    QByteArrayView(const QByteArray &bytes) noexcept : m_data(bytes.constData()), m_size(bytes.size()) {}

    constexpr const char *data() const noexcept { return m_data; }
    constexpr qsizetype size() const noexcept { return m_size; }
    constexpr QByteArrayView sliced(qsizetype pos, qsizetype n) const noexcept { return {m_data + pos, n}; }

private:
    const char *m_data = nullptr;
    qsizetype m_size = 0;
};
#endif
