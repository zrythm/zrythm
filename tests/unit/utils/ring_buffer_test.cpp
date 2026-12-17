// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <ranges>
#include <thread>
#include <vector>

#include "utils/ring_buffer.h"

#include <gtest/gtest.h>

TEST (RingBufferTest, BasicOperations)
{
  RingBuffer<int> buffer (4);
  EXPECT_EQ (buffer.capacity (), 4);

  EXPECT_TRUE (buffer.write (1));
  EXPECT_TRUE (buffer.write (2));

  int value;
  EXPECT_TRUE (buffer.read (value));
  EXPECT_EQ (value, 1);
  EXPECT_TRUE (buffer.read (value));
  EXPECT_EQ (value, 2);
  EXPECT_FALSE (buffer.read (value));
}

TEST (RingBufferTest, MultipleOperations)
{
  RingBuffer<int>  buffer (4);
  std::vector<int> input = { 1, 2, 3, 4 };
  EXPECT_TRUE (buffer.write_multiple (input.data (), input.size ()));

  std::vector<int> output (4);
  EXPECT_TRUE (buffer.read_multiple (output.data (), output.size ()));
  EXPECT_EQ (input, output);
}

// A write that does not fit fails and leaves the buffer as it was
TEST (RingBufferTest, WriteMultipleThatDoesNotFitIsRefused)
{
  RingBuffer<int>  buffer (3);
  std::vector<int> input = { 1, 2 };
  ASSERT_TRUE (buffer.write_multiple (input.data (), input.size ()));

  // Two free slots remain, so three elements do not fit
  std::vector<int> too_many = { 3, 4, 5 };
  EXPECT_FALSE (buffer.write_multiple (too_many.data (), too_many.size ()));
  EXPECT_EQ (buffer.read_space (), 2u);

  std::vector<int> output (2);
  EXPECT_TRUE (buffer.read_multiple (output.data (), output.size ()));
  EXPECT_EQ (output, input);
}

TEST (RingBufferTest, PeekOperations)
{
  RingBuffer<int> buffer (4);
  buffer.write (1);
  buffer.write (2);

  int value;
  EXPECT_TRUE (buffer.peek (value));
  EXPECT_EQ (value, 1);

  // Single-element reads consume from the buffer
  int read_val;
  EXPECT_TRUE (buffer.read (read_val));
  EXPECT_EQ (read_val, 1);
  EXPECT_TRUE (buffer.read (read_val));
  EXPECT_EQ (read_val, 2);
}

TEST (RingBufferTest, MultiThreaded)
{
  RingBuffer<int>   buffer (1024);
  std::atomic<bool> done{ false };
  std::atomic<int>  sum{ 0 };

  // Producer thread
  std::thread producer ([&] () {
    for (int i = 1; i <= 1000; i++)
      {
        while (!buffer.write (i))
          {
            std::this_thread::yield ();
          }
      }
    done = true;
  });

  // Consumer thread
  std::thread consumer ([&] () {
    int value;
    while (!done || buffer.read (value))
      {
        if (buffer.read (value))
          {
            sum += value;
          }
      }
  });

  producer.join ();
  consumer.join ();

  EXPECT_GT (sum, 0);
}

// A producer that keeps the ring full and a consumer that drains it
// share only the two heads: every block the consumer reads is a run of
// consecutive values the producer wrote
TEST (RingBufferTest, FullRingStaysConsistentBetweenProducerAndConsumer)
{
  constexpr size_t  capacity = 64;
  constexpr size_t  block = 60;
  constexpr int     blocks_to_write = 20000;
  RingBuffer<int>   buffer (capacity);
  std::atomic<bool> producer_done{ false };
  std::atomic<bool> every_block_intact{ true };

  std::vector<int> producer_block (block);
  std::vector<int> consumer_block (block);

  std::jthread producer ([&] {
    int value = 0;
    for (const auto _ : std::views::iota (0, blocks_to_write))
      {
        for (auto &sample : producer_block)
          {
            sample = value++;
          }
        // Retry until the consumer made room, which keeps the ring full
        while (!buffer.write_multiple (producer_block.data (), block))
          {
            std::this_thread::yield ();
          }
      }
    producer_done = true;
  });

  std::jthread consumer ([&] {
    while (!producer_done)
      {
        if (!buffer.read_multiple (consumer_block.data (), block))
          {
            continue;
          }
        for (const auto i : std::views::iota (1u, block))
          {
            if (consumer_block[i] != consumer_block[i - 1] + 1)
              {
                every_block_intact = false;
                return;
              }
          }
      }
  });

  producer.join ();
  consumer.join ();

  EXPECT_TRUE (every_block_intact);
}
