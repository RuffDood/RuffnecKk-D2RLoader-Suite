#pragma once

// Gold transfer rules of client command 0x27, for a transfer that the loader refused because the stash is far away.

#include <cstdint>
#include <limits>

namespace ruffneckk::remote_stash::gold {

struct Request {
    bool deposit{};
    std::int32_t amount{};
};

// A withdrawal is stored as amount - 1, a deposit as the complement of that value (SDK BankGoldCommand). 0 is invalid.
constexpr auto Decode(std::uint32_t field) noexcept -> Request {
    const bool deposit = (field >> 31U) != 0;
    const std::uint32_t value = deposit ? ~field : field;
    constexpr auto Max = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
    return {deposit, value < Max ? static_cast<std::int32_t>(value + 1U) : 0};
}

struct Balance {
    std::int32_t carried{};
    std::int32_t bank{};
};

struct Plan {
    bool valid{};
    Balance after{};
};

// `claimed` is what the client showed. The host refuses a transfer that was planned on other amounts.
constexpr auto Resolve(
    Balance now,
    Balance claimed,
    Request request,
    std::uint32_t carriedLimit,
    std::uint32_t bankLimit
) noexcept -> Plan {
    if (now.carried < 0 || now.bank < 0 || request.amount <= 0) return {};
    if (now.carried != claimed.carried || now.bank != claimed.bank) return {};
    const std::int64_t source = request.deposit ? now.carried : now.bank;
    const std::int64_t target = request.deposit ? now.bank : now.carried;
    const std::int64_t limit = request.deposit ? bankLimit : carriedLimit;
    if (request.amount > source || target + request.amount > limit
        || target + request.amount > std::numeric_limits<std::int32_t>::max()) {
        return {};
    }
    const auto left = static_cast<std::int32_t>(source - request.amount);
    const auto filled = static_cast<std::int32_t>(target + request.amount);
    return {true, request.deposit ? Balance{left, filled} : Balance{filled, left}};
}

} // namespace ruffneckk::remote_stash::gold
