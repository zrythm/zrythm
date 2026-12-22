// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <cstdint>
#include <functional>
#include <ranges>
#include <thread>
#include <vector>

#include "utils/hazard_slot.h"

#include <gtest/gtest.h>

namespace zrythm::utils
{

namespace
{

/** An object with a value, to see that the right one was read. */
struct Value
{
  explicit Value (int v) : value (v) { }
  int value;
};

}

TEST (HazardSlotTest, ExchangeReturnsTheReplacedObject)
{
  HazardSlot<Value> slot;
  Value             a (1);
  Value             b (2);

  EXPECT_EQ (slot.load (), nullptr);
  EXPECT_EQ (slot.exchange (&a), nullptr);
  EXPECT_EQ (slot.load (), &a);
  EXPECT_EQ (slot.exchange (&b), &a);
  EXPECT_EQ (slot.load (), &b);
}

TEST (HazardSlotTest, AcquireHoldsTheObjectUntilCleared)
{
  HazardSlot<Value>    slot;
  HazardPointer<Value> hazard_pointer;
  slot.register_hazard_pointer (hazard_pointer);
  Value a (1);
  slot.exchange (&a);

  EXPECT_EQ (hazard_pointer.get (), nullptr);
  EXPECT_EQ (slot.acquire (hazard_pointer), &a);
  EXPECT_EQ (hazard_pointer.get (), &a);
  EXPECT_TRUE (slot.any_hazard_pointer_matches ([] (const Value *) {
    return true;
  }));

  hazard_pointer.clear ();
  EXPECT_EQ (hazard_pointer.get (), nullptr);
  EXPECT_FALSE (slot.any_hazard_pointer_matches ([] (const Value *) {
    return true;
  }));
}

TEST (HazardSlotTest, AcquireTakesTheObjectInstalledSince)
{
  HazardSlot<Value>    slot;
  HazardPointer<Value> hazard_pointer;
  slot.register_hazard_pointer (hazard_pointer);
  Value a (1);
  Value b (2);
  slot.exchange (&a);

  // The thread holds a, then b replaces a before the thread takes it again
  EXPECT_EQ (slot.acquire (hazard_pointer), &a);
  slot.exchange (&b);
  const auto is_a = [&a] (const Value * object) { return object == &a; };
  EXPECT_TRUE (slot.any_hazard_pointer_matches (is_a));

  EXPECT_EQ (slot.acquire (hazard_pointer), &b);
  EXPECT_EQ (hazard_pointer.get (), &b);
  EXPECT_FALSE (slot.any_hazard_pointer_matches (is_a));
}

TEST (HazardSlotTest, AcquireOfAnEmptySlotReturnsNull)
{
  HazardSlot<Value>    slot;
  HazardPointer<Value> hazard_pointer;
  slot.register_hazard_pointer (hazard_pointer);

  EXPECT_EQ (slot.acquire (hazard_pointer), nullptr);
  EXPECT_EQ (hazard_pointer.get (), nullptr);
}

TEST (HazardSlotTest, UnregisteredHazardPointerIsNotSeen)
{
  HazardSlot<Value>    slot;
  HazardPointer<Value> hazard_pointer;
  slot.register_hazard_pointer (hazard_pointer);
  Value a (1);
  hazard_pointer.set (&a);

  slot.unregister_hazard_pointer (hazard_pointer);
  EXPECT_FALSE (slot.any_hazard_pointer_matches ([] (const Value *) {
    return true;
  }));
}

/**
 * @brief Readers keep taking whatever the slot holds while the control
 * thread replaces the object and frees the replaced one.
 *
 * A reader touches only the object its hazard pointer holds, and the
 * control thread frees an object only after no hazard pointer holds it.
 * At the end the last object a reader read is a replacement.
 */
TEST (HazardSlotTest, ReplacedObjectIsFreedAfterTheLastReaderLeftIt)
{
  static constexpr int kReaders = 4;
  static constexpr int kReplacements = 2000;

  HazardSlot<Value> slot;
  // Declared before the reader threads, which use them
  std::vector<HazardPointer<Value>> hazard_pointers (kReaders);
  for (auto &hazard_pointer : hazard_pointers)
    {
      slot.register_hazard_pointer (hazard_pointer);
    }
  slot.exchange (new Value (0));

  std::atomic<bool> stop{ false };
  // The number of objects the readers read, and the value of the last one
  std::atomic<std::uint64_t> reads{};
  std::atomic<int>           last_value{};
  const auto                 read = [&] (HazardPointer<Value> &hazard_pointer) {
    while (!stop.load (std::memory_order_relaxed))
      {
        const Value * object = slot.acquire (hazard_pointer);
        if (object != nullptr)
          {
            last_value.store (object->value, std::memory_order_relaxed);
            reads.fetch_add (1, std::memory_order_relaxed);
          }
      }
  };

  std::vector<std::jthread> readers;
  for (auto &hazard_pointer : hazard_pointers)
    {
      readers.emplace_back (read, std::ref (hazard_pointer));
    }

  // The replacements start once a reader has read an object
  while (reads.load (std::memory_order_relaxed) == 0)
    {
      std::this_thread::yield ();
    }

  for (const auto i : std::views::iota (1, kReplacements + 1))
    {
      Value *    replacement = new Value (i);
      Value *    replaced = slot.exchange (replacement);
      const auto holds_replaced = [&] (const Value * object) {
        return object == replaced;
      };
      while (slot.any_hazard_pointer_matches (holds_replaced))
        {
          std::this_thread::yield ();
        }
      delete replaced;
    }

  stop.store (true);
  readers.clear ();
  delete slot.load ();

  // The control thread frees a replacement only after every reader that
  // held it took the object installed since
  EXPECT_GT (last_value.load (), 0);
}

} // namespace zrythm::utils
