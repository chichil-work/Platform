#pragma once

#include <platform/kernel/Export.hpp>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace platform::kernel {

// Идентификатор записи. Новые id создаются на клиенте, без обращения к серверу.
class PLATFORM_KERNEL_EXPORT Uuid {
public:
    using Bytes = std::array<std::uint8_t, 16>;

    // Нулевой UUID.
    constexpr Uuid() noexcept = default;
    explicit constexpr Uuid(const Bytes& value) noexcept : bytes_(value) {}

    // UUID версии 7 (RFC 9562). В пределах процесса каждый следующий строго больше предыдущего.
    // Потокобезопасна.
    static Uuid generateV7();

    // Принимает только вид xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx в любом регистре.
    static std::optional<Uuid> parse(std::string_view text) noexcept;

    bool isNil() const noexcept;
    const Bytes& bytes() const noexcept;
    std::string toString() const;

    friend auto operator<=>(const Uuid&, const Uuid&) = default;

private:
    Bytes bytes_{};
};

} // namespace platform::kernel

template <> struct std::hash<platform::kernel::Uuid> {
    PLATFORM_KERNEL_EXPORT std::size_t
    operator()(const platform::kernel::Uuid& uuid) const noexcept;
};
