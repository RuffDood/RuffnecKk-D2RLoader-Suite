#include "guest_numbers.hpp"

#include <iostream>
#include <memory>

namespace {

using namespace FloatingDamage;
using namespace FloatingDamage::Guests;

int Failures{};

void Expect(bool condition, const char* message) {
    if (condition) return;
    ++Failures;
    std::cerr << message << '\n';
}

Number Tick(std::uint32_t monster, std::int32_t amount, Element element = Element::Poison) {
    return {monster, amount, 0, static_cast<std::uint8_t>(element), LossSource::Periodic};
}

Number Hit(std::uint32_t monster, std::int32_t amount, Kind kind = Kind::Normal) {
    return {monster, amount, static_cast<std::uint8_t>(kind), 0, LossSource::Direct};
}

void MessageChecks() {
    Batch batch;
    batch.Add(Hit(7, 120, Kind::Critical));
    batch.Add(Tick(8, 3, Element::Bleed));
    const Message sent = batch.Get();
    const auto size = MessageSize(sent.header.count);
    Message got;
    Expect(size == 28 && Decode(&sent, size, got), "a valid message is refused");
    Expect(got.header.count == 2 && got.numbers[0].monsterId == 7
        && got.numbers[0].amount == 120 && got.numbers[0].kind == 1
        && got.numbers[1].element == 6
        && got.numbers[1].source == LossSource::Periodic,
        "a number changed on the way");

    Expect(!Decode(nullptr, size, got), "no data is accepted");
    Expect(!Decode(&sent, 0, got) && !Decode(&sent, 3, got), "a cut header is accepted");
    Expect(!Decode(&sent, size - 1, got) && !Decode(&sent, size + 1, got),
        "a size that does not match the count is accepted");
    const auto refused = [&](auto&& change, const char* what) {
        Message bad = sent;
        change(bad);
        Expect(!Decode(&bad, size, got), what);
    };
    refused([](Message& m) { m.header.version = 2; }, "another version is accepted");
    refused([](Message& m) { m.header.count = 0; }, "an empty message is accepted");
    refused([](Message& m) { m.header.count = 0xFFFF; }, "a count above the limit is accepted");
    refused([](Message& m) { m.numbers[1].amount = 0; }, "a zero loss is accepted");
    refused([](Message& m) { m.numbers[1].amount = -5; }, "a negative loss is accepted");
    refused([](Message& m) { m.numbers[1].amount = MaxAmount + 1; }, "too large a loss is accepted");
    refused([](Message& m) { m.numbers[1].kind = 2; }, "an unknown kind is accepted");
    refused([](Message& m) { m.numbers[1].element = 7; }, "an unknown element is accepted");
    refused([](Message& m) { m.numbers[1].source = static_cast<LossSource>(4); },
        "an unknown source is accepted");
    refused([](Message& m) { m.numbers[1].reserved = 1; }, "a reserved byte is accepted");
}

void Batching() {
    Batch batch;
    std::int64_t life{};
    for (int tick = 0; tick < 25; ++tick) {
        batch.Add(Tick(1, 6 + tick % 2));
        life += 6 + tick % 2;
    }
    Expect(batch.Count() == 1 && batch.Life() == static_cast<std::uint64_t>(life),
        "ticks of one monster do not become one number with the same life");
    batch.Add(Tick(1, 5, Element::Bleed));
    batch.Add(Tick(2, 5));
    Expect(batch.Count() == 3, "ticks of another color or monster were merged");
    batch.Add(Hit(1, 10));
    batch.Add(Hit(1, 10));
    batch.Add(Hit(1, 10, Kind::Critical));
    Expect(batch.Count() == 6, "hits were merged with room left");

    Number fire = Hit(1, 2);
    fire.source = LossSource::Rapid;
    batch.Add(fire);
    batch.Add(fire);
    Expect(batch.Count() == 7, "hits of a stream do not become one number");

    const auto full = std::make_unique<Batch>();
    for (std::uint32_t monster = 0; monster < MaxNumbers; ++monster)
        Expect(full->Add(Hit(monster, 1)) == Added::New, "a number was lost with room left");
    Expect(full->Add(Hit(3, 4)) == Added::Merged && full->Life() == MaxNumbers + 4,
        "a full batch does not add up hits of one monster");
    Expect(full->Add(Hit(3, 4, Kind::Critical)) == Added::Dropped
        && full->Add(Hit(9'999, 4)) == Added::Dropped
        && full->Count() == MaxNumbers, "a full batch grew or changed a kind");
    Expect(full->Add(Tick(3, 4, Element::Physical)) == Added::Dropped,
        "a tick went into a hit's number");
    Message got;
    Expect(Decode(&full->Get(), MessageSize(MaxNumbers), got), "a full message is refused");

    Batch large;
    large.Add(Tick(1, MaxAmount));
    Expect(large.Add(Tick(1, 1)) == Added::New && large.Count() == 2,
        "a merged number passed the largest amount");
}

void Waiting() {
    Guest guest;
    guest.peer = 5;
    Expect(!guest.Due(), "an empty message is sent");
    guest.batch.Add(Tick(1, 6));
    Expect(guest.Due() && guest.Finish(SendResult::Sent).numbers == 0
        && guest.batch.Count() == 0, "a sent message stays");

    guest.batch.Add(Tick(1, 6));
    unsigned turns{}, sends{};
    Dropped dropped;
    for (; turns < 50 && dropped.numbers == 0; ++turns) {
        guest.batch.Add(Tick(1, 6));
        if (!guest.Due()) continue;
        ++sends;
        dropped = guest.Finish(SendResult::TryLater);
    }
    Expect(dropped.numbers == 1 && dropped.life == 6 * (turns + 1u) && turns <= 12
        && sends <= 4, "a refused message is retried too often, too long, or lost uncounted");
    guest.batch.Add(Tick(1, 6));
    Expect(guest.Due(), "the pause stays after the numbers were dropped");
    guest.Finish(SendResult::TryLater);
    Expect(!guest.Due() && guest.batch.Count() == 1 && guest.Due(),
        "a refused message is not kept for the next turn");
}

void Peers() {
    GuestList list;
    Expect(!list.Join(0) && list.Count() == 0, "no peer is accepted");
    Expect(list.Join(11) && !list.Join(11) && list.Count() == 1, "a second hello adds the peer again");
    list.Find(11)->batch.Add(Hit(1, 9));
    list.Leave(11);
    list.Leave(11);
    Expect(list.Count() == 0 && list.Find(11) == nullptr, "a peer that left stays");
    Expect(list.Join(12) && list.Find(12)->batch.Count() == 0,
        "a new peer gets numbers of the one before");
    for (std::uint64_t peer = 20; peer < 27; ++peer) list.Join(peer);
    Expect(list.Count() == 8 && !list.Join(99), "more peers than places");
    list.Clear();
    Expect(list.Count() == 0 && list.Join(99), "a new game keeps old peers");
}

} // namespace

int main() {
    MessageChecks();
    Batching();
    Waiting();
    Peers();
    if (Failures == 0) std::cout << "Floating Damage guest numbers: PASS\n";
    return Failures == 0 ? 0 : 1;
}
