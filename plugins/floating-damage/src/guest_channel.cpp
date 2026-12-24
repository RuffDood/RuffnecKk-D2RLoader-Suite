#include "guest_channel.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <optional>
#include <vector>

namespace FloatingDamage::Guests {
namespace {

namespace net = D2RL::Network;
namespace units = D2RL::Units;

constexpr std::uint16_t ChannelId = 1;
// Host and guest need the same value. Change it with the message.
constexpr std::uint64_t ChannelToken = 0x46444E554D530001ULL; // FDNUMS, 1
constexpr std::uint32_t MonsterUnitType = 1;
// 8 messages a second for each guest at 25 frames a second.
constexpr std::uint32_t FramesPerSend = 3;
constexpr std::uint32_t SendsPerCheck = 80;
constexpr std::uint32_t PollMs = 500;
constexpr std::uint32_t HelloEveryMs = 5'000;
constexpr std::uint32_t LongestRetryMs = 30'000;
constexpr std::size_t MaxReceived = 2 * MaxNumbers;

const D2RL::PluginContext* Context{};
const D2RL::NetworkService* Network{};
const D2RL::ThreadService* Threads{};
const D2RL::UnitService* Units{};
net::ChannelHandle Channel{net::InvalidChannelHandle};
D2RL::Threads::CallbackHandle SendCallback{};
D2RL::Threads::CallbackHandle PollCallback{};

// Messages can arrive on the UI or the game thread. No SDK call is made with
// the lock held.
std::mutex Lock;
GuestList List;
std::vector<Number> Received;
std::atomic<std::size_t> GuestCount{};
std::atomic_bool IsGuest{};

struct Totals {
    std::atomic<std::uint64_t> numbers{}, life{}, messages{}, bytes{},
        merged{}, dropped{}, droppedLife{}, limited{}, peakBytes{};
};
Totals Sent;
Totals Got;
std::atomic<std::uint64_t> Invalid{};
// Life of monsters that this guest's game does not have: far from the player.
std::atomic<std::uint64_t> FarLife{};

void Count(std::atomic<std::uint64_t>& total, std::uint64_t more) noexcept {
    total.fetch_add(more, std::memory_order_relaxed);
}

void CountDropped(Totals& totals, const Dropped& dropped) noexcept {
    Count(totals.dropped, dropped.numbers);
    Count(totals.droppedLife, dropped.life);
}

// ---- host ----

// Only a guest calls sendToHost, so the host's own client is never in the list.
void __cdecl OnHostMessage(
        const D2RL::PluginContext*,
        net::ChannelHandle,
        net::PeerHandle peer,
        std::uint16_t messageId,
        const void*,
        std::uint32_t size,
        void*) noexcept {
    if (messageId != HelloMessage || size != 0) {
        Count(Invalid, 1);
        return;
    }
    std::size_t count{};
    {
        const std::lock_guard lock(Lock);
        if (!List.Join(peer)) return;
        count = List.Count();
        GuestCount.store(count, std::memory_order_release);
    }
    D2RL::LogInfoF(Context,
        "FloatingDamage: a guest gets damage numbers from this host (%zu in all).",
        count);
}

SendResult ResultOf(net::Result result) noexcept {
    switch (result) {
    case net::Result::Success: return SendResult::Sent;
    case net::Result::RateLimited:
    case net::Result::Busy:
    case net::Result::Unavailable: return SendResult::TryLater;
    default: return SendResult::Gone;
    }
}

void SendTo(net::PeerHandle peer, const Message& message) noexcept {
    // A guest that left has no player: nothing is sent to it.
    D2RL::PlayerHandle player{D2RL::InvalidPlayerHandle};
    auto result = Network->getPeerPlayer(Context, Channel, peer, &player);
    const auto size = MessageSize(message.header.count);
    if (result == net::Result::Success) {
        result = Network->sendToClient(
            Context, Channel, peer, NumbersMessage, &message, size);
        if (result == net::Result::RateLimited) Count(Sent.limited, 1);
    }
    const auto outcome = ResultOf(result);
    std::uint64_t life{};
    std::size_t left{};
    {
        const std::lock_guard lock(Lock);
        Guest* const guest = List.Find(peer);
        if (guest == nullptr) return;
        life = guest->batch.Life();
        CountDropped(Sent, guest->Finish(outcome));
        if (outcome == SendResult::Gone) List.Leave(peer);
        left = List.Count();
        GuestCount.store(left, std::memory_order_release);
    }
    if (outcome == SendResult::Sent) {
        Count(Sent.messages, 1);
        Count(Sent.bytes, size);
        Count(Sent.numbers, message.header.count);
        Count(Sent.life, life);
    } else if (outcome == SendResult::Gone) {
        D2RL::LogInfoF(Context,
            "FloatingDamage: a guest left; no more numbers go to it (%zu left).",
            left);
    }
}

// Guests without this plugin in this game: at the last look, and the most that
// the log has named. Host frame callback only.
std::uint32_t LastSilent{}, LoggedSilent{};

// A guest without this plugin sends nothing, so only the player count shows it.
void LogSilentGuests() noexcept {
    units::SessionInfo session{};
    session.structSize = units::SessionInfoSize;
    // Not the role: D2RLoader 1.4.2 calls a TCP/IP host SinglePlayer.
    if (Units->getSessionInfo(Context, &session) != units::Result::Success
            || (session.flags & units::SessionHostFields) == 0)
        return;
    const auto known = static_cast<std::uint32_t>(
        GuestCount.load(std::memory_order_acquire)) + 1;
    const auto silent =
        session.playerCount > known ? session.playerCount - known : 0;
    // Twice in a row: a guest that just joined has not said hello yet.
    // Only when it grows: a dead player is not counted, and comes back.
    if (silent == LastSilent && silent > LoggedSilent) {
        LoggedSilent = silent;
        D2RL::LogInfoF(Context,
            "FloatingDamage: %u guest(s) without Floating Damage 2.0 see no damage numbers.",
            silent);
    }
    LastSilent = silent;
}

void __cdecl OnHostFrame(
        const D2RL::PluginContext*,
        const D2RL::Threads::HostFrameEvent* event,
        void*) noexcept {
    static std::uint64_t generation{};
    static std::uint32_t sends{};
    static std::uint64_t bytesBefore{};
    static Message message;
    if (event->generation != generation) {
        generation = event->generation;
        LastSilent = LoggedSilent = 0;
        const std::lock_guard lock(Lock);
        List.Clear();
        GuestCount.store(0, std::memory_order_release);
    }
    if (++sends % SendsPerCheck == 0) LogSilentGuests();
    if (GuestCount.load(std::memory_order_acquire) == 0) return;
    std::array<net::PeerHandle, 8> peers{};
    std::size_t due{};
    {
        const std::lock_guard lock(Lock);
        for (auto& guest : List)
            if (guest.Due()) peers[due++] = guest.peer;
    }
    for (std::size_t index{}; index < due; ++index) {
        {
            const std::lock_guard lock(Lock);
            const Guest* const guest = List.Find(peers[index]);
            if (guest == nullptr) continue;
            message = guest->batch.Get();
        }
        SendTo(peers[index], message);
    }
    // About one second.
    if (sends % 8 == 0) {
        const auto bytes = Sent.bytes.load(std::memory_order_relaxed);
        const auto second = bytes - bytesBefore;
        bytesBefore = bytes;
        if (second > Sent.peakBytes.load(std::memory_order_relaxed))
            Sent.peakBytes.store(second, std::memory_order_relaxed);
    }
}

// ---- guest ----

void __cdecl OnClientMessage(
        const D2RL::PluginContext*,
        net::ChannelHandle,
        std::uint16_t messageId,
        const void* data,
        std::uint32_t size,
        void*) noexcept {
    if (!IsGuest.load(std::memory_order_acquire)) return;
    Message message;
    if (messageId != NumbersMessage || !Decode(data, size, message)) {
        if (Invalid.fetch_add(1, std::memory_order_relaxed) == 0)
            Context->LogWarn(
                "FloatingDamage: a message from the host was not valid and was ignored.");
        return;
    }
    Count(Got.messages, 1);
    Count(Got.bytes, size);
    const std::lock_guard lock(Lock);
    for (std::size_t index{}; index < message.header.count; ++index) {
        const auto& number = message.numbers[index];
        // Only while no frame is drawn.
        if (Received.size() == MaxReceived) {
            CountDropped(Got, {1, static_cast<std::uint64_t>(number.amount)});
            continue;
        }
        Received.push_back(number);
        Count(Got.numbers, 1);
        Count(Got.life, static_cast<std::uint64_t>(number.amount));
    }
}

const char* WhyRejected(net::RejectionReason reason) noexcept {
    switch (reason) {
    case net::RejectionReason::UnknownPlugin:
    case net::RejectionReason::UnknownChannel:
        return "the host does not run Floating Damage 2.0";
    case net::RejectionReason::ScopeMismatch:
        return "the host has Floating Damage in the other plugin folder (global or mod)";
    case net::RejectionReason::Incompatible:
        return "the host runs another version of Floating Damage";
    default:
        return "the host does not answer";
    }
}

// The guest's side of the connection in one game.
struct Connection {
    std::uint64_t generation{};
    std::uint32_t waitMs{};
    std::uint32_t retryMs{PollMs};
    bool guest{};
    bool connected{};
    bool explained{};
    bool stopped{};
};

void LogNoNumbers(Connection& state, net::RejectionReason reason) noexcept {
    if (state.explained) return;
    state.explained = true;
    D2RL::LogInfoF(Context,
        "FloatingDamage: no damage numbers in this game: %s.",
        WhyRejected(reason));
}

void __cdecl OnClientUpdate(
        const D2RL::PluginContext*,
        const D2RL::Threads::ClientUpdateEvent* event,
        void*) noexcept {
    static Connection state;
    if ((event->flags & D2RL::Threads::ClientUpdateLocalPlayerReady) == 0)
        return;
    if (event->generation != state.generation) {
        units::SessionInfo session{};
        session.structSize = units::SessionInfoSize;
        if (Units->getSessionInfo(Context, &session) != units::Result::Success)
            return;
        state = {.generation = event->generation};
        state.guest = session.role == units::SessionRole::MultiplayerClient;
        IsGuest.store(state.guest, std::memory_order_release);
    }
    if (!state.guest || state.stopped) return;
    if (state.waitMs > event->elapsedMs) {
        state.waitMs -= event->elapsedMs;
        return;
    }
    state.waitMs = 0;
    net::ChannelInfo info{};
    info.structSize = net::ChannelInfoSize;
    if (Network->getChannelInfo(Context, Channel, &info)
            != net::Result::Success)
        return;
    switch (info.connectionState) {
    case net::ConnectionState::Connecting:
        return;
    case net::ConnectionState::Connected:
        // Repeated, so a host that lost this guest finds it again.
        if (Network->sendToHost(
                Context, Channel, HelloMessage, nullptr, 0)
                != net::Result::Success)
            return;
        state.waitMs = HelloEveryMs;
        state.retryMs = PollMs;
        if (!state.connected)
            Context->LogInfo(
                "FloatingDamage: damage numbers come from the host of this game.");
        state.connected = true;
        return;
    case net::ConnectionState::Rejected:
        if (info.rejectionReason != net::RejectionReason::HostUnavailable
                && info.rejectionReason != net::RejectionReason::None) {
            LogNoNumbers(state, info.rejectionReason);
            state.stopped = true;
            return;
        }
        if (state.retryMs > 4 * PollMs)
            LogNoNumbers(state, info.rejectionReason);
        break;
    default:
        break;
    }
    (void)Network->connectToHost(Context, Channel);
    state.waitMs = state.retryMs;
    state.retryMs = (std::min)(state.retryMs * 2, LongestRetryMs);
}

const char* BindServices() noexcept {
    (void)Context->QueryService(&Network);
    (void)Context->QueryService(&Threads);
    (void)Context->QueryService(&Units);
    if (!D2RL::HasNetworkServiceField(
            Network, D2RL::NetworkServiceRequiredSize))
        return "the loader has no plugin channels";
    if (!D2RL::HasThreadServiceField(
            Threads, D2RL::ThreadServiceUnregisterCallbackFieldEnd))
        return "the loader has no frame callbacks";
    if (!D2RL::HasUnitServiceField(
            Units, D2RL::UnitServiceGetSessionInfoFieldEnd))
        return "the loader has no session info";
    return nullptr;
}

const char* Register() noexcept {
    if (const char* missing = BindServices()) return missing;
    net::ChannelRegistration channel{};
    channel.structSize = net::ChannelRegistrationSize;
    channel.localChannelId = ChannelId;
    channel.compatibilityToken = ChannelToken;
    channel.hostMessage = OnHostMessage;
    channel.clientMessage = OnClientMessage;
    if (Network->registerChannel(Context, &channel, &Channel)
            != net::Result::Success)
        return "the loader refused the channel";
    D2RL::Threads::HostFrameCallbackRegistration send{};
    send.structSize = D2RL::Threads::HostFrameCallbackRegistrationSize;
    send.everyFrames = FramesPerSend;
    send.callback = OnHostFrame;
    D2RL::Threads::ClientUpdateCallbackRegistration poll{};
    poll.structSize = D2RL::Threads::ClientUpdateCallbackRegistrationSize;
    poll.minIntervalMs = PollMs;
    poll.callback = OnClientUpdate;
    if (Threads->registerHostFrameCallback(Context, &send, &SendCallback)
                != D2RL::Threads::Result::Success
            || Threads->registerClientUpdateCallback(
                Context, &poll, &PollCallback)
                != D2RL::Threads::Result::Success)
        return "the loader refused a frame callback";
    return nullptr;
}

} // namespace

void Start(const D2RL::PluginContext* context) noexcept {
    Context = context;
    if (const char* reason = Register()) {
        D2RL::LogWarnF(Context,
            "FloatingDamage: damage numbers for TCP/IP guests are off: %s.",
            reason);
        Stop();
    }
}

void Stop() noexcept {
    for (auto* callback : {&SendCallback, &PollCallback}) {
        if (*callback != D2RL::Threads::InvalidCallbackHandle)
            (void)Threads->unregisterCallback(Context, *callback);
        *callback = D2RL::Threads::InvalidCallbackHandle;
    }
    if (Channel != net::InvalidChannelHandle)
        (void)Network->unregisterChannel(Context, Channel);
    Channel = net::InvalidChannelHandle;
    Reset();
    const std::lock_guard lock(Lock);
    List.Clear();
    GuestCount.store(0, std::memory_order_release);
}

void Share(
        std::uint32_t monsterId,
        std::int32_t amount,
        Kind kind,
        Element element,
        LossSource source) noexcept {
    if (GuestCount.load(std::memory_order_acquire) == 0) return;
    const Number number{
        .monsterId = monsterId,
        .amount = amount,
        .kind = static_cast<std::uint8_t>(kind),
        .element = static_cast<std::uint8_t>(element),
        .source = source,
    };
    if (!IsValid(number)) return;
    const std::lock_guard lock(Lock);
    for (auto& guest : List) {
        if (guest.peer == net::InvalidPeerHandle) continue;
        const auto added = guest.batch.Add(number);
        if (added == Added::Merged) Count(Sent.merged, 1);
        if (added == Added::Dropped)
            CountDropped(Sent, {1, static_cast<std::uint64_t>(amount)});
    }
}

void DrawReceived() noexcept {
    if (!IsGuest.load(std::memory_order_acquire)) return;
    static std::vector<Number> numbers;
    numbers.clear();
    {
        const std::lock_guard lock(Lock);
        numbers.swap(Received);
    }
    for (const auto& number : numbers) {
        const auto identity = units::Identity(
            D2RL::Lifecycle::UnitType::Monster, number.monsterId);
        D2RL::UnitHandle unit{D2RL::InvalidUnitHandle};
        if (Units->handleFromIdentity(Context, &identity, &unit)
                != units::Result::Success) {
            Count(FarLife, static_cast<std::uint64_t>(number.amount));
            CountDamage(number.amount);
            continue;
        }
        QueueGameDamage(
            number.amount,
            MonsterUnitType,
            number.monsterId,
            static_cast<Kind>(number.kind),
            static_cast<Element>(number.element),
            InTotal(number.source));
    }
}

// Not the role: the client update knows it before the game-joined event comes.
void Reset() noexcept {
    const std::lock_guard lock(Lock);
    Received.clear();
}

std::string Status() {
    const auto value = [](const std::atomic<std::uint64_t>& total) {
        return static_cast<unsigned long long>(
            total.load(std::memory_order_relaxed));
    };
    char text[640]{};
    std::snprintf(text, sizeof(text),
        "FloatingDamage guests: channel=%s; role=%s; guests=%zu; "
        "sent: messages=%llu, bytes=%llu, peak_bytes_per_second=%llu, numbers=%llu, life=%llu, "
        "merged=%llu, rate_limited=%llu, dropped=%llu, dropped_life=%llu; "
        "received: messages=%llu, numbers=%llu, life=%llu, far_life=%llu, dropped=%llu; invalid=%llu.",
        Channel != net::InvalidChannelHandle ? "registered" : "off",
        IsGuest.load(std::memory_order_acquire) ? "guest" : "host or single player",
        GuestCount.load(std::memory_order_acquire),
        value(Sent.messages), value(Sent.bytes), value(Sent.peakBytes),
        value(Sent.numbers), value(Sent.life), value(Sent.merged),
        value(Sent.limited), value(Sent.dropped), value(Sent.droppedLife),
        value(Got.messages), value(Got.numbers), value(Got.life),
        value(FarLife), value(Got.dropped), value(Invalid));
    return text;
}

} // namespace FloatingDamage::Guests
