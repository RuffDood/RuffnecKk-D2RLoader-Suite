#pragma once

// The numbers that a TCP/IP host sends to its guests: the message, what waits
// for each guest, and the checks on arrival. D2RLoader's combat events run on
// the host only. No SDK call is made here, so the tests need no game.

#include "floating_damage.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace FloatingDamage::Guests {

// Rapid is a hit in a stream that the host put into the running total.
enum class LossSource : std::uint8_t { Direct, Periodic, CrushingBlow, Rapid };

constexpr bool InTotal(LossSource source) noexcept {
    return source == LossSource::Periodic || source == LossSource::Rapid;
}

// One visible life loss of a monster, as it travels.
struct Number {
    std::uint32_t monsterId{};
    std::int32_t amount{};
    std::uint8_t kind{};
    std::uint8_t element{};
    LossSource source{};
    std::uint8_t reserved{};
};
static_assert(sizeof(Number) == 12);

struct Header {
    std::uint16_t version{};
    std::uint16_t count{};
};
static_assert(sizeof(Header) == 4);

inline constexpr std::uint16_t HelloMessage = 1;
inline constexpr std::uint16_t NumbersMessage = 2;
inline constexpr std::uint16_t MessageVersion = 1;
inline constexpr std::size_t MaxNumbers = 256;
// A life total is an 8.8 value, so its whole part is never larger.
inline constexpr std::int32_t MaxAmount =
    std::numeric_limits<std::int32_t>::max() >> 8;

struct Message {
    Header header{};
    std::array<Number, MaxNumbers> numbers{};
};
inline constexpr std::size_t MaxMessageSize = sizeof(Message);
static_assert(MaxMessageSize <= 4096, "the SDK sends at most 4096 bytes");

constexpr std::uint32_t MessageSize(std::size_t count) noexcept {
    return static_cast<std::uint32_t>(sizeof(Header) + count * sizeof(Number));
}

constexpr bool IsValid(const Number& number) noexcept {
    return number.amount > 0 && number.amount <= MaxAmount
        && number.kind <= static_cast<std::uint8_t>(Kind::Critical)
        && number.element <= static_cast<std::uint8_t>(LastElement)
        && number.source <= LossSource::Rapid
        && number.reserved == 0;
}

// False for anything that is not a whole, valid message. Nothing of it is used then.
inline bool Decode(
        const void* data, std::uint32_t size, Message& message) noexcept {
    if (data == nullptr || size < sizeof(Header) || size > sizeof(Message))
        return false;
    std::memcpy(&message.header, data, sizeof(Header));
    const auto count = message.header.count;
    if (message.header.version != MessageVersion || count == 0
            || count > MaxNumbers || size != MessageSize(count))
        return false;
    std::memcpy(message.numbers.data(),
        static_cast<const std::uint8_t*>(data) + sizeof(Header),
        count * sizeof(Number));
    for (std::size_t index{}; index < count; ++index)
        if (!IsValid(message.numbers[index])) return false;
    return true;
}

enum class Added { New, Merged, Dropped };

// What waits for one guest. Losses for a running total become one number for
// each monster and element, because poison alone gives 25 a second. Hits stay
// apart until it is full.
class Batch {
public:
    Added Add(const Number& number) noexcept {
        const bool full = message_.header.count == MaxNumbers;
        if (InTotal(number.source) || full) {
            for (std::size_t index{}; index < message_.header.count; ++index) {
                auto& waiting = message_.numbers[index];
                if (waiting.monsterId != number.monsterId
                        || waiting.kind != number.kind
                        || waiting.element != number.element
                        || InTotal(waiting.source) != InTotal(number.source)
                        || (!full && waiting.source != number.source)
                        || waiting.amount > MaxAmount - number.amount)
                    continue;
                waiting.amount += number.amount;
                return Added::Merged;
            }
        }
        if (full) return Added::Dropped;
        message_.numbers[message_.header.count++] = number;
        return Added::New;
    }

    std::size_t Count() const noexcept { return message_.header.count; }
    const Message& Get() const noexcept { return message_; }
    void Clear() noexcept { message_.header.count = 0; }
    std::uint64_t Life() const noexcept {
        std::uint64_t life{};
        for (std::size_t index{}; index < Count(); ++index)
            life += static_cast<std::uint64_t>(message_.numbers[index].amount);
        return life;
    }

private:
    Message message_{{MessageVersion, 0}, {}};
};

enum class SendResult { Sent, TryLater, Gone };

struct Dropped {
    std::uint64_t numbers{};
    std::uint64_t life{};
};

// One guest on the host. When the loader takes no more messages, the numbers
// wait and merge, and the pause doubles. After GiveUp turns they are too old
// to show and are dropped.
class Guest {
public:
    static constexpr unsigned GiveUp = 8;

    std::uint64_t peer{};
    Batch batch;

    bool Due() noexcept {
        if (peer == 0 || batch.Count() == 0) return false;
        if (pause_ == 0) return true;
        --pause_;
        ++waited_;
        return false;
    }

    // Gone is for the owner, who frees the place.
    Dropped Finish(SendResult result) noexcept {
        if (result == SendResult::TryLater && ++waited_ < GiveUp) {
            pause_ = step_;
            step_ *= 2;
            return {};
        }
        const Dropped dropped = result == SendResult::Sent
            ? Dropped{} : Dropped{batch.Count(), batch.Life()};
        batch.Clear();
        pause_ = 0;
        waited_ = 0;
        step_ = 1;
        return dropped;
    }

private:
    unsigned pause_{};
    unsigned waited_{};
    unsigned step_{1};
};

// The host's guests. The game allows eight players, one of them the host.
class GuestList {
public:
    // True when the peer is new. A guest says hello again every few seconds.
    bool Join(std::uint64_t peer) noexcept {
        if (peer == 0 || Find(peer) != nullptr) return false;
        Guest* const free = Find(0);
        if (free == nullptr) return false;
        *free = Guest{};
        free->peer = peer;
        ++count_;
        return true;
    }

    void Leave(std::uint64_t peer) noexcept {
        Guest* const guest = peer != 0 ? Find(peer) : nullptr;
        if (guest == nullptr) return;
        *guest = Guest{};
        --count_;
    }

    void Clear() noexcept {
        for (auto& guest : guests_) guest = Guest{};
        count_ = 0;
    }

    Guest* Find(std::uint64_t peer) noexcept {
        for (auto& guest : guests_)
            if (guest.peer == peer) return &guest;
        return nullptr;
    }

    std::size_t Count() const noexcept { return count_; }
    auto begin() noexcept { return guests_.begin(); }
    auto end() noexcept { return guests_.end(); }

private:
    std::array<Guest, 8> guests_{};
    std::size_t count_{};
};

} // namespace FloatingDamage::Guests
