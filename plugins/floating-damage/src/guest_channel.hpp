#pragma once

// Damage numbers for TCP/IP guests, over one NetworkService channel. The host
// sends from its game thread, a guest connects and draws on its UI thread.

#include "guest_numbers.hpp"

#include <D2RLPlugin/api.h>

#include <string>

namespace FloatingDamage::Guests {

// While the plugin loads. Without it, everything else keeps working.
void Start(const D2RL::PluginContext* context) noexcept;
void Stop() noexcept;

// Host, on the game thread. Costs nothing without guests.
void Share(
    std::uint32_t monsterId,
    std::int32_t amount,
    Kind kind,
    Element element,
    LossSource source) noexcept;

// Guest, on the UI thread: draws what arrived since the last frame.
void DrawReceived() noexcept;
// A game starts or ends.
void Reset() noexcept;

std::string Status();

} // namespace FloatingDamage::Guests
